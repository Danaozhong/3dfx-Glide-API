// The chip simulator and HAL functions of csim.h, csimstats.h and fxhal.h.
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "board.h"
#include "display.h"
#include "lockstep.h"
#include "video.h"

namespace csim {
namespace {

constexpr FxU32 kVendorId = 0x121a;  ///< 3dfx

/**
 * @brief The simulated chips, and the HAL state Glide sees.
 *
 * The HAL calls each chip a board. With csimSetChipCount, the chips are
 * grouped into SLI boards; the first chip of a board is its master.
 */
class Simulator {
public:
  ~Simulator();

  /**
   * @brief Sets the number of chips of an SLI board, see csimSetChipCount.
   * @param[in] chipCount The number of chips.
   * @return The number of chips used.
   */
  FxU32 setChipCount(FxU32 chipCount);
  /// @brief Chips of an SLI board.
  FxU32 chipCount() const { return chipCount_; }

  /**
   * @brief A board, created on first use.
   * @param[in] index Index of the board.
   * @return nullptr if it cannot be created.
   */
  Board *board(FxU32 index);

  /**
   * @brief The board containing an address.
   * @param[in] addr An address of the program.
   * @param[out] offset Offset of @p addr in the board.
   * @return nullptr if no board contains @p addr.
   */
  Board *find(const volatile void *addr, FxU32 &offset);
  /**
   * @brief The board containing an address.
   * @param[in] addr An address of the program.
   * @return nullptr if no board contains @p addr.
   */
  Board *find(const volatile void *addr)
  {
    FxU32 offset;
    return find(addr, offset);
  }

  /**
   * @brief The index of a board.
   * @param[in] board One of the boards of the simulator.
   */
  FxU32 indexOf(const Board &board) const
  {
    return static_cast<FxU32>(&board - boards_.data());
  }

  /**
   * @brief A HAL read, see Board::specialRead.
   * @param[in] addr The address read.
   */
  template <typename T>
  T load(volatile void *addr);
  /**
   * @brief A HAL write, executed by the board of the address.
   * @param[in] addr The address written.
   * @param[in] data The value written.
   */
  template <typename T>
  void store(volatile void *addr, T data);

  /**
   * @brief A board if it was created.
   * @param[in] index Index of the board.
   * @return nullptr if the board was not created.
   */
  Board *existing(FxU32 index)
  {
    return ((index < boards_.size()) && boards_[index].exists()) ? &boards_[index] : nullptr;
  }

  /**
   * @brief The index of the master chip of the SLI board of a chip.
   * @param[in] index Index of the chip.
   */
  FxU32 masterOf(FxU32 index) const { return index - index % chipCount_; }
  /**
   * @brief The video unit of the SLI board of a chip.
   * @param[in] index Index of the chip.
   */
  Video &videoOf(FxU32 index) { return videos_[index / chipCount_]; }
  /**
   * @brief Keeps the chips of the SLI board of a chip in step.
   * @param[in] index Index of the chip.
   */
  Lockstep &lockstepOf(FxU32 index) { return locksteps_[index / chipCount_]; }
  /**
   * @brief Calls @p f with each existing chip that a write into the address
   * space of a chip goes to: all chips of the SLI board for the master, else
   * the chip itself.
   * @param[in] board The chip written.
   * @param[in] f Called with a Board &.
   */
  template <typename F>
  void forEachTarget(Board &board, F f)
  {
    const FxU32 index = indexOf(board);
    if (index != masterOf(index)) {
      f(board);
      return;
    }
    for (FxU32 i = index; i < index + chipCount_; i++) {
      if (Board *chip = existing(i)) f(*chip);
    }
  }
  /**
   * @brief Waits until all chips of the SLI board of a chip are idle.
   * @param[in] index Index of the chip.
   */
  void waitIdle(FxU32 index);
  /// @brief The statistics of the simulator and the chips, once they are idle.
  CsimStats stats();

