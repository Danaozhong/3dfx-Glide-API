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

/// @brief The 128 bits of an FXT1 block, bit 0 is the low bit of byte 0.
class BlockBits {
public:
  /// @param[in] bytes The 16 bytes of the block.
  explicit BlockBits(const std::uint8_t *bytes)
  {
    for (int i = 0; i < 16; i++) words_[i / 8] |= std::uint64_t{bytes[i]} << (8 * (i % 8));
  }

  /**
   * @brief A field of the block.
   * @param[in] position Its lowest bit.
   * @param[in] count Its width, 1 to 32.
   */
  std::uint32_t get(int position, int count) const
  {
    std::uint64_t value;
    if (position >= 64) {
      value = words_[1] >> (position - 64);
    } else if (position == 0) {
      value = words_[0];
    } else {
      value = (words_[0] >> position) | (words_[1] << (64 - position));
    }
    return static_cast<std::uint32_t>(value & ((std::uint64_t{1} << count) - 1));
  }

private:
  std::uint64_t words_[2] = {};
};

/**
 * @brief Expands a channel to 8 bits by repeating its bits.
 * @param[in] value The channel.
 * @param[in] bits Width of the channel, 1 to 8.
 */
constexpr int expand(std::uint32_t value, int bits)
{
  std::uint32_t r = (value & ((1u << bits) - 1)) << (8 - bits);
  for (int n = bits; n < 8; n *= 2) r |= r >> n;
  return static_cast<int>(r & 0xFF);
}

/**
 * @brief An opaque RGB555 color.
 * @param[in] color The color, blue in the low bits.
 */
Rgba rgb555(std::uint32_t color) { return {expand(color >> 10, 5), expand(color >> 5, 5), expand(color, 5), 0xFF}; }

/**
 * @brief An opaque RGB565 color.
 * @param[in] color The color, blue in the low bits.
 */
Rgba rgb565(std::uint32_t color) { return {expand(color >> 11, 5), expand(color >> 5, 6), expand(color, 5), 0xFF}; }

/**
 * @brief Step @p step of @p steps from @p from to @p to.
 * @param[in] from The first endpoint.
 * @param[in] to The second endpoint.
 * @param[in] step 0 for @p from to @p steps for @p to.
 * @param[in] steps The number of steps between the endpoints.
 */
Rgba lerp(const Rgba &from, const Rgba &to, int step, int steps)
{
  auto channel = [&](int a, int b) { return a + (b - a) * step / steps; };
  return {channel(from.r, to.r), channel(from.g, to.g), channel(from.b, to.b), channel(from.a, to.a)};
}

/**
 * @brief FXT1. The texels are numbered 0 to 15 in the left 4 x 4 half of the
 * block and 16 to 31 in the right half, by rows. Bits 127 to 125 select the
 * mode.
 * @param[in] block The block.
 * @param[in] x Column of the texel, 0 to 7.
 * @param[in] y Row of the texel, 0 to 3.
 */
Rgba fxt1(const std::uint8_t *block, int x, int y)
{
  const BlockBits bits(block);
  const int half = x >> 2;
  const int texel = (x & 3) + 4 * y + 16 * half;
  const std::uint32_t mode = bits.get(125, 3);

  if (mode < 2) {
    // CC_HI, 00x: 3-bit indices, 7 steps between two RGB555 colors at bit 96
    // and 111, index 7 is transparent.
    const auto index = static_cast<int>(bits.get(3 * texel, 3));
    if (index == 7) return kTransparentBlack;
    return lerp(rgb555(bits.get(96, 15)), rgb555(bits.get(111, 15)), index, 6);
  }

  const auto index = static_cast<int>(bits.get(2 * texel, 2));
  // Four 15-bit colors from bit 64, bit 124 is a mode flag.
  auto color = [&](int i) { return bits.get(64 + 15 * i, 15); };
  const bool flag = bits.get(124, 1) != 0;

  if (mode == 2) {
    // CC_CHROMA, 010: 2-bit indices into the four colors.
    return rgb555(color(index));
  }

  if (mode == 3) {
    // CC_ALPHA, 011: three colors with 5-bit alphas from bit 109. Either
    // the colors themselves with index 3 transparent, or 3 steps from color
    // 0 (left half) or 2 (right half) to color 1.
    auto colorWithAlpha = [&](int i) {
      Rgba c = rgb555(color(i));
      c.a = expand(bits.get(109 + 5 * i, 5), 5);
      return c;
    };
    if (flag) return lerp(colorWithAlpha(2 * half), colorWithAlpha(1), index, 3);
    if (index == 3) return kTransparentBlack;
    return colorWithAlpha(index);
  }

  // CC_MIXED, 1xx: colors 0 and 1 for the left half, 2 and 3 for the right.
  const std::uint32_t from = color(2 * half);
  const std::uint32_t to = color(2 * half + 1);
  if (flag) {
    // 2 steps between RGB555 colors, index 3 is transparent.
    if (index == 3) return kTransparentBlack;
    return lerp(rgb555(from), rgb555(to), index, 2);
  }
  // 3 steps between RGB565 colors. The low green bit of the second color is
  // bit 125 + half, that of the first one that bit xor the high bit of the
  // index of the first texel of the half.
  const std::uint32_t greenLsb = bits.get(125 + half, 1);
  const std::uint32_t firstIndexMsb = bits.get(32 * half + 1, 1);
  auto toRgb565 = [](std::uint32_t c555, std::uint32_t lsb) {
    return ((c555 & 0x7FE0) << 1) | (c555 & 0x1F) | (lsb << 5);
  };
  return lerp(rgb565(toRgb565(from, greenLsb ^ firstIndexMsb)), rgb565(toRgb565(to, greenLsb)), index, 3);
}

