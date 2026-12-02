// What the example programs share: the window Glide needs on Windows, the
// keys typed into the console, showing frames and saving them as images.
#ifndef GLIDE_EXAMPLE_H
#define GLIDE_EXAMPLE_H

#include <string>

#include <glide.h>

#ifndef _WIN32
#include <termios.h>
#endif

namespace example {

// A window for grSstWinOpen on Windows: on a Voodoo the full screen window
// that has the focus, on the simulator never shown. Elsewhere Glide takes 0.
class Window {
public:
  Window(const char *title, int width, int height);
  ~Window();
  Window(const Window &) = delete;
  Window &operator=(const Window &) = delete;

  // Glide takes window handles as FxU32, Windows keeps them in 32 bits for
  // that reason, also in 64-bit programs.
  FxU32 handle() const { return handle_; }

private:
  FxU32 handle_ = 0;
};

// The keys typed into the console, without waiting for Enter.
class Keyboard {
public:
  Keyboard();
  ~Keyboard();
  Keyboard(const Keyboard &) = delete;
  Keyboard &operator=(const Keyboard &) = delete;

  // Whether a key was pressed since the last call, on Windows also Esc.
  bool pressed();

private:
#ifndef _WIN32
  termios saved_ = {};
  bool console_ = false;
#endif
};

// False once the frames cannot be seen any more: the window of the
// simulator was closed.
bool displayOpen();

// Swaps the buffers and waits for the frame, and keeps the window of the
// program responsive on Windows.
void showFrame();

// Writes 0xAARRGGBB pixels, top row first, to an RGB PNG file.
bool writePng(const std::string &name, const unsigned int *pixels, int width, int height);

// Writes the back buffer, RGB 565, to <prefix><frame>.png, with the frame
// number in 3 digits. Call it before showFrame: the simulator does not read
// the front buffer back.
bool saveFrame(const std::string &prefix, int frame, int width, int height);

// On the simulator, warns on stderr if commands or pixels needed features
// that it does not simulate.
void warnAboutUnsimulated();

}  // namespace example

#endif  // GLIDE_EXAMPLE_H
