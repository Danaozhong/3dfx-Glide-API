// Smoke tests of the Glide3x library against the chip simulator
// (swlibs/csim).
//
// They go through the life cycle of a Glide application: initialize, open a
// window, draw frames, close and shut down. They fail if Glide reports an
// error, does not find the board, the commands do not arrive in the command
// FIFO, or the simulated chip renders something else than expected.
//
// Set CSIM_DUMP to a file name prefix to see the swapped images.

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

#include <glide.h>
#include <glideutl.h>
#include <g3ext.h>
#include <csimstats.h>

#include "bsp.h"
#include "quake_scene.h"
#include "scene.h"

namespace {

#if defined(_MSC_VER) && defined(_DEBUG)
// Assertions and run-time check failures of the debug CRT open a message box,
// which nobody closes on a CI runner, so report them on stderr instead.
const bool crtReportsOnStderr = [] {
  for (int type : {_CRT_WARN, _CRT_ERROR, _CRT_ASSERT}) {
    _CrtSetReportMode(type, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(type, _CRTDBG_FILE_STDERR);
  }
  return true;
}();
#endif

struct Vertex {
  float x, y;
  float r, g, b;
};

// The texture coordinates are divided by w, and in texels of the 256 texel
// side for both sides.
struct TexturedVertex {
  float x, y;
  float oow;
  float sow, tow;
};

// With the texture coordinates of TMU1 after those of TMU0.
struct DualTexturedVertex {
  float x, y;
  float oow;
  float sow0, tow0;
  float sow1, tow1;
};

// Texture formats of g3ext.h.
const GrTextureFormat_t kTexFmtArgb8888 = 0x12;
const GrTextureFormat_t kTexFmtFxt1 = 0x11;
const GrTextureFormat_t kTexFmtDxt1 = 0x16;
const GrTextureFormat_t kTexFmtDxt3 = 0x18;
const GrTextureFormat_t kTexFmtDxt5 = 0x1A;

std::vector<std::string> glideErrors;

void errorCallback(const char *string, FxBool fatal)
{
  glideErrors.push_back(std::string(fatal ? "(fatal) " : "") + string);
}

CsimStats getStats()
{
  CsimStats stats;
  csimGetStats(&stats);
  return stats;
}

// The image of the last swap, 0xAARRGGBB.
class SwappedImage {
public:
  explicit SwappedImage(unsigned int board) { valid_ = csimGetSwappedImage(board, &image_) != 0; }

  bool valid() const { return valid_; }
  unsigned int width() const { return image_.width; }
  unsigned int height() const { return image_.height; }
  unsigned int at(unsigned int x, unsigned int y) const { return image_.pixels[y * width() + x]; }

  unsigned int count(unsigned int argb) const
  {
    unsigned int n = 0;
    for (unsigned int i = 0; i < width() * height(); i++) n += (image_.pixels[i] == argb);
    return n;
  }

private:
  CsimImage image_{};
  bool valid_ = false;
};

unsigned int red(unsigned int argb) { return (argb >> 16) & 0xFF; }
unsigned int green(unsigned int argb) { return (argb >> 8) & 0xFF; }
unsigned int blue(unsigned int argb) { return argb & 0xFF; }

// A color as it comes back from the 16bpp color buffer without dithering:
// truncated to 565, then expanded with the high bits repeated.
unsigned int as565(unsigned int argb)
{
  const unsigned int r = red(argb) >> 3, g = green(argb) >> 2, b = blue(argb) >> 3;
  return 0xFF000000 | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) |
         ((b << 3) | (b >> 2));
}

// The color of a 565 texel.
unsigned int fromRgb565(unsigned int texel)
{
  const unsigned int r = (texel >> 11) & 0x1F, g = (texel >> 5) & 0x3F, b = texel & 0x1F;
  return 0xFF000000 | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) |
         ((b << 3) | (b >> 2));
}

// On Windows, grSstWinOpen needs a window handle, like a real application
// passes. It is not shown, the simulated board does not display anything.
// Elsewhere Glide takes 0.
class TestWindow {
public:
  TestWindow()
  {
#ifdef _WIN32
    window = CreateWindowExA(0, "STATIC", "Glide CSIM test", WS_POPUP, 0, 0, 640, 480,
                             NULL, NULL, GetModuleHandleA(NULL), NULL);
#endif
  }

  ~TestWindow()
  {
#ifdef _WIN32
    if (window != NULL) DestroyWindow(window);
#endif
  }

  TestWindow(const TestWindow &) = delete;
  TestWindow &operator=(const TestWindow &) = delete;

  // Glide takes window handles as FxU32, Windows keeps them in 32 bits for
  // that reason, also in 64-bit programs.
  FxU32 handle() const
  {
#ifdef _WIN32
    return static_cast<FxU32>(reinterpret_cast<uintptr_t>(window));
#else
    return 0;
#endif
  }

#ifdef _WIN32
  bool valid() const { return window != NULL; }
#else
  bool valid() const { return true; }
#endif

private:
#ifdef _WIN32
  HWND window = NULL;
#endif
};

// Glide is initialized for every test, and shut down afterwards.
class GlideCsim : public ::testing::Test {
protected:
  void SetUp() override
  {
    glideErrors.clear();
    grGlideInit();
    grErrorSetCallback(errorCallback);
  }

  void TearDown() override
  {
    if (context != 0) {
      EXPECT_TRUE(grSstWinClose(context));
    }
    grGlideShutdown();
    window.reset();

    for (const std::string &error : glideErrors) {
      ADD_FAILURE() << "Glide error: " << error;
    }
  }

  // Opens a window, 640x480 by default, with two color buffers and a depth
  // buffer.
  void openWindow(GrScreenResolution_t resolution = GR_RESOLUTION_640x480)
  {
    window.reset(new TestWindow);
    ASSERT_TRUE(window->valid()) << "could not create the window";

    grSstSelect(0);
    context = grSstWinOpen(window->handle(), resolution, GR_REFRESH_60Hz,
                           GR_COLORFORMAT_ARGB, GR_ORIGIN_UPPER_LEFT, 2, 1);
    ASSERT_NE(context, static_cast<GrContext_t>(0)) << "grSstWinOpen failed";
  }

  // Sets up Gouraud shaded triangles.
  static void setupColoredTriangles()
  {
    grVertexLayout(GR_PARAM_XY,  0,                 GR_PARAM_ENABLE);
    grVertexLayout(GR_PARAM_RGB, 2 * sizeof(float), GR_PARAM_ENABLE);
    grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE,
                   GR_COMBINE_LOCAL_ITERATED, GR_COMBINE_OTHER_NONE, FXFALSE);
    grCullMode(GR_CULL_DISABLE);
  }

  // Sets up triangles that show the texture color of TMU0, point sampled and
  // wrapped, without dithering for exact colors.
  static void setupTexturedTriangles()
  {
    grVertexLayout(GR_PARAM_XY,  0,                 GR_PARAM_ENABLE);
    grVertexLayout(GR_PARAM_Q,   2 * sizeof(float), GR_PARAM_ENABLE);
    grVertexLayout(GR_PARAM_ST0, 3 * sizeof(float), GR_PARAM_ENABLE);
    showTextureColor();
    grTexCombine(GR_TMU0, GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE,
                 GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, FXFALSE, FXFALSE);
    grTexFilterMode(GR_TMU0, GR_TEXTUREFILTER_POINT_SAMPLED, GR_TEXTUREFILTER_POINT_SAMPLED);
    grTexClampMode(GR_TMU0, GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP);
    grTexMipMapMode(GR_TMU0, GR_MIPMAP_DISABLE, FXFALSE);
    grCullMode(GR_CULL_DISABLE);
    grDitherMode(GR_DITHER_DISABLE);
  }

  static void showTextureColor()
  {
    grColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE,
                   GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_TEXTURE, FXFALSE);
  }

  // White scaled by the texture alpha shows it as gray.
  static void showTextureAlpha()
  {
    grConstantColorValue(0xFFFFFFFF);
    grColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_TEXTURE_ALPHA,
                   GR_COMBINE_LOCAL_NONE, GR_COMBINE_OTHER_CONSTANT, FXFALSE);
  }

  // Downloads a texture with its mipmaps, largest first, into a TMU and
  // selects it. With GR_MIPMAPLEVELMASK_EVEN or _ODD the TMU gets only those
  // levels.
  static void loadTexture(GrLOD_t largeLod, GrLOD_t smallLod, GrTextureFormat_t format,
                          const void *data, GrChipID_t tmu = GR_TMU0,
                          FxU32 evenOdd = GR_MIPMAPLEVELMASK_BOTH,
                          GrAspectRatio_t aspect = GR_ASPECT_LOG2_1x1)
  {
    GrTexInfo info;
    info.smallLodLog2 = smallLod;
    info.largeLodLog2 = largeLod;
    info.aspectRatioLog2 = aspect;
    info.format = format;
    info.data = const_cast<void *>(data);
    const FxU32 address = grTexMinAddress(tmu);
    grTexDownloadMipMap(tmu, address, evenOdd, &info);
    grTexSource(tmu, address, evenOdd, &info);
  }

  // Adds the texture coordinates of TMU1 after those of TMU0 (see
  // DualTexturedVertex), and lets TMU1 pass its texture on, point sampled
  // and wrapped.
  static void setupSecondTmu()
  {
    grVertexLayout(GR_PARAM_ST1, 5 * sizeof(float), GR_PARAM_ENABLE);
    grTexCombine(GR_TMU1, GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE,
                 GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, FXFALSE, FXFALSE);
    grTexFilterMode(GR_TMU1, GR_TEXTUREFILTER_POINT_SAMPLED, GR_TEXTUREFILTER_POINT_SAMPLED);
    grTexClampMode(GR_TMU1, GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP);
    grTexMipMapMode(GR_TMU1, GR_MIPMAP_DISABLE, FXFALSE);
  }

  // Draws a square of size pixels with the texture coordinates 0, 0 at the
  // top left, and s1, t1 for TMU0 and u1, v1 for TMU1 at the bottom right.
  static void drawDualTexturedSquare(float x0, float y0, float size, float s1, float t1, float u1,
                                     float v1)
  {
    const float x1 = x0 + size, y1 = y0 + size;
    const DualTexturedVertex a = {x0, y0, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    const DualTexturedVertex b = {x1, y0, 1.0f, s1, 0.0f, u1, 0.0f};
    const DualTexturedVertex c = {x1, y1, 1.0f, s1, t1, u1, v1};
    const DualTexturedVertex d = {x0, y1, 1.0f, 0.0f, t1, 0.0f, v1};
    grDrawTriangle(&a, &b, &c);
    grDrawTriangle(&a, &c, &d);
  }

  // Draws a rectangle with the texture coordinates s0, t0 at the top left
  // and s1, t1 at the bottom right, and 1/w oowTop at the top and oowBottom
  // at the bottom.
  static void drawTexturedRect(float x0, float y0, float x1, float y1, float s0, float t0,
                               float s1, float t1, float oowTop = 1.0f, float oowBottom = 1.0f)
  {
    const TexturedVertex a = {x0, y0, oowTop, s0 * oowTop, t0 * oowTop};
    const TexturedVertex b = {x1, y0, oowTop, s1 * oowTop, t0 * oowTop};
    const TexturedVertex c = {x1, y1, oowBottom, s1 * oowBottom, t1 * oowBottom};
    const TexturedVertex d = {x0, y1, oowBottom, s0 * oowBottom, t1 * oowBottom};
    grDrawTriangle(&a, &b, &c);
    grDrawTriangle(&a, &c, &d);
  }

  static void drawFrame(int frame, int numTriangles)
  {
    grBufferClear(static_cast<GrColor_t>(frame), 0, 0xFFFF);

    for (int i = 0; i < numTriangles; i++) {
      const float x = static_cast<float>((i * 37 + frame) % 600);
      const float y = static_cast<float>((i * 53 + frame) % 440);
      const Vertex a = { x,         y,         255.0f, 0.0f,   0.0f   };
      const Vertex b = { x + 40.0f, y,         0.0f,   255.0f, 0.0f   };
      const Vertex c = { x,         y + 40.0f, 0.0f,   0.0f,   255.0f };
      grDrawTriangle(&a, &b, &c);
    }

    grBufferSwap(1);
  }

  GrContext_t context = 0;
  std::unique_ptr<TestWindow> window;
};

TEST_F(GlideCsim, FindsTheSimulatedBoard)
{
  FxI32 numBoards = 0;
  grGet(GR_NUM_BOARDS, sizeof(numBoards), &numBoards);
  EXPECT_EQ(numBoards, 1);
  EXPECT_GE(getStats().boardsMapped, 1u);
}

TEST_F(GlideCsim, OpensWindowAndSetsUpCommandFifo)
{
  const CsimStats before = getStats();

  ASSERT_NO_FATAL_FAILURE(openWindow());

  EXPECT_EQ(getStats().fifoInits, before.fifoInits + 1);
}

// Programs wait for the vertical retrace with the video position, the beam
// has to move.
TEST_F(GlideCsim, ReportsTheMovingVideoPosition)
{
  ASSERT_NO_FATAL_FAILURE(openWindow());

  FxI32 line = -1;
  ASSERT_EQ(grGet(GR_VIDEO_POSITION, sizeof(line), &line), sizeof(line));
  EXPECT_GE(line, 0);

  FxI32 position[2] = {-1, -1};
  ASSERT_EQ(grGet(GR_VIDEO_POSITION, sizeof(position), position), sizeof(position));
  EXPECT_NE(position[0], line);
  EXPECT_EQ(position[1], 0);
}

