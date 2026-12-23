#include "chip.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace csim_rampage {

namespace {

float clamp01(float v) {
  return std::clamp(v, 0.0f, 1.0f);
}

float applyMod(float x, CombineMod mod) {
  switch (mod) {
    case CombineMod::None:      return x;
    case CombineMod::OneMinus:  return 1.0f - x;
    case CombineMod::Negate:    return -x;
    case CombineMod::MinusHalf: return x - 0.5f;
  }
  return x;
}

Color4f unpackStageConst(std::uint32_t ar, std::uint32_t gb) {
  // 16-bit signed/unsigned 8.8 or 0..255 channel packing: upper 8 bits of each 16-bit lane.
  // For simplicity in the initial model, support 8-bit channels in [7:0] and [23:16]
  // matching 0x00AA00RR / 0x00GG00BB.
  constexpr float kInv255 = 1.0f / 255.0f;
  return {
      static_cast<float>(ar & 0xFFu) * kInv255,
      static_cast<float>((gb >> 16u) & 0xFFu) * kInv255,
      static_cast<float>(gb & 0xFFu) * kInv255,
      static_cast<float>((ar >> 16u) & 0xFFu) * kInv255,
  };
}

Color4f decodeTexel(const std::uint8_t *vram, std::size_t vramSize,
                    std::uint32_t baseAddr, TexFormat fmt,
                    std::uint32_t x, std::uint32_t y, std::uint32_t width) {
  const std::size_t idx = static_cast<std::size_t>(y) * width + x;
  if (fmt == TexFormat::Argb8888) {
    const std::size_t off = static_cast<std::size_t>(baseAddr) + idx * 4u;
    if (off + 4u > vramSize) return {};
    std::uint32_t p = 0;
    std::memcpy(&p, vram + off, sizeof(p));
    constexpr float kInv255 = 1.0f / 255.0f;
    return {
        static_cast<float>((p >> 16u) & 0xFFu) * kInv255,
        static_cast<float>((p >> 8u) & 0xFFu) * kInv255,
        static_cast<float>(p & 0xFFu) * kInv255,
        static_cast<float>((p >> 24u) & 0xFFu) * kInv255,
    };
  }

  const std::size_t off = static_cast<std::size_t>(baseAddr) + idx * 2u;
  if (off + 2u > vramSize) return {};
  std::uint16_t p = 0;
  std::memcpy(&p, vram + off, sizeof(p));

  switch (fmt) {
    case TexFormat::Rgb565:
      return {
          static_cast<float>((p >> 11u) & 0x1Fu) / 31.0f,
          static_cast<float>((p >> 5u) & 0x3Fu) / 63.0f,
          static_cast<float>(p & 0x1Fu) / 31.0f,
          1.0f,
      };
    case TexFormat::Argb1555:
      return {
          static_cast<float>((p >> 10u) & 0x1Fu) / 31.0f,
          static_cast<float>((p >> 5u) & 0x1Fu) / 31.0f,
          static_cast<float>(p & 0x1Fu) / 31.0f,
          ((p & 0x8000u) != 0u) ? 1.0f : 0.0f,
      };
    case TexFormat::Argb4444:
      return {
          static_cast<float>((p >> 8u) & 0xFu) / 15.0f,
          static_cast<float>((p >> 4u) & 0xFu) / 15.0f,
          static_cast<float>(p & 0xFu) / 15.0f,
          static_cast<float>((p >> 12u) & 0xFu) / 15.0f,
      };
    default:
      return {};
  }
}

Color4f selectColor(CombineInput in, const Color4f &iter, const Color4f &tex,
                    const Color4f &prev, const Color4f &tcu,
                    const Color4f &c0, const Color4f &c1) {
  switch (in) {
    case CombineInput::Zero:   return {0.0f, 0.0f, 0.0f, 0.0f};
    case CombineInput::Iter:   return iter;
    case CombineInput::Tex:    return tex;
    case CombineInput::Prev:   return prev;
    case CombineInput::Tcu:    return tcu;
    case CombineInput::Const0: return c0;
    case CombineInput::Const1: return c1;
    case CombineInput::One:    return {1.0f, 1.0f, 1.0f, 1.0f};
  }
  return {};
}

float evalScalar(std::uint32_t reg, float iter, float tex, float prev, float tcu,
                 float c0, float c1) {
  auto pick = [&](CombineInput in) -> float {
    switch (in) {
      case CombineInput::Zero:   return 0.0f;
      case CombineInput::Iter:   return iter;
      case CombineInput::Tex:    return tex;
      case CombineInput::Prev:   return prev;
      case CombineInput::Tcu:    return tcu;
      case CombineInput::Const0: return c0;
      case CombineInput::Const1: return c1;
      case CombineInput::One:    return 1.0f;
    }
    return 0.0f;
  };

  const float a = applyMod(pick(static_cast<CombineInput>((reg >> 0u) & 0x7u)),
                           static_cast<CombineMod>((reg >> 3u) & 0x3u));
  const float b = applyMod(pick(static_cast<CombineInput>((reg >> 5u) & 0x7u)),
                           static_cast<CombineMod>((reg >> 8u) & 0x3u));
  const float c = applyMod(pick(static_cast<CombineInput>((reg >> 10u) & 0x7u)),
                           static_cast<CombineMod>((reg >> 13u) & 0x3u));
  const float d = applyMod(pick(static_cast<CombineInput>((reg >> 16u) & 0x7u)),
                           static_cast<CombineMod>((reg >> 19u) & 0x3u));
  const float res = (a + b) * c + d;
  return ((reg & (1u << 21u)) != 0u) ? clamp01(res) : res;
}

Color4f evalRgb(std::uint32_t reg, const Color4f &iter, const Color4f &tex,
                const Color4f &prev, const Color4f &tcu,
                const Color4f &c0, const Color4f &c1) {
  const Color4f a = selectColor(static_cast<CombineInput>((reg >> 0u) & 0x7u),
                                iter, tex, prev, tcu, c0, c1);
  const Color4f b = selectColor(static_cast<CombineInput>((reg >> 5u) & 0x7u),
                                iter, tex, prev, tcu, c0, c1);
  const Color4f c = selectColor(static_cast<CombineInput>((reg >> 10u) & 0x7u),
                                iter, tex, prev, tcu, c0, c1);
  const Color4f d = selectColor(static_cast<CombineInput>((reg >> 16u) & 0x7u),
                                iter, tex, prev, tcu, c0, c1);

  const auto aMod = static_cast<CombineMod>((reg >> 3u) & 0x3u);
  const auto bMod = static_cast<CombineMod>((reg >> 8u) & 0x3u);
  const auto cMod = static_cast<CombineMod>((reg >> 13u) & 0x3u);
  const auto dMod = static_cast<CombineMod>((reg >> 19u) & 0x3u);
  const bool doClamp = (reg & (1u << 21u)) != 0u;

  auto comp = [&](float av, float bv, float cv, float dv) {
    const float res = (applyMod(av, aMod) + applyMod(bv, bMod)) * applyMod(cv, cMod) +
                      applyMod(dv, dMod);
    return doClamp ? clamp01(res) : res;
  };

  return {
      comp(a.r, b.r, c.r, d.r),
      comp(a.g, b.g, c.g, d.g),
      comp(a.b, b.b, c.b, d.b),
      1.0f,
  };
}

}  // namespace

