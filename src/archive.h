// A game inside a .zip or .7z.
#pragma once

#include "common.h"

#include <functional>
#include <memory>

namespace pogue::archive {

// Memory that isn't cleared first, as a game can be large
struct Bytes
{
  std::unique_ptr<uint8_t[]> data;
  size_t size = 0;
};

constexpr size_t MOST = 512u << 20; // the largest cartridge there is

// Whether the file begins like one
bool Is(const fs::path& path);
// The one file in it whose name `wanted` agrees to. `problem` is none, or: "damaged", "several-games", "missing"
struct Found
{
  std::string name, problem;
  Bytes data;
};
Found Read(const fs::path& path, const std::function<bool(const std::string& name)>& wanted);

} // namespace pogue::archive
