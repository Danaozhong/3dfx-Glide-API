/**
 * @file
 * @brief Decoders of the compressed texture formats of Napalm: FXT1, DXT1,
 * DXT3 and DXT5.
 *
 * A compressed level is stored in blocks of 16 bytes, in rows from the top
 * left. A block covers 8 x 4 texels in FXT1 and DXT1, and 4 x 4 texels in
 * DXT3 and DXT5; a DXT1 block of 16 bytes holds two 4 x 4 blocks of 8 bytes
 * side by side. Levels smaller than a block take a whole block.
 *
 * Channels are expanded to 8 bits by repeating their high bits, and colors
 * between two endpoints are interpolated in 8 bits, rounded towards the
 * first endpoint.
 *
 * The formats are specified in
 * - FXT1: https://registry.khronos.org/OpenGL/extensions/3DFX/3DFX_texture_compression_FXT1.txt
 * - DXT1 to DXT5 (S3TC): https://registry.khronos.org/OpenGL/extensions/EXT/EXT_texture_compression_s3tc.txt
 */
#ifndef CSIM_TEXTURE_COMPRESSION_H
#define CSIM_TEXTURE_COMPRESSION_H

#include <cstdint>

namespace csim {

/// @brief Channels of a decoded texel: red, green, blue and alpha.
constexpr int kNumChannelsRgba = 4;
/// @brief Color channels of a decoded texel: red, green and blue.
constexpr int kNumChannelsRgb = 3;

/// @brief A compressed format, the SST_TFORMAT value with SST_COMPRESSED_TEXTURES set.
enum class CompressedFormat : std::uint32_t {
  Fxt1 = 0,
  Dxt1 = 1,
  Dxt3 = 2,  ///< Also DXT2, the premultiplied alpha is up to the application.
  Dxt5 = 3,  ///< Also DXT4.
};

/// @brief Bytes of a block.
constexpr std::uint32_t kCompressedBlockBytes = 16;
/// @brief Rows of texels of a block.
constexpr int kCompressedBlockHeight = 4;

/**
 * @brief Columns of texels of a block.
 * @param[in] format The compressed format.
 */
constexpr int compressedBlockWidth(CompressedFormat format)
{
  return ((format == CompressedFormat::Fxt1) || (format == CompressedFormat::Dxt1)) ? 8 : 4;
}

/**
 * @name The fields of an FXT1 block
 * Positions of the lowest bits in the 128 bits of a block, bit 0 is the low
 * bit of byte 0. The texels are numbered 0 to 15 in the left 4 x 4 half of
 * the block and 16 to 31 in the right half, by rows, and their indices start
 * at bit 0.
 * @{
 */
/// @brief The mode, see Fxt1Mode.
constexpr int kFxt1ModePosition = 125;
constexpr int kFxt1ModeBits = 3;
/// @brief Bits of a color, RGB555.
constexpr int kFxt1ColorBits = 15;
/// @brief CC_HI: color 0, then color 1.
constexpr int kFxt1HiColorPosition = 96;
/// @brief CC_HI: bits of an index.
constexpr int kFxt1HiIndexBits = 3;
/// @brief The other modes: colors 0 to 3 (CC_ALPHA: 0 to 2).
constexpr int kFxt1ColorPosition = 64;
/// @brief The other modes: bits of an index.
constexpr int kFxt1IndexBits = 2;
/// @brief CC_ALPHA: "lerp", the colors are interpolated. CC_MIXED: "alpha", index 3 is transparent.
constexpr int kFxt1FlagPosition = 124;
/// @brief CC_ALPHA: alphas 0 to 2.
constexpr int kFxt1AlphaPosition = 109;
constexpr int kFxt1AlphaBits = 5;
/// @brief CC_MIXED without alpha: the low green bit of color 1, of color 3 one bit higher.
constexpr int kFxt1GreenLsbPosition = 125;
/// @}

/**
 * @brief The mode of an FXT1 block, the value of its 3 mode bits. CC_HI
 * only uses the 2 high bits and CC_MIXED only the high bit; their other
 * mode bits belong to other fields.
 */
enum class Fxt1Mode : std::uint32_t {
  Hi = 0,      ///< 00x: two colors and five between them, or transparent.
  Chroma = 2,  ///< 010: four colors.
  Alpha = 3,   ///< 011: three colors with alpha.
  Mixed = 4,   ///< 1xx: two colors for each half of the block, and the colors between them.
};

/**
 * @brief Decodes a texel of a block.
 * @param[in] format The compressed format.
 * @param[in] block The 16 bytes of the block.
 * @param[in] x Column of the texel in the block, 0 to compressedBlockWidth() - 1.
 * @param[in] y Row of the texel in the block, 0 to 3.
 * @param[out] out The texel as r, g, b, a.
 */
void decodeCompressedTexel(CompressedFormat format, const std::uint8_t block[kCompressedBlockBytes], int x,
                           int y, std::uint8_t out[kNumChannelsRgba]);

}  // namespace csim

#endif  // CSIM_TEXTURE_COMPRESSION_H
