// Cartridges' files: what they are, from their headers.
#pragma once

#include "archive.h"
#include "common.h"

namespace pogue {

struct Problem
{
  std::string code, message;
};

struct Game
{
  std::string path;                                       // of the file, or the archive it is in
  std::string name, id, region;                           // TSTE; homebrew's is its title and a sum of its program
  std::vector<std::pair<std::string, std::string>> names; // language, name
  std::vector<uint8_t> icon;                              // 32 x 32, red green blue alpha
  bool homebrew = false;
  archive::Bytes data; // all of it, for playing
};

// `whole`: with its data
std::optional<Game> ReadGame(const fs::path& path, bool whole, Problem* problem);
// The games at a path: a file, or a folder with them anywhere in it
std::vector<Game> FindGames(const std::string& path, Problem* problem);
// The only one there, whole
std::optional<Game> FindGame(const std::string& path, Problem* problem);
int PrintGames(const std::string& path, const std::string& icons);
int PrintSaves(const std::string& path);

} // namespace pogue
