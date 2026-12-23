/**
 * @file
 * @brief The 3D core of the simulated 3dfx Rampage (SST2) chip.
 *
 * Pipeline units:
 * - CommandFifo: decodes Rampage PK1, PK3, PK4, and MOP packets.
 * - SetupUnit: 4-slot vertex cache (A-D), culling, edge equations.
 * - Combiner: 8-stage TCU/CCU ((A + B) * C + D) with per-stage constants and
 *   texture sampling.
 * - PixelEngine: alpha test, depth test/write, alpha blend, color buffer write.
 */
#ifndef CSIM_RAMPAGE_CHIP_H
#define CSIM_RAMPAGE_CHIP_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "rampage_stats.h"
#include "sst2defs.h"
#include "sst2regs.h"

namespace csim_rampage {

/// @brief RGBA float color in [0, 1] (unclamped during intermediate combine).
struct Color4f {
  float r = 0.0f;
  float g = 0.0f;
  float b = 0.0f;
  float a = 1.0f;
};

/// @brief One vertex in Rampage's 4-slot (A-D) setup vertex cache.
struct Vertex {
  float x = 0.0f;
  float y = 0.0f;
  float z = 0.0f;
  float oow = 1.0f;
  std::array<Color4f, kNumTmuStages> color{};
  std::array<float, kNumTmuStages> s{};
  std::array<float, kNumTmuStages> t{};
  std::array<float, kNumTmuStages> q{};
};

/// @brief Simulated 3dfx Rampage (SST2) 3D core.
class Chip {
public:
  Chip() = default;
  Chip(const Chip &) = delete;
  Chip &operator=(const Chip &) = delete;

  /// @brief Connects the chip to a board's VRAM buffer and statistics.
  void attach(std::uint8_t *vram, std::size_t vramSize, RampageStats &stats);

  /// @brief Writes a 32-bit 3D register (unit = kUnitFbi or kUnitTmu(0..7)).
  void store3dReg(std::uint32_t unit, std::uint32_t regByteOffset, std::uint32_t value);

  /// @brief Reads a 32-bit 3D register.
  std::uint32_t load3dReg(std::uint32_t unit, std::uint32_t regByteOffset) const;

  /// @brief Feeds one 32-bit word into the Command FIFO packet parser.
  void pushFifoWord(std::uint32_t word);

  /// @brief Executes a MOP (Memory Operation / Stall / Flush / Swap) word.
  void executeMop(std::uint32_t mopBits);

  /// @brief Captures the current color buffer into the swapped ARGB8888 image.
  void swapBuffers();

  /// @brief Direct access to the 3D registers (for inspection in tests).
  const Sst2Regs &regs() const { return regs_; }
  const Sst2TmuRegs &tmuRegs(std::size_t stage) const { return tmu_[stage]; }

  /// @brief Evaluates the 8-stage TCU/CCU combiner pipeline for one fragment.
  Color4f evaluateCombiner(const std::array<Color4f, kNumTmuStages> &iterColors,
                           const std::array<float, kNumTmuStages> &sCoords,
                           const std::array<float, kNumTmuStages> &tCoords) const;

  /// @brief Last swapped framebuffer image (0xAARRGGBB).
  bool hasSwappedImage() const { return !swappedImage_.empty(); }
  std::uint32_t imageWidth() const { return imageWidth_; }
  std::uint32_t imageHeight() const { return imageHeight_; }
  const std::uint32_t *imagePixels() const { return swappedImage_.data(); }

private:
  enum class FifoState {
    Header,
    Pkt1Data,
    Pkt3Vertices,
    Pkt4Data,
  };

  void startPacket(std::uint32_t header);
  void finishPkt3Vertex();
  void drawTriangle(std::uint32_t idxA, std::uint32_t idxB, std::uint32_t idxC);
  void writePixel(std::uint32_t x, std::uint32_t y, float z, const Color4f &color);
  Color4f sampleTexture(std::size_t stage, float s, float t) const;

  std::uint32_t vertexWordCount() const;
  void unpackVertexFromWords(const std::vector<std::uint32_t> &words, Vertex &out) const;

  std::uint8_t *vram_ = nullptr;
  std::size_t vramSize_ = 0;
  RampageStats *stats_ = nullptr;

  Sst2Regs regs_{};
  std::array<Sst2TmuRegs, kNumTmuStages> tmu_{};
  std::array<Vertex, 8> vertexCache_{};  // 3-bit indices (0..7) in PK3

  // Command FIFO parser state
  FifoState fifoState_ = FifoState::Header;
  std::uint32_t pktUnit_ = kUnitFbi;
  std::uint32_t pktRegOffset_ = 0;
  std::uint32_t pktRemaining_ = 0;
  bool pktInc_ = true;
  std::uint32_t pkt4Mask_ = 0;
  std::uint32_t pkt4Bit_ = 0;

  // PK3 vertex assembly state
  std::uint32_t pkt3Header_ = 0;
  std::array<std::uint32_t, 4> pkt3LoadSlots_{};
  std::uint32_t pkt3LoadCount_ = 0;
  std::uint32_t pkt3CurrentLoad_ = 0;
  std::uint32_t pkt3WordsPerVertex_ = 0;
  std::vector<std::uint32_t> pkt3VertexWords_;

  // Swapped framebuffer snapshot (0xAARRGGBB)
  std::uint32_t imageWidth_ = 0;
  std::uint32_t imageHeight_ = 0;
  std::vector<std::uint32_t> swappedImage_;
};

}  // namespace csim_rampage

#endif  // CSIM_RAMPAGE_CHIP_H
