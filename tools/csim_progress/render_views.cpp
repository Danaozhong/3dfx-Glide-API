// Draws the same views of LibreQuake maps with the Quake scene of
// examples/quake, on the simulated board, to compare the versions of the
// chip simulator, see render_version.sh.
//
//   render_views <maps> <prefix> [gouraud | one-tmu | two-tmus]
//
// Reads lq_e0m6.bsp, lq_e0m1.bsp, lq_e0m8.bsp and palette.lmp from the
// directory <maps>, and writes <prefix>temple.png, <prefix>tech_base.png and
// <prefix>hell.png, drawn with the detail of quake::Detail that the
// simulator can draw, two-tmus if not given. The images come from the simulator itself
// (csimGetSwappedImage), which every version of it has, not from reading the
// frame buffer through Glide.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include <glide.h>
#include <csimstats.h>

#include "bsp.h"
#include "quake_scene.h"

namespace {

struct View {
  const char *name;
  const char *map;
  std::size_t camera;  // the intermission is 0, the start 1
};

const View kViews[] = {
    {"temple", "lq_e0m6.bsp", 0},
    {"tech_base", "lq_e0m1.bsp", 0},
    {"hell", "lq_e0m8.bsp", 1},
};

std::uint32_t crc32(const unsigned char *data, std::size_t size, std::uint32_t crc = 0)
{
  crc = ~crc;
  for (std::size_t i = 0; i < size; i++) {
    crc ^= data[i];
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
  }
  return ~crc;
}

void put32(std::vector<unsigned char> &out, std::uint32_t v)
{
  for (int shift = 24; shift >= 0; shift -= 8) out.push_back(static_cast<unsigned char>(v >> shift));
}

void chunk(std::vector<unsigned char> &out, const char *type, const std::vector<unsigned char> &data)
{
  put32(out, static_cast<std::uint32_t>(data.size()));
  std::vector<unsigned char> body(type, type + 4);
  body.insert(body.end(), data.begin(), data.end());
  out.insert(out.end(), body.begin(), body.end());
  put32(out, crc32(body.data(), body.size()));
}

// An RGB PNG of 0xAARRGGBB pixels, with uncompressed deflate blocks.
bool writePng(const std::string &name, const CsimImage &image)
{
  std::vector<unsigned char> raw;
  for (unsigned int y = 0; y < image.height; y++) {
    raw.push_back(0);  // no filter
    for (unsigned int x = 0; x < image.width; x++) {
      const unsigned int p = image.pixels[y * image.width + x];
      raw.push_back(static_cast<unsigned char>(p >> 16));
      raw.push_back(static_cast<unsigned char>(p >> 8));
      raw.push_back(static_cast<unsigned char>(p));
    }
  }
  std::vector<unsigned char> zlib = {0x78, 0x01};
  std::uint32_t a = 1, b = 0;
  for (unsigned char c : raw) {
    a = (a + c) % 65521;
    b = (b + a) % 65521;
  }
  for (std::size_t pos = 0; pos < raw.size();) {
    const std::size_t len = std::min<std::size_t>(raw.size() - pos, 65535);
    const bool last = pos + len == raw.size();
    zlib.insert(zlib.end(), {static_cast<unsigned char>(last ? 1 : 0), static_cast<unsigned char>(len),
                             static_cast<unsigned char>(len >> 8), static_cast<unsigned char>(~len),
                             static_cast<unsigned char>(~len >> 8)});
    zlib.insert(zlib.end(), raw.begin() + static_cast<std::ptrdiff_t>(pos),
                raw.begin() + static_cast<std::ptrdiff_t>(pos + len));
    pos += len;
  }
  put32(zlib, (b << 16) | a);

  std::vector<unsigned char> header;
  put32(header, image.width);
  put32(header, image.height);
  header.insert(header.end(), {8, 2, 0, 0, 0});  // 8-bit RGB
  std::vector<unsigned char> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
  chunk(png, "IHDR", header);
  chunk(png, "IDAT", zlib);
  chunk(png, "IEND", {});

  std::FILE *file = std::fopen(name.c_str(), "wb");
  if (file == nullptr) return false;
  const bool ok = std::fwrite(png.data(), 1, png.size(), file) == png.size();
  return (std::fclose(file) == 0) && ok;
}

}  // namespace

int main(int argc, char **argv)
{
  const std::string level = (argc == 4) ? argv[3] : "two-tmus";
  quake::Detail detail = quake::Detail::kTwoTmus;
  if (level == "gouraud") {
    detail = quake::Detail::kGouraud;
  } else if (level == "one-tmu") {
    detail = quake::Detail::kOneTmu;
  } else if (level != "two-tmus") {
    argc = 0;
  }
  if (argc != 3 && argc != 4) {
    std::fprintf(stderr, "usage: %s <maps> <prefix> [gouraud | one-tmu | two-tmus]\n", argv[0]);
    return 2;
  }
  const std::string maps = argv[1], prefix = argv[2];
  quake::Palette palette;
  std::string error;
  if (!quake::loadPalette(maps + "/palette.lmp", palette, error)) {
    std::fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }

  grGlideInit();
  grSstSelect(0);
  const GrContext_t context =
      grSstWinOpen(0, GR_RESOLUTION_640x480, GR_REFRESH_60Hz, GR_COLORFORMAT_ARGB, GR_ORIGIN_UPPER_LEFT, 2, 1);
  if (context == 0) {
    std::fprintf(stderr, "grSstWinOpen failed\n");
    grGlideShutdown();
    return 1;
  }

  int status = 0;
  for (const View &view : kViews) {
    quake::Map map;
    quake::Scene scene;
    if (!map.load(maps + "/" + view.map, error) || !scene.load(map, palette, error, detail)) {
      std::fprintf(stderr, "%s: %s\n", view.map, error.c_str());
      status = 1;
      continue;
    }
    if (view.camera >= map.cameras.size()) {
      std::fprintf(stderr, "%s has no camera %u\n", view.map, static_cast<unsigned int>(view.camera));
      status = 1;
      continue;
    }
    CsimStats before, after;
    csimGetStats(&before);
    scene.draw(map.cameras[view.camera], 640.0f, 480.0f);
    grBufferSwap(1);
    grFinish();
    csimGetStats(&after);

    CsimImage image;
    const std::string name = prefix + view.name + ".png";
    if (csimGetSwappedImage(0, &image) == 0 || !writePng(name, image)) {
      std::fprintf(stderr, "could not write %s\n", name.c_str());
      status = 1;
      continue;
    }
    std::printf("%s: %u triangles, %u unsimulated commands or pixels\n", name.c_str(), scene.trianglesDrawn(),
                after.unsimulated - before.unsimulated);
  }

  grSstWinClose(context);
  grGlideShutdown();
  return status;
}
