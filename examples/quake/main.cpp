// Draws a map of LibreQuake with Glide3x on a Voodoo3/4/5, or on the
// simulated Voodoo4/5 board of the HAL_CSIM build (swlibs/csim).
//
//   quake [--map file.bsp] [--palette palette.lmp]
//
// Shows the views of the map that its designer chose for the intermission,
// and the view of the player at the start, each for a while, looking around.
// Runs until a key is pressed in the console (on Windows, also Esc), on the
// simulator also until its window is closed. The map is data/lq_e0m6.bsp by
// default, any map of Quake (BSP version 29) works.
//
//   quake [--map file.bsp] [--palette palette.lmp] frames [prefix]
//
// Writes <prefix>000.png, <prefix>001.png, ... (default prefix "quake"):
// the views in turn, each turned a bit further around than the last time.

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <glide.h>

#include "bsp.h"
#include "example.h"
#include "quake_scene.h"

namespace {

constexpr int kWidth = 640;
constexpr int kHeight = 480;
constexpr float kSecondsPerView = 8.0f;
constexpr float kLookAround = 40.0f;  // degrees to either side

}  // namespace

int main(int argc, char **argv)
{
  std::string mapPath = QUAKE_DATA_DIR "/lq_e0m6.bsp";
  std::string palettePath = QUAKE_DATA_DIR "/palette.lmp";
  int arg = 1;
  for (; arg + 1 < argc && argv[arg][0] == '-'; arg += 2) {
    if (std::strcmp(argv[arg], "--map") == 0) {
      mapPath = argv[arg + 1];
    } else if (std::strcmp(argv[arg], "--palette") == 0) {
      palettePath = argv[arg + 1];
    } else {
      break;
    }
  }
  const bool interactive = arg >= argc;
  const int frames = interactive ? 1 : std::atoi(argv[arg]);
  const std::string prefix = (arg + 1 < argc) ? argv[arg + 1] : "quake";
  if (frames < 1 || (arg < argc && argv[arg][0] == '-')) {
    std::fprintf(stderr, "usage: %s [--map file.bsp] [--palette palette.lmp] [frames [prefix]]\n", argv[0]);
    return 2;
  }

  quake::Map map;
  quake::Palette palette;
  std::string error;
  if (!map.load(mapPath, error) || !quake::loadPalette(palettePath, palette, error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  if (map.cameras.empty()) map.cameras.push_back({});

  example::Window window("quake", kWidth, kHeight);
  grGlideInit();
  grSstSelect(0);
  const GrContext_t context = grSstWinOpen(window.handle(), GR_RESOLUTION_640x480, GR_REFRESH_60Hz,
                                           GR_COLORFORMAT_ARGB, GR_ORIGIN_UPPER_LEFT, 2, 1);
  if (context == 0) {
    std::fprintf(stderr, "grSstWinOpen failed\n");
    grGlideShutdown();
    return 1;
  }
  FxI32 tmus = 0;
  grGet(GR_NUM_TMU, sizeof(tmus), &tmus);

  quake::Scene scene;
  int status = 0;
  // With one TMU, the lightmaps light the vertices.
  const quake::Detail detail = (tmus < 2) ? quake::Detail::kOneTmu : quake::Detail::kTwoTmus;
  if (!scene.load(map, palette, error, detail)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    status = 1;
  } else if (interactive) {
    // The simulator opens its window at the first swap.
    scene.draw(map.cameras[0], kWidth, kHeight);
    example::showFrame();
    if (example::displayOpen()) {
#ifdef EXAMPLE_CSIM
      std::printf("Close the window or press a key to quit.\n");
#else
      std::printf("Press a key to quit.\n");
#endif
      std::fflush(stdout);
    }
    example::Keyboard keyboard;
    const auto start = std::chrono::steady_clock::now();
    while (example::displayOpen() && !keyboard.pressed()) {
      const std::chrono::duration<float> elapsed = std::chrono::steady_clock::now() - start;
      const auto view = static_cast<std::size_t>(elapsed.count() / kSecondsPerView);
      const float phase = std::fmod(elapsed.count(), kSecondsPerView) / kSecondsPerView;
      quake::Camera camera = map.cameras[view % map.cameras.size()];
      camera.yaw += kLookAround * std::sin(2.0f * 3.14159265f * phase);
      scene.draw(camera, kWidth, kHeight);
      example::showFrame();
    }
  } else {
    const int views = static_cast<int>(map.cameras.size());
    const int turns = (frames + views - 1) / views;
    for (int frame = 0; frame < frames; frame++) {
      quake::Camera camera = map.cameras[static_cast<std::size_t>(frame % views)];
      camera.yaw += 360.0f * static_cast<float>(frame / views) / static_cast<float>(turns);
      scene.draw(camera, kWidth, kHeight);
      if (!example::saveFrame(prefix, frame, kWidth, kHeight)) {
        status = 1;
        break;
      }
      std::printf("  %u faces, %u triangles\n", scene.facesDrawn(), scene.trianglesDrawn());
      example::showFrame();
    }
  }

  example::warnAboutUnsimulated();
  grSstWinClose(context);
  grGlideShutdown();
  return status;
}
