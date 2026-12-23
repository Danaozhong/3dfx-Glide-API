#include "chip.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace csim_rampage {

namespace {

float clamp01(float v) {
  return std::clamp(v, 0.0f, 1.0f);
}

bool evalCompare(CompareFunc func, std::uint32_t incoming, std::uint32_t ref) {
  switch (func) {
    case CompareFunc::Never:        return false;
    case CompareFunc::Less:         return incoming < ref;
    case CompareFunc::Equal:        return incoming == ref;
    case CompareFunc::LessEqual:    return incoming <= ref;
    case CompareFunc::Greater:      return incoming > ref;
    case CompareFunc::NotEqual:     return incoming != ref;
    case CompareFunc::GreaterEqual: return incoming >= ref;
    case CompareFunc::Always:       return true;
  }
  return true;
}

Color4f blendFactorValue(BlendFactor f, const Color4f &src, const Color4f &dst) {
  switch (f) {
    case BlendFactor::Zero:        return {0.0f, 0.0f, 0.0f, 0.0f};
    case BlendFactor::One:         return {1.0f, 1.0f, 1.0f, 1.0f};
    case BlendFactor::SrcAlpha:    return {src.a, src.a, src.a, src.a};
    case BlendFactor::InvSrcAlpha: return {1.0f - src.a, 1.0f - src.a, 1.0f - src.a, 1.0f - src.a};
    case BlendFactor::DstAlpha:    return {dst.a, dst.a, dst.a, dst.a};
    case BlendFactor::InvDstAlpha: return {1.0f - dst.a, 1.0f - dst.a, 1.0f - dst.a, 1.0f - dst.a};
    case BlendFactor::SrcColor:    return src;
    case BlendFactor::InvSrcColor: return {1.0f - src.r, 1.0f - src.g, 1.0f - src.b, 1.0f - src.a};
    case BlendFactor::DstColor:    return dst;
    case BlendFactor::InvDstColor: return {1.0f - dst.r, 1.0f - dst.g, 1.0f - dst.b, 1.0f - dst.a};
  }
  return {1.0f, 1.0f, 1.0f, 1.0f};
}

std::uint32_t packArgb8888(const Color4f &c) {
  const auto r = static_cast<std::uint32_t>(std::lround(clamp01(c.r) * 255.0f));
  const auto g = static_cast<std::uint32_t>(std::lround(clamp01(c.g) * 255.0f));
  const auto b = static_cast<std::uint32_t>(std::lround(clamp01(c.b) * 255.0f));
  const auto a = static_cast<std::uint32_t>(std::lround(clamp01(c.a) * 255.0f));
  return (a << 24u) | (r << 16u) | (g << 8u) | b;
}

std::uint16_t packRgb565(const Color4f &c) {
  const auto r = static_cast<std::uint16_t>(std::lround(clamp01(c.r) * 31.0f));
  const auto g = static_cast<std::uint16_t>(std::lround(clamp01(c.g) * 63.0f));
  const auto b = static_cast<std::uint16_t>(std::lround(clamp01(c.b) * 31.0f));
  return static_cast<std::uint16_t>((r << 11u) | (g << 5u) | b);
}

Color4f unpackRgb565(std::uint16_t p) {
  return {
      static_cast<float>((p >> 11u) & 0x1Fu) / 31.0f,
      static_cast<float>((p >> 5u) & 0x3Fu) / 63.0f,
      static_cast<float>(p & 0x1Fu) / 31.0f,
      1.0f,
  };
}

Color4f unpackArgb(std::uint32_t p) {
  constexpr float kInv255 = 1.0f / 255.0f;
  return {
      static_cast<float>((p >> 16u) & 0xFFu) * kInv255,
      static_cast<float>((p >> 8u) & 0xFFu) * kInv255,
      static_cast<float>(p & 0xFFu) * kInv255,
      static_cast<float>((p >> 24u) & 0xFFu) * kInv255,
  };
}

float edgeFunction(float ax, float ay, float bx, float by, float px, float py) {
  return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
}

}  // namespace

