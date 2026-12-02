#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "chip.h"
#include "display.h"
#include "video.h"

namespace csim {

namespace {

/// @brief Lines of a frame per visible line, as 525 of VGA for 480.
constexpr double kTotalLinesPerLine = 525.0 / 480.0;
/// @brief Size of the beam before the first swap.
constexpr FxU32 kDefaultWidth = 640;
constexpr FxU32 kDefaultHeight = 480;

/// @brief The refresh rate of CSIM_REFRESH in Hz, 0 if it is not set.
double refreshRate()
{
  const char *value = std::getenv("CSIM_REFRESH");
  if (value == nullptr) return 0;
  const double hz = std::atof(value);
  return (hz > 0) ? hz : 0;
}

/// @brief False if CSIM_SLI_SYNC_SWAP is 0.
bool syncSwaps()
{
  const char *value = std::getenv("CSIM_SLI_SYNC_SWAP");
  return (value == nullptr) || (std::strcmp(value, "0") != 0);
}

}  // namespace

void Video::addChip(const Chip &chip, FxU32 chipCount)
{
  if (!beam_.joinable() && (chips_[0].load() == nullptr)) {
    refresh_ = refreshRate();
    syncSwaps_ = syncSwaps();
  }
  chipCount_ = chipCount;
  chips_[chip.chipId()].store(&chip);
  if ((refresh_ > 0) && (chip.chipId() == 0) && !beam_.joinable()) {
    beam_ = std::thread(&Video::scanOut, this);
  }
}

void Video::stop()
{
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
  }
  changed_.notify_all();
  if (beam_.joinable()) beam_.join();
}

void Video::present(const Chip &chip, FxU32 swapCmd, Display display)
{
  std::unique_lock<std::mutex> lock(mutex_);
  const FxU32 id = chip.chipId();
  const FxU32 swap = display.swaps;
  arrived_[id] = std::move(display);

  // The chips that swap now: all chips of the board once the last one
  // arrived, or with CSIM_SLI_SYNC_SWAP=0 the chip itself.
  FxU32 first = id, end = id + 1;
  if (syncSwaps_ && (chipCount_ > 1)) {
    arrivedSwap_[id] = swap;
    const bool all = std::all_of(arrivedSwap_, arrivedSwap_ + chipCount_,
                                 [&](FxU32 arrived) { return arrived >= swap; });
    first = 0;
    end = all ? chipCount_ : 0;
  }

  const bool vsync = (refresh_ > 0) && (swapCmd & SST_SWAP_EN_WAIT_ON_VSYNC);
  // The interval is the number of retraces since the last swap, minus 1.
  const FxU32 interval =
      ((swapCmd & SST_SWAP_BUFFER_INTERVAL) >> SST_SWAP_BUFFER_INTERVAL_SHIFT) + 1;
  FxU64 retrace = retraces_ + 1;
  for (FxU32 i = first; i < end; i++) retrace = std::max(retrace, lastSwapRetrace_[i] + interval);
  for (FxU32 i = first; i < end; i++) {
    if (vsync) {
      queued_[i] = std::move(arrived_[i]);
      queuedRetrace_[i] = retrace;
      hasQueued_[i] = true;
    } else {
      show(i, std::move(arrived_[i]), Clock::now());
    }
  }
  changed_.notify_all();
  changed_.wait(lock, [&] { return stopping_ || (shownSwap_[id] >= swap); });
}

void Video::show(FxU32 id, Display &&display, Clock::time_point time)
{
  shownSwap_[id] = display.swaps;
  if (display.valid) {
    if (refresh_ <= 0) shown_[id].clear();
    shown_[id].push_back({time, std::move(display)});
  }
  display = Display();
}

void Video::showQueued(Clock::time_point time)
{
  for (FxU32 id = 0; id < kMaxChips; id++) {
    if (!hasQueued_[id] || (queuedRetrace_[id] > retraces_)) continue;
    show(id, std::move(queued_[id]), time);
    hasQueued_[id] = false;
    lastSwapRetrace_[id] = retraces_;
  }
}

void Video::swapped(const Chip &chip)
{
  std::lock_guard<std::mutex> lock(mutex_);
  Pending &pending = pending_[chip.swaps()];
  if (pending.chips == 0) {
    pending.width = chip.imageWidth();
    pending.height = chip.imageHeight();
    pending.pixels.assign(static_cast<std::size_t>(pending.width) * pending.height, 0);
  }
  // Without SLI, all chips render all rows; the image is the one of chip 0.
  const Sli lines = chip.scanOut();
  const bool hasRows = lines.enabled || (chip.chipId() == 0);
  if (hasRows && chip.hasSwappedImage() && (chip.imageWidth() == pending.width) &&
      (chip.imageHeight() == pending.height)) {
    for (FxU32 y = 0; y < pending.height; y++) {
      if (!lines.owns(static_cast<int>(y))) continue;
      const std::size_t row = static_cast<std::size_t>(y) * pending.width;
      std::copy_n(chip.imagePixels() + row, pending.width, pending.pixels.begin() + row);
    }
  }
  if (++pending.chips < chipCount_) return;

  imageWidth_ = pending.width;
  imageHeight_ = pending.height;
  image_ = std::move(pending.pixels);
  pending_.erase(chip.swaps());
  if (imageWidth_ != 0) {
    dumpImage(images_);
    images_++;
    if (refresh_ <= 0) newImages_.fetch_add(1, std::memory_order_release);
  }
}

bool Video::image(CsimImage &image) const
{
  std::lock_guard<std::mutex> lock(mutex_);
  if (images_ == 0) return false;
  image.width = imageWidth_;
  image.height = imageHeight_;
  image.pixels = image_.data();
  return true;
}

