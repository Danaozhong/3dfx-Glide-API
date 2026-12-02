/**
 * @file
 * @brief The 3D part of a simulated Napalm chip, which renders Gouraud
 * shaded and textured triangles into the frame buffer of a board (see
 * board.h).
 *
 * The chip is a pipeline of units, in the layout of the 3dfx chip simulator
 * and with its fixed point formats (fixed_point.h):
 *
 * | Source                  | Unit                                                 |
 * |-------------------------|------------------------------------------------------|
 * | command_fifo.cpp        | CommandFifo: packets to register writes              |
 * | registers.cpp           | Chip: register writes and commands                   |
 * | triangle_setup.cpp      | SetupUnit: float vertices to gradients               |
 * | rasterization.cpp       | Rasterizer: edge walking and iteration               |
 * | texture_unit.cpp        | TextureUnit: texel fetch, filtering, texture combine |
 * | texture_compression.cpp | FXT1 and DXT texel decoders                          |
 * | fbi_pixel_pipeline.cpp  | FbiPixelPipeline: color select, tests, dither, write |
 * | color_combine.cpp       | color and alpha combine units                        |
 * | frame_buffer.cpp        | FrameBuffer: pixel addresses, swapped images         |
 * | lfb.cpp                 | Chip: 3D LFB writes in the formats of lfbMode        |
 *
 * The units get the mode registers decoded once per command, as a
 * RenderState (render_state.h), and pass pixels on as Fragments.
 *
 * TMU1 textures before TMU0 if TMU0 combines its color, else it passes on
 * 0. Not simulated are tiled and big textures, LOD dither, fog, alpha
 * blending, stencil, W-buffering, stipple and anti-aliasing.
 * Pixels that would need any of them are counted in CsimStats.unsimulated
 * and drawn without it. 3D LFB writes through the pixel pipeline are
 * dithered and masked, but not combined or tested.
 *
 * Boards with more than one chip render with SLI: every chip gets all
 * commands, and draws only its own scanlines (see Sli). A chip ignores the
 * register writes while its bit in chipMask is clear.
 */
#ifndef CSIM_CHIP_H
#define CSIM_CHIP_H

#include "chip_context.h"
#include "command_fifo.h"
#include "fbi_pixel_pipeline.h"
#include "frame_buffer.h"
#include "rasterization.h"
#include "texture_unit.h"
#include "triangle_setup.h"

namespace csim {

class Video;

/// @brief sstGo command codes.
enum class Command {
  Nop,
  Triangle,
  FastFill,
  SwapBuffer,
  BeginTriangle,  ///< sBeginTriCMD, starts a strip or fan.
  DrawTriangle,   ///< sDrawTriCMD, adds a vertex and draws.
};

/// @brief The 3D part of a simulated Napalm chip.
class Chip final : private RegisterBus {
public:
  Chip() = default;
  Chip(const Chip &) = delete;
  Chip &operator=(const Chip &) = delete;

  /**
   * @brief Connects the chip to the memory of a board.
   * @param[in,out] base The address space of the board, see Board.
   * @param[in] fbSize Bytes of frame buffer at SST_RAW_LFB_OFFSET.
   * @param[in,out] stats Statistics of the chip.
   * @param[in] chipId Index of the chip on its board.
   * @param[in,out] video The video unit of the board.
   */
  void attach(FxU8 *base, FxU32 fbSize, CsimStats &stats, FxU32 chipId, Video &video);

  /**
   * @brief Initializes the command FIFO.
   * @param[in] fifoStart Frame buffer offset of the FIFO.
   * @param[in] size Size of the FIFO in bytes.
   */
  void initCmdFifo(FxU32 fifoStart, FxU32 size) { commandFifo_.init(fifoStart, size); }

  /**
   * @brief Writes a word into the command FIFO.
   * @param[in] fbOffset Frame buffer offset of the word.
   * @param[in] data The word.
   */
  void fifoWrite(FxU32 fbOffset, FxU32 data) { commandFifo_.write(fbOffset, data); }

  /// @brief Returns the frame buffer offset of the next word the chip executes.
  FxU32 fifoReadPtr() const { return commandFifo_.readPtr(); }

  /**
   * @brief Writes a 32-bit 3D register.
   * @param[in] offset Offset from SST_3D_OFFSET, including the chip field.
   * @param[in] data The value written.
   */
  void store3d(FxU32 offset, FxU32 data);

  /**
   * @brief A write into the 3D LFB, which converts pixels in the format of
   * lfbMode into the color and aux buffers.
   *
   * The 3D LFB is 2048 pixels wide; a 32-bit write is two pixels in the
   * 16-bit formats.
   *
   * @param[in] offset Offset from SST_LFB_OFFSET.
   * @param[in] data The value written.
   * @param[in] size Bytes written, 2 or 4.
   */
  void lfbWrite(FxU32 offset, FxU32 data, FxU32 size);

  /**
   * @name The image shown by the last swapbufferCMD, 0xAARRGGBB
   * @{
   */
  bool hasSwappedImage() const { return frameBuffer_.hasImage(); }
  FxU32 imageWidth() const { return frameBuffer_.imageWidth(); }
  FxU32 imageHeight() const { return frameBuffer_.imageHeight(); }
  const unsigned int *imagePixels() const { return frameBuffer_.imagePixels(); }
  /// @}

  /// @brief Index of the chip on its board.
  FxU32 chipId() const { return context_.chipId; }
  /// @brief The rows that the chip shows.
  Sli scanOut() const { return context_.sli.scanOut(context_.chipId); }
  /// @brief swapbufferCMDs executed.
  FxU32 swaps() const { return swaps_; }

private:
  /**
   * @name RegisterBus, for the command FIFO
   * @{
   */
  void storeRegister(FxU32 offset, FxU32 data) override;
  void storeFrameBuffer(FxU32 fbOffset, FxU32 data, FxU32 byteMask) override;
  void store3dLfb(FxU32 offset, FxU32 data, FxU32 byteMask) override;
  /// @}

  /**
   * @brief Executes a command (sstGo).
   * @param[in] cmd The command.
   */
  void go(Command cmd);
  /**
   * @brief Writes a register of a TMU.
   * @param[in] tmu The TMU.
   * @param[in] reg Offset of the register, without the chip field.
   * @param[in] data The value written.
   */
  void storeTmu(int tmu, FxU32 reg, FxU32 data);
  /// @brief The mode registers, decoded.
  RenderState renderState() const;

  /**
   * @brief Executes swapbufferCMD: captures the color buffer as the swapped
   * image (see csimGetSwappedImage), and hands it to the video unit, which
   * shows it at the next vertical retrace with vsync.
   */
  void swapBuffer();

  ChipContext context_;
  Video *video_ = nullptr;
  FxU32 swaps_ = 0;
  FrameBuffer frameBuffer_{context_};
  FbiPixelPipeline fbiPixelPipeline_{context_, frameBuffer_};
  TextureUnit textureUnits_[kNumTmus] = {{context_, 0}, {context_, 1}};
  Rasterizer rasterizer_{context_, textureUnits_[0], textureUnits_[1], fbiPixelPipeline_};
  SetupUnit setupUnit_{context_};
  CommandFifo commandFifo_{context_, *this};

  /// @brief Z of the last triangle set up, see ZIterator.
  ZIterator z_;
};

}  // namespace csim

#endif  // CSIM_CHIP_H
