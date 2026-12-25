#include "save.h"

#include "console.h"

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <future>
#include <thread>

namespace pogue::save {

namespace {

constexpr int QUIET = 30;               // frames without a write: the game is done
constexpr size_t MOST = 64u << 20;      // of any cartridge
constexpr int LONGEST_END = 30'000;     // milliseconds: a slow disk has that long to take what an ending game writes
constexpr const char* NAMES[] = {"game.sav", "sdcard.img", "sdcard.img.idx"};

fs::path s_file;
std::string s_path, s_draft;
int s_lock = -1;
bool s_changed, s_flushing; // since the file was written
int s_quiet = QUIET;
std::future<bool> s_writing;
std::vector<uint8_t> s_being_written;
std::atomic<bool> s_hang;

bool Finish()
{
  if (!s_writing.valid() || s_writing.get()) return true;
  Log("error the save %s can't be written", s_path.c_str());
  s_changed = true;
  return false;
}

// On a thread of its own, as a disk can take longer than a frame
void Write()
{
  size_t size;
  const uint8_t* data = console::Save(&size);
  s_changed = false;
  if (!data || !size) return;
  s_being_written.assign(data, data + size);
  s_writing = std::async(std::launch::async, [] {
    while (s_hang) sleep(1);
    return WriteFile(s_file, s_being_written.data(), s_being_written.size());
  });
}

} // namespace

fs::path Folder(const std::string& id) { return DataFolder() / "saves" / id; }

std::vector<std::string> Files(const std::string& id)
{
  std::vector<std::string> files;
  std::error_code error;
  for (const char* name : NAMES)
    if (fs::exists(Folder(id) / name, error)) files.push_back("saves/" + id + "/" + name);
  return files;
}

bool Lock(const fs::path& folder)
{
  s_file = folder / NAMES[0];
  s_path = s_file.string(), s_draft = s_path + ".crash";
  s_lock = open(folder.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  if (s_lock < 0) return false;
  // Alone it is a game that runs; shared, one that ends
  for (int waited = 0; flock(s_lock, LOCK_EX | LOCK_NB); waited += 20)
  {
    if (errno != EWOULDBLOCK || waited >= LONGEST_END || flock(s_lock, LOCK_SH | LOCK_NB)) return false;
    flock(s_lock, LOCK_UN);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return true;
}

void Ending()
{
  const int error = errno;
  if (s_lock >= 0) flock(s_lock, LOCK_SH | LOCK_NB);
  errno = error;
}

int LockFile() { return s_lock; }

bool Read(std::vector<uint8_t>* data)
{
  std::error_code error;
  if (!fs::exists(s_file, error)) return !error;
  auto file = ReadFile(s_file, MOST);
  if (file && !file->empty())
  {
    *data = std::move(*file);
    return true;
  }
  if (!file && access(s_path.c_str(), R_OK)) return false;
  // Not a save: keep it, and start with a new one
  Log("error %s isn't a save", s_path.c_str());
  fs::rename(s_file, s_path + ".damaged", error);
  return !error;
}

void Changed() { s_changed = true, s_quiet = 0; }

void Update()
{
  if (s_writing.valid() && s_writing.wait_for(std::chrono::seconds(0)) == std::future_status::ready && !Finish()) s_quiet = 0;
  if (s_quiet < QUIET) ++s_quiet;
  if (s_changed && s_quiet >= QUIET && !s_writing.valid()) Write();
}

bool Quiet() { return !s_changed || s_quiet >= QUIET; }

bool Flush()
{
  s_flushing = true;
  Finish();
  if (s_changed) Write();
  const bool good = Finish();
  s_flushing = false;
  return good;
}

void WriteInCrash()
{
  // In the middle of the game's saving the file stays as it was before, which is whole
  if (s_lock < 0 || (!s_changed && !s_flushing && !s_writing.valid()) || (s_quiet < QUIET && !s_flushing)) return;
  size_t size;
  const uint8_t* data = console::Save(&size);
  if (!data || !size) return;
  const int file = open(s_draft.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (file < 0) return;
  size_t at = 0;
  while (at < size)
  {
    const ssize_t wrote = write(file, data + at, size - at);
    if (wrote <= 0) break;
    at += size_t(wrote);
  }
  if (at == size && fsync(file) == 0) std::rename(s_draft.c_str(), s_path.c_str());
  close(file);
}

void Hang() { s_hang = true; }

} // namespace pogue::save