TEST_F(GlideCsim, DrawsFramesThroughTheCommandFifo)
{
  // Enough data for the 128kB command FIFO to wrap around several times.
  const int numFrames = 64;
  const int numTriangles = 256;

  ASSERT_NO_FATAL_FAILURE(openWindow());
  setupColoredTriangles();

  const CsimStats before = getStats();
  for (int frame = 0; frame < numFrames; frame++) {
    drawFrame(frame, numTriangles);
  }
  grFinish();
  const CsimStats after = getStats();

  // Every triangle is at least a packet header and 3 * (x, y, r, g, b).
  EXPECT_GE(after.fifoWords - before.fifoWords, numFrames * numTriangles * 16u);
  EXPECT_GE(after.fifoWraps - before.fifoWraps, 1u);
  EXPECT_EQ(after.foreignAccesses, before.foreignAccesses)
      << "Glide accessed hardware outside of the simulated board";

  EXPECT_EQ(after.fifoErrors, before.fifoErrors);
  EXPECT_EQ(after.unsimulated, before.unsimulated);
  EXPECT_EQ(after.swaps - before.swaps, static_cast<unsigned int>(numFrames));
  EXPECT_EQ(after.fastFills - before.fastFills, static_cast<unsigned int>(numFrames));
}

// The colors are exact in 16 and 32 bits per pixel.
TEST_F(GlideCsim, ClearsTheScreen)
{
  const GrColor_t color = 0xFF8400FF;

  ASSERT_NO_FATAL_FAILURE(openWindow());
  grDitherMode(GR_DITHER_DISABLE);
  grBufferClear(color, 0, 0xFFFF);
  grBufferSwap(1);
  grFinish();

  const SwappedImage image(0);
  ASSERT_TRUE(image.valid());
  ASSERT_EQ(image.width(), 640u);
  ASSERT_EQ(image.height(), 480u);
  EXPECT_EQ(image.count(color), 640u * 480u);
}

// The widescreen resolutions of sst1vid.h, also wider than 2048 pixels.
TEST_F(GlideCsim, OpensWidescreenResolutions)
{
  const struct {
    GrScreenResolution_t resolution;
    unsigned int width, height;
  } modes[] = {
      {GR_RESOLUTION_1280x720, 1280, 720},
      {GR_RESOLUTION_1920x1080, 1920, 1080},
      {GR_RESOLUTION_2560x1080, 2560, 1080},
      {GR_RESOLUTION_1400x600, 1400, 600},
  };
  const GrColor_t color = 0xFF8400FF;

  for (const auto &mode : modes) {
    SCOPED_TRACE(mode.width);
    ASSERT_NO_FATAL_FAILURE(openWindow(mode.resolution));
    grDitherMode(GR_DITHER_DISABLE);
    grBufferClear(color, 0, 0xFFFF);
    grBufferSwap(1);
    grFinish();

    const SwappedImage image(0);
    ASSERT_TRUE(image.valid());
    ASSERT_EQ(image.width(), mode.width);
    ASSERT_EQ(image.height(), mode.height);
    EXPECT_EQ(image.count(color), mode.width * mode.height);

    EXPECT_TRUE(grSstWinClose(context));
    context = 0;
  }
}

TEST_F(GlideCsim, DrawsGouraudShadedTriangles)
{
  ASSERT_NO_FATAL_FAILURE(openWindow());
  setupColoredTriangles();
  grDitherMode(GR_DITHER_DISABLE);

  const CsimStats before = getStats();
  grBufferClear(0xFF000000, 0, 0xFFFF);
  // Flat red, the top left half of a 200 x 200 square.
  const Vertex flat[3] = {{100.0f, 100.0f, 255.0f, 0.0f, 0.0f},
                          {300.0f, 100.0f, 255.0f, 0.0f, 0.0f},
                          {100.0f, 300.0f, 255.0f, 0.0f, 0.0f}};
  grDrawTriangle(&flat[0], &flat[1], &flat[2]);
  // Red, green and blue corners.
  const Vertex shaded[3] = {{400.0f, 100.0f, 255.0f, 0.0f, 0.0f},
                            {600.0f, 100.0f, 0.0f, 255.0f, 0.0f},
                            {400.0f, 300.0f, 0.0f, 0.0f, 255.0f}};
  grDrawTriangle(&shaded[0], &shaded[1], &shaded[2]);
  grBufferSwap(1);
  grFinish();
  const CsimStats after = getStats();

  EXPECT_EQ(after.fifoErrors, before.fifoErrors);
  EXPECT_EQ(after.unsimulated, before.unsimulated);

  const SwappedImage image(0);
  ASSERT_TRUE(image.valid());
  ASSERT_EQ(image.width(), 640u);
  ASSERT_EQ(image.height(), 480u);

  // The pixel centers of row y are inside for x < 299 - y + 100, so the
  // flat triangle has 199 + 198 + ... + 0 pixels, plus the ones on the
  // diagonal that the fill rule decides.
  const unsigned int redPixels = image.count(0xFFFF0000);
  EXPECT_GE(redPixels, 199u * 200u / 2u);
  EXPECT_LE(redPixels, 200u * 201u / 2u);
  EXPECT_EQ(image.at(100, 100), 0xFFFF0000u);
  EXPECT_EQ(image.at(297, 100), 0xFFFF0000u);
  EXPECT_EQ(image.at(100, 297), 0xFFFF0000u);
  EXPECT_EQ(image.at(99, 150), 0xFF000000u);
  EXPECT_EQ(image.at(150, 99), 0xFF000000u);
  EXPECT_EQ(image.at(250, 250), 0xFF000000u);

  // Near the corners, and where the colors are 1/2, 1/4 and 1/4.
  EXPECT_GE(red(image.at(400, 100)), 0xF0u);
  EXPECT_GE(green(image.at(597, 101)), 0xF0u);
  EXPECT_GE(blue(image.at(401, 297)), 0xF0u);
  const unsigned int mixed = image.at(450, 150);
  EXPECT_NEAR(red(mixed), 126.0, 8.0);
  EXPECT_NEAR(green(mixed), 64.0, 8.0);
  EXPECT_NEAR(blue(mixed), 64.0, 8.0);
}

// Alpha blending with what is in the color buffer: x, y, r, g, b, a.
struct AlphaVertex {
  float x, y;
  float r, g, b, a;
};

TEST_F(GlideCsim, BlendsWithTheColorBuffer)
{
  ASSERT_NO_FATAL_FAILURE(openWindow());
  grVertexLayout(GR_PARAM_XY,  0,                 GR_PARAM_ENABLE);
  grVertexLayout(GR_PARAM_RGB, 2 * sizeof(float), GR_PARAM_ENABLE);
  grVertexLayout(GR_PARAM_A,   5 * sizeof(float), GR_PARAM_ENABLE);
  grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_LOCAL_ITERATED,
                 GR_COMBINE_OTHER_NONE, FXFALSE);
  grAlphaCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_LOCAL_ITERATED,
                 GR_COMBINE_OTHER_NONE, FXFALSE);
  grCullMode(GR_CULL_DISABLE);
  grDitherMode(GR_DITHER_DISABLE);

  // Draws a square with the color and alpha at (x, y).
  const int size = 40;
  auto square = [size](float x, float y, float r, float g, float b, float a) {
    const float s = static_cast<float>(size);
    const AlphaVertex v[4] = {{x, y, r, g, b, a},
                              {x + s, y, r, g, b, a},
                              {x + s, y + s, r, g, b, a},
                              {x, y + s, r, g, b, a}};
    grDrawTriangle(&v[0], &v[1], &v[2]);
    grDrawTriangle(&v[0], &v[2], &v[3]);
  };

  // A quarter of the alpha is drawn twice: (3/4)^2 of the blue is left.
  const double kKeptTwice = 0.75 * 0.75;
  const float full = 255.0f, half = 128.0f, quarter = 64.0f, none = 0.0f;
  const GrColor_t clearBlue = 0xFF0000FF, opaqueRed = 0xFFFF0000, black = 0xFF000000;

  const CsimStats before = getStats();
  grBufferClear(clearBlue, 0, 0xFFFF);

  // Red with half alpha: the usual transparency.
  grAlphaBlendFunction(GR_BLEND_SRC_ALPHA, GR_BLEND_ONE_MINUS_SRC_ALPHA, GR_BLEND_ONE, GR_BLEND_ZERO);
  square(10, 10, full, none, none, half);
  // Added to the blue: the glow of the flames.
  grAlphaBlendFunction(GR_BLEND_SRC_ALPHA, GR_BLEND_ONE, GR_BLEND_ONE, GR_BLEND_ZERO);
  square(100, 10, full, none, none, half);
  // Opaque, and fully transparent.
  grAlphaBlendFunction(GR_BLEND_SRC_ALPHA, GR_BLEND_ONE_MINUS_SRC_ALPHA, GR_BLEND_ONE, GR_BLEND_ZERO);
  square(190, 10, full, none, none, full);
  square(280, 10, full, none, none, none);
  // Without blending the alpha is ignored.
  grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ZERO, GR_BLEND_ONE, GR_BLEND_ZERO);
  square(370, 10, full, none, none, half);
  // Source color times destination color (the destination factor is the
  // color of the source): green on blue leaves nothing, white keeps blue.
  grAlphaBlendFunction(GR_BLEND_ZERO, GR_BLEND_SRC_COLOR, GR_BLEND_ONE, GR_BLEND_ZERO);
  square(10, 100, none, full, none, full);
  square(100, 100, full, full, full, full);
  // Drawn twice, a quarter of the alpha: 1 - (3/4)^2 of the red.
  grAlphaBlendFunction(GR_BLEND_SRC_ALPHA, GR_BLEND_ONE_MINUS_SRC_ALPHA, GR_BLEND_ONE, GR_BLEND_ZERO);
  square(190, 100, full, none, none, quarter);
  square(190, 100, full, none, none, quarter);
  grBufferSwap(1);
  grFinish();
  const CsimStats after = getStats();
  EXPECT_EQ(after.unsimulated, before.unsimulated);

  const SwappedImage image(0);
  ASSERT_TRUE(image.valid());
  auto center = [&](int x, int y) { return image.at(x + size / 2, y + size / 2); };

  EXPECT_NEAR(red(center(10, 10)), half, 6.0);
  EXPECT_NEAR(green(center(10, 10)), 0.0, 1.0);
  EXPECT_NEAR(blue(center(10, 10)), full - half, 8.0);  // 565 truncates

  EXPECT_NEAR(red(center(100, 10)), half, 6.0);
  EXPECT_GE(blue(center(100, 10)), 0xF8u);  // the blue stays

  EXPECT_EQ(center(190, 10), as565(opaqueRed));
  EXPECT_EQ(center(280, 10), as565(clearBlue));
  EXPECT_EQ(center(370, 10), as565(opaqueRed));

  EXPECT_EQ(center(10, 100), as565(black));
  EXPECT_EQ(center(100, 100), as565(clearBlue));

  EXPECT_NEAR(red(center(190, 100)), full * (1.0 - kKeptTwice), 6.0);
  EXPECT_NEAR(blue(center(190, 100)), full * kKeptTwice, 10.0);

  // What was not drawn is still the clear color.
  EXPECT_EQ(image.at(5, 5), as565(clearBlue));
}

// Fog on 1/W: x, y, r, g, b, q.
struct FogVertex {
  float x, y;
  float r, g, b, q;
};

TEST_F(GlideCsim, FogsWithTheFogTable)
{
  ASSERT_NO_FATAL_FAILURE(openWindow());
  grVertexLayout(GR_PARAM_XY,  0,                 GR_PARAM_ENABLE);
  grVertexLayout(GR_PARAM_RGB, 2 * sizeof(float), GR_PARAM_ENABLE);
  grVertexLayout(GR_PARAM_Q,   5 * sizeof(float), GR_PARAM_ENABLE);
  grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_LOCAL_ITERATED,
                 GR_COMBINE_OTHER_NONE, FXFALSE);
  grCullMode(GR_CULL_DISABLE);
  grDitherMode(GR_DITHER_DISABLE);

  // No fog at W = 1, all fog from W = 128 on.
  const float nearW = 1.0f, farW = 128.0f;
  const int tableEntries = 64;
  GrFog_t table[tableEntries];
  guFogGenerateLinear(table, nearW, farW);
  grFogTable(table);
  grFogColorValue(0xFF0000FF);  // blue
  grFogMode(GR_FOG_WITH_TABLE_ON_Q);

  const int size = 40;
  auto square = [size](float x, float y, float w) {
    const float s = static_cast<float>(size), q = 1.0f / w, full = 255.0f;
    const FogVertex v[4] = {{x, y, full, full, full, q},
                            {x + s, y, full, full, full, q},
                            {x + s, y + s, full, full, full, q},
                            {x, y + s, full, full, full, q}};
    grDrawTriangle(&v[0], &v[1], &v[2]);
    grDrawTriangle(&v[0], &v[2], &v[3]);
  };

  const CsimStats before = getStats();
  grBufferClear(0xFF000000, 0, 0xFFFF);
  const float midW = 32.0f, beyondW = 1000.0f;
  square(10, 10, nearW);
  square(100, 10, midW);
  square(190, 10, farW);
  square(280, 10, beyondW);
  grFogMode(GR_FOG_DISABLE);
  square(370, 10, beyondW);
  grBufferSwap(1);
  grFinish();
  const CsimStats after = getStats();
  EXPECT_EQ(after.unsimulated, before.unsimulated);

  const SwappedImage image(0);
  ASSERT_TRUE(image.valid());
  auto center = [&](int x, int y) { return image.at(x + size / 2, y + size / 2); };

  // White stays white near, and is the fog color far away.
  EXPECT_EQ(center(10, 10), as565(0xFFFFFFFF));
  EXPECT_EQ(center(190, 10), as565(0xFF0000FF));
  EXPECT_EQ(center(280, 10), as565(0xFF0000FF));
  // The red and green are what is left of the white.
  const double fogged = (midW - nearW) / (farW - nearW);
  EXPECT_NEAR(red(center(100, 10)), 255.0 * (1.0 - fogged), 16.0);
  EXPECT_NEAR(green(center(100, 10)), 255.0 * (1.0 - fogged), 16.0);
  EXPECT_GE(blue(center(100, 10)), 0xF8u);
  // Without fog the distance does not matter.
  EXPECT_EQ(center(370, 10), as565(0xFFFFFFFF));
}

