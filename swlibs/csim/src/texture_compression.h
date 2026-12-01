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
 * The decoders do not depend on the rest of the simulator, so that they can
 * be tested on their own.
 */
#ifndef CSIM_TEXTURE_COMPRESSION_H
#define CSIM_TEXTURE_COMPRESSION_H

#include <cstdint>

namespace csim {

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
 * @brief Decodes a texel of a block.
 * @param[in] format The compressed format.
 * @param[in] block The 16 bytes of the block.
 * @param[in] x Column of the texel in the block, 0 to compressedBlockWidth() - 1.
 * @param[in] y Row of the texel in the block, 0 to 3.
 * @param[out] out The texel as r, g, b, a.
 */
void decodeCompressedTexel(CompressedFormat format, const std::uint8_t block[kCompressedBlockBytes], int x,
                           int y, std::uint8_t out[4]);

}  // namespace csim

#endif  // CSIM_TEXTURE_COMPRESSION_H
