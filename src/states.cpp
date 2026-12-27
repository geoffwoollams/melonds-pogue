#include "states.h"

#include "console.h"
#include "save.h"
#include "watch.h"

#include <miniz.h>
#include <sys/stat.h>

#include <chrono>
#include <cstring>
#include <exception>
#include <future>

namespace pogue::states {

namespace {

// Ahead of the core's own state, compressed
struct Header
{
  char mark[8] = {'N', 'D', 'S', 'P', 'O', 'G', 'U', 'E'};
  uint32_t version = 1;
  uint32_t size = 0;
};
constexpr size_t MOST = 256u << 20;

fs::path s_folder;
std::future<bool> s_writing;
int s_slot;
fs::path File(int slot) { return s_folder / ("slot" + std::to_string(slot + 1) + ".state"); }

bool Write(const fs::path& path, const std::vector<uint8_t>& state)
{
  Header header;
  header.size = uint32_t(state.size());
  mz_ulong size = mz_compressBound(mz_ulong(state.size()));
  std::vector<uint8_t> file(sizeof header + size);
  if (mz_compress2(file.data() + sizeof header, &size, state.data(), mz_ulong(state.size()), MZ_BEST_SPEED) != MZ_OK) return false;
  std::memcpy(file.data(), &header, sizeof header);
  return WriteFile(path, file.data(), sizeof header + size);
}

} // namespace

void Open(const fs::path& folder) { s_folder = folder; }

bool Save(int slot)
{
  std::vector<uint8_t> state = console::SaveState();
  if (state.empty() || s_writing.valid()) return false;
  s_slot = slot;
  watch::Keep(true);
  try
  {
    s_writing = std::async(std::launch::async, [path = File(slot), state = std::move(state)] {
      const struct Kept
      {
        ~Kept() { watch::Keep(false); }
      } kept;
      try
      {
        return Write(path, state);
      }
      catch (const std::exception&) // no memory left
      {
        return false;
      }
    });
  }
  catch (const std::exception&) // no more threads
  {
    watch::Keep(false);
    return false;
  }
  return true;
}

bool Writing() { return s_writing.valid(); }

void Wait()
{
  if (s_writing.valid()) s_writing.wait();
}

std::optional<Done> Written(bool wait)
{
  if (!s_writing.valid() || (!wait && s_writing.wait_for(std::chrono::seconds(0)) != std::future_status::ready)) return {};
  return Done{s_slot, s_writing.get()};
}

bool Load(int slot)
{
  const auto file = ReadFile(File(slot), MOST);
  Header header;
  const Header right;
  if (!file || file->size() < sizeof header) return false;
  std::memcpy(&header, file->data(), sizeof header);
  if (std::memcmp(header.mark, right.mark, sizeof header.mark) || header.version != right.version || header.size > MOST) return false;
  std::vector<uint8_t> state(header.size);
  mz_ulong size = header.size;
  if (mz_uncompress(state.data(), &size, file->data() + sizeof header, mz_ulong(file->size() - sizeof header)) != MZ_OK ||
      size != header.size)
    return false;
  // Should the core stop half way, the game goes on from where it was
  std::vector<uint8_t> now = console::SaveState();
  if (now.empty() || !save::Flush()) return false;
  if (console::LoadState(state)) return true;
  console::LoadState(now);
  return false;
}

int64_t Time(int slot)
{
  struct stat info;
  return stat(File(slot).c_str(), &info) == 0 ? int64_t(info.st_mtime) : 0;
}

} // namespace pogue::states