// A depth buffer of 24 bits with 8 bits of stencil, in 32bpp: x, y, z, r, g, b, a.
struct StencilVertex {
  float x, y, z;
  float r, g, b, a;
};

// The Napalm extensions, which are only available through grGetProcAddress.
struct NapalmProcs {
  GrContext_t (FX_CALL *winOpen)(FxU32, GrScreenResolution_t, GrScreenRefresh_t, GrColorFormat_t,
                                 GrOriginLocation_t, GrPixelFormat_t, int, int) = nullptr;
  void (FX_CALL *stencilFunc)(GrCmpFnc_t, GrStencil_t, GrStencil_t) = nullptr;
  void (FX_CALL *stencilMask)(GrStencil_t) = nullptr;
  void (FX_CALL *stencilOp)(GrStencilOp_t, GrStencilOp_t, GrStencilOp_t) = nullptr;
  void (FX_CALL *bufferClear)(GrColor_t, GrAlpha_t, FxU32, GrStencil_t) = nullptr;

  NapalmProcs()
  {
    winOpen = reinterpret_cast<decltype(winOpen)>(grGetProcAddress(const_cast<char *>("grSstWinOpenExt")));
    stencilFunc = reinterpret_cast<decltype(stencilFunc)>(grGetProcAddress(const_cast<char *>("grStencilFuncExt")));
    stencilMask = reinterpret_cast<decltype(stencilMask)>(grGetProcAddress(const_cast<char *>("grStencilMaskExt")));
    stencilOp = reinterpret_cast<decltype(stencilOp)>(grGetProcAddress(const_cast<char *>("grStencilOpExt")));
    bufferClear = reinterpret_cast<decltype(bufferClear)>(grGetProcAddress(const_cast<char *>("grBufferClearExt")));
  }
};

// True if the board is a Voodoo Banshee: Glide is built without Napalm
// support (GLIDE_NAPALM=OFF), see csim.h.
constexpr bool boardIsBanshee()
{
#ifdef FX_GLIDE_NAPALM
  return false;
#else
  return true;
#endif
}

// The Napalm build has a Voodoo4/5 with 2 TMUs and the pixel extensions
// (32bpp, stencil), the build without it a Banshee with none of that.
TEST_F(GlideCsim, ReportsTheBoard)
{
  ASSERT_NO_FATAL_FAILURE(openWindow());
  const std::string extensions = grGetString(GR_EXTENSION);
  FxU32 tmus = 0;
  ASSERT_EQ(grGet(GR_NUM_TMU, sizeof(tmus), reinterpret_cast<FxI32 *>(&tmus)), sizeof(tmus));
  if (boardIsBanshee()) {
    EXPECT_EQ(extensions.find("PIXEXT"), std::string::npos);
    EXPECT_EQ(tmus, 1u);
  } else {
    EXPECT_NE(extensions.find("PIXEXT"), std::string::npos);
    EXPECT_EQ(tmus, 2u);
  }
}

TEST_F(GlideCsim, StencilsInA32BppFrameBuffer)
{
  if (boardIsBanshee()) GTEST_SKIP() << "A Banshee has no stencil buffer";
  const NapalmProcs napalm;
  ASSERT_NE(napalm.winOpen, nullptr);
  ASSERT_NE(napalm.stencilFunc, nullptr);
  ASSERT_NE(napalm.stencilMask, nullptr);
  ASSERT_NE(napalm.stencilOp, nullptr);
  ASSERT_NE(napalm.bufferClear, nullptr);

  window.reset(new TestWindow);
  ASSERT_TRUE(window->valid());
  grSstSelect(0);
  context = napalm.winOpen(window->handle(), GR_RESOLUTION_640x480, GR_REFRESH_60Hz,
                            GR_COLORFORMAT_ARGB, GR_ORIGIN_UPPER_LEFT, GR_PIXFMT_ARGB_8888, 2, 1);
  ASSERT_NE(context, static_cast<GrContext_t>(0)) << "grSstWinOpenExt failed";

  FxI32 zRange[2] = {0, 0};
  ASSERT_EQ(grGet(GR_ZDEPTH_MIN_MAX, sizeof(zRange), zRange), sizeof(zRange));
  // Glide can use either end for near, here 0 is near like for most renderers.
  const FxU32 depthRange = static_cast<FxU32>(zRange[0]);
  ASSERT_EQ(depthRange, 0xFFFFFFu);

  grVertexLayout(GR_PARAM_XY,  0,                 GR_PARAM_ENABLE);
  grVertexLayout(GR_PARAM_Z,   2 * sizeof(float), GR_PARAM_ENABLE);
  grVertexLayout(GR_PARAM_RGB, 3 * sizeof(float), GR_PARAM_ENABLE);
  grVertexLayout(GR_PARAM_A,   6 * sizeof(float), GR_PARAM_ENABLE);
  grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_LOCAL_ITERATED,
                 GR_COMBINE_OTHER_NONE, FXFALSE);
  grAlphaCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_LOCAL_ITERATED,
                 GR_COMBINE_OTHER_NONE, FXFALSE);
  grCullMode(GR_CULL_DISABLE);
  grDepthBufferMode(GR_DEPTHBUFFER_ZBUFFER);
  grDepthBufferFunction(GR_CMP_LEQUAL);
  grDepthMask(FXTRUE);

  // A square, 40 pixels wide, at a depth from 0 (near) to 1 (far).
  const float size = 40;
  auto square = [size, depthRange](float x, float y, float depth, float r, float g, float b, float a) {
    const float z = static_cast<float>(depthRange) * depth;
    const StencilVertex v[4] = {{x, y, z, r, g, b, a},
                                {x + size, y, z, r, g, b, a},
                                {x + size, y + size, z, r, g, b, a},
                                {x, y + size, z, r, g, b, a}};
    grDrawTriangle(&v[0], &v[1], &v[2]);
    grDrawTriangle(&v[0], &v[2], &v[3]);
  };
  const float surface = 0.5f, behind = 0.75f, inFront = 0.25f;
  const float full = 255.0f, half = 128.0f, none = 0.0f;

  const CsimStats before = getStats();
  grEnable(GR_STENCIL_MODE_EXT);
  napalm.stencilMask(0xFF);
  napalm.bufferClear(0xFF000000, 0, depthRange, 0);

  // Two rows of five squares of surface, at y = 10 and y = 100.
  const float rows[2] = {10, 100};
  napalm.stencilFunc(GR_CMP_ALWAYS, 0, 0xFF);
  napalm.stencilOp(GR_STENCILOP_KEEP, GR_STENCILOP_KEEP, GR_STENCILOP_KEEP);
  napalm.stencilMask(0);
  for (const float y : rows) {
    for (int i = 0; i < 5; i++) square(10 + 50.0f * i, y, surface, full, full, full, full);
  }

  // Volumes that only change the stencil: where the depth test fails the
  // value counts up, or down for the second one. Square 0 gets one volume
  // behind it, square 1 two (one counts up, one down), square 2 two that both
  // count up, square 3 one in front of the surface, which does nothing.
  grColorMask(FXFALSE, FXFALSE);
  grDepthMask(FXFALSE);
  napalm.stencilMask(0xFF);
  napalm.stencilFunc(GR_CMP_ALWAYS, 0, 0xFF);
  for (const float y : rows) {
    napalm.stencilOp(GR_STENCILOP_KEEP, GR_STENCILOP_INCR_WRAP, GR_STENCILOP_KEEP);
    square(10, y, behind, full, full, full, full);
    square(60, y, behind, full, full, full, full);
    square(110, y, behind, full, full, full, full);
    square(110, y, behind, full, full, full, full);
    square(160, y, inFront, full, full, full, full);
    napalm.stencilOp(GR_STENCILOP_KEEP, GR_STENCILOP_DECR_WRAP, GR_STENCILOP_KEEP);
    square(60, y, behind, full, full, full, full);
  }

  // Row 1 is darkened where there is a stencil value: squares 0 and 2.
  grColorMask(FXTRUE, FXFALSE);
  grDepthBufferMode(GR_DEPTHBUFFER_DISABLE);
  napalm.stencilMask(0);
  napalm.stencilFunc(GR_CMP_NOTEQUAL, 0, 0xFF);
  napalm.stencilOp(GR_STENCILOP_KEEP, GR_STENCILOP_KEEP, GR_STENCILOP_KEEP);
  grAlphaBlendFunction(GR_BLEND_SRC_ALPHA, GR_BLEND_ONE_MINUS_SRC_ALPHA, GR_BLEND_ONE, GR_BLEND_ZERO);
  for (int i = 0; i < 5; i++) square(10 + 50.0f * i, rows[0], surface, none, none, none, half);

  // Row 2: a stencil value of exactly 2 is only in square 2, which turns green.
  grAlphaBlendFunction(GR_BLEND_ONE, GR_BLEND_ZERO, GR_BLEND_ONE, GR_BLEND_ZERO);
  napalm.stencilFunc(GR_CMP_EQUAL, 2, 0xFF);
  for (int i = 0; i < 5; i++) square(10 + 50.0f * i, rows[1], surface, none, full, none, full);
  // Comparing only the lowest bit (the mask is 1) matches the value 1 of
  // square 0, but not the 2 of square 2, which is green already.
  napalm.stencilFunc(GR_CMP_EQUAL, 1, 0x01);
  for (int i = 0; i < 5; i++) square(10 + 50.0f * i, rows[1], surface, full, none, none, full);

  grBufferSwap(1);
  grFinish();
  const CsimStats after = getStats();
  EXPECT_EQ(after.unsimulated, before.unsimulated);

  const SwappedImage image(0);
  ASSERT_TRUE(image.valid());
  auto center = [&](int x, int y) { return image.at(x + size / 2, y + size / 2); };
  const int row0 = static_cast<int>(rows[0]), row1 = static_cast<int>(rows[1]);
  EXPECT_NEAR(red(center(10, row0)), 128.0, 4.0);   // 1
  EXPECT_EQ(center(60, row0), 0xFFFFFFFFu);         // 1 - 1 = 0
  EXPECT_NEAR(red(center(110, row0)), 128.0, 4.0);  // 2
  EXPECT_EQ(center(160, row0), 0xFFFFFFFFu);        // not behind the surface
  EXPECT_EQ(center(210, row0), 0xFFFFFFFFu);        // no volume

  EXPECT_EQ(center(10, row1), 0xFFFF0000u);
  EXPECT_EQ(center(60, row1), 0xFFFFFFFFu);
  EXPECT_EQ(center(110, row1), 0xFF00FF00u);
  EXPECT_EQ(center(160, row1), 0xFFFFFFFFu);
  EXPECT_EQ(center(210, row1), 0xFFFFFFFFu);
}

// The scene of examples/teapot: depth buffered triangle strips.
TEST_F(GlideCsim, DrawsTheUtahTeapot)
{
  ASSERT_NO_FATAL_FAILURE(openWindow());

  const CsimStats before = getStats();
  teapot::Scene scene;
  scene.draw(30.0f, 640.0f, 480.0f);
  grBufferSwap(1);
  grFinish();
  const CsimStats after = getStats();

  EXPECT_EQ(after.fifoErrors, before.fifoErrors);
  EXPECT_EQ(after.unsimulated, before.unsimulated);

  const SwappedImage image(0);
  ASSERT_TRUE(image.valid());
  ASSERT_EQ(image.width(), 640u);
  ASSERT_EQ(image.height(), 480u);

  // The red teapot covers about 41000 pixels, in front of the floor.
  unsigned int teapotPixels = 0;
  for (unsigned int y = 0; y < image.height(); y++) {
    for (unsigned int x = 0; x < image.width(); x++) {
      const unsigned int p = image.at(x, y);
      teapotPixels += (red(p) > 60) && (red(p) > 2 * green(p)) && (red(p) > 2 * blue(p));
    }
  }
  EXPECT_GT(teapotPixels, 35000u);
  EXPECT_LT(teapotPixels, 47000u);
  EXPECT_GT(red(image.at(300, 250)), 100u) << "teapot body";
  EXPECT_GT(blue(image.at(320, 2)), red(image.at(320, 2))) << "sky";
  EXPECT_GT(green(image.at(20, 470)), 80u) << "floor";
}

