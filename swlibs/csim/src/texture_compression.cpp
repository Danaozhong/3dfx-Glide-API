#include "texture_compression.h"

namespace csim {

namespace {

/// @brief A decoded texel, with signed channels for the interpolation.
struct Rgba {
  int r = 0;
  int g = 0;
  int b = 0;
  int a = 0;
};

constexpr Rgba kTransparentBlack = {0, 0, 0, 0};

/// @brief Bits of a decoded channel.
constexpr int kChannelBits = 8;
/// @brief A full decoded channel, the alpha of opaque texels.
constexpr int kChannelMax = (1 << kChannelBits) - 1;

/// @name The fields of 16-bit colors, blue in the low bits
/// @{
constexpr int kRgb555RedShift = 10;
constexpr int kRgb555GreenShift = 5;
constexpr int kRgb555ChannelBits = 5;
constexpr int kRgb565RedShift = 11;
constexpr int kRgb565GreenShift = 5;
constexpr int kRgb565GreenBits = 6;
constexpr int kRgb565RedBlueBits = 5;
/// @}

/// @name FXT1, besides the fields of texture_compression.h
/// @{
/// @brief Columns and rows of a half of a block.
constexpr int kFxt1HalfSide = 4;
constexpr int kFxt1TexelsPerHalf = kFxt1HalfSide * kFxt1HalfSide;
/// @brief CC_HI: 7 colors from color 0 to color 1, and transparent.
constexpr int kFxt1HiIntervals = 6;
constexpr int kFxt1HiTransparentIndex = 7;
/// @brief CC_ALPHA interpolated and CC_MIXED opaque: 4 colors from one color to another.
constexpr int kFxt1Intervals = 3;
/// @brief CC_MIXED with alpha: 3 colors from one color to another, and transparent.
constexpr int kFxt1MixedAlphaIntervals = 2;
/// @brief CC_ALPHA not interpolated and CC_MIXED with alpha.
constexpr int kFxt1TransparentIndex = 3;
/// @}

/// @name DXT, see the S3TC specification in texture_compression.h
/// @{
/// @brief Columns and rows of a block.
constexpr int kDxtBlockSide = 4;
/// @brief The color block: two RGB565 colors, then a 2-bit index for each texel.
constexpr int kDxtColorBlockBytes = 8;
constexpr int kDxtColorBytes = 2;
constexpr int kDxtIndicesOffset = 2 * kDxtColorBytes;
constexpr int kDxtIndexBits = 2;
/// @brief 4 colors from color 0 to color 1.
constexpr int kDxtIntervals = 3;
/// @brief DXT1 with color 0 not above color 1: 3 colors from color 0 to color 1, and transparent.
constexpr int kDxt1Intervals = 2;
constexpr int kDxt1TransparentIndex = 3;
/// @brief DXT3: a 4-bit alpha for each texel, before the color block.
constexpr int kDxt3AlphaBits = 4;
/// @brief DXT5: two 8-bit alphas, then a 3-bit index for each texel, before the color block.
constexpr int kDxt5IndicesOffset = 2;
constexpr int kDxt5IndicesBytes = 6;
constexpr int kDxt5IndexBits = 3;
/// @brief DXT5 with alpha 0 above alpha 1: 8 alphas from alpha 0 to alpha 1.
constexpr int kDxt5Intervals = 7;
/// @brief DXT5 with alpha 0 not above alpha 1: 6 alphas from alpha 0 to alpha 1, then 0 and 255.
constexpr int kDxt5ShortIntervals = 5;
constexpr int kDxt5ZeroIndex = 6;
constexpr int kDxt5FullIndex = 7;
/// @}

/// @brief The mask of the low @p bits bits.
constexpr std::uint32_t lowBits(int bits) { return (std::uint32_t{1} << bits) - 1; }

/**
 * @brief Expands a channel to 8 bits by repeating its bits.
 * @param[in] value The channel.
 * @param[in] bits Width of the channel, 1 to 8.
 */
constexpr int expand(std::uint32_t value, int bits)
{
  std::uint32_t r = (value & lowBits(bits)) << (kChannelBits - bits);
  for (int n = bits; n < kChannelBits; n *= 2) r |= r >> n;
  return static_cast<int>(r & kChannelMax);
}

/**
 * @brief An opaque RGB555 color.
 *
 * For example orange, 0x7E00 = 0b0'11111'10000'00000, has red 31, green 16
 * and blue 0, which give r = 255, g = 132, b = 0 and a = 255.
 * @param[in] color The color, blue in the low bits.
 */
Rgba rgb555(std::uint32_t color)
{
  return {expand(color >> kRgb555RedShift, kRgb555ChannelBits),
          expand(color >> kRgb555GreenShift, kRgb555ChannelBits), expand(color, kRgb555ChannelBits), kChannelMax};
}

/**
 * @brief An opaque RGB565 color.
 *
 * For example orange, 0xFD20 = 0b11111'101001'00000, has red 31, green 41
 * and blue 0, which give r = 255, g = 166, b = 0 and a = 255.
 * @param[in] color The color, blue in the low bits.
 */
Rgba rgb565(std::uint32_t color)
{
  return {expand(color >> kRgb565RedShift, kRgb565RedBlueBits), expand(color >> kRgb565GreenShift, kRgb565GreenBits),
          expand(color, kRgb565RedBlueBits), kChannelMax};
}

/**
 * @brief An RGB555 color as RGB565, with the low green bit that FXT1 stores
 * apart from it.
 * @param[in] color The color, blue in the low bits.
 * @param[in] greenLsb The low green bit, 0 or 1.
 */
std::uint32_t rgb555To565(std::uint32_t color, std::uint32_t greenLsb)
{
  const std::uint32_t redGreen = color >> kRgb555GreenShift;
  const std::uint32_t blue = color & lowBits(kRgb555ChannelBits);
  return (redGreen << (kRgb565GreenShift + 1)) | (greenLsb << kRgb565GreenShift) | blue;
}

/**
 * @brief Interpolates linearly between two channel values, rounded towards
 * @p from.
 * @param[in] from The value at position 0.
 * @param[in] to The value at position @p intervals.
 * @param[in] position The position, 0 to @p intervals.
 * @param[in] intervals The number of equal intervals between @p from and @p to.
 */
constexpr int interpolateLinear(int from, int to, int position, int intervals)
{
  return from + (to - from) * position / intervals;
}

/**
 * @brief Interpolates linearly between two colors, each channel rounded
 * towards @p from: the color at @p position of @p intervals equal intervals
 * from @p from to @p to.
 * @param[in] from The color at position 0.
 * @param[in] to The color at position @p intervals.
 * @param[in] position The position, 0 to @p intervals.
 * @param[in] intervals The number of equal intervals between @p from and @p to.
 */
Rgba interpolateLinear(const Rgba &from, const Rgba &to, int position, int intervals)
{
  return {interpolateLinear(from.r, to.r, position, intervals), interpolateLinear(from.g, to.g, position, intervals),
          interpolateLinear(from.b, to.b, position, intervals), interpolateLinear(from.a, to.a, position, intervals)};
}

/**
 * @brief An FXT1 block, with the fields of texture_compression.h. The
 * sections of the FXT1 specification describe its modes.
 */
class Fxt1Block {
public:
  /// @param[in] bytes The 16 bytes of the block.
  explicit Fxt1Block(const std::uint8_t *bytes)
  {
    for (int i = 0; i < static_cast<int>(kCompressedBlockBytes); i++) {
      words_[i / 8] |= std::uint64_t{bytes[i]} << (8 * (i % 8));
    }
  }

