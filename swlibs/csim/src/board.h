/**
 * @file
 * @brief A simulated chip of a Voodoo4/5 board, see csim.h.
 */
#ifndef CSIM_BOARD_H
#define CSIM_BOARD_H

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "chip.h"
#include "glide_headers.h"

namespace csim {

class Lockstep;
class Video;

/**
 * @brief Size of the address space of a board: memBaseAddr0 followed by
 * memBaseAddr1, see h3defs.h.
 */
constexpr std::size_t kBoardSize = SST_MAX_LEGAL_OFFSET;

constexpr FxU32 kFbiMemMB = 32;  ///< Frame buffer memory.
constexpr FxU32 kTmuMemMB = 16;  ///< Texture memory per TMU.

/// @brief What a write into the address space of a board was.
enum class Write {
  Register,  ///< A register write.
  Fifo,      ///< A word of the command FIFO.
};

/**
 * @brief A simulated VSA-100 (Napalm, Voodoo4/5) chip with its memory, a
 * "board" of the HAL.
 *
 * The address space is plain memory. Writes are stored and reads return the
 * stored value, except for the registers in specialRead(). The chip
 * (chip.h) executes the command FIFO, 3D register and 3D LFB writes in a
 * thread of its own, in the order of the writes. The host thread queues
 * them in batches; reads hand the batches to the chips of the SLI board, so
 * that the host sees the chip progress when it polls.
 */
class Board {
public:
  Board() = default;
  ~Board();
  Board(const Board &) = delete;
  Board &operator=(const Board &) = delete;

  /**
   * @brief Allocates the address space and starts the chip.
   * @param[in] chipId Index of the chip on its SLI board.
   * @param[in,out] video The video unit of the SLI board.
   * @param[in,out] lockstep Keeps the chips of the SLI board in step.
   * @param[in,out] master The first chip of the SLI board, followed by the
   * others.
   * @param[in] chipCount Chips of the SLI board.
   * @return False if there is not enough memory.
   */
  bool create(FxU32 chipId, Video &video, Lockstep &lockstep, Board *master, FxU32 chipCount);
  /// @brief True after a successful create().
  bool exists() const { return base_ != nullptr; }
  /// @brief Stops the thread of the chip, dropping the writes it did not execute.
  void stop();

  /// @brief The 3D registers.
  SstRegs *regs() const;
  /// @brief The linear frame buffer.
  SstRegs *rawLfb() const;
  /// @brief The CSIM private state that Glide reads, see csim.h.
  CsimPrivate &privateState() { return private_; }
  const Chip &chip() const { return chip_; }
  /// @brief Statistics of the chip, while it is idle.
  const CsimStats &chipStats() const { return chipStats_; }

  /**
   * @brief Offset of @p addr in the address space, if it is inside.
   * @param[in] addr An address of the program.
   */
  std::optional<FxU32> offsetOf(const volatile void *addr) const;

  /**
   * @brief Sets up the command FIFO in the frame buffer.
   * @param[in] fifoStart Frame buffer offset of the FIFO.
   * @param[in] size Size of the FIFO in bytes.
   * @param[in] disableHoles Sets SST_CMDFIFO_DISABLE_HOLES in the FIFO registers.
   * @return False for configurations a real chip does not support.
   */
  bool initCmdFifo(FxU32 fifoStart, FxU32 size, bool disableHoles);

  /**
   * @brief A write into the address space: stores it, or queues it for the
   * chip.
   * @param[in] offset Offset of the write in the address space.
   * @param[in] size Bytes written: 1, 2 or 4.
   * @param[in] data The value written.
   * @return What the write was.
   */
  Write write(FxU32 offset, FxU32 size, FxU32 data);

  /**
   * @brief Value of a 32-bit read, if it does not simply return memory: the
   * status shows the chip busy until it executed the writes, the read
   * pointer of the command FIFO moves as the chip executes it, and the video
   * beam (vidCurrentLine) moves with every read, or in real time with
   * CSIM_REFRESH.
   * @param[in] offset Offset of the read in the address space.
   */
  std::optional<FxU32> specialRead(FxU32 offset);

  /// @brief Waits until the chip executed all writes.
  void waitIdle();

private:
  /// @brief A write that the chip executes.
  struct Work {
    enum class Kind : FxU8 { Fifo, Register3d, Lfb } kind;
    FxU8 size;
    FxU32 offset;
    FxU32 data;
  };

  /**
   * @brief True if @p offset is inside of the command FIFO.
   * @param[in] offset Offset in the address space.
   */
  bool isFifoWrite(FxU32 offset) const;
  /**
   * @brief Queues a write for the chip.
   * @param[in] work The write.
   */
  void queue(const Work &work);
  /// @brief Hands the queued writes of all chips of the SLI board to them,
  /// then waits while their queues are full.
  void flush();
  /// @brief Hands the queued writes to the chip.
  void handOver();
  /// @brief Waits while the chip has kMaxQueued writes queued.
  void waitForRoom();
  /// @brief True while the chip has writes to execute.
  bool busy();
  /// @brief The thread of the chip.
  void run();

  FxU8 *base_ = nullptr;
  CsimPrivate private_{};
  CsimStats chipStats_{};
  Chip chip_;
  Video *video_ = nullptr;
  Lockstep *lockstep_ = nullptr;
  Board *master_ = this;  ///< The first chip of the SLI board.
  FxU32 chipCount_ = 1;   ///< Chips of the SLI board.
  FxU32 fifoStart_ = 0;  ///< Command FIFO, frame buffer offset.
  FxU32 fifoSize_ = 0;   ///< Command FIFO size in bytes. 0 means not configured.
  FxU32 currentLine_ = 0;  ///< Next value of vidCurrentLine without CSIM_REFRESH.

  std::vector<Work> batch_;  ///< Host thread only: writes not handed to the chip yet.
  std::mutex mutex_;
  std::condition_variable workQueued_;  ///< Work or stop for the chip.
  std::condition_variable workDone_;    ///< The chip executed work.
  std::vector<Work> work_;              ///< Guarded by mutex_.
  /// Work queued or executing; changed under mutex_, so that the waits see it.
  std::atomic<std::size_t> outstanding_{0};
  bool stopping_ = false;               ///< Guarded by mutex_.
  std::atomic<FxU32> readPtr_{0};       ///< FIFO read pointer of the chip.
  std::thread thread_;
};

}  // namespace csim

#endif  // CSIM_BOARD_H