// The average colors of the blocks of kThumbnailBlock x kThumbnailBlock
// pixels of an image, 0xRRGGBB.
constexpr unsigned int kThumbnailBlock = 16;

std::vector<unsigned int> thumbnail(const SwappedImage &image)
{
  std::vector<unsigned int> blocks;
  for (unsigned int by = 0; by + kThumbnailBlock <= image.height(); by += kThumbnailBlock) {
    for (unsigned int bx = 0; bx + kThumbnailBlock <= image.width(); bx += kThumbnailBlock) {
      unsigned int r = 0, g = 0, b = 0;
      for (unsigned int y = by; y < by + kThumbnailBlock; y++) {
        for (unsigned int x = bx; x < bx + kThumbnailBlock; x++) {
          r += red(image.at(x, y));
          g += green(image.at(x, y));
          b += blue(image.at(x, y));
        }
      }
      const unsigned int n = kThumbnailBlock * kThumbnailBlock;
      blocks.push_back(((r / n) << 16) | ((g / n) << 8) | (b / n));
    }
  }
  return blocks;
}

// Golden files, which tests compare their results with. With
// CSIM_UPDATE_GOLDEN set, the tests write them instead.
const std::string kGoldenDir = CSIM_GOLDEN_DIR;

// The golden thumbnails are text files of RRGGBB in hex, a row of blocks per
// line.

std::vector<unsigned int> readGolden(const std::string &name)
{
  std::vector<unsigned int> blocks;
  std::FILE *file = std::fopen((kGoldenDir + "/" + name).c_str(), "r");
  if (file == nullptr) return blocks;
  for (unsigned int value; std::fscanf(file, "%6x", &value) == 1;) blocks.push_back(value);
  std::fclose(file);
  return blocks;
}

bool writeGolden(const std::string &name, const std::vector<unsigned int> &blocks, unsigned int perRow)
{
  std::FILE *file = std::fopen((kGoldenDir + "/" + name).c_str(), "w");
  if (file == nullptr) return false;
  for (std::size_t i = 0; i < blocks.size(); i++) {
    std::fprintf(file, "%06x%c", blocks[i], ((i + 1) % perRow == 0) ? '\n' : ' ');
  }
  return std::fclose(file) == 0;
}

// Compares the thumbnail of the image with the golden one. Blocks may differ
// a bit, the vertices are computed in floating point on the CPU, which
// rounds differently with x87 and SSE.
void expectLikeGolden(const SwappedImage &image, const std::string &name)
{
  const std::vector<unsigned int> actual = thumbnail(image);
  if (std::getenv("CSIM_UPDATE_GOLDEN") != nullptr) {
    EXPECT_TRUE(writeGolden(name, actual, image.width() / kThumbnailBlock)) << "cannot write " << name;
    return;
  }
  const std::vector<unsigned int> golden = readGolden(name);
  ASSERT_EQ(golden.size(), actual.size()) << "no golden thumbnail " << kGoldenDir << "/" << name
                                          << ", set CSIM_UPDATE_GOLDEN to write it";
  const unsigned int perRow = image.width() / kThumbnailBlock;
  unsigned int different = 0;
  for (std::size_t i = 0; i < actual.size(); i++) {
    unsigned int worst = 0;
    for (int shift : {16, 8, 0}) {
      const int a = static_cast<int>((actual[i] >> shift) & 0xFF), g = static_cast<int>((golden[i] >> shift) & 0xFF);
      worst = std::max(worst, static_cast<unsigned int>(std::abs(a - g)));
    }
    EXPECT_LE(worst, 48u) << name << ": block " << i % perRow << ", " << i / perRow << " is " << std::hex
                          << actual[i] << " instead of " << golden[i];
    different += worst > 6;
  }
  EXPECT_LE(different, actual.size() / 100) << name << ": blocks that differ by more than 6";
}

// The map of examples/quake: palette textures with mipmaps on TMU0, times
// the lightmaps on TMU1, in the views of the map.
TEST_F(GlideCsim, DrawsALibreQuakeMap)
{
  if (boardIsBanshee()) GTEST_SKIP() << "Needs the second TMU, a Banshee has one";
  quake::Map map;
  quake::Palette palette;
  std::string error;
  ASSERT_TRUE(map.load(QUAKE_DATA_DIR "/lq_e0m6.bsp", error)) << error;
  ASSERT_TRUE(quake::loadPalette(QUAKE_DATA_DIR "/palette.lmp", palette, error)) << error;
  ASSERT_EQ(map.cameras.size(), 2u) << "the intermission and the start";

  ASSERT_NO_FATAL_FAILURE(openWindow());
  const CsimStats before = getStats();
  quake::Scene scene;
  ASSERT_TRUE(scene.load(map, palette, error)) << error;
  for (std::size_t view = 0; view < map.cameras.size(); view++) {
    scene.draw(map.cameras[view], 640.0f, 480.0f);
    grBufferSwap(1);
    grFinish();
    EXPECT_GT(scene.trianglesDrawn(), 5000u) << "view " << view;

    const SwappedImage image(0);
    ASSERT_TRUE(image.valid());
    ASSERT_EQ(image.width(), 640u);
    ASSERT_EQ(image.height(), 480u);
    expectLikeGolden(image, "quake_lq_e0m6_view" + std::to_string(view) + ".txt");
  }
  const CsimStats after = getStats();
  EXPECT_EQ(after.fifoErrors, before.fifoErrors);
  EXPECT_EQ(after.unsimulated, before.unsimulated);
}

// A 565 texel with red growing along s, green along t.
FxU16 rampTexel(unsigned int i, unsigned int j)
{
  return static_cast<FxU16>(((i * 4) << 11) | ((j * 8) << 5) | (i + j + 8));
}

std::vector<FxU16> rampTexture()
{
  std::vector<FxU16> texture;
  for (unsigned int j = 0; j < 8; j++) {
    for (unsigned int i = 0; i < 8; i++) texture.push_back(rampTexel(i, j));
  }
  return texture;
}

// An 8 x 8 texture magnified to 128 x 128 pixels, 16 pixels per texel.
TEST_F(GlideCsim, MapsTexturesWithPointSampling)
{
  ASSERT_NO_FATAL_FAILURE(openWindow());
  setupTexturedTriangles();
  const std::vector<FxU16> texture = rampTexture();

  const CsimStats before = getStats();
  grBufferClear(0xFF000000, 0, 0xFFFF);
  loadTexture(GR_LOD_LOG2_8, GR_LOD_LOG2_8, GR_TEXFMT_RGB_565, texture.data());
  drawTexturedRect(100.0f, 100.0f, 228.0f, 228.0f, 0.0f, 0.0f, 256.0f, 256.0f);
  grBufferSwap(1);
  grFinish();
  const CsimStats after = getStats();

  EXPECT_EQ(after.fifoErrors, before.fifoErrors);
  EXPECT_EQ(after.unsimulated, before.unsimulated);

  const SwappedImage image(0);
  ASSERT_TRUE(image.valid());
  for (unsigned int j = 0; j < 8; j++) {
    for (unsigned int i = 0; i < 8; i++) {
      const unsigned int expected = fromRgb565(rampTexel(i, j));
      const unsigned int x = 100 + 16 * i, y = 100 + 16 * j;
      EXPECT_EQ(image.at(x, y), expected) << "texel " << i << ", " << j;
      EXPECT_EQ(image.at(x + 15, y + 15), expected) << "texel " << i << ", " << j;
    }
  }
  EXPECT_EQ(image.at(99, 150), 0xFF000000u);
  EXPECT_EQ(image.at(228, 150), 0xFF000000u);
}

// Twice the texture across: repeated, clamped to its last column, or mirrored.
TEST_F(GlideCsim, WrapsClampsAndMirrorsTextureCoordinates)
{
  ASSERT_NO_FATAL_FAILURE(openWindow());
  setupTexturedTriangles();
  const std::vector<FxU16> texture = rampTexture();
  const GrTextureClampMode_t modes[3] = {GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_CLAMP,
                                         GR_TEXTURECLAMP_MIRROR_EXT};

  const CsimStats before = getStats();
  grBufferClear(0xFF000000, 0, 0xFFFF);
  loadTexture(GR_LOD_LOG2_8, GR_LOD_LOG2_8, GR_TEXFMT_RGB_565, texture.data());
  for (int m = 0; m < 3; m++) {
    grTexClampMode(GR_TMU0, modes[m], modes[m]);
    const float y = 20.0f + 150.0f * static_cast<float>(m);
    drawTexturedRect(100.0f, y, 356.0f, y + 128.0f, 0.0f, 0.0f, 512.0f, 256.0f);
  }
  grBufferSwap(1);
  grFinish();
  const CsimStats after = getStats();

  EXPECT_EQ(after.fifoErrors, before.fifoErrors);
  EXPECT_EQ(after.unsimulated, before.unsimulated);

  const SwappedImage image(0);
  ASSERT_TRUE(image.valid());
  const unsigned int j = 3;
  for (unsigned int k = 0; k < 16; k++) {
    const unsigned int wrapped = k % 8;
    const unsigned int clamped = (k < 8) ? k : 7;
    const unsigned int mirrored = (k < 8) ? k : 15 - k;
    const unsigned int x = 100 + 16 * k + 8;
    const unsigned int y = 16 * j + 8;
    EXPECT_EQ(image.at(x, 20 + y), fromRgb565(rampTexel(wrapped, j))) << "wrap, column " << k;
    EXPECT_EQ(image.at(x, 170 + y), fromRgb565(rampTexel(clamped, j))) << "clamp, column " << k;
    EXPECT_EQ(image.at(x, 320 + y), fromRgb565(rampTexel(mirrored, j))) << "mirror, column " << k;
  }
}

// Between the texel centers the colors are interpolated, across the edge of
// the texture with the texel on the other side.
TEST_F(GlideCsim, FiltersTexturesBilinearly)
{
  ASSERT_NO_FATAL_FAILURE(openWindow());
  setupTexturedTriangles();
  grTexFilterMode(GR_TMU0, GR_TEXTUREFILTER_BILINEAR, GR_TEXTUREFILTER_BILINEAR);
  const std::vector<FxU16> texture = rampTexture();

  const CsimStats before = getStats();
  grBufferClear(0xFF000000, 0, 0xFFFF);
  loadTexture(GR_LOD_LOG2_8, GR_LOD_LOG2_8, GR_TEXFMT_RGB_565, texture.data());
  drawTexturedRect(100.0f, 100.0f, 228.0f, 228.0f, 0.0f, 0.0f, 256.0f, 256.0f);
  grBufferSwap(1);
  grFinish();
  const CsimStats after = getStats();

  EXPECT_EQ(after.fifoErrors, before.fifoErrors);
  EXPECT_EQ(after.unsimulated, before.unsimulated);

  const SwappedImage image(0);
  ASSERT_TRUE(image.valid());
  // Pixel x is at texel (x - 100 + 0.5) / 16, the centers at .5.
  auto redAt = [&](double texel) {
    const double u = texel - 0.5;
    const unsigned int i = static_cast<unsigned int>(u + 8) % 8;
    const double f = u - std::floor(u);
    return (1 - f) * red(fromRgb565(rampTexel(i, 2))) + f * red(fromRgb565(rampTexel((i + 1) % 8, 2)));
  };
  const unsigned int y = 100 + 16 * 2 + 8;
  for (unsigned int x : {100u, 140u, 147u, 160u, 227u}) {
    EXPECT_NEAR(red(image.at(x, y)), redAt((x - 100 + 0.5) / 16), 9.0) << "x " << x;
  }
  EXPECT_NE(image.at(147, y), image.at(140, y)) << "the same texel, not filtered";
}

// 1/w is 4 times larger at the bottom, so the middle of the texture is 1/5
// down the rectangle instead of halfway.
TEST_F(GlideCsim, MapsTexturesPerspectiveCorrect)
{
  ASSERT_NO_FATAL_FAILURE(openWindow());
  setupTexturedTriangles();
  std::vector<FxU16> texture(8 * 8, 0xF800);
  std::fill(texture.begin() + 4 * 8, texture.end(), 0x001F);

  const CsimStats before = getStats();
  grBufferClear(0xFF000000, 0, 0xFFFF);
  loadTexture(GR_LOD_LOG2_8, GR_LOD_LOG2_8, GR_TEXFMT_RGB_565, texture.data());
  drawTexturedRect(100.0f, 100.0f, 300.0f, 300.0f, 0.0f, 0.0f, 256.0f, 256.0f, 0.25f, 1.0f);
  grBufferSwap(1);
  grFinish();
  const CsimStats after = getStats();

  EXPECT_EQ(after.fifoErrors, before.fifoErrors);
  EXPECT_EQ(after.unsimulated, before.unsimulated);

  // t = 256 f / (0.25 + 0.75 f) at f of the height is 128 at f = 0.2.
  const SwappedImage image(0);
  ASSERT_TRUE(image.valid());
  EXPECT_EQ(image.at(200, 101), 0xFFFF0000u);
  EXPECT_EQ(image.at(200, 136), 0xFFFF0000u);
  EXPECT_EQ(image.at(200, 144), 0xFF0000FFu);
  EXPECT_EQ(image.at(200, 190), 0xFF0000FFu) << "interpolated without perspective";
  EXPECT_EQ(image.at(200, 299), 0xFF0000FFu);
}

