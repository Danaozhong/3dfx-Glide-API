/**
 * @file
 * @brief Keeps the chips of an SLI board in step.
 *
 * The chips of a real board run from one clock and get the same commands, so
 * they drift apart only as far as their own scanlines take longer to draw.
 * The threads of the simulated chips also drift apart when the host has
 * fewer cores than threads. So a chip waits when it is more than kMaxLead
 * words of the command FIFO ahead of a chip that executes commands; the
 * drift up to that comes from the work of the chips.
 */
#ifndef CSIM_LOCKSTEP_H
#define CSIM_LOCKSTEP_H

#include <condition_variable>
#include <mutex>

#include "glide_headers.h"

namespace csim {

/// @brief Keeps the chips of an SLI board in step.
class Lockstep {
public:
  /// @brief Chips of a board, see csimSetChipCount.
  static constexpr FxU32 kMaxChips = 8;
  /// @brief Words of the command FIFO a chip may be ahead of the others.
  static constexpr FxU64 kMaxLead = 1024;

  /**
   * @brief Sets the chips of the board, from the thread of the host before
   * they run.
   * @param[in] chips Chips of the board.
   */
  void setChips(FxU32 chips) { chips_ = chips; }

  /**
   * @brief A chip starts to execute commands.
   * @param[in] chip Index of the chip.
   */
  void start(FxU32 chip)
  {
    std::lock_guard<std::mutex> lock(mutex_);
    active_[chip] = true;
  }

  /**
   * @brief A chip executed FIFO words; waits while it is too far ahead.
   * @param[in] chip Index of the chip.
   * @param[in] words FIFO words the chip executed so far.
   */
  void advance(FxU32 chip, FxU64 words)
  {
    if (chips_ < 2) return;
    std::unique_lock<std::mutex> lock(mutex_);
    words_[chip] = words;
    changed_.notify_all();
    changed_.wait(lock, [&] {
      if (stopping_) return true;
      for (FxU32 other = 0; other < chips_; other++) {
        if (active_[other] && (words_[other] + kMaxLead < words)) return false;
      }
      return true;
    });
  }

  /**
   * @brief A chip has no commands to execute.
   * @param[in] chip Index of the chip.
   */
  void idle(FxU32 chip)
  {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      active_[chip] = false;
    }
    changed_.notify_all();
  }

  /// @brief Releases the chips that wait.
  void stop()
  {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopping_ = true;
    }
    changed_.notify_all();
  }

private:
  FxU32 chips_ = 1;
  std::mutex mutex_;
  std::condition_variable changed_;
  bool stopping_ = false;
  FxU64 words_[kMaxChips] = {};
  bool active_[kMaxChips] = {};
};

}  // namespace csim

#endif  // CSIM_LOCKSTEP_H
