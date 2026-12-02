// Shows the tearing of an SLI board without vsync, on the simulated board of
// the HAL_CSIM build (swlibs/csim).
//
//   quake_sli [--map file.bsp] [--palette palette.lmp] [--chips n] [--frames n]
//             [--turn degrees] [--swap-interval n] [prefix]
//
// The chips of an SLI board render alternating bands of scanlines, each in a
// thread of its own. Real boards swap all chips together over sync pins; the
// program turns that off (CSIM_SLI_SYNC_SWAP=0, unless it is set), so each
// chip swaps on its own. Without vsync (swap interval 0, the default), each
// chip shows its new frame as soon as it finished it, from the line the beam
// of the monitor is on. As the chips finish at slightly different times, the
// bands of the chips tear at different lines, and between the tears, bands
// of the new frame alternate with bands of the old one.
//
// The program turns the camera by --turn degrees per frame (default 6), for
// --frames frames (default 120), on a board of --chips chips (default 2,
// FX_GLIDE_NUM_CHIPS). The video unit of the simulator scans the frames out
// at CSIM_REFRESH Hz (default 60). The program watches the scanned frames,
// and counts the lines that show an older frame than a line above them,
// which a board whose chips swap together does not have. It writes the frame
// where the most chips swapped during the scan, and of those the one with
// the most such lines:
//
//   <prefix>scan.png   the frame as the monitor showed it
//   <prefix>chips.png  the same, with a bar on the left: the color is the chip
//                      of the line, bright for the newest frame, dark for older ones
//   <prefix>zoom.png   the lines between the tears, 2x
//
// The prefix is "sli_" by default.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include <glide.h>
#include <csimstats.h>

#include "bsp.h"
#include "example.h"
#include "quake_scene.h"

namespace {

constexpr int kWidth = 640;
constexpr int kHeight = 480;
constexpr unsigned int kMaxChips = 8;
constexpr int kBarWidth = 12;
constexpr int kZoomMargin = 24;  // lines above and below the tears

// Sets an environment variable if it is not set.
void setDefault(const char *name, const std::string &value)
{
  if (std::getenv(name) != nullptr) return;
#ifdef _WIN32
  _putenv_s(name, value.c_str());
#else
  setenv(name, value.c_str(), 0);
#endif
}

// A scanned frame, and where its chips show different frames.
struct Scan {
  unsigned int number = 0;
  int width = 0;
  int height = 0;
  std::vector<unsigned int> pixels;
  std::vector<unsigned int> lineSwaps;
  std::vector<unsigned int> lineChips;

  unsigned int chips = 0;
  int mismatches = 0;  // lines that show an older frame than a line above them
  int firstMismatch = 0, lastMismatch = -1;
  int tear[kMaxChips] = {};  // first line of each chip with a newer frame, -1 if none

  void analyze()
  {
    chips = 0;
    for (int y = 0; y < height; y++) chips = std::max(chips, lineChips[static_cast<std::size_t>(y)] + 1);
    chips = std::min(chips, kMaxChips);

    // The frame of each chip from its first line on.
    unsigned int shown[kMaxChips] = {};
    bool seen[kMaxChips] = {};
    for (int y = 0; y < height; y++) {
      const unsigned int chip = lineChips[static_cast<std::size_t>(y)];
      if ((chip < kMaxChips) && !seen[chip]) {
        seen[chip] = true;
        shown[chip] = lineSwaps[static_cast<std::size_t>(y)];
      }
    }
    for (unsigned int chip = 0; chip < chips; chip++) tear[chip] = -1;
    mismatches = 0;
    firstMismatch = 0;
    lastMismatch = -1;
    // The tear of a board whose chips swap together only goes from the older
    // frame above to the newer one below.
    unsigned int newestAbove = 0;
    for (int y = 0; y < height; y++) {
      const unsigned int chip = lineChips[static_cast<std::size_t>(y)];
      const unsigned int swap = lineSwaps[static_cast<std::size_t>(y)];
      if (chip >= chips) continue;
      if ((swap != shown[chip]) && (tear[chip] < 0)) tear[chip] = y;
      shown[chip] = swap;
      if (swap < newestAbove) {
        if (mismatches++ == 0) firstMismatch = y;
        lastMismatch = y;
      }
      newestAbove = std::max(newestAbove, swap);
    }
  }

  /// @brief Swaps between the oldest and the newest line.
  unsigned int spread() const
  {
    const auto range = std::minmax_element(lineSwaps.begin(), lineSwaps.end());
    return *range.second - *range.first;
  }

  /// @brief Chips that swapped while the frame was scanned out.
  int tornChips() const
  {
    return static_cast<int>(std::count_if(tear, tear + chips, [](int line) { return line >= 0; }));
  }

