// Controllers, the keyboard, the mouse and a touch screen as the console's buttons and its pen.
#pragma once

#include "common.h"

#include <pogue_overlay_sdl3.h>

#include <SDL3/SDL.h>

namespace pogue {

// --player's DEVICE=N. Returns whether it makes sense
bool AddPlayer(const std::string& value);
// --only-players: devices that --player doesn't name are nobody's
void OnlyPlayers();
int PrintControllers();

namespace input {

// What the player does in one frame
struct Held
{
  uint16_t buttons = 0; // console::Button
  bool touched = false;
  double x = 0, y = 0;  // the pen on the lower screen
  bool blows = false;
  bool pointer = false; // show where the pen is: it is moved by a stick
};

// The dot on the lower screen at a place in a window. `clamp`: the nearest one if it is beside it, else false
using Finder = bool (*)(SDL_WindowID window, float x, float y, bool clamp, double* dot_x, double* dot_y);

// Before SDL starts
void Prepare();
// After that, and before SDL looks for controllers. The helper has SDL keep to those that are this copy's now
void Share(PogueOverlaySDL3* helper);
void Open(Finder finder);
void Close();

void Event(const SDL_Event& event);
// Whether an event is this copy's: with --only-players those of other devices aren't, for the game or the menu.
// The mouse and a touch screen belong to the keyboard
bool Ours(const SDL_Event& event);
bool HasKeyboard();
// The menu has the input: nothing is held, and nothing shakes
void LetGo();
// The game has it again: the sticks are where they are
void TakeUp();

// Once for each frame, as the sticks move the pen on
Held Next();
const Held& Last();
// Whether the buttons for these were pressed since it was asked
bool WantsSwap();
bool WantsLid();

// The Rumble Pak shakes for that many milliseconds
void Rumble(unsigned length);

} // namespace input
} // namespace pogue
