// Unit tests of the FXT1 and DXT decoders of the chip simulator
// (swlibs/csim/src/texture_compression.cpp), with blocks put together field
// by field.

#include <gtest/gtest.h>

#include <array>
#include <cstdint>

#include "texture_compression.h"

namespace {

using csim::CompressedFormat;
using Block = std::array<std::uint8_t, csim::kCompressedBlockBytes>;

// Sets a field of a block, bit 0 is the low bit of byte 0.
void setBits(Block &block, int position, int count, std::uint32_t value)
{
  for (int i = 0; i < count; i++) {
    const int bit = position + i;
    const auto mask = static_cast<std::uint8_t>(1u << (bit % 8));
    if ((value >> i) & 1) {
      block[bit / 8] |= mask;
    } else {
      block[bit / 8] &= static_cast<std::uint8_t>(~mask);
    }
  }
}

// The decoded texel as 0xAARRGGBB.
std::uint32_t decode(CompressedFormat format, const Block &block, int x, int y)
{
  std::uint8_t out[4];
  csim::decodeCompressedTexel(format, block.data(), x, y, out);
  return (std::uint32_t{out[3]} << 24) | (std::uint32_t{out[0]} << 16) | (std::uint32_t{out[1]} << 8) | out[2];
}

std::uint32_t gray(std::uint32_t value, std::uint32_t alpha = 0xFF)
{
  return (alpha << 24) | (value * 0x010101);
}

// An FXT1 texel, 0 to 15 in the left half and 16 to 31 in the right half.
int fxt1Texel(int x, int y) { return (x & 3) + 4 * y + 16 * (x >> 2); }

// FXT1 mode field, bits 127 to 125.
constexpr std::uint32_t kFxt1Chroma = 0x2;
constexpr std::uint32_t kFxt1Alpha = 0x3;
constexpr std::uint32_t kFxt1Mixed = 0x4;

constexpr std::uint32_t kWhite555 = 0x7FFF;

TEST(TextureCompression, Fxt1HiInterpolatesSevenStepsWithIndex7Transparent)
{
  // Black at bit 96, white at bit 111; its top bit is bit 125, which is why
  // CC_HI is mode 00x.
  Block block{};
  setBits(block, 96, 15, 0x0000);
  setBits(block, 111, 15, kWhite555);
  for (int t = 0; t < 32; t++) setBits(block, 3 * t, 3, static_cast<std::uint32_t>(t % 8));

  for (int y = 0; y < 4; y++) {
    for (int x = 0; x < 8; x++) {
      const int index = fxt1Texel(x, y) % 8;
      const std::uint32_t expected = (index == 7) ? 0 : gray(255u * index / 6);
      EXPECT_EQ(decode(CompressedFormat::Fxt1, block, x, y), expected) << x << ", " << y;
    }
  }
}

TEST(TextureCompression, Fxt1ChromaSelectsOneOfFourColors)
{
  Block block{};
  setBits(block, 125, 3, kFxt1Chroma);
  const std::uint32_t colors[4] = {0x7C00, 0x03E0, 0x001F, 0x4210};
  for (int i = 0; i < 4; i++) setBits(block, 64 + 15 * i, 15, colors[i]);
  for (int t = 0; t < 32; t++) setBits(block, 2 * t, 2, static_cast<std::uint32_t>(t % 4));

  const std::uint32_t expected[4] = {0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFF848484};
  for (int y = 0; y < 4; y++) {
    for (int x = 0; x < 8; x++) {
      EXPECT_EQ(decode(CompressedFormat::Fxt1, block, x, y), expected[fxt1Texel(x, y) % 4]) << x << ", " << y;
    }
  }
}

TEST(TextureCompression, Fxt1MixedOpaqueHasRgb565ColorsPerHalf)
{
  // Left half black to white, right half red to blue, 3 steps each. The low
  // green bit of white is bit 125, that of black bit 125 xor the high index
  // bit of texel 0.
  Block block{};
  setBits(block, 125, 3, kFxt1Mixed | 0x1);
  setBits(block, 64, 15, 0x0000);
  setBits(block, 79, 15, kWhite555);
  setBits(block, 94, 15, 0x7C00);
  setBits(block, 109, 15, 0x001F);
  for (int t = 0; t < 32; t++) setBits(block, 2 * t, 2, static_cast<std::uint32_t>(t % 4));

  // Black has green 000001 of 6 bits, 4 in 8 bits.
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 0, 0), 0xFF000400u);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 1, 0), 0xFF555755u);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 2, 0), 0xFFAAABAAu);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 3, 0), 0xFFFFFFFFu);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 4, 0), 0xFFFF0000u);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 5, 0), 0xFFAA0055u);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 7, 0), 0xFF0000FFu);

  // With the high index bit of texel 0 set, the low green bit of black is 0.
  setBits(block, 0, 2, 0x2);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 0, 0), 0xFFAAAAAAu);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 3, 0), 0xFFFFFFFFu);
  setBits(block, 0, 2, 0x0);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 0, 0), 0xFF000400u);
}

