#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#if !defined(MAP_ANON) && defined(MAP_ANONYMOUS)
#define MAP_ANON MAP_ANONYMOUS
#endif
#endif

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <initializer_list>

#include "board.h"
#include "lockstep.h"
#include "video.h"

namespace csim {

namespace {

/// @brief Status of an idle chip: PCI FIFO free, not busy, no swaps pending.
constexpr FxU32 kIdleStatus = SST_PCIFIFO_FREE;
/// @brief Status bits of a busy chip.
constexpr FxU32 kBusyStatus = SST_FBI_BUSY | SST_TREX_BUSY | SST_BUSY;

/// @brief Writes the host queues before it hands them to the chip.
constexpr std::size_t kBatchSize = 1024;
/// @brief Writes the chip may have queued before the host waits for it, as
/// for a full FIFO.
constexpr std::size_t kMaxQueued = 64 * 1024;
/// @brief FIFO words between the checks of Lockstep, a power of 2.
constexpr FxU64 kLockstepWords = 128;
/// @brief FIFO words between the updates of the read pointer for the host, a power of 2.
constexpr FxU64 kReadPtrWords = 64;
/// @brief Pause of the host when it polls a busy chip, which leaves the cores
/// to the chips.
constexpr std::chrono::microseconds kPollPause{20};
/// @brief Largest value of the depth register of the command FIFO, 20 bits.
constexpr std::size_t kMaxFifoDepth = 0xFFFFF;

/// @brief Registers are aliased every 0x400 bytes in the 3D space, see SST_CHIP.
constexpr FxU32 k3dAliasMask = 0x3FF;
/// @brief The 3D registers of all chips.
constexpr FxU32 k3dRegisterSpace = 0x4000;

/**
 * @brief Allocates zeroed memory.
 * @param[in] size Bytes to allocate.
 * @return nullptr on failure.
 */
void *allocate(std::size_t size)
{
#if defined(_WIN64)
  // Above 4GB, so that the tests catch addresses truncated to 32 bits.
  return VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT | MEM_TOP_DOWN, PAGE_READWRITE);
#elif defined(_WIN32)
  return VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
  void *p = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
  return (p == MAP_FAILED) ? nullptr : p;
#endif
}

/**
 * @brief Frees memory of allocate().
 * @param[in] p The memory.
 * @param[in] size The size passed to allocate().
 */
void release(void *p, std::size_t size)
{
#ifdef _WIN32
  (void)size;
  VirtualFree(p, 0, MEM_RELEASE);
#else
  munmap(p, size);
#endif
}

/**
 * @brief Stores a write into memory.
 * @param[out] p The memory.
 * @param[in] size Bytes written: 1, 2 or 4.
 * @param[in] data The value written.
 */
void storeMemory(FxU8 *p, FxU32 size, FxU32 data)
{
  if (size == 1) {
    *p = static_cast<FxU8>(data);
  } else if (size == 2) {
    const auto value = static_cast<FxU16>(data);
    std::memcpy(p, &value, sizeof(value));
  } else {
    std::memcpy(p, &data, sizeof(data));
  }
}

}  // namespace

Board::~Board()
{
  stop();
  if (base_ != nullptr) release(base_, kBoardSize);
}

bool Board::create(FxU32 chipId, Video &video, Lockstep &lockstep, Board *master, FxU32 chipCount)
{
  base_ = static_cast<FxU8 *>(allocate(kBoardSize));
  if (base_ == nullptr) return false;
  video_ = &video;
  lockstep_ = &lockstep;
  master_ = master;
  chipCount_ = chipCount;
  chip_.attach(base_, MBYTE(kFbiMemMB), chipStats_, chipId, video);
  thread_ = std::thread(&Board::run, this);
  return true;
}

void Board::stop()
{
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
  }
  workQueued_.notify_all();
  workDone_.notify_all();
  if (thread_.joinable()) thread_.join();
}

SstRegs *Board::regs() const
{
  return reinterpret_cast<SstRegs *>(base_ + SST_3D_OFFSET);
}