  HalInfo &halInfo() { return halInfo_; }
  /// @brief The statistics that the host thread counts.
  CsimStats &hostStats() { return stats_; }
  /// @brief Flushes the CSIM_TRACE file.
  void flushTrace()
  {
    if (trace_) std::fflush(trace_.get());
  }

private:
  struct CloseFile {
    void operator()(std::FILE *file) const { std::fclose(file); }
  };

  FxU32 chipCount_ = 1;
  std::array<Board, HAL_MAX_BOARDS> boards_;
  std::array<Video, HAL_MAX_BOARDS> videos_;  ///< By SLI board.
  std::array<Lockstep, HAL_MAX_BOARDS> locksteps_;  ///< By SLI board.
  HalInfo halInfo_{};
  CsimStats stats_{};
  std::unique_ptr<std::FILE, CloseFile> trace_;
};

Simulator::~Simulator()
{
  // The chips may wait for the beam and for each other.
  for (Video &video : videos_) video.stop();
  for (Lockstep &lockstep : locksteps_) lockstep.stop();
  for (Board &board : boards_) board.stop();
}

FxU32 Simulator::setChipCount(FxU32 chipCount)
{
  const bool valid = (chipCount == 1) || (chipCount == 2) || (chipCount == 4) || (chipCount == 8);
  const bool created = std::any_of(boards_.begin(), boards_.end(),
                                   [](const Board &board) { return board.exists(); });
  if (!valid || (chipCount > boards_.size()) || (chipCount > Video::kMaxChips) ||
      (created && (chipCount != chipCount_))) {
    std::fprintf(stderr, "csim: cannot simulate boards with %u chips, using 1\n", unsigned(chipCount));
    if (!created) chipCount_ = 1;
    return chipCount_;
  }
  chipCount_ = chipCount;
  return chipCount_;
}

void Simulator::waitIdle(FxU32 index)
{
  const FxU32 master = masterOf(index);
  for (FxU32 i = master; i < master + chipCount_; i++) {
    if (Board *chip = existing(i)) chip->waitIdle();
  }
}

CsimStats Simulator::stats()
{
  CsimStats stats = stats_;
  for (FxU32 i = 0; i < boards_.size(); i++) {
    Board *board = existing(i);
    if (board == nullptr) continue;
    board->waitIdle();
    const CsimStats &chip = board->chipStats();
    // All chips of an SLI board execute the commands, but render different pixels.
    if (i == masterOf(i)) {
      stats.fifoWraps += chip.fifoWraps;
      stats.fastFills += chip.fastFills;
      stats.swaps += chip.swaps;
    }
    stats.fifoErrors += chip.fifoErrors;
    stats.unsimulated += chip.unsimulated;
  }
  return stats;
}

Board *Simulator::board(FxU32 index)
{
  if (index >= boards_.size()) return nullptr;

  Board &board = boards_[index];
  if (board.exists()) return &board;

  Video &video = videoOf(index);
  Lockstep &lockstep = lockstepOf(index);
  lockstep.setChips(chipCount_);
  if (!board.create(index - masterOf(index), video, lockstep, &boards_[masterOf(index)], chipCount_)) {
    std::fprintf(stderr, "csim: could not allocate the memory of board %u\n", unsigned(index));
    return nullptr;
  }
  video.addChip(board.chip(), chipCount_);

  if (!trace_) {
    if (const char *file = std::getenv("CSIM_TRACE")) trace_.reset(std::fopen(file, "w"));
  }

  // Glide overrides the PCI location (see _grSstDetectResources).
  FxDeviceInfo &info = halInfo_.boardInfo[index];
  info = FxDeviceInfo{};
  info.size = sizeof(info);
  info.virtAddr[0] = board.regs();
  info.virtAddr[1] = board.rawLfb();
  // There is no physical address, physAddr[] stays 0.
  info.vendorID = kVendorId;
  info.deviceID = SST_DEVICE_ID_AP_OEM;
  info.fbiRevision = 1;
  info.fbiVideoWidth = 640;
  info.fbiVideoHeight = 480;
  info.fbiMemSize = kFbiMemMB;
  info.numberTmus = kNumTmus;
  info.tmuMemSize[0] = kTmuMemMB;
  info.tmuMemSize[1] = kTmuMemMB;
  info.parentDevice = (index == masterOf(index));
  info.sstCSIM = board.regs();

  if (index >= halInfo_.boardsFound) halInfo_.boardsFound = index + 1;
  stats_.boardsMapped++;

  return &board;
}

Board *Simulator::find(const volatile void *addr, FxU32 &offset)
{
  for (Board &board : boards_) {
    if (const auto boardOffset = board.offsetOf(addr)) {
      offset = *boardOffset;
      return &board;
    }
  }
  return nullptr;
}

template <typename T>
T Simulator::load(volatile void *addr)
{
  FxU32 offset;
  if (Board *board = find(addr, offset)) {
    stats_.regReads++;
    videoOf(indexOf(*board)).showNewImages();
    if constexpr (sizeof(T) == 4) {
      if (const auto value = board->specialRead(offset)) return *value;
    }
  } else {
    stats_.foreignAccesses++;
  }
  return *static_cast<volatile T *>(addr);
}

template <typename T>
void Simulator::store(volatile void *addr, T data)
{
  FxU32 offset;
  Board *board = find(addr, offset);
  if (board == nullptr) {
    *static_cast<volatile T *>(addr) = data;
    stats_.foreignAccesses++;
    return;
  }

  if (trace_) {
    std::fprintf(trace_.get(), "W %u %08x %08x\n", unsigned(indexOf(*board)),
                 unsigned(offset), unsigned(data));
  }

  Write write = Write::Register;
  forEachTarget(*board, [&](Board &chip) { write = chip.write(offset, sizeof(T), data); });
  switch (write) {
  case Write::Register:
    stats_.regWrites++;
    break;
  case Write::Fifo:
    stats_.fifoWords++;
    break;
  }
  videoOf(indexOf(*board)).showNewImages();
}

Simulator simulator;

/**
 * @brief FXTRUE if an address is in the memory of a board.
 * @param[in] addr An address of the program.
 */
FxBool isBoard(const volatile void *addr)
{
  return (simulator.find(addr) != nullptr) ? FXTRUE : FXFALSE;
}

/**
 * @brief Waits until the chips of the SLI board of an address are idle.
 * @param[in] addr An address of the program.
 * @return FXTRUE if a board contains @p addr.
 */
FxBool waitIdle(const volatile void *addr)
{
  const Board *board = simulator.find(addr);
  if (board == nullptr) return FXFALSE;
  simulator.waitIdle(simulator.indexOf(*board));
  return FXTRUE;
}

}  // namespace
}  // namespace csim