/**
 * @brief The color part of a DXT block, 8 bytes: two RGB565 colors, then
 * 2-bit indices by rows.
 * @param[in] p The 8 bytes.
 * @param[in] x Column of the texel, 0 to 3.
 * @param[in] y Row of the texel, 0 to 3.
 * @param[in] dxt1 With the first color not above the second, index 2 is
 * halfway and index 3 transparent, as in DXT1. Otherwise both are a third
 * of the way.
 */
Rgba dxtColor(const std::uint8_t *p, int x, int y, bool dxt1)
{
  const std::uint32_t c0 = p[0] | (std::uint32_t{p[1]} << 8);
  const std::uint32_t c1 = p[2] | (std::uint32_t{p[3]} << 8);
  const std::uint32_t indices =
      p[4] | (std::uint32_t{p[5]} << 8) | (std::uint32_t{p[6]} << 16) | (std::uint32_t{p[7]} << 24);
  const auto index = static_cast<int>((indices >> (2 * (x + 4 * y))) & 3);
  const Rgba from = rgb565(c0), to = rgb565(c1);

  if (index == 0) return from;
  if (index == 1) return to;
  if (!dxt1 || (c0 > c1)) return lerp(from, to, index - 1, 3);
  if (index == 3) return kTransparentBlack;
  return lerp(from, to, 1, 2);
}

/**
 * @brief The alpha of a DXT5 block, 8 bytes: two alphas, then 3-bit indices
 * by rows.
 * @param[in] p The 8 bytes.
 * @param[in] texel The texel, x + 4 y.
 */
int dxt5Alpha(const std::uint8_t *p, int texel)
{
  std::uint64_t indices = 0;
  for (int i = 0; i < 6; i++) indices |= std::uint64_t{p[2 + i]} << (8 * i);
  const auto index = static_cast<int>((indices >> (3 * texel)) & 7);
  const int a0 = p[0], a1 = p[1];

  if (index == 0) return a0;
  if (index == 1) return a1;
  // Above the second alpha 7 steps between them, else 5 steps, 0 and 255.
  if (a0 > a1) return a0 + (a1 - a0) * (index - 1) / 7;
  if (index == 6) return 0x00;
  if (index == 7) return 0xFF;
  return a0 + (a1 - a0) * (index - 1) / 5;
}

}  // namespace

void decodeCompressedTexel(CompressedFormat format, const std::uint8_t block[kCompressedBlockBytes], int x,
                           int y, std::uint8_t out[4])
{
  Rgba c;
  switch (format) {
  case CompressedFormat::Fxt1: c = fxt1(block, x, y); break;
  case CompressedFormat::Dxt1: c = dxtColor(block + 8 * (x >> 2), x & 3, y, true); break;
  case CompressedFormat::Dxt3: {
    // 4-bit alphas by rows, the low nibble first.
    const int texel = x + 4 * y;
    c = dxtColor(block + 8, x, y, false);
    c.a = expand(block[texel / 2] >> (4 * (texel & 1)), 4);
    break;
  }
  case CompressedFormat::Dxt5:
    c = dxtColor(block + 8, x, y, false);
    c.a = dxt5Alpha(block, x + 4 * y);
    break;
  }
  out[0] = static_cast<std::uint8_t>(c.r);
  out[1] = static_cast<std::uint8_t>(c.g);
  out[2] = static_cast<std::uint8_t>(c.b);
  out[3] = static_cast<std::uint8_t>(c.a);
}

}  // namespace csim