  /// @brief True if the scan shows the tearing better than @p other: more
  /// chips swapped during the scan, or as many and more lines differ.
  bool betterThan(const Scan &other) const
  {
    if (mismatches == 0) return false;
    if (tornChips() != other.tornChips()) return tornChips() > other.tornChips();
    return mismatches > other.mismatches;
  }
};

// Watches the frames that the beam scans out, and keeps the one that shows
// the tearing best.
class Watcher {
public:
  Watcher() : thread_(&Watcher::run, this) {}
  ~Watcher() { stop(); }

  void stop()
  {
    done_ = true;
    if (thread_.joinable()) thread_.join();
  }

  unsigned int scanned() const { return scanned_; }
  unsigned int torn() const { return torn_; }
  /// @brief Scanned frames by Scan::spread, the last one for that many or more.
  static constexpr unsigned int kSpreads = 4;
  const unsigned int *spreads() const { return spreads_; }
  const Scan &best() const { return best_; }

private:
  void run()
  {
    bool any = false;
    unsigned int last = 0;
    Scan scan;
    while (!done_) {
      CsimScannedFrame frame;
      if ((csimGetScannedFrame(0, &frame) != 0) && (!any || (frame.number != last))) {
        any = true;
        last = frame.number;
        scanned_++;
        scan.number = frame.number;
        scan.width = static_cast<int>(frame.width);
        scan.height = static_cast<int>(frame.height);
        scan.pixels.assign(frame.pixels, frame.pixels + frame.width * frame.height);
        scan.lineSwaps.assign(frame.lineSwaps, frame.lineSwaps + frame.height);
        scan.lineChips.assign(frame.lineChips, frame.lineChips + frame.height);
        scan.analyze();
        if (scan.mismatches > 0) torn_++;
        spreads_[std::min<unsigned int>(scan.spread(), kSpreads - 1)]++;
        if (scan.betterThan(best_)) best_ = scan;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
  }

  std::atomic<bool> done_{false};
  unsigned int scanned_ = 0;
  unsigned int torn_ = 0;
  unsigned int spreads_[kSpreads] = {};
  Scan best_;
  std::thread thread_;
};

unsigned int scale(unsigned int argb, unsigned int percent)
{
  const unsigned int r = ((argb >> 16) & 0xFF) * percent / 100;
  const unsigned int g = ((argb >> 8) & 0xFF) * percent / 100;
  const unsigned int b = (argb & 0xFF) * percent / 100;
  return 0xFF000000 | (r << 16) | (g << 8) | b;
}

bool writeImages(const Scan &scan, const std::string &prefix)
{
  bool ok = example::writePng(prefix + "scan.png", scan.pixels.data(), scan.width, scan.height);

  const unsigned int chipColors[kMaxChips] = {0xFFFF4040, 0xFF40FF40, 0xFF4080FF, 0xFFFFFF40,
                                              0xFFFF40FF, 0xFF40FFFF, 0xFFFF8000, 0xFFFFFFFF};
  const unsigned int newest = *std::max_element(scan.lineSwaps.begin(), scan.lineSwaps.end());
  std::vector<unsigned int> chips = scan.pixels;
  for (int y = 0; y < scan.height; y++) {
    const std::size_t line = static_cast<std::size_t>(y);
    const unsigned int color = chipColors[scan.lineChips[line] % kMaxChips];
    const unsigned int bar = scale(color, (scan.lineSwaps[line] == newest) ? 100 : 35);
    for (int x = 0; x < kBarWidth; x++) chips[line * static_cast<std::size_t>(scan.width) + static_cast<std::size_t>(x)] = bar;
  }
  ok = example::writePng(prefix + "chips.png", chips.data(), scan.width, scan.height) && ok;

  const int top = std::max(scan.firstMismatch - kZoomMargin, 0);
  const int bottom = std::min(scan.lastMismatch + kZoomMargin, scan.height - 1);
  const int zoomHeight = 2 * (bottom - top + 1), zoomWidth = 2 * scan.width;
  std::vector<unsigned int> zoom(static_cast<std::size_t>(zoomWidth) * static_cast<std::size_t>(zoomHeight));
  for (int y = 0; y < zoomHeight; y++) {
    for (int x = 0; x < zoomWidth; x++) {
      zoom[static_cast<std::size_t>(y) * static_cast<std::size_t>(zoomWidth) + static_cast<std::size_t>(x)] =
          chips[static_cast<std::size_t>(top + y / 2) * static_cast<std::size_t>(scan.width) + static_cast<std::size_t>(x / 2)];
    }
  }
  return example::writePng(prefix + "zoom.png", zoom.data(), zoomWidth, zoomHeight) && ok;
}

}  // namespace

int main(int argc, char **argv)
{
  std::string mapPath = QUAKE_DATA_DIR "/lq_e0m6.bsp";
  std::string palettePath = QUAKE_DATA_DIR "/palette.lmp";
  std::string chips = "2";
  int frames = 120;
  float turn = 6.0f;
  FxU32 swapInterval = 0;
  int arg = 1;
  for (; arg + 1 < argc && argv[arg][0] == '-'; arg += 2) {
    const char *value = argv[arg + 1];
    if (std::strcmp(argv[arg], "--map") == 0) {
      mapPath = value;
    } else if (std::strcmp(argv[arg], "--palette") == 0) {
      palettePath = value;
    } else if (std::strcmp(argv[arg], "--chips") == 0) {
      chips = value;
    } else if (std::strcmp(argv[arg], "--frames") == 0) {
      frames = std::atoi(value);
    } else if (std::strcmp(argv[arg], "--turn") == 0) {
      turn = static_cast<float>(std::atof(value));
    } else if (std::strcmp(argv[arg], "--swap-interval") == 0) {
      swapInterval = static_cast<FxU32>(std::atoi(value));
    } else {
      break;
    }
  }
  const std::string prefix = (arg < argc) ? argv[arg] : "sli_";
  if ((frames < 1) || (arg + 1 < argc) || ((arg < argc) && (argv[arg][0] == '-'))) {
    std::fprintf(stderr,
                 "usage: %s [--map file.bsp] [--palette palette.lmp] [--chips n] [--frames n]\n"
                 "          [--turn degrees] [--swap-interval n] [prefix]\n",
                 argv[0]);
    return 2;
  }
  setDefault("FX_GLIDE_NUM_CHIPS", chips);
  setDefault("CSIM_REFRESH", "60");
  setDefault("CSIM_SLI_SYNC_SWAP", "0");

  quake::Map map;
  quake::Palette palette;
  std::string error;
  if (!map.load(mapPath, error) || !quake::loadPalette(palettePath, palette, error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  if (map.cameras.empty()) map.cameras.push_back({});

  example::Window window("quake_sli", kWidth, kHeight);
  grGlideInit();
  grSstSelect(0);
  const GrContext_t context = grSstWinOpen(window.handle(), GR_RESOLUTION_640x480, GR_REFRESH_60Hz,
                                           GR_COLORFORMAT_ARGB, GR_ORIGIN_UPPER_LEFT, 2, 1);
  if (context == 0) {
    std::fprintf(stderr, "grSstWinOpen failed\n");
    grGlideShutdown();
    return 1;
  }
  FxI32 numChips = 1;
  grGet(GR_NUM_FB, sizeof(numChips), &numChips);

  quake::Scene scene;
  if (!scene.load(map, palette, error, quake::Detail::kTwoTmus)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    grSstWinClose(context);
    grGlideShutdown();
    return 1;
  }

  Watcher watcher;
  const auto start = std::chrono::steady_clock::now();
  quake::Camera camera = map.cameras[0];
  bool windowed = false;  // the simulator opens its window at the first swap
  int drawn = 0;
  for (; drawn < frames; drawn++) {
    if (windowed && !example::displayOpen()) break;
    scene.draw(camera, kWidth, kHeight);
    grBufferSwap(swapInterval);
    camera.yaw += turn;
    if (drawn == 0) windowed = example::displayOpen();
  }
  grFinish();
  const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - start;
  // The last frame stays on the screen for a while.
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  watcher.stop();

  std::printf("%d chips, %d frames in %.1f s (%.1f fps), swap interval %u\n", numChips, drawn, elapsed.count(),
              drawn / elapsed.count(), static_cast<unsigned int>(swapInterval));
  std::printf("%u frames scanned out, %u with SLI tearing (lines older than a line above them)\n", watcher.scanned(),
              watcher.torn());
  const unsigned int *spreads = watcher.spreads();
  std::printf("frames by swaps between the oldest and the newest line: 0: %u, 1: %u, 2: %u, %u or more: %u\n",
              spreads[0], spreads[1], spreads[2], Watcher::kSpreads - 1, spreads[Watcher::kSpreads - 1]);
  int status = 0;
  const Scan &best = watcher.best();
  if (best.mismatches == 0) {
    std::printf("no frame with SLI tearing\n");
  } else {
    std::printf("scanned frame %u: %d lines from line %d to %d show an older frame than a line above them\n",
                best.number, best.mismatches, best.firstMismatch, best.lastMismatch);
    for (unsigned int chip = 0; chip < best.chips; chip++) {
      if (best.tear[chip] < 0) {
        std::printf("  chip %u: no swap during the frame\n", chip);
      } else {
        std::printf("  chip %u: swapped at line %d\n", chip, best.tear[chip]);
      }
    }
    if (writeImages(best, prefix)) {
      std::printf("wrote %sscan.png, %schips.png and %szoom.png\n", prefix.c_str(), prefix.c_str(), prefix.c_str());
    } else {
      std::fprintf(stderr, "could not write the images\n");
      status = 1;
    }
  }

  example::warnAboutUnsimulated();
  grSstWinClose(context);
  grGlideShutdown();
  return status;
}