using csim::Board;
using csim::isBoard;
using csim::simulator;
using csim::waitIdle;

extern "C" {

/*---------------------------------------------------------------------------
** Tests, see csimstats.h
**-------------------------------------------------------------------------*/

void csimGetStats(CsimStats *stats)
{
  if (stats != nullptr) *stats = simulator.stats();
}

int csimGetSwappedImage(unsigned int board, CsimImage *image)
{
  const Board *b = simulator.existing(board);
  if ((b == nullptr) || (image == nullptr)) return 0;
  simulator.waitIdle(board);
  if (board == simulator.masterOf(board)) return simulator.videoOf(board).image(*image) ? 1 : 0;

  if (!b->chip().hasSwappedImage()) return 0;
  image->width = b->chip().imageWidth();
  image->height = b->chip().imageHeight();
  image->pixels = b->chip().imagePixels();
  return 1;
}

int csimGetScannedFrame(unsigned int board, CsimScannedFrame *frame)
{
  if ((simulator.existing(board) == nullptr) || (frame == nullptr) ||
      (board != simulator.masterOf(board))) {
    return 0;
  }
  return simulator.videoOf(board).scannedFrame(*frame) ? 1 : 0;
}

int csimWindowIsOpen(void)
{
  return csim::windowIsOpen() ? 1 : 0;
}

int csimIsBoardMemory(const void *p, unsigned int size)
{
  FxU32 offset;
  return (simulator.find(p, offset) != nullptr) && (size <= csim::kBoardSize - offset);
}

/*---------------------------------------------------------------------------
** Simulator, see csim.h and fxhal.h
**-------------------------------------------------------------------------*/

CsimPrivate *csimGetPrivate(const volatile void *sst)
{
  Board *board = simulator.find(sst);
  return (board != nullptr) ? &board->privateState() : nullptr;
}

FxU32 csimSetChipCount(FxU32 chipCount) { return simulator.setChipCount(chipCount); }

volatile SstRegs *csimInit(FxU32 chipIndex)
{
  Board *board = simulator.board(chipIndex);
  return (board != nullptr) ? board->regs() : nullptr;
}

void csimMakeMultiFunctionDevice(volatile SstRegs *) {}

void FX_CALL csimInitDriver(FxU32, volatile FxU32 *, volatile FxU32 *) {}
void FX_CALL csimInitMemory(FxU32, volatile FxU32 *) {}
void FX_CALL csimInitHwAddress(volatile FxU32 *) {}

/*---------------------------------------------------------------------------
** Memory mapped register access
**-------------------------------------------------------------------------*/

void FX_CALL halStore8(volatile void *addr, FxU8 data)   { simulator.store(addr, data); }
void FX_CALL halStore16(volatile void *addr, FxU16 data) { simulator.store(addr, data); }
void FX_CALL halStore32(volatile void *addr, FxU32 data) { simulator.store(addr, data); }

void FX_CALL halStore32f(volatile void *addr, FxFloat data)
{
  FxU32 bits;
  std::memcpy(&bits, &data, sizeof(bits));
  simulator.store(addr, bits);
}

FxU8 FX_CALL halLoad8(volatile void *addr)   { return simulator.load<FxU8>(addr); }
FxU16 FX_CALL halLoad16(volatile void *addr) { return simulator.load<FxU16>(addr); }
FxU32 FX_CALL halLoad32(volatile void *addr) { return simulator.load<FxU32>(addr); }

/*---------------------------------------------------------------------------
** PCI configuration space and I/O ports. Not simulated.
**-------------------------------------------------------------------------*/

FxU32 FX_CALL halCfgLoad32(FxU16, int, FxU32, FxU32, FxU32, FxU32) { return 0; }
void FX_CALL halCfgStore32(FxU16, int, FxU32, FxU32, FxU32, FxU32, FxU32) {}

void  halOutPort8(FxU16, FxU8)   {}
void  halOutPort16(FxU16, FxU16) {}
void  halOutPort32(FxU16, FxU32) {}
FxU8  halInPort8(FxU16)          { return 0; }
FxU16 halInPort16(FxU16)         { return 0; }
FxU32 halInPort32(FxU16)         { return 0; }

/*---------------------------------------------------------------------------
** AGP memory. Not simulated, Glide uses the command FIFO in board memory.
**-------------------------------------------------------------------------*/

void FX_CALL agpMemInit(void) {}
FxU32 *FX_CALL agpMemAlloc(SstRegs *, unsigned) { return nullptr; }
void FX_CALL agpWriteMem32(FxU32 *, FxU32) {}
FxU32 FX_CALL agpReadMem32(FxU32 *) { return 0; }
void FX_CALL agpPhysWriteMem32(FxU32, FxU32, FxU32) {}
FxU32 FX_CALL agpPhysReadMem32(FxU32, FxU32) { return 0; }
FxU32 *FX_CALL agpPhysToVirt(FxU32, FxU32) { return nullptr; }

void FX_CALL agpVirtToPhys(FxU32 *, FxU32 *physAddrHi, FxU32 *physAddrLo)
{
  if (physAddrHi != nullptr) *physAddrHi = 0;
  if (physAddrLo != nullptr) *physAddrLo = 0;
}

/*---------------------------------------------------------------------------
** HAL (hardware abstraction layer)
**-------------------------------------------------------------------------*/

void FX_CALL fxHalPutenv(char *) {}

HalInfo *FX_CALL fxHalInit(FxU32)
{
  simulator.halInfo().csim = 1;
  simulator.halInfo().hw = 0;
  return &simulator.halInfo();
}

FxU32 FX_CALL fxHalNumBoardsInSystem(void) { return simulator.halInfo().boardsFound; }

SstRegs *FX_CALL fxHalMapBoard(FxU32 boardNum)
{
  Board *board = simulator.board(boardNum);
  return (board != nullptr) ? board->regs() : nullptr;
}

FxBool FX_CALL fxHalInitCmdFifo(SstRegs *sst, int which, FxU32 fifoStart, FxU32 size,
                                FxBool, FxBool disableHoles, FxBool agpEnable)
{
  Board *board = simulator.find(sst);
  if ((board == nullptr) || (which != 0) || agpEnable) return FXFALSE;
  bool ok = true;
  simulator.forEachTarget(*board, [&](Board &chip) {
    ok = chip.initCmdFifo(fifoStart, size, disableHoles != FXFALSE) && ok;
  });
  if (!ok) return FXFALSE;
  simulator.hostStats().fifoInits++;
  return FXTRUE;
}

FxBool FX_CALL fxHalInitRegisters(SstRegs *sst)          { return isBoard(sst); }
FxBool FX_CALL fxHalInitRenderingRegisters(SstRegs *sst) { return isBoard(sst); }
FxBool FX_CALL fxHalInitGuiRegisters(SstGRegs *sstg)     { return isBoard(sstg); }
FxBool FX_CALL fxHalInitCmdAgpRegisters(SstCRegs *sstc)  { return isBoard(sstc); }
FxBool FX_CALL fxHalInitGamma(SstRegs *sst, FxFloat)     { return isBoard(sst); }
FxBool FX_CALL fxHalInitGammaRGB(SstRegs *sst, FxFloat, FxFloat, FxFloat) { return isBoard(sst); }
FxBool FX_CALL fxHalInitVideo(SstRegs *sst, FxU32, FxU32, FxVideoTimingInfo *) { return isBoard(sst); }

FxBool FX_CALL fxHalIdle(SstRegs *sst)       { return waitIdle(sst); }
FxBool FX_CALL fxHalIdleNoNop(SstRegs *sst)  { return waitIdle(sst); }
FxBool FX_CALL fxHalIdle2(SstRegs *sst)      { return waitIdle(sst); }
FxBool FX_CALL fxHalIdleNoNop2(SstRegs *sst) { return waitIdle(sst); }
// The simulated chips are never shut down.
FxBool FX_CALL fxHalInitUSWC(SstRegs *sst)   { return isBoard(sst); }
FxBool FX_CALL fxHalShutdown(SstRegs *sst)   { return isBoard(sst); }

void FX_CALL fxHalShutdownAll(void) { simulator.flushTrace(); }

FxBool FX_CALL fxHalGetDeviceInfo(SstRegs *sst, FxDeviceInfo *info)
{
  Board *board = simulator.find(sst);
  if ((board == nullptr) || (info == nullptr)) return FXFALSE;
  *info = simulator.halInfo().boardInfo[simulator.indexOf(*board)];
  return FXTRUE;
}

FxBool FX_CALL fxHalVsync(SstRegs *sst)    { return isBoard(sst); }
FxBool FX_CALL fxHalVsyncNot(SstRegs *sst) { return isBoard(sst); }

void FX_CALL fxHalInitVideoOverlaySurface(SstRegs *, FxU32, FxU32, FxU32, FxU32, FxU32,
                                          FxU32, FxU32, FxU32, FxU32, FxU32, FxU32,
                                          FxU32, FxU32)
{
}

}  // extern "C"
