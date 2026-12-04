// Renders the Utah teapot with Glide3x on a Voodoo3/4/5, or on the simulated
// Voodoo4/5 board of the HAL_CSIM build (swlibs/csim).
//
//   teapot
//
// Turns the teapot until a key is pressed in the console (on Windows, also
// Esc), on the simulator also until its window is closed. On the simulator
// without a window (no Qt, or CSIM_WINDOW=0), writes teapot000.png instead.
//
//   teapot frames [prefix]
//
// Writes <prefix>000.png, <prefix>001.png, ... (default prefix "teapot"),
// with the teapot turning a full circle over the frames.

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <glide.h>

#include "example.h"
#include "scene.h"

namespace {

constexpr int kWidth = 640;
constexpr int kHeight = 480;
constexpr float kStartAngle = 30.0f;
constexpr float kDegreesPerSecond = 60.0f;

// Ctrl+C quits like a key, so that the board leaves the mode of the window.
volatile std::sig_atomic_t interrupted = 0;

void onInterrupt(int) { interrupted = 1; }

}  // namespace

int main(int argc, char **argv)
{
  const bool interactive = argc < 2;
  const int frames = interactive ? 1 : std::atoi(argv[1]);
  const std::string prefix = (argc > 2) ? argv[2] : "teapot";
  if (frames < 1) {
    std::fprintf(stderr, "usage: %s [frames [prefix]]\n", argv[0]);
    return 2;
  }

  example::Window window("teapot", kWidth, kHeight);
  grGlideInit();
  grSstSelect(0);
  const GrContext_t context = grSstWinOpen(window.handle(), GR_RESOLUTION_640x480, GR_REFRESH_60Hz,
                                           GR_COLORFORMAT_ARGB, GR_ORIGIN_UPPER_LEFT, 2, 1);
  if (context == 0) {
    std::fprintf(stderr, "grSstWinOpen failed\n");
    grGlideShutdown();
    return 1;
  }

  teapot::Scene scene;
  int status = 0;
  if (interactive) {
    // The simulator opens its window at the first swap.
    scene.draw(kStartAngle, kWidth, kHeight);
    example::showFrame();
  }
  if (interactive && example::displayOpen()) {
#ifdef EXAMPLE_CSIM
    std::printf("Close the window or press a key to quit.\n");
#else
    std::printf("Press a key to quit.\n");
#endif
    std::fflush(stdout);
    std::signal(SIGINT, onInterrupt);
    std::signal(SIGTERM, onInterrupt);
    example::Keyboard keyboard;
    const auto start = std::chrono::steady_clock::now();
    while (example::displayOpen() && !interrupted && !keyboard.pressed()) {
      const std::chrono::duration<float> elapsed = std::chrono::steady_clock::now() - start;
      scene.draw(kStartAngle + kDegreesPerSecond * elapsed.count(), kWidth, kHeight);
      example::showFrame();
    }
  } else {
    std::signal(SIGINT, onInterrupt);
    std::signal(SIGTERM, onInterrupt);
    for (int frame = 0; frame < frames && !interrupted; frame++) {
      scene.draw(kStartAngle + 360.0f * static_cast<float>(frame) / static_cast<float>(frames),
                 kWidth, kHeight);
      if (!example::saveFrame(prefix, frame, kWidth, kHeight)) {
        status = 1;
        break;
      }
      example::showFrame();
    }
  }

  example::warnAboutUnsimulated();
  grSstWinClose(context);
  grGlideShutdown();
  return status;
}
