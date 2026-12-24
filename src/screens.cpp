#include "screens.h"

#include "console.h"

#include <algorithm>
#include <cmath>

namespace pogue::screens {

const char* const NAMES[LAYOUTS] = {"auto", "above", "beside", "large", "windows"};

namespace {

constexpr double WIDTH = console::WIDTH, HEIGHT = console::HEIGHT;
constexpr double SMALLEST = 0.32; // the small screen beside a large one, as a part of it

Rect Put(double x, double y, double scale)
{
  return {int(std::lround(x)), int(std::lround(y)), int(std::lround(WIDTH * scale)), int(std::lround(HEIGHT * scale))};
}

Places InOrder(const Rect& one, const Rect& two, int first) { return first ? Places{two, one} : Places{one, two}; }

double FitAbove(const Rect& area, int gap) { return std::min(area.width / WIDTH, area.height / (2 * HEIGHT + gap)); }
double FitBeside(const Rect& area, int gap) { return std::min(area.width / (2 * WIDTH + gap), area.height / HEIGHT); }

Places Large(const Rect& area, int gap, int first)
{
  const double w = area.width, h = area.height;
  const double beside = std::min(w / (WIDTH * (1 + SMALLEST) + gap), h / HEIGHT), below = std::min(w / WIDTH, h / (HEIGHT * (1 + SMALLEST) + gap));
  if (beside >= below)
  {
    const double space = gap * beside, small = std::min((w - WIDTH * beside - space) / WIDTH, beside);
    const double x = area.x + (w - WIDTH * (beside + small) - space) / 2, y = area.y + (h - HEIGHT * beside) / 2;
    return InOrder(Put(x, y, beside), Put(x + WIDTH * beside + space, y + HEIGHT * (beside - small), small), first);
  }
  const double space = gap * below, small = std::min((h - HEIGHT * below - space) / HEIGHT, below);
  const double x = area.x + (w - WIDTH * below) / 2, y = area.y + (h - HEIGHT * (below + small) - space) / 2;
  return InOrder(Put(x, y, below), Put(x + WIDTH * (below - small) / 2, y + HEIGHT * below + space, small), first);
}

} // namespace

Places Arrange(Layout layout, const Rect& area, int gap, int first)
{
  if (area.width <= 0 || area.height <= 0) return {};
  if (layout == LARGE) return Large(area, gap, first);
  if (layout == WINDOWS)
  {
    const double scale = std::min(area.width / WIDTH, area.height / HEIGHT);
    const Rect one = Put(area.x + (area.width - WIDTH * scale) / 2, area.y + (area.height - HEIGHT * scale) / 2, scale);
    return InOrder(one, {}, first);
  }
  const double above = FitAbove(area, gap), beside = FitBeside(area, gap);
  if (layout == ABOVE || (layout == AUTO && above >= beside))
  {
    const double x = area.x + (area.width - WIDTH * above) / 2, y = area.y + (area.height - (2 * HEIGHT + gap) * above) / 2;
    return InOrder(Put(x, y, above), Put(x, y + (HEIGHT + gap) * above, above), first);
  }
  const double x = area.x + (area.width - (2 * WIDTH + gap) * beside) / 2, y = area.y + (area.height - HEIGHT * beside) / 2;
  return InOrder(Put(x, y, beside), Put(x + (WIDTH + gap) * beside, y, beside), first);
}

Places Other(const Rect& area, int first) { return Arrange(WINDOWS, area, 0, !first); }

int Scale(const Places& places) { return int(std::ceil(std::max(places.upper.width, places.lower.width) / WIDTH - 0.02)); }

} // namespace pogue::screens