void Chip::drawTriangle(std::uint32_t idxA, std::uint32_t idxB, std::uint32_t idxC) {
  if (stats_ != nullptr) ++stats_->trianglesSubmitted;

  const Vertex &v0 = vertexCache_[idxA & 0x7u];
  const Vertex &v1 = vertexCache_[idxB & 0x7u];
  const Vertex &v2 = vertexCache_[idxC & 0x7u];

  const float area = edgeFunction(v0.x, v0.y, v1.x, v1.y, v2.x, v2.y);
  if (area == 0.0f) {
    if (stats_ != nullptr) ++stats_->trianglesCulled;
    return;
  }

  if ((regs_.suMode & kSuCullEnable) != 0u) {
    const bool cullPositive = (regs_.suMode & kSuCullSign) != 0u;
    if ((cullPositive && area > 0.0f) || (!cullPositive && area < 0.0f)) {
      if (stats_ != nullptr) ++stats_->trianglesCulled;
      return;
    }
  }

  const std::uint32_t bufWidth = regs_.peBufferSize & 0xFFFu;
  const std::uint32_t bufHeight = (regs_.peBufferSize >> 16u) & 0xFFFu;
  if (vram_ == nullptr || bufWidth == 0 || bufHeight == 0) return;

  // Determine active clip rectangle from buffer bounds and suClip[0].
  int clipMinX = 0;
  int clipMinY = 0;
  int clipMaxX = static_cast<int>(bufWidth);
  int clipMaxY = static_cast<int>(bufHeight);

  if ((regs_.suClipEnables & 1u) != 0u) {
    clipMinX = std::max(clipMinX, static_cast<int>((regs_.suClipMinXMaxX[0] >> kClipMinShift) & kClipMask));
    clipMaxX = std::min(clipMaxX, static_cast<int>((regs_.suClipMinXMaxX[0] >> kClipMaxShift) & kClipMask));
    clipMinY = std::max(clipMinY, static_cast<int>((regs_.suClipMinYMaxY[0] >> kClipMinShift) & kClipMask));
    clipMaxY = std::min(clipMaxY, static_cast<int>((regs_.suClipMinYMaxY[0] >> kClipMaxShift) & kClipMask));
  }

  const int minX = std::max(clipMinX, static_cast<int>(std::floor(std::min({v0.x, v1.x, v2.x}))));
  const int maxX = std::min(clipMaxX - 1, static_cast<int>(std::ceil(std::max({v0.x, v1.x, v2.x}))));
  const int minY = std::max(clipMinY, static_cast<int>(std::floor(std::min({v0.y, v1.y, v2.y}))));
  const int maxY = std::min(clipMaxY - 1, static_cast<int>(std::ceil(std::max({v0.y, v1.y, v2.y}))));

  if (minX > maxX || minY > maxY) return;

  const float invArea = 1.0f / area;
  const std::uint32_t numStages = ((regs_.taControl >> kTaNumTmusShift) & kTaNumTmusMask) + 1u;
  const bool hasW = (regs_.suMode & kSuEnW) != 0u;

  for (int y = minY; y <= maxY; ++y) {
    const float py = static_cast<float>(y) + 0.5f;
    for (int x = minX; x <= maxX; ++x) {
      const float px = static_cast<float>(x) + 0.5f;

      const float w0 = edgeFunction(v1.x, v1.y, v2.x, v2.y, px, py) * invArea;
      const float w1 = edgeFunction(v2.x, v2.y, v0.x, v0.y, px, py) * invArea;
      const float w2 = edgeFunction(v0.x, v0.y, v1.x, v1.y, px, py) * invArea;

      if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;

      const float z = w0 * v0.z + w1 * v1.z + w2 * v2.z;
      const float oow = hasW ? (w0 * v0.oow + w1 * v1.oow + w2 * v2.oow) : 1.0f;
      const float invOow = (hasW && oow != 0.0f) ? (1.0f / oow) : 1.0f;

      std::array<Color4f, kNumTmuStages> iterColors{};
      std::array<float, kNumTmuStages> sCoords{};
      std::array<float, kNumTmuStages> tCoords{};

      for (std::uint32_t i = 0; i < numStages; ++i) {
        iterColors[i] = {
            w0 * v0.color[i].r + w1 * v1.color[i].r + w2 * v2.color[i].r,
            w0 * v0.color[i].g + w1 * v1.color[i].g + w2 * v2.color[i].g,
            w0 * v0.color[i].b + w1 * v1.color[i].b + w2 * v2.color[i].b,
            w0 * v0.color[i].a + w1 * v1.color[i].a + w2 * v2.color[i].a,
        };
        if (hasW) {
          sCoords[i] = (w0 * v0.s[i] + w1 * v1.s[i] + w2 * v2.s[i]) * invOow;
          tCoords[i] = (w0 * v0.t[i] + w1 * v1.t[i] + w2 * v2.t[i]) * invOow;
        } else {
          sCoords[i] = w0 * v0.s[i] + w1 * v1.s[i] + w2 * v2.s[i];
          tCoords[i] = w0 * v0.t[i] + w1 * v1.t[i] + w2 * v2.t[i];
        }
      }

      const Color4f shaded = evaluateCombiner(iterColors, sCoords, tCoords);
      writePixel(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y), z, shaded);
    }
  }
}