SstRegs *Board::rawLfb() const
{
  return reinterpret_cast<SstRegs *>(base_ + SST_RAW_LFB_OFFSET);
}

std::optional<FxU32> Board::offsetOf(const volatile void *addr) const
{
  const auto *p = static_cast<const volatile FxU8 *>(addr);
  if ((base_ == nullptr) || (p < base_) || (p >= base_ + kBoardSize)) return std::nullopt;
  return static_cast<FxU32>(p - base_);
}

bool Board::initCmdFifo(FxU32 fifoStart, FxU32 size, bool disableHoles)
{
  if ((size < 0x1000) || ((fifoStart & 0xFFF) != 0) || ((size & 0xFFF) != 0) ||
      (fifoStart + size > MBYTE(kFbiMemMB))) {
    return false;
  }

  waitIdle();
  fifoStart_ = fifoStart;
  fifoSize_ = size;
  chip_.initCmdFifo(fifoStart, size);
  readPtr_.store(fifoStart);

  FxU32 baseSize = ((size >> 12) - 1) | SST_EN_CMDFIFO;
  if (disableHoles) baseSize |= SST_CMDFIFO_DISABLE_HOLES;

  // Glide reads the registers through the board, and the CSIM private copy.
  auto *cRegs = reinterpret_cast<SstCRegs *>(base_ + SST_CMDAGP_OFFSET);
  for (SstCRegs *regs : {cRegs, &private_.cmd}) {
    regs->cmdFifo0.baseAddrL = fifoStart >> 12;
    regs->cmdFifo0.baseSize = baseSize;
    regs->cmdFifo0.readPtrL = fifoStart;
  }
  return true;
}

bool Board::isFifoWrite(FxU32 offset) const
{
  return (fifoSize_ != 0) &&
         (offset >= SST_RAW_LFB_OFFSET + fifoStart_) &&
         (offset < SST_RAW_LFB_OFFSET + fifoStart_ + fifoSize_);
}

Write Board::write(FxU32 offset, FxU32 size, FxU32 data)
{
  if (SST_IS_LFB_ADDR(offset)) {
    storeMemory(base_ + offset, size, data);
    queue({Work::Kind::Lfb, static_cast<FxU8>(size), offset - SST_LFB_OFFSET, data});
    return Write::Register;
  }
  if (size == 4) {
    if (isFifoWrite(offset)) {
      storeMemory(base_ + offset, size, data);
      queue({Work::Kind::Fifo, 4, offset - SST_RAW_LFB_OFFSET, data});
      return Write::Fifo;
    }
    // The chip stores the 3D registers, in order with the commands.
    if ((offset >= SST_3D_OFFSET) && (offset < SST_3D_OFFSET + k3dRegisterSpace)) {
      queue({Work::Kind::Register3d, 4, offset - SST_3D_OFFSET, data});
      return Write::Register;
    }
  }
  storeMemory(base_ + offset, size, data);
  return Write::Register;
}

void Board::queue(const Work &work)
{
  batch_.push_back(work);
  if (batch_.size() >= kBatchSize) flush();
}

void Board::flush()
{
  // A chip may wait for a write that the host still has for another chip of
  // the board, such as a swap: so all chips get their writes before the
  // host waits for any of them.
  for (FxU32 i = 0; i < chipCount_; i++) {
    if (master_[i].exists()) master_[i].handOver();
  }
  for (FxU32 i = 0; i < chipCount_; i++) {
    if (master_[i].exists()) master_[i].waitForRoom();
  }
}

void Board::handOver()
{
  if (batch_.empty()) return;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    work_.insert(work_.end(), batch_.begin(), batch_.end());
    outstanding_ += batch_.size();
  }
  workQueued_.notify_one();
  batch_.clear();
}

void Board::waitForRoom()
{
  std::unique_lock<std::mutex> lock(mutex_);
  workDone_.wait(lock, [&] { return stopping_ || (work_.size() < kMaxQueued); });
}

