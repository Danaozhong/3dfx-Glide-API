#include <algorithm>
#include <array>

#include "color_combine.h"
#include "fixed_point.h"
#include "fbi_pixel_pipeline.h"
#include "texture_compression.h"

namespace csim {

namespace {

/// @brief The 4x4 ordered dither matrix.
constexpr int kDitherMatrix[4][4] = {
    {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

/**
 * @brief The kDepthBits pixel depth from the Z iterator.
 *
 * In 16bpp the low 8 bits are fraction and dropped, so the depth moves in
 * steps of 256.
 *
 * @param[in] z64 The Z iterator.
 * @param[in] is32Bpp The color buffer is 32bpp.
 * @param[in] clamp Saturate instead of wrapping, see saturateOrWrap().
 */
FxU32 clampDepth(FxI64 z64, bool is32Bpp, bool clamp)
{
  const FxI32 step = is32Bpp ? 1 : 1 << 8;
  const FxI32 z = signExtend(static_cast<FxU32>(z64 >> kZIteratorFracBits32Bpp),
                             kDepthBits + kIteratorOverflowBits) &
                  -step;
  return saturateOrWrap(z, (1 << kDepthBits) - step, step, clamp);
}

/**
 * @brief The chroma key test.
 * @param[in] r Red, 8 bits.
 * @param[in] g Green, 8 bits.
 * @param[in] b Blue, 8 bits.
 * @param[in] key The chromaKey register: the key, or the low end of the range.
 * @param[in] range The chromaRange register: the high end and the mode.
 * @return True if the pixel is discarded.
 */
bool chromaTest(FxU32 r, FxU32 g, FxU32 b, FxU32 key, FxU32 range)
{
  if (!(range & SST_ENCHROMARANGE)) return ((r << 16) | (g << 8) | b) == (key & 0x00FFFFFF);

  bool rPass = (r >= ((key >> 16) & 0xFF)) && (r <= ((range >> 16) & 0xFF));
  bool gPass = (g >= ((key >> 8) & 0xFF)) && (g <= ((range >> 8) & 0xFF));
  bool bPass = (b >= (key & 0xFF)) && (b <= (range & 0xFF));
  if (range & SST_CHROMARANGE_RED_EX) rPass = !rPass;
  if (range & SST_CHROMARANGE_GREEN_EX) gPass = !gPass;
  if (range & SST_CHROMARANGE_BLUE_EX) bPass = !bPass;
  if (range & SST_CHROMARANGE_BLOCK_OR) return rPass || gPass || bPass;
  return rPass && gPass && bPass;
}

/**
 * @brief Dithers an 8-bit channel to 5 bits.
 * @param[in] v The channel.
 * @param[in] d The value of the dither matrix, 0 to 15.
 */
FxU32 dither5(FxU32 v, int d) { return ((v << 1) - (v >> 4) + (v >> 7) + d) >> 4; }
/**
 * @brief Dithers an 8-bit channel to 6 bits.
 * @param[in] v The channel.
 * @param[in] d The value of the dither matrix, 0 to 15.
 */
FxU32 dither6(FxU32 v, int d) { return ((v << 2) - (v >> 4) + (v >> 6) + d) >> 4; }

/**
 * @brief Increments a 24-bit statistics register.
 * @param[in,out] counter The register.
 */
void increment(volatile FxU32 &counter) { counter = (counter + 1) & 0xFFFFFF; }

/// @brief The alpha comes after the red, green and blue channels.
constexpr int kAlpha = kNumChannelsRgb;
/// @brief The largest value of an 8-bit channel or blend factor.
constexpr FxU32 kChannelMax = 0xFF;
constexpr FxU32 kStencilMax = 0xFF;
constexpr int kStencilShift = 24;  ///< The stencil value is the top byte of the aux buffer.
constexpr FxU32 kDepthMask = 0x00FFFFFF;
/// @brief Fraction bits of a blend factor: factor f scales by (f + 1) / 256.
constexpr int kFactorFractionBits = 8;

/// @name The fields of a 565, 1555 or 8888 pixel of the color buffer
/// @{
constexpr int kRed565Shift = 11;
constexpr int kGreen565Shift = 5;
constexpr int kRed1555Shift = 10;
constexpr int kGreen1555Shift = 5;
constexpr int kBits5 = 5;
constexpr int kBits6 = 6;
constexpr FxU32 kAlphaBit1555 = 0x8000;
constexpr int kRed8888Shift = 16;
constexpr int kGreen8888Shift = 8;
constexpr int kAlpha8888Shift = 24;
/// @}

/// @name The 16-bit floating point W of the fog table
/// @{
constexpr int kWFloatExponentShift = 12;
constexpr FxU32 kWFloatMantissaMask = 0xFFF;
constexpr FxU32 kWFloatMax = 0xFFFF;
constexpr int kWFloatMantissaTopBit = 19;  ///< Where the mantissa starts, minus the exponent.
constexpr int kFogW0_32Shift = 2;          ///< 2.30 to 0.32.
/// @}

/// @name The fog table lookup
/// @{
constexpr int kFogIndexShift = 10;     ///< 64 entries: the exponent and 2 bits of the mantissa.
constexpr int kFogFractionShift = 2;   ///< The next 8 bits interpolate between two entries.
constexpr FxU32 kFogDeltaMask = 0xFC;  ///< The delta has 2 fraction bits.
constexpr FxU32 kFogDeltaZoneBit = 2;  ///< With fog zones, the delta is negative.
constexpr int kFogDeltaShift = 6;
constexpr int kFogDitherShift = 4;     ///< The dither matrix has 4 bits.
/// @}

/// @brief A pixel of the color buffer, 8 bits per channel: red, green, blue
/// and alpha.
using Rgba8 = std::array<FxU32, kNumChannelsRgba>;

/**
 * @brief Expands a channel of a 16bpp pixel to 8 bits by repeating its high
 * bits, so that all ones is 0xFF.
 * @param[in] value The channel.
 * @param[in] bits Its width, 5 or 6.
 */
FxU32 expandChannel(FxU32 value, int bits)
{
  return (value << (8 - bits)) | (value >> (2 * bits - 8));
}

/**
 * @brief Reads the destination pixel of the alpha blend.
 *
 * The alpha comes from the 32bpp color buffer, from the alpha buffer if there
 * is one, from the alpha bit of 15bpp, and is 0xFF otherwise.
 *
 * @param[in] frameBuffer The memory.
 * @param[in] state The decoded mode registers.
 * @param[in] x Pixel column.
 * @param[in] y Pixel row, after the y origin is applied.
 */
Rgba8 readDestination(const FrameBuffer &frameBuffer, const RenderState &state, int x, int y)
{
  const FxU32 pixel = frameBuffer.readPixel(state.color, x, y);
  const FxU32 bufferAlpha =
      state.alphaBuffer ? (frameBuffer.readPixel(state.aux, x, y) & kChannelMax) : kChannelMax;
  switch (state.format) {
  case PixelFormat::Argb8888:
    return {(pixel >> kRed8888Shift) & kChannelMax, (pixel >> kGreen8888Shift) & kChannelMax,
            pixel & kChannelMax, pixel >> kAlpha8888Shift};
  case PixelFormat::Argb1555:
    return {expandChannel((pixel >> kRed1555Shift) & mask(kBits5), kBits5),
            expandChannel((pixel >> kGreen1555Shift) & mask(kBits5), kBits5),
            expandChannel(pixel & mask(kBits5), kBits5),
            state.alphaBuffer ? bufferAlpha : ((pixel & kAlphaBit1555) ? kChannelMax : 0)};
  default:
    return {expandChannel((pixel >> kRed565Shift) & mask(kBits5), kBits5),
            expandChannel((pixel >> kGreen565Shift) & mask(kBits6), kBits6),
            expandChannel(pixel & mask(kBits5), kBits5), bufferAlpha};
  }
}

/**
 * @brief One blend factor, 0 to 0xFF.
 *
 * "Color" of a source factor is the destination color, and the other way
 * round; "same color" is the color of the factor's own operand.
 *
 * @param[in] code The SST_A_* code.
 * @param[in] isSource The factor of the source (the new pixel), not of the
 * destination.
 * @param[in] src The source channel (a color channel, or the alpha for the
 * alpha blend).
 * @param[in] dst The destination channel.
 * @param[in] srcAlpha Alpha of the source.
 * @param[in] dstAlpha Alpha of the destination.
 */
FxU32 blendFactor(FxU32 code, bool isSource, FxU32 src, FxU32 dst, FxU32 srcAlpha, FxU32 dstAlpha)
{
  const FxU32 other = isSource ? dst : src;  // the color of the other operand
  const FxU32 same = isSource ? src : dst;
  switch (code) {
  case SST_A_ZERO: return 0;
  case SST_A_SRCALPHA: return srcAlpha;
  case SST_A_COLOR: return other;
  case SST_A_DSTALPHA: return dstAlpha;
  case SST_A_ONE: return kChannelMax;
  case SST_AOM_SRCALPHA: return kChannelMax - srcAlpha;
  case SST_AOM_COLOR: return kChannelMax - other;
  case SST_AOM_DSTALPHA: return kChannelMax - dstAlpha;
  case SST_A_SAMECOLOR: return same;
  case SST_AOM_SAMECOLOR: return kChannelMax - same;
  case SST_A_SATURATE:  // for the destination: the color before the fog, which is not simulated
    return isSource ? std::min(srcAlpha, kChannelMax - dstAlpha) : kChannelMax;
  default: return isSource ? kChannelMax : 0;  // reserved
  }
}

/**
 * @brief Blends the new pixel with the one in the color buffer:
 * source * source factor + destination * destination factor, per channel.
 *
 * A factor of 0xFF keeps the value, 0 clears it; the others scale it with
 * (factor + 1) / 256, as the hardware does.
 *
 * @param[in,out] pixel Red, green, blue and alpha of the new pixel; the result.
 * @param[in] dest The pixel of the color buffer.
 * @param[in] config The blend factors.
 */
void blend(FxU8 pixel[kNumChannelsRgba], const Rgba8 &dest, const BlendConfig &config)
{
  Rgba8 src;
  for (int i = 0; i < kNumChannelsRgba; i++) src[i] = pixel[i];
  for (int i = 0; i < kNumChannelsRgba; i++) {
    // The alpha channel is blended with its own factors, and its "color" is
    // the alpha.
    const bool isAlpha = (i == kAlpha);
    const FxU32 srcCode = isAlpha ? config.alphaSrc : config.rgbSrc;
    const FxU32 dstCode = isAlpha ? config.alphaDst : config.rgbDst;
    const FxU32 srcFactor = blendFactor(srcCode, true, src[i], dest[i], src[kAlpha], dest[kAlpha]);
    const FxU32 dstFactor = blendFactor(dstCode, false, src[i], dest[i], src[kAlpha], dest[kAlpha]);
    const FxU32 sum = ((src[i] * (srcFactor + 1)) >> kFactorFractionBits) +
                      ((dest[i] * (dstFactor + 1)) >> kFactorFractionBits);
    pixel[i] = static_cast<FxU8>(std::min(sum, kChannelMax));
  }
}

/**
 * @brief The 16-bit floating point W that indexes the fog table: 4 bits of
 * exponent and 12 of mantissa of 1/(1/W), increasing with the distance.
 *
 * A fog table entry i is at W = 2^(3 + i / 4) / (8 - i % 4), see
 * guFogTableIndexToW(): the exponent of 1/W selects 4 entries, 2 mantissa
 * bits one of them.
 *
 * @param[in] oow 1/W of the pixel, 2.30.
 * @return 0 for W up to 1, 0xFFFF for W beyond 65536.
 */
FxU32 fogWFloat(FxI64 oow)
{
  if (oow < 0 || oow >= (FxI64{1} << SST_W_FRACBITS)) return 0;
  const FxU32 fraction = static_cast<FxU32>(oow) << kFogW0_32Shift;  // 0.32
  if ((fraction & 0xFFFF0000u) == 0) return kWFloatMax;
  int exponent = 0;
  while (!(fraction & (0x80000000u >> exponent))) exponent++;
  FxU32 wfloat = (static_cast<FxU32>(exponent) << kWFloatExponentShift) |
                 ((~fraction >> (kWFloatMantissaTopBit - exponent)) & kWFloatMantissaMask);
  if (wfloat < kWFloatMax) wfloat++;
  return wfloat;
}

/**
 * @brief Fogs the color after the color combine: the color moves towards the
 * fog color by the blend factor, which comes from the fog table, the alpha
 * or the depth.
 *
 * @param[in,out] rgb Red, green and blue.
 * @param[in] fog The decoded fog registers.
 * @param[in] oow 1/W of the pixel, 2.30.
 * @param[in] alpha The iterated alpha.
 * @param[in] depth The pixel depth, kDepthBits.
 * @param[in] x Pixel column.
 * @param[in] y Pixel row, after the y origin is applied.
 */
void applyFog(FxU8 rgb[kNumChannelsRgb], const FogConfig &fog, FxI64 oow, FxU32 alpha, FxU32 depth,
              int x, int y)
{
  const FxU32 fogRgb[kNumChannelsRgb] = {(fog.color >> kRed8888Shift) & kChannelMax,
                                         (fog.color >> kGreen8888Shift) & kChannelMax,
                                         fog.color & kChannelMax};
  if (fog.constant) {
    for (int i = 0; i < kNumChannelsRgb; i++) rgb[i] = static_cast<FxU8>(std::min(rgb[i] + fogRgb[i], kChannelMax));
    return;
  }

  FxI32 blendFactor = 0;
  switch (fog.source) {
  case FogSource::Table: {
    const FxU32 wfloat = fogWFloat(oow);
    const FxU32 index = wfloat >> kFogIndexShift;
    const FxU32 delta = fog.delta[index];
    FxI32 step = static_cast<FxI32>((delta & kFogDeltaMask) * ((wfloat >> kFogFractionShift) & kChannelMax));
    if (fog.zones && (delta & kFogDeltaZoneBit)) step = -step;
    step >>= kFogDeltaShift;
    if (fog.dither) step += kDitherMatrix[y & 3][x & 3];
    step >>= kFogDitherShift;
    blendFactor = fog.blend[index] + step;
    break;
  }
  case FogSource::IteratedAlpha: blendFactor = static_cast<FxI32>(alpha); break;
  case FogSource::IteratedZ: blendFactor = static_cast<FxI32>(depth >> (kDepthBits - 8)); break;
  case FogSource::Unsupported: return;
  }
  // A factor f scales by (f + 1) / 256.
  blendFactor = std::clamp(blendFactor, 0, static_cast<FxI32>(kChannelMax)) + 1;

  for (int i = 0; i < kNumChannelsRgb; i++) {
    FxI32 fogged = fog.add ? 0 : static_cast<FxI32>(fogRgb[i]);
    if (!fog.mult) fogged -= rgb[i];
    fogged = (fogged * blendFactor) >> kFactorFractionBits;
    if (!fog.mult) fogged += rgb[i];
    rgb[i] = static_cast<FxU8>(std::clamp(fogged, 0, static_cast<FxI32>(kChannelMax)));
  }
}

/**
 * @brief The stencil value after an operation.
 * @param[in] op The operation.
 * @param[in] stencil The value in the buffer.
 * @param[in] ref The reference value.
 */
FxU32 applyStencilOp(StencilOp op, FxU32 stencil, FxU32 ref)
{
  switch (op) {
  case StencilOp::Keep: return stencil;
  case StencilOp::Zero: return 0;
  case StencilOp::Replace: return ref;
  case StencilOp::IncrementClamp: return std::min(stencil + 1, kStencilMax);
  case StencilOp::DecrementClamp: return stencil > 0 ? stencil - 1 : 0;
  case StencilOp::Invert: return ~stencil & kStencilMax;
  case StencilOp::IncrementWrap: return (stencil + 1) & kStencilMax;
  case StencilOp::DecrementWrap: return (stencil - 1) & kStencilMax;
  }
  return stencil;
}

/// @brief The inputs of the color path for one pixel.
struct Colors {
  FxU8 iterated[4];
  const FxU8 *texture;
  FxU32 color0, color1;
  FxU8 depthAlpha;  ///< High bits of the pixel depth.

  /**
   * @brief The color of an input of the color combine unit.
   * @param[in] source The input.
   * @param[out] out Red, green and blue.
   */
  void rgb(RgbSource source, FxU8 out[3]) const
  {
    auto channels = [&](FxU32 color) {
      out[0] = static_cast<FxU8>(color >> 16);
      out[1] = static_cast<FxU8>(color >> 8);
      out[2] = static_cast<FxU8>(color);
    };
    auto all = [&](FxU32 value) { out[0] = out[1] = out[2] = static_cast<FxU8>(value); };
    switch (source) {
    case RgbSource::Iterated: out[0] = iterated[0]; out[1] = iterated[1]; out[2] = iterated[2]; break;
    case RgbSource::Texture: out[0] = texture[0]; out[1] = texture[1]; out[2] = texture[2]; break;
    case RgbSource::Color0: channels(color0); break;
    case RgbSource::Color1: channels(color1); break;
    case RgbSource::IteratedAlpha: all(iterated[3]); break;
    case RgbSource::TextureAlpha: all(texture[3]); break;
    case RgbSource::Color0Alpha: all(color0 >> 24); break;
    case RgbSource::Color1Alpha: all(color1 >> 24); break;
    case RgbSource::Zero: all(0); break;
    }
  }

  /**
   * @brief The alpha of an input of the alpha combine unit.
   * @param[in] source The input.
   */
  FxU8 alpha(AlphaSource source) const
  {
    switch (source) {
    case AlphaSource::Iterated: return iterated[3];
    case AlphaSource::Texture: return texture[3];
    case AlphaSource::Color0: return static_cast<FxU8>(color0 >> 24);
    case AlphaSource::Color1: return static_cast<FxU8>(color1 >> 24);
    case AlphaSource::Z: return depthAlpha;
    case AlphaSource::W: return 0;  // W is not simulated
    case AlphaSource::Zero: return 0;
    }
    return 0;
  }
};

}  // namespace

void FbiPixelPipeline::shade(const Fragment &fragment, const RenderState &state)
{
  SstRegs &s = context_.sst();
  const int x = fragment.x;
  const int y = state.flipY ? state.yOrigin - fragment.y : fragment.y;
  const bool is32Bpp = state.format == PixelFormat::Argb8888;

  Colors colors;
  colors.iterated[0] = clampIterator(fragment.r, state.clampIterators);
  colors.iterated[1] = clampIterator(fragment.g, state.clampIterators);
  colors.iterated[2] = clampIterator(fragment.b, state.clampIterators);
  colors.iterated[3] = clampIterator(fragment.a, state.clampIterators);
  colors.texture = fragment.texture;
  colors.color0 = state.color0;
  colors.color1 = state.color1;
  FxU32 z = clampDepth(fragment.z64, is32Bpp, state.clampIterators);
  colors.depthAlpha = static_cast<FxU8>(z >> (kDepthBits - 8));

  FxU8 other[4];
  colors.rgb(state.otherRgb, other);
  other[3] = colors.alpha(state.otherAlpha);

  // The alpha mask fails after the chroma key, like the hardware.
  const bool alphaMaskFailed = state.alphaMask && !(other[3] & 1);
  if (alphaMaskFailed) increment(s.stats.fbiAfuncFail);
  if (state.chromaKey &&
      chromaTest(other[0], other[1], other[2], state.chromaKeyColor, state.chromaRange)) {
    increment(s.stats.fbiChromaFail);
    return;
  }
  if (alphaMaskFailed) return;

  CombineInputs inputs;
  colors.rgb(state.mselect7, inputs.mselect7);
  for (int i = 0; i < 3; i++) {
    inputs.mlod[i] = colors.texture[3];
    inputs.mlodFrac[i] = colors.texture[i];
    inputs.addBoth[i] = colors.texture[i];
  }
  inputs.alphaMlod = colors.texture[3];
  inputs.alphaMlodFrac = colors.iterated[3];
  inputs.alphaMaiter = static_cast<FxU8>(colors.color1 >> 24);
  inputs.alphaAddBoth = colors.texture[3];

  FxU8 local[4];
  if (state.localRgbFromTextureAlpha) {
    colors.rgb((colors.texture[3] & 0x80) ? RgbSource::Color0 : RgbSource::Iterated, local);
  } else {
    colors.rgb(state.localRgb, local);
  }
  local[3] = colors.alpha(state.localAlpha);

  combineColor(local, other, inputs, state.combine);
  combineAlpha(local, other, inputs, state.combine);

  if (state.alphaTest && !state.alphaFunc.passes(local[3], state.alphaRef)) {
    increment(s.stats.fbiAfuncFail);
    return;
  }

  if (state.depthBias) {
    z += static_cast<FxU32>(state.depthBiasValue);
    if (z & 0x80000000) z = 0;
  }
  if (z > 0xFFFFFF) z = 0xFFFFFF;
  // The aux buffer of 32bpp has the stencil value on top of the depth.
  FxU32 stencilValue = 0;
  const FxU32 stored = is32Bpp ? frameBuffer_.readPixel(state.aux, x, y) : 0;
  const FxU32 storedStencil = stored >> kStencilShift;
  const StencilConfig &stencil = state.stencil;
  const bool stencilPassed =
      !is32Bpp || !stencil.enabled ||
      stencil.func.passes(stencil.ref & stencil.mask, storedStencil & stencil.mask);
  bool depthPassed = true;
  if (state.depthTest) {
    FxU32 ztest, zref;
    if (is32Bpp) {
      ztest = state.depthFromZaColor ? (state.zaColor & kDepthMask) : z;
      zref = stored & kDepthMask;
    } else {
      ztest = state.depthFromZaColor ? (state.zaColor & 0xFFFF) : (z >> 8);
      zref = frameBuffer_.readPixel(state.aux, x, y);
    }
    depthPassed = state.depthFunc.passes(ztest, zref);
  }

  if (is32Bpp) {
    // The stencil value changes whether the pixel is drawn or not.
    const StencilOp op = !stencilPassed ? stencil.onStencilFail
                         : !depthPassed ? stencil.onDepthFail
                                        : stencil.onPass;
    const FxU32 changed = applyStencilOp(op, storedStencil, stencil.ref);
    const FxU32 newStencil = (storedStencil & ~state.stencilWriteMask) | (changed & state.stencilWriteMask);
    if (!stencilPassed || !depthPassed) {
      if (!stencilPassed) increment(s.fbiStencilFail);
      else increment(s.stats.fbiZfuncFail);
      if (state.stencilWriteMask && (newStencil != storedStencil)) {
        frameBuffer_.writePixel(state.aux, x, y, (newStencil << kStencilShift) | (stored & kDepthMask));
      }
      return;
    }
    stencilValue = newStencil;
  } else if (!depthPassed) {
    increment(s.stats.fbiZfuncFail);
    return;
  }

  if (state.fog.enabled) applyFog(local, state.fog, fragment.w, colors.iterated[kAlpha], z, x, y);
  if (state.alphaBlend) blend(local, readDestination(frameBuffer_, state, x, y), state.blend);

  if (is32Bpp) {
            z = (stencilValue << kStencilShift) | ((state.auxWrite ? z : stored) & kDepthMask);
  }
  ditherAndWrite(x, y, local[0], local[1], local[2], local[3], z, state);
}

void FbiPixelPipeline::fill(int x, int y, const RenderState &state)
{
  if (state.flipY) y = state.yOrigin - y;
  const FxU32 c1 = state.color1;
  const FxU32 r = (c1 >> 16) & 0xFF, g = (c1 >> 8) & 0xFF, b = c1 & 0xFF;

  if (state.format == PixelFormat::Argb8888) {
    FxU32 z = (state.zaColor & 0x00FFFFFF) | (state.stencilRef << 24);
    if (state.auxWrite || state.stencilWriteMask) {
      const FxU32 old = frameBuffer_.readPixel(state.aux, x, y);
      if (!state.auxWrite) z = (z & 0xFF000000) | (old & 0x00FFFFFF);
      if (!state.stencilWriteMask) z = (z & 0x00FFFFFF) | (old & 0xFF000000);
    }
    ditherAndWrite(x, y, r, g, b, c1 >> 24, z, state);
  } else {
    ditherAndWrite(x, y, r, g, b, state.zaColor >> 24, (state.zaColor & 0xFFFF) << 8, state);
  }
}

void FbiPixelPipeline::lfbWrite(int x, int y, const LfbPixel &pixel, bool pixelPipeline,
                                const RenderState &state)
{
  RenderState writes = state;
  writes.rgbWrite = pixel.hasColor && (state.rgbWrite || !pixelPipeline);
  writes.auxWrite = pixel.hasDepth && (state.auxWrite || !pixelPipeline);
  writes.alphaBuffer = false;
  if (pixelPipeline) {
    context_.stats->unsimulated++;
  } else {
    // Bypassing the pipeline, the pixel is stored as it is.
    writes.dither = Dither::None;
    writes.colorWriteMask = 0xFFFFFFFF;
    writes.alpha1555 = Alpha1555::Source;
    writes.stencilWriteMask = 0;
  }
  if (!writes.rgbWrite && !writes.auxWrite) return;

  FxU32 z = pixel.z;
  if ((state.format == PixelFormat::Argb8888) && !writes.auxWrite) {
    z = frameBuffer_.readPixel(state.aux, x, y);
  }
  ditherAndWrite(x, y, pixel.r, pixel.g, pixel.b, pixel.a, z, writes);
}

void FbiPixelPipeline::ditherAndWrite(int x, int y, FxU32 r, FxU32 g, FxU32 b, FxU32 a, FxU32 z,
                                   const RenderState &state)
{
  const bool is565 = state.format == PixelFormat::Rgb565;
  const bool is1555 = state.format == PixelFormat::Argb1555;

  if (is565 || is1555) {
    if (state.dither != Dither::None) {
      // The 2x2 matrix is the centered top left of the 4x4 one.
      const int d = (state.dither == Dither::Matrix2x2) ? (kDitherMatrix[y & 1][x & 1] | 2)
                                                        : kDitherMatrix[y & 3][x & 3];
      r = dither5(r, d) << 3;
      g = is565 ? (dither6(g, d) << 2) : (dither5(g, d) << 3);
      b = dither5(b, d) << 3;
    } else {
      r &= 0xF8;
      g &= is565 ? 0xFC : 0xF8;
      b &= 0xF8;
    }
  }

  switch (state.format) {
  case PixelFormat::Argb8888:
    if (state.rgbWrite) {
      const FxU32 old = frameBuffer_.readPixel(state.color, x, y);
      const FxU32 color = (a << 24) | (r << 16) | (g << 8) | b;
      frameBuffer_.writePixel(state.color, x, y,
                              (old & ~state.colorWriteMask) | (color & state.colorWriteMask));
    }
    if (state.auxWrite || state.stencilWriteMask) frameBuffer_.writePixel(state.aux, x, y, z);
    break;

  case PixelFormat::Rgb565:
    if (state.rgbWrite) frameBuffer_.writePixel(state.color, x, y, (r << 8) | (g << 3) | (b >> 3));
    if (state.auxWrite) frameBuffer_.writePixel(state.aux, x, y, state.alphaBuffer ? a : (z >> 8));
    break;

  case PixelFormat::Argb1555:
    if (state.alpha1555 == Alpha1555::Zero) a = 0x00;
    if (state.alpha1555 == Alpha1555::One) a = 0xFF;
    a &= 0x80;
    if (state.rgbWrite) {
      frameBuffer_.writePixel(state.color, x, y, (a << 8) | (r << 7) | (g << 2) | (b >> 3));
    }
    if (state.auxWrite) frameBuffer_.writePixel(state.aux, x, y, state.alphaBuffer ? a : (z >> 8));
    break;

  case PixelFormat::Unsupported:
    context_.stats->unsimulated++;
    return;
  }

  increment(context_.sst().stats.fbiPixelsOut);
}

}  // namespace csim