  /**
   * @brief Decodes a texel.
   * @param[in] x Column of the texel, 0 to 7.
   * @param[in] y Row of the texel, 0 to 3.
   */
  Rgba texel(int x, int y) const
  {
    const int half = x / kFxt1HalfSide;
    const int texel = (x % kFxt1HalfSide) + kFxt1HalfSide * y + kFxt1TexelsPerHalf * half;
    switch (mode()) {
    case Fxt1Mode::Hi: return hi(texel);
    case Fxt1Mode::Chroma: return chroma(texel);
    case Fxt1Mode::Alpha: return alpha(texel, half);
    case Fxt1Mode::Mixed: return mixed(texel, half);
    }
    return kTransparentBlack;
  }

private:
  /**
   * @brief A field of the block.
   * @param[in] position Its lowest bit.
   * @param[in] count Its width, 1 to 32.
   */
  std::uint32_t field(int position, int count) const
  {
    std::uint64_t value = 0;
    if (position >= 64) {
      value = words_[1] >> (position - 64);
    } else if (position == 0) {
      value = words_[0];
    } else {
      value = (words_[0] >> position) | (words_[1] << (64 - position));
    }
    return static_cast<std::uint32_t>(value & ((std::uint64_t{1} << count) - 1));
  }

  Fxt1Mode mode() const
  {
    const std::uint32_t bits = field(kFxt1ModePosition, kFxt1ModeBits);
    if (bits >= static_cast<std::uint32_t>(Fxt1Mode::Mixed)) return Fxt1Mode::Mixed;
    if (bits < static_cast<std::uint32_t>(Fxt1Mode::Chroma)) return Fxt1Mode::Hi;
    return static_cast<Fxt1Mode>(bits);
  }

