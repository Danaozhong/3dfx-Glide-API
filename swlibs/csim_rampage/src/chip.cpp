#include "chip.h"

#include <cstring>

namespace csim_rampage {

namespace {

float bitsToFloat(std::uint32_t u) {
  float f = 0.0f;
  std::memcpy(&f, &u, sizeof(f));
  return f;
}

Color4f unpackArgb8888(std::uint32_t argb) {
  constexpr float kInv255 = 1.0f / 255.0f;
  return {
      static_cast<float>((argb >> 16u) & 0xFFu) * kInv255,
      static_cast<float>((argb >> 8u) & 0xFFu) * kInv255,
      static_cast<float>(argb & 0xFFu) * kInv255,
      static_cast<float>((argb >> 24u) & 0xFFu) * kInv255,
  };
}

std::uint32_t rgb565ToArgb8888(std::uint16_t p) {
  const std::uint32_t r = ((p >> 11u) & 0x1Fu);
  const std::uint32_t g = ((p >> 5u) & 0x3Fu);
  const std::uint32_t b = (p & 0x1Fu);
  const std::uint32_t r8 = (r << 3u) | (r >> 2u);
  const std::uint32_t g8 = (g << 2u) | (g >> 4u);
  const std::uint32_t b8 = (b << 3u) | (b >> 2u);
  return 0xFF000000u | (r8 << 16u) | (g8 << 8u) | b8;
}

}  // namespace

void Chip::attach(std::uint8_t *vram, std::size_t vramSize, RampageStats &stats) {
  vram_ = vram;
  vramSize_ = vramSize;
  stats_ = &stats;
  regs_ = {};
  tmu_ = {};
  vertexCache_ = {};
  fifoState_ = FifoState::Header;
  swappedImage_.clear();
  imageWidth_ = 0;
  imageHeight_ = 0;
}

void Chip::store3dReg(std::uint32_t unit, std::uint32_t regByteOffset, std::uint32_t value) {
  if (unit >= kUnitTmu0 && unit < kUnitTmu0 + kNumTmuStages) {
    const std::size_t stage = unit - kUnitTmu0;
    const std::uint32_t tmuBase = offsetof(Sst2Regs, tmu);
    if (regByteOffset >= tmuBase && regByteOffset + 4u <= tmuBase + sizeof(Sst2TmuRegs)) {
      std::memcpy(reinterpret_cast<std::uint8_t *>(&tmu_[stage]) + (regByteOffset - tmuBase),
                  &value, sizeof(value));
      if (stage == 0) {
        std::memcpy(reinterpret_cast<std::uint8_t *>(&regs_) + regByteOffset, &value, sizeof(value));
      }
      return;
    }
  }

  if (regByteOffset + 4u > sizeof(Sst2Regs)) return;
  std::memcpy(reinterpret_cast<std::uint8_t *>(&regs_) + regByteOffset, &value, sizeof(value));

  // Keep stage 0 mirror synchronized when FBI writes directly into tmu offsets.
  const std::uint32_t tmuBase = offsetof(Sst2Regs, tmu);
  if (regByteOffset >= tmuBase && regByteOffset + 4u <= tmuBase + sizeof(Sst2TmuRegs)) {
    std::memcpy(reinterpret_cast<std::uint8_t *>(&tmu_[0]) + (regByteOffset - tmuBase),
                &value, sizeof(value));
  }

  if (regByteOffset == offsetof(Sst2Regs, mopCMD)) {
    executeMop(value);
  }
}

std::uint32_t Chip::load3dReg(std::uint32_t unit, std::uint32_t regByteOffset) const {
  if (unit >= kUnitTmu0 && unit < kUnitTmu0 + kNumTmuStages) {
    const std::size_t stage = unit - kUnitTmu0;
    const std::uint32_t tmuBase = offsetof(Sst2Regs, tmu);
    if (regByteOffset >= tmuBase && regByteOffset + 4u <= tmuBase + sizeof(Sst2TmuRegs)) {
      std::uint32_t val = 0;
      std::memcpy(&val,
                  reinterpret_cast<const std::uint8_t *>(&tmu_[stage]) + (regByteOffset - tmuBase),
                  sizeof(val));
      return val;
    }
  }
  if (regByteOffset + 4u > sizeof(Sst2Regs)) return 0;
  std::uint32_t val = 0;
  std::memcpy(&val, reinterpret_cast<const std::uint8_t *>(&regs_) + regByteOffset, sizeof(val));
  return val;
}

void Chip::executeMop(std::uint32_t mopBits) {
  if (stats_ != nullptr) ++stats_->mopPackets;
  if ((mopBits & kMopQueueSwap) != 0u) {
    swapBuffers();
  }
}

void Chip::swapBuffers() {
  const std::uint32_t width = regs_.peBufferSize & 0xFFFu;
  const std::uint32_t height = (regs_.peBufferSize >> 16u) & 0xFFFu;
  if (vram_ == nullptr || width == 0 || height == 0) return;

  const std::uint32_t fbFmt = (regs_.peFbzMode >> kPeFbFormatShift) & kPeFbFormatMask;
  const std::uint32_t colBase = regs_.peColBufferAddr;

  imageWidth_ = width;
  imageHeight_ = height;
  swappedImage_.resize(static_cast<std::size_t>(width) * height);

  if (fbFmt == kPeFbArgb8888) {
    for (std::uint32_t y = 0; y < height; ++y) {
      for (std::uint32_t x = 0; x < width; ++x) {
        const std::size_t idx = static_cast<std::size_t>(y) * width + x;
        const std::size_t off = static_cast<std::size_t>(colBase) + idx * 4u;
        std::uint32_t px = 0;
        if (off + 4u <= vramSize_) {
          std::memcpy(&px, vram_ + off, sizeof(px));
        }
        swappedImage_[idx] = px;
      }
    }
  } else {
    for (std::uint32_t y = 0; y < height; ++y) {
      for (std::uint32_t x = 0; x < width; ++x) {
        const std::size_t idx = static_cast<std::size_t>(y) * width + x;
        const std::size_t off = static_cast<std::size_t>(colBase) + idx * 2u;
        std::uint16_t px = 0;
        if (off + 2u <= vramSize_) {
          std::memcpy(&px, vram_ + off, sizeof(px));
        }
        swappedImage_[idx] = rgb565ToArgb8888(px);
      }
    }
  }

  if (stats_ != nullptr) ++stats_->swaps;
}

std::uint32_t Chip::vertexWordCount() const {
  std::uint32_t words = 2u;  // vpX, vpY are always present
  if ((regs_.suMode & kSuEnW) != 0u) ++words;
  if ((regs_.suMode & kSuEnZ) != 0u) ++words;

  const std::uint32_t numStages = ((regs_.taControl >> kTaNumTmusShift) & kTaNumTmusMask) + 1u;
  const bool packedRgb = (regs_.suMode & kSuPackedRgb) != 0u;
  for (std::uint32_t i = 0; i < numStages; ++i) {
    const bool hasRgb = (regs_.suParamMask & kSuParamRgb(i)) != 0u;
    const bool hasA = (regs_.suParamMask & kSuParamA(i)) != 0u;
    if (packedRgb) {
      if (hasRgb || hasA) ++words;
    } else {
      if (hasRgb) words += 3u;
      if (hasA) ++words;
    }
    if ((regs_.suParamMask & kSuParamSt(i)) != 0u) words += 2u;
    if ((regs_.suParamMask & kSuParamQ(i)) != 0u) ++words;
  }
  return words;
}

void Chip::unpackVertexFromWords(const std::vector<std::uint32_t> &words, Vertex &out) const {
  out = {};
  std::size_t idx = 0;
  auto nextWord = [&]() -> std::uint32_t {
    return (idx < words.size()) ? words[idx++] : 0u;
  };

  if ((regs_.suMode & kSuEnW) != 0u) {
    out.oow = bitsToFloat(nextWord());
  }
  out.x = bitsToFloat(nextWord());
  out.y = bitsToFloat(nextWord());
  if ((regs_.suMode & kSuEnZ) != 0u) {
    out.z = bitsToFloat(nextWord());
  }

  const std::uint32_t numStages = ((regs_.taControl >> kTaNumTmusShift) & kTaNumTmusMask) + 1u;
  const bool packedRgb = (regs_.suMode & kSuPackedRgb) != 0u;
  for (std::uint32_t i = 0; i < numStages; ++i) {
    const bool hasRgb = (regs_.suParamMask & kSuParamRgb(i)) != 0u;
    const bool hasA = (regs_.suParamMask & kSuParamA(i)) != 0u;
    if (packedRgb) {
      if (hasRgb || hasA) {
        out.color[i] = unpackArgb8888(nextWord());
      }
    } else {
      if (hasRgb) {
        out.color[i].r = bitsToFloat(nextWord());
        out.color[i].g = bitsToFloat(nextWord());
        out.color[i].b = bitsToFloat(nextWord());
      }
      if (hasA) {
        out.color[i].a = bitsToFloat(nextWord());
      }
    }
    if ((regs_.suParamMask & kSuParamSt(i)) != 0u) {
      out.s[i] = bitsToFloat(nextWord());
      out.t[i] = bitsToFloat(nextWord());
    }
    if ((regs_.suParamMask & kSuParamQ(i)) != 0u) {
      out.q[i] = bitsToFloat(nextWord());
    }
  }
}

void Chip::startPacket(std::uint32_t header) {
  const std::uint32_t type = header & kPktTypeMask;
  switch (type) {
    case kPkt0: {
      // MOP / NOP packets
      executeMop(header);
      fifoState_ = FifoState::Header;
      break;
    }
    case kPkt1: {
      if (stats_ != nullptr) ++stats_->pk1Packets;
      pktUnit_ = (header >> kPkt1UnitShift) & kPkt1UnitMask;
      pktRegOffset_ = ((header >> kPktRegBaseShift) & kPktRegBaseMask) << 2u;
      pktRemaining_ = (header >> kPkt1NWordsShift) & kPkt1NWordsMask;
      pktInc_ = (header & kPkt1IncBit) != 0u;
      fifoState_ = (pktRemaining_ > 0) ? FifoState::Pkt1Data : FifoState::Header;
      break;
    }
    case kPkt4: {
      if (stats_ != nullptr) ++stats_->pk4Packets;
      pktUnit_ = (header >> kPkt4UnitShift) & kPkt4UnitMask;
      pktRegOffset_ = ((header >> kPktRegBaseShift) & kPktRegBaseMask) << 2u;
      pkt4Mask_ = (header >> kPkt4MaskShift) & kPkt4MaskBits;
      pkt4Bit_ = 0;
      fifoState_ = (pkt4Mask_ != 0) ? FifoState::Pkt4Data : FifoState::Header;
      break;
    }
    case kPkt3: {
      if (stats_ != nullptr) ++stats_->pk3Packets;
      pkt3Header_ = header;
      pkt3LoadCount_ = 0;
      if ((header & kPkt3LoadA) != 0u) {
        pkt3LoadSlots_[pkt3LoadCount_++] = (header >> kPkt3IdxAShift) & kPkt3IdxMask;
      }
      if ((header & kPkt3LoadB) != 0u) {
        pkt3LoadSlots_[pkt3LoadCount_++] = (header >> kPkt3IdxBShift) & kPkt3IdxMask;
      }
      if ((header & kPkt3LoadC) != 0u) {
        pkt3LoadSlots_[pkt3LoadCount_++] = (header >> kPkt3IdxCShift) & kPkt3IdxMask;
      }
      if ((header & kPkt3LoadD) != 0u) {
        pkt3LoadSlots_[pkt3LoadCount_++] = (header >> kPkt3IdxDShift) & kPkt3IdxMask;
      }
      pkt3CurrentLoad_ = 0;
      pkt3WordsPerVertex_ = vertexWordCount();
      pkt3VertexWords_.clear();
      pkt3VertexWords_.reserve(pkt3WordsPerVertex_);
      if (pkt3LoadCount_ > 0 && pkt3WordsPerVertex_ > 0) {
        fifoState_ = FifoState::Pkt3Vertices;
      } else {
        // Draw directly from already-loaded vertex cache slots.
        if ((pkt3Header_ & kPkt3DrawAbc) != 0u) {
          drawTriangle((pkt3Header_ >> kPkt3IdxAShift) & kPkt3IdxMask,
                       (pkt3Header_ >> kPkt3IdxBShift) & kPkt3IdxMask,
                       (pkt3Header_ >> kPkt3IdxCShift) & kPkt3IdxMask);
        }
        if ((pkt3Header_ & kPkt3DrawCbd) != 0u) {
          drawTriangle((pkt3Header_ >> kPkt3IdxCShift) & kPkt3IdxMask,
                       (pkt3Header_ >> kPkt3IdxBShift) & kPkt3IdxMask,
                       (pkt3Header_ >> kPkt3IdxDShift) & kPkt3IdxMask);
        }
        fifoState_ = FifoState::Header;
      }
      break;
    }
    default:
      fifoState_ = FifoState::Header;
      break;
  }
}

void Chip::finishPkt3Vertex() {
  const std::uint32_t slot = pkt3LoadSlots_[pkt3CurrentLoad_];
  unpackVertexFromWords(pkt3VertexWords_, vertexCache_[slot]);
  pkt3VertexWords_.clear();
  ++pkt3CurrentLoad_;

  if (pkt3CurrentLoad_ == pkt3LoadCount_) {
    if ((pkt3Header_ & kPkt3DrawAbc) != 0u) {
      drawTriangle((pkt3Header_ >> kPkt3IdxAShift) & kPkt3IdxMask,
                   (pkt3Header_ >> kPkt3IdxBShift) & kPkt3IdxMask,
                   (pkt3Header_ >> kPkt3IdxCShift) & kPkt3IdxMask);
    }
    if ((pkt3Header_ & kPkt3DrawCbd) != 0u) {
      drawTriangle((pkt3Header_ >> kPkt3IdxCShift) & kPkt3IdxMask,
                   (pkt3Header_ >> kPkt3IdxBShift) & kPkt3IdxMask,
                   (pkt3Header_ >> kPkt3IdxDShift) & kPkt3IdxMask);
    }
    fifoState_ = FifoState::Header;
  }
}

void Chip::pushFifoWord(std::uint32_t word) {
  if (stats_ != nullptr) ++stats_->fifoWords;

  switch (fifoState_) {
    case FifoState::Header:
      startPacket(word);
      break;

    case FifoState::Pkt1Data:
      store3dReg(pktUnit_, pktRegOffset_, word);
      if (pktInc_) pktRegOffset_ += 4u;
      if (--pktRemaining_ == 0u) {
        fifoState_ = FifoState::Header;
      }
      break;

    case FifoState::Pkt4Data:
      while (pkt4Bit_ < 14u && ((pkt4Mask_ & (1u << pkt4Bit_)) == 0u)) {
        ++pkt4Bit_;
      }
      if (pkt4Bit_ < 14u) {
        store3dReg(pktUnit_, pktRegOffset_ + pkt4Bit_ * 4u, word);
        pkt4Mask_ &= ~(1u << pkt4Bit_);
        ++pkt4Bit_;
      }
      if (pkt4Mask_ == 0u || pkt4Bit_ >= 14u) {
        fifoState_ = FifoState::Header;
      }
      break;

    case FifoState::Pkt3Vertices:
      pkt3VertexWords_.push_back(word);
      if (pkt3VertexWords_.size() == pkt3WordsPerVertex_) {
        finishPkt3Vertex();
      }
      break;
  }
}

}  // namespace csim_rampage
