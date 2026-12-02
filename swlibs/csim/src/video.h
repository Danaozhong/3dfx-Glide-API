/**
 * @file
 * @brief The video unit of a board: what its monitor shows.
 *
 * With SLI, each chip of a board has only its own scanlines (see Sli). The
 * video unit puts the images of the chips together:
 *
 * - The swapped image of the board (csimGetSwappedImage) is made of the
 *   images that the chips captured at the same swap, so it does not depend
 *   on how far apart in time the chips swapped.
 * - With the environment variable CSIM_REFRESH set to a refresh rate in Hz,
 *   a beam scans the images of the last swaps of the chips out in real
 *   time, line by line, each line from the chip that has it
 *   (csimGetScannedFrame). The beam shows the images of swaps with vsync at
 *   its vertical retrace; without vsync, the new image shows from the line
 *   the beam is on.
 *
 * The chips of a board swap together, like boards that swap over the
 * sli_syncin/sli_syncout pins (cfgInitEnable): the last chip at a swap shows
 * the images of all of them at once. Setting CSIM_SLI_SYNC_SWAP to 0 makes
 * each chip swap on its own, like with the vsync swap algorithm. The chips
 * run in threads of their own (kept in step by Lockstep), so they swap at
 * slightly different times, and without vsync a frame shows the bands of
 * each chip torn at a different line.
 *
 * If the environment variable CSIM_DUMP is set, every swapped image is also
 * written to "<CSIM_DUMP><n>.ppm", n counting from 0. The window (display.h)
 * shows the swapped images, or the scanned frames with CSIM_REFRESH.
 */
#ifndef CSIM_VIDEO_H
#define CSIM_VIDEO_H

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "chip_context.h"
#include "glide_headers.h"

namespace csim {

class Chip;

/**
 * @brief What the video unit shows of a chip: the image of a swap.
 *
 * The image is a copy, as Glide of the HAL_CSIM build draws all frames into
 * one buffer and never moves leftOverlayBuf.
 */
struct Display {
  bool valid = false;  ///< False for swaps that do not swap, or of an empty clip window.
  /// The rows of the chip, 0xAARRGGBB, width * height; the others are 0.
  std::shared_ptr<const std::vector<unsigned int>> pixels;
  FxU32 width = 0;
  FxU32 height = 0;
  FxU32 swaps = 0;  ///< Swaps of the chip up to the one of the image.
  Sli sli;          ///< The rows that the chip shows.
};

/// @brief The video unit of a board.
class Video {
public:
  /// @brief Chips of a board, see csimSetChipCount.
  static constexpr FxU32 kMaxChips = 8;

  Video() = default;
  ~Video() { stop(); }
  Video(const Video &) = delete;
  Video &operator=(const Video &) = delete;

  /**
   * @brief Connects a chip, from the thread of the host. The beam starts with
   * the first chip.
   * @param[in] chip The chip.
   * @param[in] chipCount Chips of the board.
   */
  void addChip(const Chip &chip, FxU32 chipCount);
  /// @brief Ends the beam, and releases the chips that wait for it.
  void stop();

  /**
   * @name From the threads of the chips
   * @{
   */
  /**
   * @brief Shows the image of a swap. Unless CSIM_SLI_SYNC_SWAP is 0, the
   * last chip at the swap shows the images of all chips at once. With vsync, the beam
   * shows them at the vertical retrace of the swap interval. The chip waits
   * until its image is shown.
   * @param[in] chip The chip, after it counted the swap.
   * @param[in] swapCmd The value of swapbufferCMD.
   * @param[in] display The image; the chip shows the last one if it is not valid.
   */
  void present(const Chip &chip, FxU32 swapCmd, Display display);
  /**
   * @brief Takes the rows of a chip into the swapped image, after it swapped.
   * @param[in] chip The chip.
   */
  void swapped(const Chip &chip);
  /// @}

  /**
   * @name From the thread of the host
   * @{
   */
  /**
   * @brief The last swapped image, while the chips are idle.
   * @param[out] image Receives the image.
   * @return False before the first swap.
   */
  bool image(CsimImage &image) const;
  /**
   * @brief Copies the last frame of the beam.
   * @param[out] frame Receives the frame, which points to memory of the video
   * unit until the next call.
   * @return False without CSIM_REFRESH, or before the first frame.
   */
  bool scannedFrame(CsimScannedFrame &frame);
  /// @brief Shows the images that are new since the last call in the window.
  void showNewImages();
  /// @brief True with CSIM_REFRESH.
  bool hasBeam() const { return refresh_ > 0; }
  /// @brief The line the beam is on, with CSIM_REFRESH.
  FxU32 currentLine() const;
  /// @brief True while the beam is in the vertical retrace, with CSIM_REFRESH.
  bool inRetrace() const { return currentLine() >= frameHeight_.load(std::memory_order_relaxed); }
  /// @}

private:
  using Clock = std::chrono::steady_clock;