// A 64 x 64 texture with a color per mipmap level, drawn at 48, 24 and 12
// pixels: 1.33, 2.67 and 5.33 texels per pixel select the 64, 32 and 16
// texel levels.
TEST_F(GlideCsim, SelectsMipmapLevels)
{
  ASSERT_NO_FATAL_FAILURE(openWindow());
  setupTexturedTriangles();
  grTexMipMapMode(GR_TMU0, GR_MIPMAP_NEAREST, FXFALSE);
  const FxU16 levelColors[3] = {0xF800, 0x07E0, 0x001F};
  std::vector<FxU16> texture;
  for (unsigned int size = 64, level = 0; size >= 1; size /= 2, level++) {
    texture.insert(texture.end(), size * size, (level < 3) ? levelColors[level] : 0xFFFF);
  }

  const CsimStats before = getStats();
  grBufferClear(0xFF000000, 0, 0xFFFF);
  loadTexture(GR_LOD_LOG2_64, GR_LOD_LOG2_1, GR_TEXFMT_RGB_565, texture.data());
  drawTexturedRect(100.0f, 100.0f, 148.0f, 148.0f, 0.0f, 0.0f, 256.0f, 256.0f);
  drawTexturedRect(200.0f, 100.0f, 224.0f, 124.0f, 0.0f, 0.0f, 256.0f, 256.0f);
  drawTexturedRect(300.0f, 100.0f, 312.0f, 112.0f, 0.0f, 0.0f, 256.0f, 256.0f);
  grBufferSwap(1);
  grFinish();
  const CsimStats after = getStats();

  EXPECT_EQ(after.fifoErrors, before.fifoErrors);
  EXPECT_EQ(after.unsimulated, before.unsimulated);

  const SwappedImage image(0);
  ASSERT_TRUE(image.valid());
  EXPECT_EQ(image.at(124, 124), 0xFFFF0000u) << "64 x 64";
  EXPECT_EQ(image.at(212, 112), 0xFF00FF00u) << "32 x 32";
  EXPECT_EQ(image.at(306, 106), 0xFF0000FFu) << "16 x 16";
}

// Every uncompressed format, with a different texel in each quadrant of the
// texture. Its color and its alpha are drawn side by side.
TEST_F(GlideCsim, DecodesTextureFormats)
{
  ASSERT_NO_FATAL_FAILURE(openWindow());
  setupTexturedTriangles();

  GuTexPalette palette = {};
  palette.data[0] = 0xFF0000;
  palette.data[1] = 0x00FF00;
  palette.data[2] = 0x0000FF;
  palette.data[255] = 0x123456;
  GuTexPalette palette6666 = {};
  palette6666.data[0] = 0x80FF0000;
  palette6666.data[1] = 0xFF00FF00;
  palette6666.data[2] = 0x400000FF;
  palette6666.data[255] = 0xFF123456;
  // Y in steps of 17, I1 = (40, 0, -40) and Q2 = (0, 30, 0), the other I and
  // Q are 0.
  GuNccTable ncc = {};
  for (unsigned int k = 0; k < 16; k++) ncc.packed_data[k / 4] |= (17u * k) << (8 * (k % 4));
  auto iq = [](int r, int g, int b) {
    return (static_cast<FxU32>(r & 0x1FF) << 18) | (static_cast<FxU32>(g & 0x1FF) << 9) |
           static_cast<FxU32>(b & 0x1FF);
  };
  ncc.packed_data[4 + 1] = iq(40, 0, -40);
  ncc.packed_data[8 + 2] = iq(0, 30, 0);

  struct FormatCase {
    const char *name;
    GrTextureFormat_t format;
    unsigned int bytesPerTexel;
    unsigned int texels[4];    // top left, top right, bottom left, bottom right
    unsigned int expected[4];  // 0xAARRGGBB
    GrTexTable_t tableType;
    void *table;
  };
  const FormatCase cases[] = {
      {"RGB_332", GR_TEXFMT_RGB_332, 1, {0xE0, 0x1C, 0x03, 0x6D},
       {0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFF6D6D55}, 0, nullptr},
      {"YIQ_422", GR_TEXFMT_YIQ_422, 1, {0xF4, 0xF0, 0x84, 0x52},
       {0xFFFFFFD7, 0xFFFFFFFF, 0xFFB08860, 0xFF557355}, GR_TEXTABLE_NCC0, &ncc},
      {"ALPHA_8", GR_TEXFMT_ALPHA_8, 1, {0x00, 0x40, 0x80, 0xFF},
       {0x00000000, 0x40404040, 0x80808080, 0xFFFFFFFF}, 0, nullptr},
      {"INTENSITY_8", GR_TEXFMT_INTENSITY_8, 1, {0x00, 0x40, 0x80, 0xFF},
       {0xFF000000, 0xFF404040, 0xFF808080, 0xFFFFFFFF}, 0, nullptr},
      {"ALPHA_INTENSITY_44", GR_TEXFMT_ALPHA_INTENSITY_44, 1, {0xF0, 0x0F, 0x5A, 0xA5},
       {0xFF000000, 0x00FFFFFF, 0x55AAAAAA, 0xAA555555}, 0, nullptr},
      {"P_8", GR_TEXFMT_P_8, 1, {0x00, 0x01, 0x02, 0xFF},
       {0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFF123456}, GR_TEXTABLE_PALETTE, &palette},
      {"P_8_6666", GR_TEXFMT_P_8_6666, 1, {0x00, 0x01, 0x02, 0xFF},
       {0x82FF0000, 0xFF00FF00, 0x410000FF, 0xFF103455}, GR_TEXTABLE_PALETTE_6666_EXT,
       &palette6666},
      {"ARGB_8332", GR_TEXFMT_ARGB_8332, 2, {0x80E0, 0x401C, 0xFF03, 0x006D},
       {0x80FF0000, 0x4000FF00, 0xFF0000FF, 0x006D6D55}, 0, nullptr},
      {"AYIQ_8422", GR_TEXFMT_AYIQ_8422, 2, {0x80F4, 0x40F0, 0xFF84, 0x0052},
       {0x80FFFFD7, 0x40FFFFFF, 0xFFB08860, 0x00557355}, GR_TEXTABLE_NCC0, &ncc},
      {"RGB_565", GR_TEXFMT_RGB_565, 2, {0xF800, 0x07E0, 0x001F, 0x8410},
       {0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0xFF848284}, 0, nullptr},
      {"ARGB_1555", GR_TEXFMT_ARGB_1555, 2, {0xFC00, 0x03E0, 0x801F, 0x4210},
       {0xFFFF0000, 0x0000FF00, 0xFF0000FF, 0x00848484}, 0, nullptr},
      {"ARGB_4444", GR_TEXFMT_ARGB_4444, 2, {0xFF00, 0x80F0, 0x400F, 0x0123},
       {0xFFFF0000, 0x8800FF00, 0x440000FF, 0x00112233}, 0, nullptr},
      {"ALPHA_INTENSITY_88", GR_TEXFMT_ALPHA_INTENSITY_88, 2, {0xFF00, 0x00FF, 0x8040, 0x4080},
       {0xFF000000, 0x00FFFFFF, 0x80404040, 0x40808080}, 0, nullptr},
      {"AP_88", GR_TEXFMT_AP_88, 2, {0x8000, 0x4001, 0xFF02, 0x00FF},
       {0x80FF0000, 0x4000FF00, 0xFF0000FF, 0x00123456}, GR_TEXTABLE_PALETTE, &palette},
      {"ARGB_8888", kTexFmtArgb8888, 4, {0x80FF0000, 0x4000FF00, 0xFF0000FF, 0x00123456},
       {0x80FF0000, 0x4000FF00, 0xFF0000FF, 0x00123456}, 0, nullptr},
  };

  const CsimStats before = getStats();
  for (const FormatCase &c : cases) {
    SCOPED_TRACE(c.name);
    // A Banshee has no 32 bit textures.
    if (boardIsBanshee() && (c.format == kTexFmtArgb8888)) continue;
    std::vector<FxU8> texture(8 * 8 * c.bytesPerTexel);
    for (unsigned int j = 0; j < 8; j++) {
      for (unsigned int i = 0; i < 8; i++) {
        const unsigned int texel = c.texels[(j / 4) * 2 + i / 4];
        for (unsigned int b = 0; b < c.bytesPerTexel; b++) {
          texture[(j * 8 + i) * c.bytesPerTexel + b] = static_cast<FxU8>(texel >> (8 * b));
        }
      }
    }
    if (c.table != nullptr) grTexDownloadTable(c.tableType, c.table);

    grBufferClear(0xFF000000, 0, 0xFFFF);
    loadTexture(GR_LOD_LOG2_8, GR_LOD_LOG2_8, c.format, texture.data());
    showTextureColor();
    drawTexturedRect(100.0f, 100.0f, 164.0f, 164.0f, 0.0f, 0.0f, 256.0f, 256.0f);
    showTextureAlpha();
    drawTexturedRect(300.0f, 100.0f, 364.0f, 164.0f, 0.0f, 0.0f, 256.0f, 256.0f);
    grBufferSwap(1);
    grFinish();

    const SwappedImage image(0);
    ASSERT_TRUE(image.valid());
    for (unsigned int q = 0; q < 4; q++) {
      const unsigned int x = 16 + 32 * (q % 2), y = 116 + 32 * (q / 2);
      const unsigned int alpha = c.expected[q] >> 24;
      EXPECT_EQ(image.at(100 + x, y), as565(c.expected[q])) << "color of texel " << q;
      EXPECT_EQ(image.at(300 + x, y), as565(alpha * 0x010101)) << "alpha of texel " << q;
    }
  }
  const CsimStats after = getStats();

  EXPECT_EQ(after.fifoErrors, before.fifoErrors);
  EXPECT_EQ(after.unsimulated, before.unsimulated);
}

// An 8 x 8 565 texture in two colors, split at column 4 or at row 4.
std::vector<FxU16> splitTexture(FxU16 first, FxU16 second, bool columns)
{
  std::vector<FxU16> texture;
  for (unsigned int j = 0; j < 8; j++) {
    for (unsigned int i = 0; i < 8; i++) texture.push_back(((columns ? i : j) < 4) ? first : second);
  }
  return texture;
}

// TMU0 adds its texel to that of TMU1. TMU1 has its own texture coordinates,
// mirrored in s.
TEST_F(GlideCsim, CombinesTheTexturesOfBothTmus)
{
  if (boardIsBanshee()) GTEST_SKIP() << "Needs the second TMU, a Banshee has one";
  FxI32 numTmus = 0;
  grGet(GR_NUM_TMU, sizeof(numTmus), &numTmus);
  ASSERT_EQ(numTmus, 2);

  ASSERT_NO_FATAL_FAILURE(openWindow());
  setupTexturedTriangles();
  setupSecondTmu();
  grTexCombine(GR_TMU0, GR_COMBINE_FUNCTION_SCALE_OTHER_ADD_LOCAL, GR_COMBINE_FACTOR_ONE,
               GR_COMBINE_FUNCTION_SCALE_OTHER_ADD_LOCAL, GR_COMBINE_FACTOR_ONE, FXFALSE, FXFALSE);
  const std::vector<FxU16> blueTop = splitTexture(0x001F, 0x0000, false);
  const std::vector<FxU16> redLeft = splitTexture(0xF800, 0x0000, true);

  const CsimStats before = getStats();
  grBufferClear(0xFF000000, 0, 0xFFFF);
  loadTexture(GR_LOD_LOG2_8, GR_LOD_LOG2_8, GR_TEXFMT_RGB_565, blueTop.data(), GR_TMU0);
  loadTexture(GR_LOD_LOG2_8, GR_LOD_LOG2_8, GR_TEXFMT_RGB_565, redLeft.data(), GR_TMU1);
  const DualTexturedVertex a = {100.0f, 100.0f, 1.0f, 0.0f, 0.0f, 256.0f, 0.0f};
  const DualTexturedVertex b = {228.0f, 100.0f, 1.0f, 256.0f, 0.0f, 0.0f, 0.0f};
  const DualTexturedVertex c = {228.0f, 228.0f, 1.0f, 256.0f, 256.0f, 0.0f, 256.0f};
  const DualTexturedVertex d = {100.0f, 228.0f, 1.0f, 0.0f, 256.0f, 256.0f, 256.0f};
  grDrawTriangle(&a, &b, &c);
  grDrawTriangle(&a, &c, &d);
  grBufferSwap(1);
  grFinish();
  const CsimStats after = getStats();

  EXPECT_EQ(after.fifoErrors, before.fifoErrors);
  EXPECT_EQ(after.unsimulated, before.unsimulated);

  const SwappedImage image(0);
  ASSERT_TRUE(image.valid());
  EXPECT_EQ(image.at(132, 132), 0xFF0000FFu) << "top left: blue";
  EXPECT_EQ(image.at(196, 132), 0xFFFF00FFu) << "top right: blue and red";
  EXPECT_EQ(image.at(132, 196), 0xFF000000u) << "bottom left: neither";
  EXPECT_EQ(image.at(196, 196), 0xFFFF0000u) << "bottom right: red";
}

// The levels of a 64 x 64 texture in different colors, the last ones black.
const FxU16 kLevelColors[7] = {0xF800, 0x07E0, 0x001F, 0xFFFF, 0x0000, 0x0000, 0x0000};

