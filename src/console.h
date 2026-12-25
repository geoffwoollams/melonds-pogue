// The console: melonDS's core, with a cartridge in it.
#pragma once

#include "common.h"

#include <array>

namespace pogue {

struct Game;

namespace console {

constexpr int WIDTH = 256, HEIGHT = 192; // of each screen

// The buttons' bits, as the console has them
enum Button { A, B, SELECT, START, RIGHT, LEFT, UP, DOWN, R, L, X, Y, BUTTONS };

struct Held
{
  uint16_t buttons = 0;
  bool touched = false;
  int x = 0, y = 0; // on the lower screen
};

struct Start
{
  Game* game = nullptr; // its data goes to the console
  std::string player;   // the name in the console's settings: 10 letters
  std::string language; // two letters
  std::array<uint8_t, 6> address{}; // of its wireless, unlike any other's
  int birth_month = 1, birth_day = 1, colour = 0;
  bool hardware = false; // the graphics card draws
  bool recompiler = true;
  int scale = 1;
  bool rumble = false;
  fs::path sdcard; // homebrew's
  std::vector<uint8_t> save;
};

bool Load(Start start);
void Unload();
bool Loaded();
void RunFrame(const Held& held);
double Rate(); // frames a second
void SetScale(int scale); // of the graphics card's picture

// The picture: either the graphics card's, as an array of two textures (0 is the upper screen), or 256 x 192 dots in memory each
struct Picture
{
  unsigned texture = 0;
  int width = WIDTH, height = HEIGHT; // of a screen in it
  const uint32_t *upper = nullptr, *lower = nullptr;
};
Picture GetPicture();
// Whether the upper screen is the one the game draws with its better half: where most games have the action
bool UpperIsMain();

void SetLid(bool closed);
bool LidClosed();
// The clock is the computer's
void SetClock();

std::vector<uint8_t> SaveState();
bool LoadState(std::vector<uint8_t>& state);

// What the cartridge keeps
const uint8_t* Save(size_t* size);
bool HasStopped(); // the game turned the console off

} // namespace console
} // namespace pogue