bool Board::busy()
{
  flush();
  return outstanding_.load(std::memory_order_acquire) != 0;
}

void Board::waitIdle()
{
  if (!exists()) return;
  flush();
  std::unique_lock<std::mutex> lock(mutex_);
  workDone_.wait(lock, [&] { return stopping_ || (outstanding_ == 0); });
}

void Board::run()
{
  std::vector<Work> work;
  FxU64 fifoWords = 0;
  for (;;) {
    {
      std::unique_lock<std::mutex> lock(mutex_);
      if (work_.empty()) lockstep_->idle(chip_.chipId());
      workQueued_.wait(lock, [&] { return stopping_ || !work_.empty(); });
      if (stopping_) return;
      work.swap(work_);
      lockstep_->start(chip_.chipId());
    }
    workDone_.notify_all();  // room in the queue

    for (const Work &w : work) {
      switch (w.kind) {
      case Work::Kind::Fifo:
        chip_.fifoWrite(w.offset, w.data);
        fifoWords++;
        if ((fifoWords & (kReadPtrWords - 1)) == 0) {
          readPtr_.store(chip_.fifoReadPtr(), std::memory_order_release);
        }
        if ((fifoWords & (kLockstepWords - 1)) == 0) lockstep_->advance(chip_.chipId(), fifoWords);
        break;
      case Work::Kind::Register3d:
        chip_.store3d(w.offset, w.data);
        break;
      case Work::Kind::Lfb:
        chip_.lfbWrite(w.offset, w.data, w.size);
        break;
      }
    }

    readPtr_.store(chip_.fifoReadPtr(), std::memory_order_release);
    {
      std::lock_guard<std::mutex> lock(mutex_);
      outstanding_ -= work.size();
    }
    workDone_.notify_all();
    work.clear();
  }
}

std::optional<FxU32> Board::specialRead(FxU32 offset)
{
  const bool status = ((offset >= SST_3D_OFFSET) && (offset < SST_TEX_OFFSET) &&
                       (((offset - SST_3D_OFFSET) & k3dAliasMask) == offsetof(SstRegs, status))) ||
                      (offset == SST_IO_OFFSET + offsetof(SstIORegs, status)) ||
                      (offset == SST_2D_OFFSET + offsetof(SstGRegs, status));
  if (status) {
    FxU32 value = kIdleStatus;
    if (!video_->hasBeam() || video_->inRetrace()) value |= SST_VRETRACE;
    if (busy()) {
      value |= kBusyStatus;
      std::this_thread::sleep_for(kPollPause);
    }
    return value;
  }

  if (offset == SST_IO_OFFSET + offsetof(SstIORegs, vidCurrentLine)) {
    if (video_->hasBeam()) {
      return (video_->currentLine() << SST_VIDEO_CURRENT_LINE_SHIFT) & SST_VIDEO_CURRENT_LINE;
    }
    // There is no video timing, the beam moves one line per read, through
    // all values of the register, so that every wait for a line ends.
    return (currentLine_++ << SST_VIDEO_CURRENT_LINE_SHIFT) & SST_VIDEO_CURRENT_LINE;
  }

  if (offset == SST_CMDAGP_OFFSET + offsetof(SstCRegs, cmdFifo0.readPtrL)) {
    flush();
    const FxU32 readPtr = readPtr_.load(std::memory_order_acquire);
    if (busy()) std::this_thread::sleep_for(kPollPause);
    return readPtr;
  }

  if (offset == SST_CMDAGP_OFFSET + offsetof(SstCRegs, cmdFifo0.depth)) {
    flush();
    return static_cast<FxU32>(std::min<std::size_t>(outstanding_.load(std::memory_order_acquire), kMaxFifoDepth));
  }

  if ((offset == SST_CMDAGP_OFFSET + offsetof(SstCRegs, cmdFifo0.readPtrH)) ||
      (offset == SST_CMDAGP_OFFSET + offsetof(SstCRegs, cmdFifo0.holeCount))) {
    return 0;
  }

  return std::nullopt;
}

}  // namespace csim