std::vector<FxU16> levelColoredTexture()
{
  std::vector<FxU16> texture;
  for (unsigned int size = 64, level = 0; size >= 1; size /= 2, level++) {
    texture.insert(texture.end(), size * size, kLevelColors[level]);
  }
  return texture;
}

// The weight of each texture level in trilinear filtering at lod levels
// below the 64 x 64 level.
double levelWeight(double lod, unsigned int level)
{
  const double k = std::floor(lod), f = lod - k;
  if (level == k) return 1.0 - f;
  if (level == k + 1) return f;
  return 0.0;
}

// Expects a color within the 565 rounding and the 8-bit blend factors of
// the weighted sum of the level colors.
void expectWeightedLevels(unsigned int actual, const double weights[7], const std::string &what)
{
  double r = 0, g = 0, b = 0;
  for (unsigned int level = 0; level < 7; level++) {
    const unsigned int color = fromRgb565(kLevelColors[level]);
    r += weights[level] * red(color);
    g += weights[level] * green(color);
    b += weights[level] * blue(color);
  }
  EXPECT_NEAR(red(actual), r, 10.0) << what;
  EXPECT_NEAR(green(actual), g, 10.0) << what;
  EXPECT_NEAR(blue(actual), b, 10.0) << what;
}

// The LODs of the trilinear tests, in levels below the 64 x 64 level, on
// even and odd levels of the hardware (LOD 0 is 256 x 256). The tests take
// out the LOD bias of 0.5 that Glide sets by default.
const double kTrilinearLods[] = {0.25, 0.5, 0.75, 1.25, 1.5, 1.75, 2.5};

// Single pass trilinear filtering: TMU0 has the even levels, TMU1 the odd
// ones, and TMU0 blends with the LOD fraction. The color goes from one level
// to the next one with the fraction, also from odd to even levels.
TEST_F(GlideCsim, FiltersTrilinearlyWithBothTmus)
{
  if (boardIsBanshee()) GTEST_SKIP() << "Needs the second TMU, a Banshee has one";
  ASSERT_NO_FATAL_FAILURE(openWindow());
  setupTexturedTriangles();
  setupSecondTmu();
  const std::vector<FxU16> texture = levelColoredTexture();

  const CsimStats before = getStats();
  grBufferClear(0xFF000000, 0, 0xFFFF);
  loadTexture(GR_LOD_LOG2_64, GR_LOD_LOG2_1, GR_TEXFMT_RGB_565, texture.data(), GR_TMU0,
              GR_MIPMAPLEVELMASK_EVEN);
  loadTexture(GR_LOD_LOG2_64, GR_LOD_LOG2_1, GR_TEXFMT_RGB_565, texture.data(), GR_TMU1,
              GR_MIPMAPLEVELMASK_ODD);
  grTexMipMapMode(GR_TMU0, GR_MIPMAP_NEAREST, FXTRUE);
  grTexMipMapMode(GR_TMU1, GR_MIPMAP_NEAREST, FXTRUE);
  grTexLodBiasValue(GR_TMU0, 0.0f);
  grTexLodBiasValue(GR_TMU1, 0.0f);
  grTexCombine(GR_TMU0, GR_COMBINE_FUNCTION_BLEND, GR_COMBINE_FACTOR_LOD_FRACTION,
               GR_COMBINE_FUNCTION_BLEND, GR_COMBINE_FACTOR_LOD_FRACTION, FXFALSE, FXFALSE);
  // A 32 pixel square with 32 << (2 + lod) texels across, of the 256 texel
  // level, is at LOD 2 + lod.
  float x = 20.0f;
  for (double lod : kTrilinearLods) {
    const auto texels = static_cast<float>(32.0 * std::pow(2.0, 2.0 + lod));
    drawDualTexturedSquare(x, 100.0f, 32.0f, texels, texels, texels, texels);
    x += 40.0f;
  }
  grBufferSwap(1);
  grFinish();
  const CsimStats after = getStats();

  EXPECT_EQ(after.fifoErrors, before.fifoErrors);
  EXPECT_EQ(after.unsimulated, before.unsimulated);

  const SwappedImage image(0);
  ASSERT_TRUE(image.valid());
  x = 20.0f;
  for (double lod : kTrilinearLods) {
    double weights[7];
    for (unsigned int level = 0; level < 7; level++) weights[level] = levelWeight(lod, level);
    expectWeightedLevels(image.at(static_cast<unsigned int>(x) + 16, 116), weights,
                         "LOD " + std::to_string(lod));
    x += 40.0f;
  }
}

// Two pass trilinear filtering with one TMU, which has all levels: one pass
// scales the even level by its weight, the other the odd level. Glide picks
// the odd levels for the factor 1 - LOD fraction.
TEST_F(GlideCsim, FiltersTrilinearlyInTwoPasses)
{
  ASSERT_NO_FATAL_FAILURE(openWindow());
  setupTexturedTriangles();
  const std::vector<FxU16> texture = levelColoredTexture();

  const CsimStats before = getStats();
  grBufferClear(0xFF000000, 0, 0xFFFF);
  loadTexture(GR_LOD_LOG2_64, GR_LOD_LOG2_1, GR_TEXFMT_RGB_565, texture.data());
  grTexMipMapMode(GR_TMU0, GR_MIPMAP_NEAREST, FXTRUE);
  grTexLodBiasValue(GR_TMU0, 0.0f);
  const GrCombineFactor_t factors[2] = {GR_COMBINE_FACTOR_LOD_FRACTION,
                                        GR_COMBINE_FACTOR_ONE_MINUS_LOD_FRACTION};
  for (int pass = 0; pass < 2; pass++) {
    grTexCombine(GR_TMU0, GR_COMBINE_FUNCTION_BLEND_LOCAL, factors[pass],
                 GR_COMBINE_FUNCTION_BLEND_LOCAL, factors[pass], FXFALSE, FXFALSE);
    float x = 20.0f;
    for (double lod : kTrilinearLods) {
      const auto texels = static_cast<float>(32.0 * std::pow(2.0, 2.0 + lod));
      drawTexturedRect(x, 100.0f + 50.0f * pass, x + 32.0f, 132.0f + 50.0f * pass, 0.0f, 0.0f, texels,
                       texels);
      x += 40.0f;
    }
  }
  grBufferSwap(1);
  grFinish();
  const CsimStats after = getStats();

  EXPECT_EQ(after.fifoErrors, before.fifoErrors);
  EXPECT_EQ(after.unsimulated, before.unsimulated);

  // The hardware LOD is the level + 2, so even levels are even LODs.
  const SwappedImage image(0);
  ASSERT_TRUE(image.valid());
  for (int pass = 0; pass < 2; pass++) {
    float x = 20.0f;
    for (double lod : kTrilinearLods) {
      double weights[7];
      for (unsigned int level = 0; level < 7; level++) {
        weights[level] = ((level % 2) == static_cast<unsigned int>(pass)) ? levelWeight(lod, level) : 0.0;
      }
      expectWeightedLevels(image.at(static_cast<unsigned int>(x) + 16, 116 + 50 * pass), weights,
                           std::string(pass ? "odd" : "even") + " pass, LOD " + std::to_string(lod));
      x += 40.0f;
    }
  }
}

// A compressed block of 16 bytes.
using CompressedBlock = std::array<FxU8, 16>;

// Sets a field of a block, bit 0 is the low bit of byte 0.
void setBits(CompressedBlock &block, int position, int count, FxU32 value)
{
  for (int i = 0; i < count; i++) {
    if ((value >> i) & 1) block[(position + i) / 8] |= static_cast<FxU8>(1u << ((position + i) % 8));
  }
}

// An RGB555 or RGB565 color with each channel off or on.
FxU16 rgb555(bool r, bool g, bool b) { return static_cast<FxU16>((r ? 0x7C00 : 0) | (g ? 0x03E0 : 0) | (b ? 0x1F : 0)); }
FxU16 rgb565(bool r, bool g, bool b) { return static_cast<FxU16>((r ? 0xF800 : 0) | (g ? 0x07E0 : 0) | (b ? 0x1F : 0)); }

// An FXT1 block of 8 x 4 texels in CC_CHROMA mode: the left half in color
// left, the right half in color right, RGB555.
CompressedBlock fxt1Chroma(FxU16 left, FxU16 right)
{
  CompressedBlock block{};
  setBits(block, 32, 32, 0x55555555);  // index 1 in the right half
  setBits(block, 64, 15, left);
  setBits(block, 79, 15, right);
  setBits(block, 125, 3, 0x2);
  return block;
}

// An FXT1 block in CC_ALPHA mode without interpolation: the left half in
// color left with alpha leftAlpha, the right half in color right with alpha
// rightAlpha, 5 bits each.
CompressedBlock fxt1Alpha(FxU16 left, FxU32 leftAlpha, FxU16 right, FxU32 rightAlpha)
{
  CompressedBlock block{};
  setBits(block, 32, 32, 0x55555555);
  setBits(block, 64, 15, left);
  setBits(block, 79, 15, right);
  setBits(block, 109, 5, leftAlpha);
  setBits(block, 114, 5, rightAlpha);
  setBits(block, 125, 3, 0x3);
  return block;
}

// A DXT color block of 8 bytes, at offset of block: with c0 > c1 all
// indices 0 show c0, else index 3 is transparent.
void setDxtColor(CompressedBlock &block, int offset, FxU16 c0, FxU16 c1, FxU32 indices)
{
  block[offset + 0] = static_cast<FxU8>(c0);
  block[offset + 1] = static_cast<FxU8>(c0 >> 8);
  block[offset + 2] = static_cast<FxU8>(c1);
  block[offset + 3] = static_cast<FxU8>(c1 >> 8);
  for (int i = 0; i < 4; i++) block[offset + 4 + i] = static_cast<FxU8>(indices >> (8 * i));
}

// The blocks of a 4 x 4 texel quadrant of an 8 x 8 texture in one color
// with an 8-bit alpha, as stored by the application: FXT1 has two blocks of
// 8 x 4, DXT1 four blocks of 8 bytes, DXT3 and DXT5 four blocks of 16 bytes.
std::vector<FxU8> compressedQuadrants(GrTextureFormat_t format, const unsigned int argb[4])
{
  auto to565 = [](unsigned int c) {
    return static_cast<FxU16>(((red(c) >> 3) << 11) | ((green(c) >> 2) << 5) | (blue(c) >> 3));
  };
  auto to555 = [](unsigned int c) {
    return static_cast<FxU16>(((red(c) >> 3) << 10) | ((green(c) >> 3) << 5) | (blue(c) >> 3));
  };
  std::vector<FxU8> data;
  auto append = [&](const CompressedBlock &block, size_t bytes) {
    data.insert(data.end(), block.begin(), block.begin() + static_cast<std::ptrdiff_t>(bytes));
  };
  if (format == kTexFmtFxt1) {
    append(fxt1Chroma(to555(argb[0]), to555(argb[1])), 16);
    append(fxt1Alpha(to555(argb[2]), argb[2] >> 27, to555(argb[3]), argb[3] >> 27), 16);
    return data;
  }
  for (unsigned int q = 0; q < 4; q++) {
    CompressedBlock block{};
    const unsigned int alpha = argb[q] >> 24;
    if (format == kTexFmtDxt1) {
      // Transparent with c0 below c1 and index 3.
      if (alpha == 0) {
        setDxtColor(block, 0, 0x0000, 0xFFFF, 0xFFFFFFFF);
      } else {
        setDxtColor(block, 0, to565(argb[q]), to565(argb[q]), 0);
      }
      append(block, 8);
      continue;
    }
    if (format == kTexFmtDxt3) {
      for (int i = 0; i < 8; i++) block[i] = static_cast<FxU8>((alpha >> 4) * 0x11);
    } else {
      block[0] = block[1] = static_cast<FxU8>(alpha);
    }
    setDxtColor(block, 8, to565(argb[q]), to565(argb[q]), 0);
    append(block, 16);
  }
  return data;
}

// The compressed formats of Napalm, with a different color in each quadrant
// of the texture. The color and the alpha are drawn side by side.
TEST_F(GlideCsim, DecodesCompressedTextureFormats)
{
  if (boardIsBanshee()) GTEST_SKIP() << "A Banshee has no compressed textures";
  ASSERT_NO_FATAL_FAILURE(openWindow());
  setupTexturedTriangles();

  struct FormatCase {
    const char *name;
    GrTextureFormat_t format;
    unsigned int colors[4];  // top left, top right, bottom left, bottom right
  };
  // Alphas that the formats keep: 5 bits in FXT1, 4 bits in DXT3, 0 or 255
  // in DXT1.
  const FormatCase cases[] = {
      {"FXT1", kTexFmtFxt1, {0xFFFF0000, 0xFF00FF00, 0x840000FF, 0x00FFFFFF}},
      {"DXT1", kTexFmtDxt1, {0xFFFF0000, 0xFF00FF00, 0xFF0000FF, 0x00000000}},
      {"DXT3", kTexFmtDxt3, {0xFFFF0000, 0x8800FF00, 0x440000FF, 0x00FFFFFF}},
      {"DXT5", kTexFmtDxt5, {0xFFFF0000, 0x8000FF00, 0x400000FF, 0x00FFFFFF}},
  };

  const CsimStats before = getStats();
  for (const FormatCase &c : cases) {
    SCOPED_TRACE(c.name);
    const std::vector<FxU8> texture = compressedQuadrants(c.format, c.colors);

    grBufferClear(0xFF000000, 0, 0xFFFF);
    loadTexture(GR_LOD_LOG2_8, GR_LOD_LOG2_8, c.format, texture.data());
    showTextureColor();
    drawTexturedRect(100.0f, 100.0f, 164.0f, 164.0f, 0.0f, 0.0f, 256.0f, 256.0f);
    showTextureAlpha();
    drawTexturedRect(300.0f, 100.0f, 364.0f, 164.0f, 0.0f, 0.0f, 256.0f, 256.0f);
    grBufferSwap(1);
    grFinish();

    const SwappedImage image(0);
    ASSERT_TRUE(image.valid());
    for (unsigned int q = 0; q < 4; q++) {
      const unsigned int x = 16 + 32 * (q % 2), y = 116 + 32 * (q / 2);
      const unsigned int alpha = c.colors[q] >> 24;
      EXPECT_EQ(image.at(100 + x, y), as565(c.colors[q])) << "color of quadrant " << q;
      EXPECT_EQ(image.at(300 + x, y), as565(alpha * 0x010101)) << "alpha of quadrant " << q;
    }
  }
  const CsimStats after = getStats();

  EXPECT_EQ(after.fifoErrors, before.fifoErrors);
  EXPECT_EQ(after.unsimulated, before.unsimulated);
}

