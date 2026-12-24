// What the cartridge keeps: in the core while a game runs, and in a file that is always whole.
#pragma once

#include "common.h"

namespace pogue::save {

// The files with a game's saves, below the data folder; those that are there
std::vector<std::string> Files(const std::string& id);
fs::path Folder(const std::string& id);

// One copy at a time plays a game with a data folder. Held until the program ends
bool Lock(const fs::path& folder);
// This program is ending: another start waits for it, rather than say that the game is running. For signal handlers too
void Ending();
int LockFile();
// What was saved before, for the console; false: it can't be read
bool Read(std::vector<uint8_t>* data);

// The game has written to it. Called by the core
void Changed();
// Each frame: writes the file once the game is done, half a second after its last write
void Update();
// Whether the game isn't in the middle of saving
bool Quiet();
// Now. False: it can't be written
bool Flush();
// From a signal handler, or a copy of the program made there
void WriteInCrash();
// For tests: a disk that no longer answers
void Hang();

} // namespace pogue::save