TEST(TextureCompression, Fxt1MixedWithAlphaHasHalfwayAndTransparent)
{
  Block block{};
  setBits(block, 125, 3, kFxt1Mixed);
  setBits(block, 124, 1, 1);
  setBits(block, 64, 15, 0x0000);
  setBits(block, 79, 15, kWhite555);
  setBits(block, 94, 15, 0x7C00);
  setBits(block, 109, 15, 0x001F);
  for (int t = 0; t < 32; t++) setBits(block, 2 * t, 2, static_cast<std::uint32_t>(t % 4));

  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 0, 0), 0xFF000000u);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 1, 0), 0xFF7F7F7Fu);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 2, 0), 0xFFFFFFFFu);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 3, 0), 0x00000000u);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 5, 1), 0xFF80007Fu);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 7, 3), 0x00000000u);
}

TEST(TextureCompression, Fxt1AlphaHasColorsWithAlpha)
{
  // Red with alpha 0, white with alpha 31, blue with alpha 16.
  Block block{};
  setBits(block, 125, 3, kFxt1Alpha);
  setBits(block, 64, 15, 0x7C00);
  setBits(block, 79, 15, kWhite555);
  setBits(block, 94, 15, 0x001F);
  setBits(block, 109, 5, 0);
  setBits(block, 114, 5, 31);
  setBits(block, 119, 5, 16);
  for (int t = 0; t < 32; t++) setBits(block, 2 * t, 2, static_cast<std::uint32_t>(t % 4));

  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 0, 0), 0x00FF0000u);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 1, 0), 0xFFFFFFFFu);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 2, 0), 0x840000FFu);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 3, 0), 0x00000000u);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 6, 2), 0x840000FFu);

  // Interpolated: 3 steps from color 0 (left) or color 2 (right) to color 1.
  setBits(block, 124, 1, 1);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 0, 0), 0x00FF0000u);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 1, 0), 0x55FF5555u);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 3, 0), 0xFFFFFFFFu);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 4, 0), 0x840000FFu);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 5, 0), 0xAD5555FFu);
  EXPECT_EQ(decode(CompressedFormat::Fxt1, block, 7, 0), 0xFFFFFFFFu);
}

// A DXT color block of 8 bytes.
void setDxtColors(Block &block, int offset, std::uint16_t c0, std::uint16_t c1, std::uint32_t indices)
{
  block[offset + 0] = static_cast<std::uint8_t>(c0);
  block[offset + 1] = static_cast<std::uint8_t>(c0 >> 8);
  block[offset + 2] = static_cast<std::uint8_t>(c1);
  block[offset + 3] = static_cast<std::uint8_t>(c1 >> 8);
  for (int i = 0; i < 4; i++) block[offset + 4 + i] = static_cast<std::uint8_t>(indices >> (8 * i));
}

// Indices 0, 1, 2, 3 in each row.
constexpr std::uint32_t kDxtIndexRamp = 0xE4E4E4E4;

