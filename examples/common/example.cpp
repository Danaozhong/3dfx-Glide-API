#include "example.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <conio.h>
#include <windows.h>
#else
#include <sys/select.h>
#include <unistd.h>
#endif

#ifdef EXAMPLE_CSIM
#include <csimstats.h>
#endif

namespace example {

namespace {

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

}  // namespace

// An RGB PNG, with uncompressed deflate blocks.
bool writePng(const std::string &name, const unsigned int *pixels, int width, int height)
{
  std::vector<unsigned char> raw;
  for (int y = 0; y < height; y++) {
    raw.push_back(0);  // no filter
    for (int x = 0; x < width; x++) {
      const unsigned int p = pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)];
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
  for (std::size_t pos = 0; pos < raw.size() || pos == 0;) {
    const std::size_t len = std::min<std::size_t>(raw.size() - pos, 65535);
    const bool last = pos + len == raw.size();
    zlib.push_back(last ? 1 : 0);
    zlib.push_back(static_cast<unsigned char>(len));
    zlib.push_back(static_cast<unsigned char>(len >> 8));
    zlib.push_back(static_cast<unsigned char>(~len));
    zlib.push_back(static_cast<unsigned char>(~len >> 8));
    zlib.insert(zlib.end(), raw.begin() + static_cast<std::ptrdiff_t>(pos),
                raw.begin() + static_cast<std::ptrdiff_t>(pos + len));
    pos += len;
    if (last) break;
  }
  put32(zlib, (b << 16) | a);

  std::vector<unsigned char> header;
  put32(header, static_cast<std::uint32_t>(width));
  put32(header, static_cast<std::uint32_t>(height));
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

Window::Window(const char *title, int width, int height)
{
#ifdef _WIN32
#ifdef EXAMPLE_CSIM
  const DWORD style = WS_POPUP;
#else
  const DWORD style = WS_POPUP | WS_VISIBLE;
#endif
  HWND hwnd = CreateWindowExA(0, "STATIC", title, style, 0, 0, width, height, NULL, NULL,
                              GetModuleHandleA(NULL), NULL);
  handle_ = static_cast<FxU32>(reinterpret_cast<std::uintptr_t>(hwnd));
#else
  (void)title;
  (void)width;
  (void)height;
#endif
}

Window::~Window()
{
#ifdef _WIN32
  if (handle_ != 0) DestroyWindow(reinterpret_cast<HWND>(static_cast<std::uintptr_t>(handle_)));
#endif
}

Keyboard::Keyboard()
{
#ifndef _WIN32
  if (isatty(STDIN_FILENO) && (tcgetattr(STDIN_FILENO, &saved_) == 0)) {
    termios unbuffered = saved_;
    unbuffered.c_lflag &= ~ICANON;
    tcsetattr(STDIN_FILENO, TCSANOW, &unbuffered);
    console_ = true;
  }
#endif
}

Keyboard::~Keyboard()
{
#ifndef _WIN32
  if (console_) tcsetattr(STDIN_FILENO, TCSANOW, &saved_);
#endif
}

bool Keyboard::pressed()
{
#ifdef _WIN32
  // On hardware, the window of the program has the focus, not the console.
  if (_kbhit()) {
    _getch();
    return true;
  }
  return (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
#else
  if (!console_) return false;
  fd_set keys;
  FD_ZERO(&keys);
  FD_SET(STDIN_FILENO, &keys);
  timeval noWait = {0, 0};
  if (select(STDIN_FILENO + 1, &keys, nullptr, nullptr, &noWait) <= 0) return false;
  char key;
  return read(STDIN_FILENO, &key, 1) == 1;
#endif
}

bool displayOpen()
{
#ifdef EXAMPLE_CSIM
  return csimWindowIsOpen() != 0;
#else
  return true;  // the monitor of the board
#endif
}

void showFrame()
{
  grBufferSwap(1);
  grFinish();
#ifdef _WIN32
  MSG msg;
  while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }
#endif
}

bool saveFrame(const std::string &prefix, int frame, int width, int height)
{
  char number[16];
  std::snprintf(number, sizeof(number), "%03d", frame);
  const std::string name = prefix + number + ".png";

  std::vector<FxU16> pixels(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
  bool ok = grLfbReadRegion(GR_BUFFER_BACKBUFFER, 0, 0, static_cast<FxU32>(width), static_cast<FxU32>(height),
                            static_cast<FxU32>(width) * sizeof(FxU16), pixels.data()) != FXFALSE;
  if (ok) {
    std::vector<unsigned int> argb(pixels.size());
    for (std::size_t i = 0; i < pixels.size(); i++) {
      const unsigned int r = (pixels[i] >> 11) & 0x1F, g = (pixels[i] >> 5) & 0x3F, b = pixels[i] & 0x1F;
      argb[i] = 0xFF000000 | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
    }
    ok = writePng(name, argb.data(), width, height);
  }
  if (!ok) {
    std::fprintf(stderr, "could not write %s\n", name.c_str());
    return false;
  }
  std::printf("%s\n", name.c_str());
  return true;
}

void warnAboutUnsimulated()
{
#ifdef EXAMPLE_CSIM
  CsimStats stats;
  csimGetStats(&stats);
  if (stats.unsimulated != 0) {
    std::fprintf(stderr, "warning: %u commands or pixels needed unsimulated features\n", stats.unsimulated);
  }
#endif
}

}  // namespace example
