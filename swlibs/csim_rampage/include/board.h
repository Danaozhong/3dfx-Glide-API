/**
 * @file
 * @brief A simulated 3dfx Voodoo Rampage (SST2) board.
 */
#ifndef CSIM_RAMPAGE_BOARD_H
#define CSIM_RAMPAGE_BOARD_H

#include <cstddef>
#include <cstdint>
#include <vector>

#include "chip.h"
#include "rampage_stats.h"
#include "sst2defs.h"
#include "sst2regs.h"

namespace csim_rampage {

/// @brief A simulated 3dfx Rampage (SST2) PCI board.
///
/// Owns VRAM, I/O and Command/CAM registers, and the 3D Chip core. Designed to
/// be driven directly by standalone tests or wrapped by an emulator such as
/// 86Box/PCem.
class Board {
public:
  Board() = default;
  Board(const Board &) = delete;
  Board &operator=(const Board &) = delete;

  /// @brief Allocates VRAM and resets all registers.
  bool create(std::size_t vramBytes = kDefaultVramBytes);

  /// @brief True after a successful create().
  bool exists() const { return !vram_.empty(); }

  /// @brief Configures the Command FIFO ring buffer inside VRAM.
  bool initCmdFifo(std::uint32_t fifoStart, std::uint32_t sizeBytes);

  /// @brief Writes a 32-bit value to BAR0 MMIO space.
  void mmioWrite(std::uint32_t offset, std::uint32_t value);

  /// @brief Reads a 32-bit value from BAR0 MMIO space.
  std::uint32_t mmioRead(std::uint32_t offset) const;

  /// @brief Writes bytes directly into VRAM (BAR1 linear aperture).
  void vramWrite32(std::uint32_t offset, std::uint32_t value);
  void vramWrite16(std::uint32_t offset, std::uint16_t value);
  std::uint32_t vramRead32(std::uint32_t offset) const;
  std::uint16_t vramRead16(std::uint32_t offset) const;

  /// @brief Appends one 32-bit command word to the configured Command FIFO.
  void writeFifoWord(std::uint32_t word);

  /// @brief Convenience helper to write a sequence of Command FIFO words.
  void submitFifo(const std::uint32_t *words, std::size_t count);

  std::uint8_t *vram() { return vram_.data(); }
  const std::uint8_t *vram() const { return vram_.data(); }
  std::size_t vramSize() const { return vram_.size(); }

  const Sst2IORegs &ioRegs() const { return ioRegs_; }
  const Sst2CRegs &cmdRegs() const { return cmdRegs_; }
  const Chip &chip() const { return chip_; }
  Chip &chip() { return chip_; }
  const RampageStats &stats() const { return stats_; }

private:
  std::vector<std::uint8_t> vram_;
  Sst2IORegs ioRegs_{};
  Sst2CRegs cmdRegs_{};
  RampageStats stats_{};
  Chip chip_;

  std::uint32_t fifoStart_ = 0;
  std::uint32_t fifoSize_ = 0;
  std::uint32_t fifoWritePtr_ = 0;
  std::uint32_t fifoReadPtr_ = 0;
};

}  // namespace csim_rampage

#endif  // CSIM_RAMPAGE_BOARD_H
