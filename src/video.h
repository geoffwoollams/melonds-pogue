// The windows, and drawing the console's two screens in them, with OpenGL.
#pragma once

#include "screens.h"

#include <functional>

#include <SDL3/SDL.h>

namespace pogue::video {

using screens::Rect;

// Makes the window; `flags` are added to its own. Returns false if there can't be one, or no OpenGL.
// With POGUE_WINDOW_PARENT it is inside that window of another program, which decides its place and size: `windowed` means nothing then.
// `aspect` is the picture's shape, for a window's size
bool Open(const std::string& title, bool windowed, double aspect, SDL_WindowFlags flags);
void Close();
SDL_Window* Window();
bool Inside();
// Whether the window was destroyed from outside. SDL can't take it down any more, so SDL_Quit has to be left out
bool Gone();
// Whether a graphics card draws, not the processor pretending to be one
bool Accelerated();
const std::string& Card();

// A second window on another monitor, which is closed and goes to full screen with the first; false if there is no other monitor
bool OpenOther(const std::string& title);
void CloseOther();
SDL_Window* Other();
// Whether there is a monitor for it
bool OtherFits();

struct Pointer
{
  bool shown = false, pressed = false;
  double x = 0, y = 0; // on the lower screen
};

// Draws the console's picture in the first window, and black around it. `over` draws more into the window after that: OpenGL's state
// is taken over from the core and given back once for all of it. `first` is called where the driver is, for tests
void Draw(const screens::Places& places, const Pointer& pointer, const std::function<void()>& first, const std::function<void()>& over);
void DrawNumber(const Rect& where, int number); // for `over`
// The second window, whole
void DrawOther(const screens::Places& places, const Pointer& pointer);
bool SaveScreenshot(const screens::Places& places, const fs::path& path);
// Everything in a window, for tests
bool SaveWindow(const fs::path& path);
bool SaveOther(const screens::Places& places, const Pointer& pointer, const fs::path& path);
void Show();
// Every how many of the display's frames; 0: at once
void SetVsync(int frames);
// The display's frames a second, or 0
double DisplayRate();

} // namespace pogue::video
