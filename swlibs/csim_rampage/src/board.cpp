#include "board.h"

#include <cstring>

namespace csim_rampage {

namespace {

// Status: PCI FIFO free, chip idle, vertical retrace active.
constexpr std::uint32_t kIdleStatus = 0x0000003Fu;

}  // namespace

bool Board::create(std::size_t vramBytes) {
  if (vramBytes == 0) return false;
  vram_.assign(vramBytes, 0);
  ioRegs_ = {};
  cmdRegs_ = {};
  stats_ = {};
  fifoStart_ = 0;
  fifoSize_ = 0;
  fifoWritePtr_ = 0;
  fifoReadPtr_ = 0;
  chip_.attach(vram_.data(), vram_.size(), stats_);
  return true;
}

bool Board::initCmdFifo(std::uint32_t fifoStart, std::uint32_t sizeBytes) {
  if ((sizeBytes < 0x1000u) || ((fifoStart & 0xFFFu) != 0u) ||
      ((sizeBytes & 0xFFFu) != 0u) ||
      (static_cast<std::size_t>(fifoStart) + sizeBytes > vram_.size())) {
    return false;
  }
  fifoStart_ = fifoStart;
  fifoSize_ = sizeBytes;
  fifoWritePtr_ = fifoStart;
  fifoReadPtr_ = fifoStart;

  cmdRegs_.cmdFifo.baseAddr = fifoStart >> 12u;
  cmdRegs_.cmdFifo.baseSize = ((sizeBytes >> 12u) - 1u) | 0x100u;
  cmdRegs_.cmdFifo.readPtr = fifoStart;
  cmdRegs_.cmdFifo.depth = 0;
  cmdRegs_.cmdFifo.holeCount = 0;
  return true;
}

void Board::mmioWrite(std::uint32_t offset, std::uint32_t value) {
  ++stats_.mmioWrites;

  if (offset >= kIoRegsOffset && offset + 4u <= kIoRegsOffset + sizeof(Sst2IORegs)) {
    std::memcpy(reinterpret_cast<std::uint8_t *>(&ioRegs_) + (offset - kIoRegsOffset),
                &value, sizeof(value));
    return;
  }

  if (offset >= kCmdRegsOffset && offset + 4u <= kCmdRegsOffset + sizeof(Sst2CRegs)) {
    const std::uint32_t rel = offset - kCmdRegsOffset;
    std::memcpy(reinterpret_cast<std::uint8_t *>(&cmdRegs_) + rel, &value, sizeof(value));
    if (rel == offsetof(Sst2CRegs, cmdFifo) + offsetof(Sst2CmdFifo, bump)) {
      // Advance readPtr across bumped words in the VRAM ring buffer.
      for (std::uint32_t i = 0; i < value && fifoSize_ != 0; ++i) {
        const std::uint32_t word = vramRead32(fifoReadPtr_);
        fifoReadPtr_ += 4u;
        if (fifoReadPtr_ >= fifoStart_ + fifoSize_) {
          fifoReadPtr_ = fifoStart_;
        }
        cmdRegs_.cmdFifo.readPtr = fifoReadPtr_;
        chip_.pushFifoWord(word);
      }
    }
    return;
  }

  if (offset >= k3dRegsOffset && offset + 4u <= k3dRegsOffset + sizeof(Sst2Regs)) {
    chip_.store3dReg(kUnitFbi, offset - k3dRegsOffset, value);
    return;
  }
}

std::uint32_t Board::mmioRead(std::uint32_t offset) const {
  if (offset == kIoRegsOffset + offsetof(Sst2IORegs, status)) {
    return kIdleStatus;
  }
  if (offset >= kIoRegsOffset && offset + 4u <= kIoRegsOffset + sizeof(Sst2IORegs)) {
    std::uint32_t val = 0;
    std::memcpy(&val, reinterpret_cast<const std::uint8_t *>(&ioRegs_) + (offset - kIoRegsOffset),
                sizeof(val));
    return val;
  }
  if (offset >= kCmdRegsOffset && offset + 4u <= kCmdRegsOffset + sizeof(Sst2CRegs)) {
    const std::uint32_t rel = offset - kCmdRegsOffset;
    if (rel == offsetof(Sst2CRegs, cmdFifo) + offsetof(Sst2CmdFifo, readPtr)) {
      return fifoReadPtr_;
    }
    if (rel == offsetof(Sst2CRegs, cmdFifo) + offsetof(Sst2CmdFifo, depth) ||
        rel == offsetof(Sst2CRegs, cmdFifo) + offsetof(Sst2CmdFifo, holeCount)) {
      return 0;
    }
    std::uint32_t val = 0;
    std::memcpy(&val, reinterpret_cast<const std::uint8_t *>(&cmdRegs_) + rel, sizeof(val));
    return val;
  }
  if (offset >= k3dRegsOffset && offset + 4u <= k3dRegsOffset + sizeof(Sst2Regs)) {
    return chip_.load3dReg(kUnitFbi, offset - k3dRegsOffset);
  }
  return 0;
}

void Board::vramWrite32(std::uint32_t offset, std::uint32_t value) {
  if (static_cast<std::size_t>(offset) + 4u > vram_.size()) return;
  std::memcpy(vram_.data() + offset, &value, sizeof(value));
}

void Board::vramWrite16(std::uint32_t offset, std::uint16_t value) {
  if (static_cast<std::size_t>(offset) + 2u > vram_.size()) return;
  std::memcpy(vram_.data() + offset, &value, sizeof(value));
}

std::uint32_t Board::vramRead32(std::uint32_t offset) const {
  if (static_cast<std::size_t>(offset) + 4u > vram_.size()) return 0;
  std::uint32_t val = 0;
  std::memcpy(&val, vram_.data() + offset, sizeof(val));
  return val;
}

std::uint16_t Board::vramRead16(std::uint32_t offset) const {
  if (static_cast<std::size_t>(offset) + 2u > vram_.size()) return 0;
  std::uint16_t val = 0;
  std::memcpy(&val, vram_.data() + offset, sizeof(val));
  return val;
}

void Board::writeFifoWord(std::uint32_t word) {
  if (fifoSize_ != 0) {
    vramWrite32(fifoWritePtr_, word);
    fifoWritePtr_ += 4u;
    if (fifoWritePtr_ >= fifoStart_ + fifoSize_) {
      fifoWritePtr_ = fifoStart_;
    }
    fifoReadPtr_ = fifoWritePtr_;
    cmdRegs_.cmdFifo.readPtr = fifoReadPtr_;
  }
  chip_.pushFifoWord(word);
}

void Board::submitFifo(const std::uint32_t *words, std::size_t count) {
  for (std::size_t i = 0; i < count; ++i) {
    writeFifoWord(words[i]);
  }
}

}  // namespace csim_rampage