  /// @brief The 2-bit index of a texel, in all modes but CC_HI.
  int index(int texel) const { return static_cast<int>(field(kFxt1IndexBits * texel, kFxt1IndexBits)); }

  /// @brief Color @p i of all modes but CC_HI, RGB555.
  std::uint32_t color(int i) const { return field(kFxt1ColorPosition + kFxt1ColorBits * i, kFxt1ColorBits); }

  /// @brief The "lerp" bit of CC_ALPHA, the "alpha" bit of CC_MIXED.
  bool flag() const { return field(kFxt1FlagPosition, 1) != 0; }

  /// @brief "CC_HI": a 3-bit index into 7 colors from color 0 to color 1, or transparent.
  Rgba hi(int texel) const
  {
    const auto index = static_cast<int>(field(kFxt1HiIndexBits * texel, kFxt1HiIndexBits));
    if (index == kFxt1HiTransparentIndex) return kTransparentBlack;
    const Rgba color0 = rgb555(field(kFxt1HiColorPosition, kFxt1ColorBits));
    const Rgba color1 = rgb555(field(kFxt1HiColorPosition + kFxt1ColorBits, kFxt1ColorBits));
    return interpolateLinear(color0, color1, index, kFxt1HiIntervals);
  }

  /// @brief "CC_CHROMA": an index into the four colors.
  Rgba chroma(int texel) const { return rgb555(color(index(texel))); }

  /**
   * @brief "CC_ALPHA": three colors with 5-bit alphas. Either the colors
   * themselves with index 3 transparent, or with "lerp" 4 colors from color
   * 0 (left half) or 2 (right half) to color 1.
   */
  Rgba alpha(int texel, int half) const
  {
    auto colorWithAlpha = [this](int i) {
      Rgba c = rgb555(color(i));
      c.a = expand(field(kFxt1AlphaPosition + kFxt1AlphaBits * i, kFxt1AlphaBits), kFxt1AlphaBits);
      return c;
    };
    const int i = index(texel);
    if (flag()) return interpolateLinear(colorWithAlpha(2 * half), colorWithAlpha(1), i, kFxt1Intervals);
    if (i == kFxt1TransparentIndex) return kTransparentBlack;
    return colorWithAlpha(i);
  }

  /**
   * @brief "CC_MIXED": colors 0 and 1 for the left half, 2 and 3 for the
   * right half. With "alpha" 3 RGB555 colors from the first to the second,
   * and transparent. Without, 4 RGB565 colors from the first to the second.
   * The low green bit of the second color is bit 125 for the left half and
   * 126 for the right half, that of the first color that bit xor the high
   * bit of the index of the first texel of the half.
   */
  Rgba mixed(int texel, int half) const
  {
    const std::uint32_t from = color(2 * half);
    const std::uint32_t to = color(2 * half + 1);
    const int i = index(texel);
    if (flag()) {
      if (i == kFxt1TransparentIndex) return kTransparentBlack;
      return interpolateLinear(rgb555(from), rgb555(to), i, kFxt1MixedAlphaIntervals);
    }
    const std::uint32_t greenLsb = field(kFxt1GreenLsbPosition + half, 1);
    const std::uint32_t firstIndexMsb = field(kFxt1IndexBits * kFxt1TexelsPerHalf * half + 1, 1);
    return interpolateLinear(rgb565(rgb555To565(from, greenLsb ^ firstIndexMsb)), rgb565(rgb555To565(to, greenLsb)),
                             i, kFxt1Intervals);
  }

