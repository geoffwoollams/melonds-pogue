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
using Wanted = std::function<bool(const std::string& name)>;
// The one file in it whose name `wanted` agrees to. `problem` is none, or: "damaged", "several-games", "missing"
struct Found
{
  std::string name, problem;
  Bytes data;
};
Found Read(const fs::path& path, const Wanted& wanted);

// The same file without all of it: only as much is unpacked as `read` is asked for, from its beginning on, so damage after that isn't
// found. `read` gives a part, or less at the file's end. Returns the problem
using Part = std::function<std::vector<uint8_t>(size_t at, size_t length)>;
using Look = std::function<void(const std::string& name, size_t size, const Part& read)>;
std::string LookInside(const fs::path& path, const Wanted& wanted, const Look& look);

} // namespace pogue::archive