Color4f Chip::sampleTexture(std::size_t stage, float s, float t) const {
  const Sst2TmuRegs &tr = tmu_[stage];
  if (vram_ == nullptr || (tr.taMode & kTaEnTexture) == 0u) {
    return {0.0f, 0.0f, 0.0f, 1.0f};
  }

  const std::uint32_t log2W = tr.taLMS & 0xFu;
  const std::uint32_t log2H = (tr.taLMS >> 4u) & 0xFu;
  const std::uint32_t width = 1u << log2W;
  const std::uint32_t height = 1u << log2H;
  const auto fmt = static_cast<TexFormat>((tr.taMode >> kTaFormatShift) & kTaFormatMask);

  auto wrapCoord = [](float u, std::uint32_t dim, bool clamp) -> float {
    if (clamp) {
      return std::clamp(u, 0.0f, 1.0f) * static_cast<float>(dim - 1u);
    }
    float f = u - std::floor(u);
    return f * static_cast<float>(dim);
  };

  const float u = wrapCoord(s, width, (tr.taMode & kTaClampS) != 0u);
  const float v = wrapCoord(t, height, (tr.taMode & kTaClampT) != 0u);

  if ((tr.taMode & kTaBilinear) == 0u) {
    const std::uint32_t x = static_cast<std::uint32_t>(std::floor(u)) % width;
    const std::uint32_t y = static_cast<std::uint32_t>(std::floor(v)) % height;
    return decodeTexel(vram_, vramSize_, tr.taBaseAddr0, fmt, x, y, width);
  }

  const std::uint32_t x0 = static_cast<std::uint32_t>(std::floor(u)) % width;
  const std::uint32_t y0 = static_cast<std::uint32_t>(std::floor(v)) % height;
  const std::uint32_t x1 = ((tr.taMode & kTaClampS) != 0u) ? std::min(x0 + 1u, width - 1u) : ((x0 + 1u) % width);
  const std::uint32_t y1 = ((tr.taMode & kTaClampT) != 0u) ? std::min(y0 + 1u, height - 1u) : ((y0 + 1u) % height);
  const float fx = u - std::floor(u);
  const float fy = v - std::floor(v);

  const Color4f c00 = decodeTexel(vram_, vramSize_, tr.taBaseAddr0, fmt, x0, y0, width);
  const Color4f c10 = decodeTexel(vram_, vramSize_, tr.taBaseAddr0, fmt, x1, y0, width);
  const Color4f c01 = decodeTexel(vram_, vramSize_, tr.taBaseAddr0, fmt, x0, y1, width);
  const Color4f c11 = decodeTexel(vram_, vramSize_, tr.taBaseAddr0, fmt, x1, y1, width);

  auto bilerp = [&](float a00, float a10, float a01, float a11) {
    const float top = a00 + (a10 - a00) * fx;
    const float bot = a01 + (a11 - a01) * fx;
    return top + (bot - top) * fy;
  };
  return {
      bilerp(c00.r, c10.r, c01.r, c11.r),
      bilerp(c00.g, c10.g, c01.g, c11.g),
      bilerp(c00.b, c10.b, c01.b, c11.b),
      bilerp(c00.a, c10.a, c01.a, c11.a),
  };
}

