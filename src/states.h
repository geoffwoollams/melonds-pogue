// Saved states: a file for each slot.
#pragma once

#include "common.h"

namespace pogue::states {

constexpr int SLOTS = 10;

void Open(const fs::path& folder);

// Of the game as it is now; its file is written on a thread of its own, as that takes longer than a frame. One at a time: Written says
// when it is done. False: there is no state to write
bool Save(int slot);
bool Writing();
void Wait();
// The one that was written since, once; `wait` for it if there is one
struct Done
{
  int slot;
  bool worked;
};
std::optional<Done> Written(bool wait);
bool Load(int slot);
// When it was saved, in seconds since 1970; 0: never
int64_t Time(int slot);

} // namespace pogue::states