TEST(TextureCompression, Dxt1HasFourColorsOrThreeAndTransparent)
{
  // The left 4 x 4 block from white down to black, the right one from black
  // up to white.
  Block block{};
  setDxtColors(block, 0, 0xFFFF, 0x0000, kDxtIndexRamp);
  setDxtColors(block, 8, 0x0000, 0xFFFF, kDxtIndexRamp);

  EXPECT_EQ(decode(CompressedFormat::Dxt1, block, 0, 0), 0xFFFFFFFFu);
  EXPECT_EQ(decode(CompressedFormat::Dxt1, block, 1, 1), 0xFF000000u);
  EXPECT_EQ(decode(CompressedFormat::Dxt1, block, 2, 2), gray(0xAA));
  EXPECT_EQ(decode(CompressedFormat::Dxt1, block, 3, 3), gray(0x55));

  EXPECT_EQ(decode(CompressedFormat::Dxt1, block, 4, 0), 0xFF000000u);
  EXPECT_EQ(decode(CompressedFormat::Dxt1, block, 5, 1), 0xFFFFFFFFu);
  EXPECT_EQ(decode(CompressedFormat::Dxt1, block, 6, 2), gray(0x7F));
  EXPECT_EQ(decode(CompressedFormat::Dxt1, block, 7, 3), 0x00000000u);
}

TEST(TextureCompression, Dxt3HasExplicitAlpha)
{
  // Alpha 0 to 15 by rows, the low nibble first.
  Block block{};
  for (int texel = 0; texel < 16; texel++) {
    block[texel / 2] |= static_cast<std::uint8_t>(texel << (4 * (texel & 1)));
  }
  setDxtColors(block, 8, 0x0000, 0xFFFF, kDxtIndexRamp);

  EXPECT_EQ(decode(CompressedFormat::Dxt3, block, 0, 0), 0x00000000u);
  EXPECT_EQ(decode(CompressedFormat::Dxt3, block, 1, 0), 0x11FFFFFFu);
  EXPECT_EQ(decode(CompressedFormat::Dxt3, block, 2, 1), 0x66555555u) << "no transparent color";
  EXPECT_EQ(decode(CompressedFormat::Dxt3, block, 3, 3), 0xFFAAAAAAu);
}

TEST(TextureCompression, Dxt5InterpolatesAlpha)
{
  // Indices 0 to 7 in the first two rows, then again.
  Block block{};
  std::uint64_t indices = 0;
  for (int texel = 0; texel < 16; texel++) indices |= std::uint64_t(texel % 8) << (3 * texel);
  for (int i = 0; i < 6; i++) block[2 + i] = static_cast<std::uint8_t>(indices >> (8 * i));
  setDxtColors(block, 8, 0xFFFF, 0xFFFF, 0);

  // 7 steps from 0xFF to 0x00.
  block[0] = 0xFF;
  block[1] = 0x00;
  EXPECT_EQ(decode(CompressedFormat::Dxt5, block, 0, 0), 0xFFFFFFFFu);
  EXPECT_EQ(decode(CompressedFormat::Dxt5, block, 1, 0), 0x00FFFFFFu);
  EXPECT_EQ(decode(CompressedFormat::Dxt5, block, 2, 0), 0xDBFFFFFFu);
  EXPECT_EQ(decode(CompressedFormat::Dxt5, block, 3, 1), 0x25FFFFFFu);

  // 5 steps from 0x00 to 0xA0, then 0 and 255.
  block[0] = 0x00;
  block[1] = 0xA0;
  EXPECT_EQ(decode(CompressedFormat::Dxt5, block, 2, 0), 0x20FFFFFFu);
  EXPECT_EQ(decode(CompressedFormat::Dxt5, block, 1, 1), 0x80FFFFFFu);
  EXPECT_EQ(decode(CompressedFormat::Dxt5, block, 2, 1), 0x00FFFFFFu);
  EXPECT_EQ(decode(CompressedFormat::Dxt5, block, 3, 1), 0xFFFFFFFFu);
}

}  // namespace