Color4f Chip::evaluateCombiner(const std::array<Color4f, kNumTmuStages> &iterColors,
                               const std::array<float, kNumTmuStages> &sCoords,
                               const std::array<float, kNumTmuStages> &tCoords) const {
  const std::uint32_t numStages = ((regs_.taControl >> kTaNumTmusShift) & kTaNumTmusMask) + 1u;
  const std::uint32_t pushMask = (regs_.taControl >> kTaRecPushShift) & 0xFFu;
  const std::uint32_t popMask = (regs_.taControl >> kTaRecPopShift) & 0xFFu;

  Color4f prev = iterColors[0];
  Color4f pushed = prev;

  for (std::uint32_t stage = 0; stage < numStages; ++stage) {
    const Sst2TmuRegs &tr = tmu_[stage];
    const Color4f iter = iterColors[stage];
    const Color4f tex = sampleTexture(stage, sCoords[stage], tCoords[stage]);
    const Color4f c0 = unpackStageConst(tr.taColorAR0, tr.taColorGB0);
    const Color4f c1 = unpackStageConst(tr.taColorAR1, tr.taColorGB1);

    if ((popMask & (1u << stage)) != 0u) {
      prev = pushed;
    }

    Color4f tcu = evalRgb(tr.taTcuColor, iter, tex, prev, {}, c0, c1);
    tcu.a = evalScalar(tr.taTcuAlpha, iter.a, tex.a, prev.a, 0.0f, c0.a, c1.a);

    Color4f ccu = evalRgb(tr.taCcuColor, iter, tex, prev, tcu, c0, c1);
    ccu.a = evalScalar(tr.taCcuAlpha, iter.a, tex.a, prev.a, tcu.a, c0.a, c1.a);

    if ((pushMask & (1u << stage)) != 0u) {
      pushed = ccu;
    }
    prev = ccu;
  }

  return {clamp01(prev.r), clamp01(prev.g), clamp01(prev.b), clamp01(prev.a)};
}

}  // namespace csim_rampage