bool Video::scannedFrame(CsimScannedFrame &frame)
{
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (frame_.width == 0) return false;
    hostFrame_ = frame_;
  }
  frame.number = hostFrame_.number;
  frame.width = hostFrame_.width;
  frame.height = hostFrame_.height;
  frame.pixels = hostFrame_.pixels.data();
  frame.lineSwaps = hostFrame_.lineSwaps.data();
  frame.lineChips = hostFrame_.lineChips.data();
  return true;
}

void Video::showNewImages()
{
  const FxU32 images = newImages_.load(std::memory_order_acquire);
  if (images == shownImages_) return;
  shownImages_ = images;

  std::vector<unsigned int> pixels;
  FxU32 width, height;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (refresh_ > 0) {
      pixels = frame_.pixels;
      width = frame_.width;
      height = frame_.height;
    } else {
      pixels = image_;
      width = imageWidth_;
      height = imageHeight_;
    }
  }
  if (width != 0) showImage(pixels.data(), width, height);
}

FxU32 Video::currentLine() const
{
  const Clock::rep start = frameStart_.load(std::memory_order_acquire);
  const Clock::rep period = linePeriod_.load(std::memory_order_relaxed);
  const FxU32 lines = frameLines_.load(std::memory_order_relaxed);
  const Clock::rep elapsed = Clock::now().time_since_epoch().count() - start;
  if ((period <= 0) || (lines == 0) || (elapsed <= 0)) return 0;
  return static_cast<FxU32>(std::min<Clock::rep>(elapsed / period, lines - 1));
}

void Video::scanOut()
{
  using Seconds = std::chrono::duration<double>;

  Frame frame;
  FxU32 width = kDefaultWidth, height = kDefaultHeight;  // of the last image of chip 0
  Clock::time_point start = Clock::now();
  for (FxU32 number = 0;; number++) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (!shown_[0].empty()) {
      width = shown_[0].back().display.width;
      height = shown_[0].back().display.height;
    }
    // At least one line of retrace, also for tiny images.
    const FxU32 lines = std::max(height + 1, static_cast<FxU32>(height * kTotalLinesPerLine));
    const auto linePeriod = std::chrono::duration_cast<Clock::duration>(Seconds(1.0 / (refresh_ * lines)));
    const Clock::time_point retrace = start + linePeriod * height;
    const Clock::time_point next = start + linePeriod * lines;
    frameHeight_.store(height, std::memory_order_relaxed);
    frameLines_.store(lines, std::memory_order_relaxed);
    linePeriod_.store(linePeriod.count(), std::memory_order_relaxed);
    frameStart_.store(start.time_since_epoch().count(), std::memory_order_release);

    changed_.wait_until(lock, retrace, [&] { return stopping_; });
    if (stopping_) return;
    frame.number = number;
    frame.width = width;
    frame.height = height;
    frame.pixels.assign(static_cast<std::size_t>(width) * height, 0);
    frame.lineSwaps.assign(height, 0);
    frame.lineChips.assign(height, 0);
    for (FxU32 y = 0; y < height; y++) scanLine(y, start + linePeriod * y, frame);
    std::swap(frame_, frame);
    retraces_++;
    showQueued(retrace);
    // The next frame starts with the last image shown before it.
    for (std::deque<Shown> &shown : shown_) {
      while ((shown.size() > 1) && (shown[1].time <= next)) shown.pop_front();
    }
    lock.unlock();
    changed_.notify_all();
    newImages_.fetch_add(1, std::memory_order_release);

    start = next;
    // After a stop in the debugger, the beam goes on from now.
    if (Clock::now() - start > std::chrono::seconds(1)) start = Clock::now();
    lock.lock();
    changed_.wait_until(lock, start, [&] { return stopping_; });
    if (stopping_) return;
  }
}

void Video::scanLine(FxU32 y, Clock::time_point time, Frame &frame) const
{
  for (FxU32 id = 0; id < kMaxChips; id++) {
    // The last image the chip showed before the beam got to the line.
    const Display *display = nullptr;
    for (const Shown &shown : shown_[id]) {
      if (shown.time > time) break;
      display = &shown.display;
    }
    if ((display == nullptr) || !display->sli.owns(static_cast<int>(y)) || (y >= display->height)) continue;
    std::copy_n(display->pixels->begin() + static_cast<std::ptrdiff_t>(std::size_t{y} * display->width),
                std::min(frame.width, display->width),
                frame.pixels.begin() + static_cast<std::ptrdiff_t>(std::size_t{y} * frame.width));
    frame.lineSwaps[y] = display->swaps;
    frame.lineChips[y] = id;
    return;
  }
}

void Video::dumpImage(FxU32 number) const
{
  const char *prefix = std::getenv("CSIM_DUMP");
  if ((prefix == nullptr) || (*prefix == '\0')) return;

  const std::string name = prefix + std::to_string(number) + ".ppm";
  std::FILE *file = std::fopen(name.c_str(), "wb");
  if (file == nullptr) return;
  std::fprintf(file, "P6\n%u %u\n255\n", unsigned(imageWidth_), unsigned(imageHeight_));
  for (const unsigned int argb : image_) {
    const unsigned char rgb[3] = {static_cast<unsigned char>(argb >> 16),
                                  static_cast<unsigned char>(argb >> 8),
                                  static_cast<unsigned char>(argb)};
    std::fwrite(rgb, 1, sizeof(rgb), file);
  }
  std::fclose(file);
}

}  // namespace csim