  std::uint64_t words_[2] = {};
};

/**
 * @brief A texel of the color block of DXT, 8 bytes, see "DXT1" in the S3TC
 * specification.
 * @param[in] p The 8 bytes.
 * @param[in] x Column of the texel, 0 to 3.
 * @param[in] y Row of the texel, 0 to 3.
 * @param[in] dxt1 With the first color not above the second, index 2 is
 * halfway and index 3 transparent, as in DXT1. Otherwise both are a third
 * of the way.
 */
Rgba dxtColor(const std::uint8_t *p, int x, int y, bool dxt1)
{
  // Bytes 0 and 1 are color 0, bytes 2 and 3 color 1, little endian.
  const std::uint32_t c0 = p[0] | (std::uint32_t{p[1]} << 8);
  const std::uint32_t c1 = p[kDxtColorBytes] | (std::uint32_t{p[kDxtColorBytes + 1]} << 8);
  // Bytes 4 to 7 are the indices of the 16 texels by rows, little endian,
  // that of texel 0 in the low 2 bits.
  std::uint32_t indices = 0;
  for (int i = 0; i < 4; i++) indices |= std::uint32_t{p[kDxtIndicesOffset + i]} << (8 * i);
  const int texel = x + kDxtBlockSide * y;
  const auto index = static_cast<int>((indices >> (kDxtIndexBits * texel)) & lowBits(kDxtIndexBits));
  const Rgba from = rgb565(c0), to = rgb565(c1);

  if (index == 0) return from;
  if (index == 1) return to;
  if (!dxt1 || (c0 > c1)) return interpolateLinear(from, to, index - 1, kDxtIntervals);
  if (index == kDxt1TransparentIndex) return kTransparentBlack;
  return interpolateLinear(from, to, 1, kDxt1Intervals);
}

/**
 * @brief The alpha of a DXT5 block, see "DXT5" in the S3TC specification:
 * two 8-bit alphas in bytes 0 and 1, then the 3-bit indices of the 16
 * texels by rows in bytes 2 to 7, little endian, that of texel 0 in the low
 * 3 bits.
 * @param[in] p The 8 bytes.
 * @param[in] texel The texel, x + 4 y.
 */
int dxt5Alpha(const std::uint8_t *p, int texel)
{
  std::uint64_t indices = 0;
  for (int i = 0; i < kDxt5IndicesBytes; i++) indices |= std::uint64_t{p[kDxt5IndicesOffset + i]} << (8 * i);
  const auto index = static_cast<int>((indices >> (kDxt5IndexBits * texel)) & lowBits(kDxt5IndexBits));
  const int a0 = p[0], a1 = p[1];

  if (index == 0) return a0;
  if (index == 1) return a1;
  if (a0 > a1) return interpolateLinear(a0, a1, index - 1, kDxt5Intervals);
  if (index == kDxt5ZeroIndex) return 0;
  if (index == kDxt5FullIndex) return kChannelMax;
  return interpolateLinear(a0, a1, index - 1, kDxt5ShortIntervals);
}

}  // namespace

void decodeCompressedTexel(CompressedFormat format, const std::uint8_t block[kCompressedBlockBytes], int x,
                           int y, std::uint8_t out[kNumChannelsRgba])
{
  Rgba c;
  switch (format) {
  case CompressedFormat::Fxt1: c = Fxt1Block(block).texel(x, y); break;
  case CompressedFormat::Dxt1:
    // Two color blocks side by side.
    c = dxtColor(block + kDxtColorBlockBytes * (x / kDxtBlockSide), x % kDxtBlockSide, y, true);
    break;
  case CompressedFormat::Dxt3: {
    // The 4-bit alphas of the texels by rows, the low nibble first, then the
    // color block.
    const int texel = x + kDxtBlockSide * y;
    c = dxtColor(block + kDxtColorBlockBytes, x, y, false);
    c.a = expand(block[texel / 2] >> (kDxt3AlphaBits * (texel % 2)), kDxt3AlphaBits);
    break;
  }
  case CompressedFormat::Dxt5:
    // The alpha block, then the color block.
    c = dxtColor(block + kDxtColorBlockBytes, x, y, false);
    c.a = dxt5Alpha(block, x + kDxtBlockSide * y);
    break;
  }
  out[0] = static_cast<std::uint8_t>(c.r);
  out[1] = static_cast<std::uint8_t>(c.g);
  out[2] = static_cast<std::uint8_t>(c.b);
  out[3] = static_cast<std::uint8_t>(c.a);
}

}  // namespace csim