// A compressed mipmapped texture, width x height down to 1 x 1, each level
// in a color of its own: a block of 16 bytes covers 8 x 4 texels in FXT1, a
// block of 8 bytes 4 x 4 texels in DXT1, and one of 16 bytes 4 x 4 texels in
// DXT5. A level takes at least one block.
std::vector<FxU8> compressedLevels(GrTextureFormat_t format, unsigned int width, unsigned int height,
                                   const FxU16 colors555[], const FxU16 colors565[])
{
  const unsigned int blockWidth = (format == kTexFmtFxt1) ? 8 : 4;
  const size_t blockBytes = (format == kTexFmtDxt1) ? 8 : 16;
  std::vector<FxU8> data;
  for (unsigned int level = 0;; level++) {
    const unsigned int w = std::max(1u, width >> level), h = std::max(1u, height >> level);
    CompressedBlock block{};
    if (format == kTexFmtFxt1) {
      block = fxt1Chroma(colors555[level], colors555[level]);
    } else if (format == kTexFmtDxt1) {
      setDxtColor(block, 0, colors565[level], colors565[level], 0);
    } else {
      block[0] = block[1] = 0xFF;
      setDxtColor(block, 8, colors565[level], colors565[level], 0);
    }
    const unsigned int blocks = ((w + blockWidth - 1) / blockWidth) * ((h + 3) / 4);
    for (unsigned int i = 0; i < blocks; i++) {
      data.insert(data.end(), block.begin(), block.begin() + static_cast<std::ptrdiff_t>(blockBytes));
    }
    if ((w == 1) && (h == 1)) break;
  }
  return data;
}

// Like the factory test of the compressed texture addresses: every level of
// mipmapped FXT1, DXT1 and DXT5 textures, square, wide and tall, down to
// the levels smaller than a block.
TEST_F(GlideCsim, AddressesTheMipmapLevelsOfCompressedTextures)
{
  if (boardIsBanshee()) GTEST_SKIP() << "A Banshee has no compressed textures";
  ASSERT_NO_FATAL_FAILURE(openWindow());
  setupTexturedTriangles();
  grTexMipMapMode(GR_TMU0, GR_MIPMAP_NEAREST, FXFALSE);

  FxU16 colors555[7], colors565[7];
  unsigned int expected[7];
  for (unsigned int level = 0; level < 7; level++) {
    const unsigned int bits = level + 1;  // not black
    const bool r = bits & 1, g = bits & 2, b = bits & 4;
    colors555[level] = rgb555(r, g, b);
    colors565[level] = rgb565(r, g, b);
    expected[level] = fromRgb565(colors565[level]);
  }

  struct AspectCase {
    const char *name;
    GrAspectRatio_t aspect;
    unsigned int width, height;
  };
  const AspectCase aspects[] = {
      {"64 x 64", GR_ASPECT_LOG2_1x1, 64, 64},
      {"64 x 16", GR_ASPECT_LOG2_4x1, 64, 16},
      {"16 x 64", GR_ASPECT_LOG2_1x4, 16, 64},
  };
  const std::pair<const char *, GrTextureFormat_t> formats[] = {
      {"FXT1", kTexFmtFxt1}, {"DXT1", kTexFmtDxt1}, {"DXT5", kTexFmtDxt5}};

  const CsimStats before = getStats();
  for (const auto &format : formats) {
    for (const AspectCase &a : aspects) {
      SCOPED_TRACE(std::string(format.first) + ", " + a.name);
      const std::vector<FxU8> texture = compressedLevels(format.second, a.width, a.height, colors555, colors565);

      grBufferClear(0xFF000000, 0, 0xFFFF);
      loadTexture(GR_LOD_LOG2_64, GR_LOD_LOG2_1, format.second, texture.data(), GR_TMU0,
                  GR_MIPMAPLEVELMASK_BOTH, a.aspect);
      // A 16 pixel square with 16 << (2 + level) texels across the wider
      // side is at LOD 2 + level.
      for (unsigned int level = 0; level < 7; level++) {
        const auto wide = static_cast<float>(16u << (2 + level));
        const float s = (a.width >= a.height) ? wide : wide * a.width / a.height;
        const float t = (a.height >= a.width) ? wide : wide * a.height / a.width;
        const float x = 20.0f + 40.0f * static_cast<float>(level);
        drawTexturedRect(x, 100.0f, x + 16.0f, 116.0f, 0.0f, 0.0f, s, t);
      }
      grBufferSwap(1);
      grFinish();

      const SwappedImage image(0);
      ASSERT_TRUE(image.valid());
      for (unsigned int level = 0; level < 7; level++) {
        EXPECT_EQ(image.at(28 + 40 * level, 108), expected[level]) << "level " << level;
      }
    }
  }
  const CsimStats after = getStats();

  EXPECT_EQ(after.fifoErrors, before.fifoErrors);
  EXPECT_EQ(after.unsimulated, before.unsimulated);
}

// Input data of the tests.
const std::string kDataDir = CSIM_DATA_DIR;

bool updatingGolden() { return std::getenv("CSIM_UPDATE_GOLDEN") != nullptr; }

bool readFile(const std::string &path, std::vector<FxU8> &bytes)
{
  std::ifstream file(path, std::ios::binary);
  if (!file) return false;
  bytes.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
  return true;
}

bool writeFile(const std::string &path, const std::vector<FxU8> &bytes)
{
  std::ofstream file(path, std::ios::binary);
  file.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  return static_cast<bool>(file);
}

// Golden images are RGB PNG files with uncompressed deflate blocks, which
// writePng writes and readPng reads back without a zlib library. Other PNG
// files are rejected.
void putBigEndian32(std::vector<FxU8> &out, std::uint32_t value)
{
  for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<FxU8>(value >> shift));
}

std::uint32_t getBigEndian32(const FxU8 *p)
{
  return (std::uint32_t{p[0]} << 24) | (std::uint32_t{p[1]} << 16) | (std::uint32_t{p[2]} << 8) | p[3];
}

std::uint32_t crc32(const FxU8 *data, std::size_t size)
{
  std::uint32_t crc = 0xFFFFFFFF;
  for (std::size_t i = 0; i < size; i++) {
    crc ^= data[i];
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
  }
  return ~crc;
}

void appendPngChunk(std::vector<FxU8> &png, const char *type, const std::vector<FxU8> &data)
{
  putBigEndian32(png, static_cast<std::uint32_t>(data.size()));
  const std::size_t start = png.size();
  png.insert(png.end(), type, type + 4);
  png.insert(png.end(), data.begin(), data.end());
  putBigEndian32(png, crc32(png.data() + start, png.size() - start));
}

const FxU8 kPngSignature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
constexpr std::size_t kStoredBlockMax = 65535;

// Writes width x height pixels of 0xAARRGGBB, without the alpha.
bool writePng(const std::string &path, unsigned int width, unsigned int height, const std::vector<unsigned int> &argb)
{
  std::vector<FxU8> raw;
  for (unsigned int y = 0; y < height; y++) {
    raw.push_back(0);  // no filter
    for (unsigned int x = 0; x < width; x++) {
      const unsigned int pixel = argb[y * width + x];
      raw.insert(raw.end(), {static_cast<FxU8>(red(pixel)), static_cast<FxU8>(green(pixel)),
                             static_cast<FxU8>(blue(pixel))});
    }
  }
  std::vector<FxU8> zlib = {0x78, 0x01};
  std::uint32_t a = 1, b = 0;
  for (FxU8 c : raw) {
    a = (a + c) % 65521;
    b = (b + a) % 65521;
  }
  for (std::size_t pos = 0; pos < raw.size();) {
    const std::size_t length = std::min(raw.size() - pos, kStoredBlockMax);
    const bool last = pos + length == raw.size();
    zlib.insert(zlib.end(), {static_cast<FxU8>(last ? 1 : 0), static_cast<FxU8>(length),
                             static_cast<FxU8>(length >> 8), static_cast<FxU8>(~length),
                             static_cast<FxU8>(~length >> 8)});
    zlib.insert(zlib.end(), raw.begin() + static_cast<std::ptrdiff_t>(pos),
                raw.begin() + static_cast<std::ptrdiff_t>(pos + length));
    pos += length;
  }
  putBigEndian32(zlib, (b << 16) | a);

  std::vector<FxU8> header;
  putBigEndian32(header, width);
  putBigEndian32(header, height);
  header.insert(header.end(), {8, 2, 0, 0, 0});  // 8 bits, RGB
  std::vector<FxU8> png(kPngSignature, kPngSignature + 8);
  appendPngChunk(png, "IHDR", header);
  appendPngChunk(png, "IDAT", zlib);
  appendPngChunk(png, "IEND", {});
  return writeFile(path, png);
}

// Reads a PNG of writePng as opaque 0xFFRRGGBB pixels.
bool readPng(const std::string &path, unsigned int &width, unsigned int &height, std::vector<unsigned int> &argb)
{
  std::vector<FxU8> png;
  if (!readFile(path, png) || (png.size() < 8) || !std::equal(kPngSignature, kPngSignature + 8, png.begin())) {
    return false;
  }
  std::vector<FxU8> zlib;
  width = height = 0;
  for (std::size_t pos = 8; pos + 12 <= png.size();) {
    const std::uint32_t length = getBigEndian32(&png[pos]);
    if (pos + 12 + length > png.size()) return false;
    const std::string type(reinterpret_cast<const char *>(&png[pos + 4]), 4);
    const FxU8 *data = &png[pos + 8];
    if (type == "IHDR") {
      if ((length != 13) || (data[8] != 8) || (data[9] != 2) || (data[12] != 0)) return false;
      width = getBigEndian32(data);
      height = getBigEndian32(data + 4);
    } else if (type == "IDAT") {
      zlib.insert(zlib.end(), data, data + length);
    }
    pos += 12 + length;
  }

  std::vector<FxU8> raw;
  std::size_t pos = 2;
  for (bool last = false; !last;) {
    if ((pos + 5 > zlib.size()) || ((zlib[pos] & 0x06) != 0)) return false;  // only stored blocks
    last = (zlib[pos] & 1) != 0;
    const std::size_t length = zlib[pos + 1] | (std::size_t{zlib[pos + 2]} << 8);
    pos += 5;
    if (pos + length > zlib.size()) return false;
    raw.insert(raw.end(), zlib.begin() + static_cast<std::ptrdiff_t>(pos),
               zlib.begin() + static_cast<std::ptrdiff_t>(pos + length));
    pos += length;
  }

  const std::size_t stride = 1 + 3 * std::size_t{width};
  if (raw.size() != stride * height) return false;
  argb.resize(std::size_t{width} * height);
  for (unsigned int y = 0; y < height; y++) {
    const FxU8 *row = &raw[y * stride];
    if (row[0] != 0) return false;  // filtered
    for (unsigned int x = 0; x < width; x++) {
      const FxU8 *p = row + 1 + 3 * x;
      argb[y * width + x] = 0xFF000000u | (static_cast<unsigned int>(p[0]) << 16) | (static_cast<unsigned int>(p[1]) << 8) | p[2];
    }
  }
  return true;
}

// The sample textures of CompressesSampleTexturesLikeTheGoldenImage, 64 x 64
// texels of 0xAARRGGBB.
constexpr unsigned int kSampleSide = 64;

unsigned int makeArgb(unsigned int a, unsigned int r, unsigned int g, unsigned int b)
{
  return (a << 24) | (r << 16) | (g << 8) | b;
}

// Smooth gradients, in the colors and in the alpha, which the compressed
// formats approximate with colors between two endpoints.
std::vector<unsigned int> gradientsTexture()
{
  std::vector<unsigned int> texels;
  for (unsigned int y = 0; y < kSampleSide; y++) {
    for (unsigned int x = 0; x < kSampleSide; x++) {
      const unsigned int r = 255 * x / (kSampleSide - 1), g = 255 * y / (kSampleSide - 1);
      texels.push_back(makeArgb(255 * (x + y) / (2 * kSampleSide - 2), r, g, 255 - (r + g) / 2));
    }
  }
  return texels;
}