  /// @brief An image a chip showed, from a time on.
  struct Shown {
    Clock::time_point time;
    Display display;
  };
  /// @brief A swapped image, while the chips put their rows in.
  struct Pending {
    FxU32 width = 0;
    FxU32 height = 0;
    FxU32 chips = 0;  ///< Chips that put their rows in.
    std::vector<unsigned int> pixels;
  };
  /// @brief A frame of the beam.
  struct Frame {
    FxU32 number = 0;
    FxU32 width = 0;
    FxU32 height = 0;
    std::vector<unsigned int> pixels;
    std::vector<unsigned int> lineSwaps;
    std::vector<unsigned int> lineChips;
  };

  /**
   * @brief The beam, in a thread of its own. It wakes up at each vertical
   * retrace, and puts the frame together from the images that the chips
   * showed at the time of each line.
   */
  void scanOut();
  /**
   * @brief Scans a line out, under mutex_.
   * @param[in] y The line.
   * @param[in] time When the beam was on the line.
   * @param[in,out] frame Receives the line.
   */
  void scanLine(FxU32 y, Clock::time_point time, Frame &frame) const;
  /**
   * @brief Shows the image of a swap of a chip, under mutex_.
   * @param[in] id The chip.
   * @param[in,out] display The image, taken.
   * @param[in] time When the chip shows it from.
   */
  void show(FxU32 id, Display &&display, Clock::time_point time);
  /**
   * @brief Shows the images queued for the retrace, under mutex_.
   * @param[in] time The time of the retrace.
   */
  void showQueued(Clock::time_point time);
  /**
   * @brief Writes the swapped image as PPM file if CSIM_DUMP is set.
   * @param[in] number Number of the image, from 0.
   */
  void dumpImage(FxU32 number) const;

  std::atomic<const Chip *> chips_[kMaxChips]{};  ///< By chip index.
  FxU32 chipCount_ = 1;  ///< Set up before the chips run.
  double refresh_ = 0;         ///< CSIM_REFRESH, 0 without beam.
  bool syncSwaps_ = true;      ///< CSIM_SLI_SYNC_SWAP is not 0.

  mutable std::mutex mutex_;
  std::condition_variable changed_;  ///< Retraces, swaps of chips and stop.
  bool stopping_ = false;
  std::map<FxU32, Pending> pending_;  ///< By swap number.
  FxU32 images_ = 0;                  ///< Swapped images so far.
  FxU32 imageWidth_ = 0;
  FxU32 imageHeight_ = 0;
  std::vector<unsigned int> image_;
  FxU64 retraces_ = 0;                        ///< Vertical retraces of the beam.
  FxU64 lastSwapRetrace_[kMaxChips] = {};     ///< Retrace of the last swap with vsync, by chip.
  FxU32 arrivedSwap_[kMaxChips] = {};         ///< Swap that each chip is at, CSIM_SLI_SYNC_SWAP.
  Display arrived_[kMaxChips];                ///< Images of swaps that wait for the other chips.
  FxU32 shownSwap_[kMaxChips] = {};           ///< The last swap shown, by chip.
  /// The images of each chip, by time, from the last one shown before the
  /// frame the beam is on. Only the last one without CSIM_REFRESH.
  std::deque<Shown> shown_[kMaxChips];
  Display queued_[kMaxChips];                 ///< Images waiting for a retrace, by chip.
  FxU64 queuedRetrace_[kMaxChips] = {};       ///< Retrace for queued_.
  bool hasQueued_[kMaxChips] = {};
  Frame frame_;                               ///< The last frame of the beam.

  std::thread beam_;
  /// @name The timing of the frame the beam is on, for currentLine()
  /// @{
  std::atomic<Clock::rep> frameStart_{0};  ///< Time of its first line.
  std::atomic<Clock::rep> linePeriod_{0};
  std::atomic<FxU32> frameHeight_{0};      ///< Visible lines.
  std::atomic<FxU32> frameLines_{0};       ///< With the retrace.
  /// @}
  std::atomic<FxU32> newImages_{0};  ///< Images and frames for the window.
  FxU32 shownImages_ = 0;            ///< Host thread only.
  Frame hostFrame_;                  ///< Host thread only, see scannedFrame.
};

}  // namespace csim

#endif  // CSIM_VIDEO_H
