// Where the two screens go in the window, or in two.
#pragma once

#include "common.h"

namespace pogue::screens {

struct Rect
{
  int x = 0, y = 0, width = 0, height = 0;
};

enum Layout { AUTO, ABOVE, BESIDE, LARGE, WINDOWS, LAYOUTS };
extern const char* const NAMES[LAYOUTS]; // of the setting's values

struct Places
{
  Rect upper, lower; // no width: not here
};

// In a window with `area` for the picture. `first`: which screen is the large one, and which is on the left or in the main window:
// 0 the upper, 1 the lower. `gap` is in the console's own dots
Places Arrange(Layout layout, const Rect& area, int gap, int first);
// The other window's
Places Other(const Rect& area, int first);
// How many times the console's own size the largest screen is, rounded up
int Scale(const Places& places);

} // namespace pogue::screens