// Hard edges: a checkerboard in the top left quarter, rings elsewhere, and
// a disc that is opaque inside, half transparent at its edge and
// transparent outside.
std::vector<unsigned int> patternTexture()
{
  std::vector<unsigned int> texels;
  for (unsigned int y = 0; y < kSampleSide; y++) {
    for (unsigned int x = 0; x < kSampleSide; x++) {
      const int dx = static_cast<int>(2 * x + 1) - static_cast<int>(kSampleSide);
      const int dy = static_cast<int>(2 * y + 1) - static_cast<int>(kSampleSide);
      const int distance2 = (dx * dx + dy * dy) / 4;  // in texels squared
      int ring = 0;
      while ((ring + 1) * (ring + 1) * 16 <= distance2) ring++;  // 4 texels wide
      unsigned int color = (ring % 2) ? 0xFF8000 : 0x102080;
      if ((x < kSampleSide / 2) && (y < kSampleSide / 2)) color = ((x / 4 + y / 4) % 2) ? 0xFFFFFF : 0x000000;
      const unsigned int alpha = (distance2 < 24 * 24) ? 255 : (distance2 < 28 * 28) ? 128 : 0;
      texels.push_back((alpha << 24) | color);
    }
  }
  return texels;
}

// The compressor of the texus2 library in Glide, which applications get
// from grGetProcAddress.
typedef void(FX_CALL *TxImgQuantizeProc)(char *dst, char *src, int w, int h, FxU32 format, FxU32 dither);

// The sample textures, uncompressed and compressed by Glide with texus2,
// drawn point sampled at their size: the color, and below it the alpha as
// gray. The image is compared with the golden image
// golden/compressed_textures.png texel by texel.
//
// The compressed textures are in data/, as texus2 wrote them, since texus2
// computes them in floating point, so that they could differ between
// compilers and processors. With CSIM_UPDATE_GOLDEN set, the test compresses
// the textures again and writes them and the golden image.
TEST_F(GlideCsim, CompressesSampleTexturesLikeTheGoldenImage)
{
  if (boardIsBanshee()) GTEST_SKIP() << "A Banshee has no compressed textures";
  ASSERT_NO_FATAL_FAILURE(openWindow());
  setupTexturedTriangles();

  const std::vector<std::pair<const char *, std::vector<unsigned int>>> textures = {
      {"gradients", gradientsTexture()}, {"pattern", patternTexture()}};
  const std::vector<std::pair<const char *, GrTextureFormat_t>> formats = {{"argb8888", kTexFmtArgb8888},
                                                                {"fxt1", kTexFmtFxt1},
                                                                {"dxt1", kTexFmtDxt1},
                                                                {"dxt3", kTexFmtDxt3},
                                                                {"dxt5", kTexFmtDxt5}};
  // Through void (*)(), which GCC accepts for any function type.
  const auto quantize = reinterpret_cast<TxImgQuantizeProc>(
      reinterpret_cast<void (*)()>(grGetProcAddress(const_cast<char *>("txImgQuantize"))));
  if (updatingGolden()) {
    ASSERT_NE(quantize, nullptr) << "Glide has no texus2";
  }

  const CsimStats before = getStats();
  grBufferClear(0xFF000000, 0, 0xFFFF);
  FxU32 address = grTexMinAddress(GR_TMU0);
  for (std::size_t i = 0; i < textures.size(); i++) {
    for (std::size_t f = 0; f < formats.size(); f++) {
      const std::string name = std::string("compressed_") + textures[i].first + "_" + formats[f].first;
      SCOPED_TRACE(name);
      const std::vector<unsigned int> &texels = textures[i].second;
      std::vector<FxU8> data(reinterpret_cast<const FxU8 *>(texels.data()),
                             reinterpret_cast<const FxU8 *>(texels.data() + texels.size()));
      if (formats[f].second != kTexFmtArgb8888) {
        const std::string path = kDataDir + "/" + name + ".bin";
        if (updatingGolden()) {
          std::vector<FxU8> compressed(data.size());
          quantize(reinterpret_cast<char *>(compressed.data()), reinterpret_cast<char *>(data.data()),
                   static_cast<int>(kSampleSide), static_cast<int>(kSampleSide), formats[f].second, 0);
          GrTexInfo info = {GR_LOD_LOG2_64, GR_LOD_LOG2_64, GR_ASPECT_LOG2_1x1, formats[f].second, nullptr};
          compressed.resize(grTexTextureMemRequired(GR_MIPMAPLEVELMASK_BOTH, &info));
          ASSERT_TRUE(writeFile(path, compressed)) << "cannot write " << path;
        }
        ASSERT_TRUE(readFile(path, data)) << "cannot read " << path;
      }

      GrTexInfo info = {GR_LOD_LOG2_64, GR_LOD_LOG2_64, GR_ASPECT_LOG2_1x1, formats[f].second, data.data()};
      ASSERT_EQ(data.size(), grTexTextureMemRequired(GR_MIPMAPLEVELMASK_BOTH, &info));
      grTexDownloadMipMap(GR_TMU0, address, GR_MIPMAPLEVELMASK_BOTH, &info);
      grTexSource(GR_TMU0, address, GR_MIPMAPLEVELMASK_BOTH, &info);
      address += grTexTextureMemRequired(GR_MIPMAPLEVELMASK_BOTH, &info);

      const auto side = static_cast<float>(kSampleSide);
      const float x = side * static_cast<float>(f), y = 2 * side * static_cast<float>(i);
      showTextureColor();
      drawTexturedRect(x, y, x + side, y + side, 0.0f, 0.0f, 256.0f, 256.0f);
      showTextureAlpha();
      drawTexturedRect(x, y + side, x + side, y + 2 * side, 0.0f, 0.0f, 256.0f, 256.0f);
    }
  }
  grBufferSwap(1);
  grFinish();
  const CsimStats after = getStats();
  EXPECT_EQ(after.fifoErrors, before.fifoErrors);
  EXPECT_EQ(after.unsimulated, before.unsimulated);

  const SwappedImage image(0);
  ASSERT_TRUE(image.valid());
  const unsigned int width = kSampleSide * static_cast<unsigned int>(formats.size());
  const unsigned int height = 2 * kSampleSide * static_cast<unsigned int>(textures.size());
  std::vector<unsigned int> actual;
  for (unsigned int y = 0; y < height; y++) {
    for (unsigned int x = 0; x < width; x++) actual.push_back(image.at(x, y));
  }

  const std::string golden = kGoldenDir + "/compressed_textures.png";
  if (updatingGolden()) {
    EXPECT_TRUE(writePng(golden, width, height, actual)) << "cannot write " << golden;
    return;
  }
  unsigned int goldenWidth = 0, goldenHeight = 0;
  std::vector<unsigned int> expected;
  ASSERT_TRUE(readPng(golden, goldenWidth, goldenHeight, expected))
      << "cannot read " << golden << ", set CSIM_UPDATE_GOLDEN to write it";
  ASSERT_EQ(goldenWidth, width);
  ASSERT_EQ(goldenHeight, height);
  unsigned int different = 0;
  for (std::size_t i = 0; i < actual.size(); i++) different += (actual[i] != expected[i]);
  if (different != 0) {
    writePng("compressed_textures_actual.png", width, height, actual);
    ADD_FAILURE() << different << " pixels differ from " << golden
                  << ", the image is in compressed_textures_actual.png in the working directory";
  }
}

// The boards can be anywhere in the address space of 64-bit programs, so
// this fails if Glide passes board addresses through 32-bit variables.
TEST_F(GlideCsim, LocksTheFrameBufferInsideTheBoard)
{
  const FxU32 height = 480;
  const FxU32 pixel = 0x1234;

  ASSERT_NO_FATAL_FAILURE(openWindow());

  // Writes in the frame buffer format without the pixel pipeline go
  // directly into the color buffer.
  GrLfbInfo_t write;
  write.size = sizeof(write);
  ASSERT_TRUE(grLfbLock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_ANY,
                        GR_ORIGIN_UPPER_LEFT, FXFALSE, &write));
  ASSERT_TRUE(csimIsBoardMemory(write.lfbPtr, write.strideInBytes * height))
      << "write pointer " << write.lfbPtr;
  const bool is32Bit = (write.writeMode == GR_LFBWRITEMODE_8888);
  if (is32Bit) {
    *static_cast<FxU32 *>(write.lfbPtr) = pixel;
  } else {
    *static_cast<FxU16 *>(write.lfbPtr) = static_cast<FxU16>(pixel);
  }
  EXPECT_TRUE(grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER));

  GrLfbInfo_t read;
  read.size = sizeof(read);
  ASSERT_TRUE(grLfbLock(GR_LFB_READ_ONLY, GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_ANY,
                        GR_ORIGIN_UPPER_LEFT, FXFALSE, &read));
  ASSERT_TRUE(csimIsBoardMemory(read.lfbPtr, read.strideInBytes * height))
      << "read pointer " << read.lfbPtr;
  if (is32Bit) {
    EXPECT_EQ(*static_cast<const FxU32 *>(read.lfbPtr), pixel);
  } else {
    EXPECT_EQ(*static_cast<const FxU16 *>(read.lfbPtr), static_cast<FxU16>(pixel));
  }
  EXPECT_TRUE(grLfbUnlock(GR_LFB_READ_ONLY, GR_BUFFER_BACKBUFFER));

  // Writes through the pixel pipeline go to the 3D LFB space instead.
  GrLfbInfo_t pipeline;
  pipeline.size = sizeof(pipeline);
  ASSERT_TRUE(grLfbLock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_ANY,
                        GR_ORIGIN_UPPER_LEFT, FXTRUE, &pipeline));
  EXPECT_TRUE(csimIsBoardMemory(pipeline.lfbPtr, pipeline.strideInBytes * height))
      << "pixel pipeline pointer " << pipeline.lfbPtr;
  EXPECT_TRUE(grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER));
}

// The stride of the lock is the one of the color buffer, so the pixel of
// row y appears in row y of the swapped image.
TEST_F(GlideCsim, WritesPixelsThroughTheLockedFrameBuffer)
{
  ASSERT_NO_FATAL_FAILURE(openWindow());
  grBufferClear(0xFF000000, 0, 0xFFFF);

  GrLfbInfo_t write;
  write.size = sizeof(write);
  ASSERT_TRUE(grLfbLock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER, GR_LFBWRITEMODE_565,
                        GR_ORIGIN_UPPER_LEFT, FXFALSE, &write));
  ASSERT_EQ(write.writeMode, GR_LFBWRITEMODE_565);
  for (FxU32 y = 100; y < 110; y++) {
    auto *row = reinterpret_cast<FxU16 *>(static_cast<FxU8 *>(write.lfbPtr) + y * write.strideInBytes);
    for (FxU32 x = 200; x < 220; x++) row[x] = 0xF800;
  }
  EXPECT_TRUE(grLfbUnlock(GR_LFB_WRITE_ONLY, GR_BUFFER_BACKBUFFER));
  grBufferSwap(1);
  grFinish();

  const SwappedImage image(0);
  ASSERT_TRUE(image.valid());
  EXPECT_EQ(image.count(0xFFFF0000), 10u * 20u);
  EXPECT_EQ(image.at(200, 100), 0xFFFF0000u);
  EXPECT_EQ(image.at(219, 109), 0xFFFF0000u);
}

// grLfbWriteRegion writes through the 3D LFB, which converts the source
// format into the one of the color buffer; grLfbReadRegion reads it back.
TEST_F(GlideCsim, WritesRegionsThroughThe3dLfb)
{
  ASSERT_NO_FATAL_FAILURE(openWindow());
  grDitherMode(GR_DITHER_DISABLE);
  grBufferClear(0xFF000000, 0, 0xFFFF);

  const CsimStats before = getStats();
  std::vector<FxU16> green(16 * 8, 0x07E0);
  EXPECT_TRUE(grLfbWriteRegion(GR_BUFFER_BACKBUFFER, 100, 50, GR_LFB_SRC_FMT_565, 16, 8, FXFALSE,
                               16 * sizeof(FxU16), green.data()));
  std::vector<FxU32> blue(8 * 4, 0x000000FF);
  EXPECT_TRUE(grLfbWriteRegion(GR_BUFFER_BACKBUFFER, 300, 200, GR_LFB_SRC_FMT_888, 8, 4, FXFALSE,
                               8 * sizeof(FxU32), blue.data()));
  std::vector<FxU16> readBack(16 * 8, 0);
  EXPECT_TRUE(grLfbReadRegion(GR_BUFFER_BACKBUFFER, 100, 50, 16, 8, 16 * sizeof(FxU16),
                              readBack.data()));
  grBufferSwap(1);
  grFinish();
  const CsimStats after = getStats();

  EXPECT_EQ(after.unsimulated, before.unsimulated);
  EXPECT_EQ(readBack, green);
  const SwappedImage image(0);
  ASSERT_TRUE(image.valid());
  EXPECT_EQ(image.count(0xFF00FF00), 16u * 8u);
  EXPECT_EQ(image.at(100, 50), 0xFF00FF00u);
  EXPECT_EQ(image.at(115, 57), 0xFF00FF00u);
  EXPECT_EQ(image.count(0xFF0000FF), 8u * 4u);
  EXPECT_EQ(image.at(307, 203), 0xFF0000FFu);
}

}  // namespace