void Chip::writePixel(std::uint32_t x, std::uint32_t y, float z, const Color4f &color) {
  if (stats_ != nullptr) ++stats_->pixelsIn;

  // 1. Alpha test (peAlphaTest)
  if ((regs_.peAlphaTest & kPeEnAlphaColorTest) != 0u) {
    const auto func = static_cast<CompareFunc>((regs_.peAlphaTest >> kPeAlphaFuncShift) & 0x7u);
    const std::uint32_t ref = (regs_.peAlphaTest >> kPeAlphaRefShift) & 0xFFu;
    const auto alpha8 = static_cast<std::uint32_t>(std::lround(clamp01(color.a) * 255.0f));
    if (!evalCompare(func, alpha8, ref)) {
      if (stats_ != nullptr) ++stats_->pixelsAlphaFailed;
      return;
    }
  }

  const std::uint32_t width = regs_.peBufferSize & 0xFFFu;
  const std::size_t idx = static_cast<std::size_t>(y) * width + x;

  // 2. Depth test & write (16-bit Z in peAuxBufferAddr)
  const auto z16 = static_cast<std::uint16_t>(std::lround(clamp01(z) * 65535.0f));
  const std::size_t auxOff = static_cast<std::size_t>(regs_.peAuxBufferAddr) + idx * 2u;
  if ((regs_.peFbzMode & kPeEnDepthTest) != 0u && auxOff + 2u <= vramSize_) {
    std::uint16_t existingZ = 0;
    std::memcpy(&existingZ, vram_ + auxOff, sizeof(existingZ));
    const auto func = static_cast<CompareFunc>((regs_.peFbzMode >> kPeDepthFuncShift) & kPeDepthFuncMask);
    if (!evalCompare(func, z16, existingZ)) {
      if (stats_ != nullptr) ++stats_->pixelsDepthFailed;
      return;
    }
  }
  if ((regs_.peFbzMode & kPeEnDepthWr) != 0u && auxOff + 2u <= vramSize_) {
    std::memcpy(vram_ + auxOff, &z16, sizeof(z16));
  }

  // 3. Color blend & write (peAlphaMode + peColBufferAddr)
  if ((regs_.peFbzMode & kPeEnColorWr) == 0u) return;

  const std::uint32_t fbFmt = (regs_.peFbzMode >> kPeFbFormatShift) & kPeFbFormatMask;
  const std::size_t bpp = (fbFmt == kPeFbArgb8888) ? 4u : 2u;
  const std::size_t colOff = static_cast<std::size_t>(regs_.peColBufferAddr) + idx * bpp;
  if (colOff + bpp > vramSize_) return;

  Color4f out = color;
  if ((regs_.peAlphaMode & kPeEnAlphaBlend) != 0u) {
    Color4f dst{};
    if (fbFmt == kPeFbArgb8888) {
      std::uint32_t raw = 0;
      std::memcpy(&raw, vram_ + colOff, sizeof(raw));
      dst = unpackArgb(raw);
    } else {
      std::uint16_t raw = 0;
      std::memcpy(&raw, vram_ + colOff, sizeof(raw));
      dst = unpackRgb565(raw);
    }
    const auto srcF = blendFactorValue(
        static_cast<BlendFactor>((regs_.peAlphaMode >> kPeSrcBlendShift) & kPeBlendMask), color, dst);
    const auto dstF = blendFactorValue(
        static_cast<BlendFactor>((regs_.peAlphaMode >> kPeDstBlendShift) & kPeBlendMask), color, dst);
    out = {
        clamp01(color.r * srcF.r + dst.r * dstF.r),
        clamp01(color.g * srcF.g + dst.g * dstF.g),
        clamp01(color.b * srcF.b + dst.b * dstF.b),
        clamp01(color.a * srcF.a + dst.a * dstF.a),
    };
  }

  if (fbFmt == kPeFbArgb8888) {
    const std::uint32_t packed = packArgb8888(out);
    std::memcpy(vram_ + colOff, &packed, sizeof(packed));
  } else {
    const std::uint16_t packed = packRgb565(out);
    std::memcpy(vram_ + colOff, &packed, sizeof(packed));
  }

  if (stats_ != nullptr) ++stats_->pixelsDrawn;
}

}  // namespace csim_rampage
