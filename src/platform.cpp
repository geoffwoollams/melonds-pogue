// What melonDS's core asks of the program around it (Platform.h).
#include "audio.h"
#include "common.h"
#include "input.h"
#include "microphone.h"
#include "save.h"
#include "wireless.h"

#include <Platform.h>
#include <SPI_Firmware.h>

#include <sys/stat.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <thread>

namespace melonDS::Platform {

void SignalStop(StopReason reason, void*)
{
  if (reason == StopReason::BadExceptionRegion) pogue::Log("error the game has crashed, as it would on a console");
  else pogue::Log("the console is off: %d", int(reason));
}

// ---- files: only homebrew's SD card is one

static std::FILE* Of(FileHandle* file) { return reinterpret_cast<std::FILE*>(file); }

std::string GetLocalFilePath(const std::string& path) { return path; }

FileHandle* OpenFile(const std::string& path, FileMode mode)
{
  const bool there = FileExists(path);
  if ((mode & (FileMode::ReadWrite | FileMode::Append)) == FileMode::None || (!there && mode & FileMode::NoCreate)) return nullptr;
  const char* how = mode & FileMode::Append ? "ae" : !(mode & FileMode::Write) ? "rbe" : there && mode & FileMode::Preserve ? "r+be" : mode & FileMode::Read ? "w+be" : "wbe";
  return reinterpret_cast<FileHandle*>(std::fopen(path.c_str(), how));
}

FileHandle* OpenLocalFile(const std::string& path, FileMode mode) { return OpenFile(path, mode); }

bool FileExists(const std::string& path)
{
  struct stat about;
  return !stat(path.c_str(), &about) && S_ISREG(about.st_mode);
}

bool LocalFileExists(const std::string& path) { return FileExists(path); }

bool CheckFileWritable(const std::string& path)
{
  std::FILE* file = std::fopen(path.c_str(), "ae");
  return file && !std::fclose(file);
}

bool CheckLocalFileWritable(const std::string& path) { return CheckFileWritable(path); }
bool CloseFile(FileHandle* file) { return !std::fclose(Of(file)); }
bool IsEndOfFile(FileHandle* file) { return std::feof(Of(file)); }
bool FileReadLine(char* line, int count, FileHandle* file) { return std::fgets(line, count, Of(file)); }
u64 FilePosition(FileHandle* file) { return u64(ftello(Of(file))); }

bool FileSeek(FileHandle* file, s64 offset, FileSeekOrigin origin)
{
  return !fseeko(Of(file), offset, origin == FileSeekOrigin::Start ? SEEK_SET : origin == FileSeekOrigin::Current ? SEEK_CUR : SEEK_END);
}

void FileRewind(FileHandle* file) { std::rewind(Of(file)); }
u64 FileRead(void* data, u64 size, u64 count, FileHandle* file) { return std::fread(data, size, count, Of(file)); }
bool FileFlush(FileHandle* file) { return !std::fflush(Of(file)); }
u64 FileWrite(const void* data, u64 size, u64 count, FileHandle* file) { return std::fwrite(data, size, count, Of(file)); }

u64 FileWriteFormatted(FileHandle* file, const char* format, ...)
{
  std::va_list arguments;
  va_start(arguments, format);
  const int wrote = std::vfprintf(Of(file), format, arguments);
  va_end(arguments);
  return wrote < 0 ? 0 : u64(wrote);
}

u64 FileLength(FileHandle* file)
{
  struct stat about;
  return fstat(fileno(Of(file)), &about) ? 0 : u64(about.st_size);
}

void Log(LogLevel level, const char* format, ...)
{
  if (level == LogLevel::Debug) return;
  // A game can do the same wrong thing in every frame
  static std::atomic<int> left = 400;
  if (left <= 0 || --left < 0) return;
  char line[1024];
  std::va_list arguments;
  va_start(arguments, format);
  std::vsnprintf(line, sizeof line, format, arguments);
  va_end(arguments);
  pogue::Log("core: %s%s", level == LogLevel::Error ? "error " : level == LogLevel::Warn ? "warning " : "", line);
}

// ---- threads

struct Thread
{
  std::thread thread;
};

Thread* Thread_Create(std::function<void()> function) { return new Thread{std::thread(std::move(function))}; }

void Thread_Free(Thread* thread)
{
  Thread_Wait(thread);
  delete thread;
}

void Thread_Wait(Thread* thread)
{
  if (thread->thread.joinable()) thread->thread.join();
}

struct Semaphore
{
  std::mutex mutex;
  std::condition_variable news;
  int count = 0;
};

Semaphore* Semaphore_Create() { return new Semaphore; }
void Semaphore_Free(Semaphore* semaphore) { delete semaphore; }

void Semaphore_Reset(Semaphore* semaphore)
{
  const std::lock_guard lock(semaphore->mutex);
  semaphore->count = 0;
}

void Semaphore_Wait(Semaphore* semaphore)
{
  std::unique_lock lock(semaphore->mutex);
  semaphore->news.wait(lock, [&] { return semaphore->count > 0; });
  --semaphore->count;
}

bool Semaphore_TryWait(Semaphore* semaphore, int milliseconds)
{
  std::unique_lock lock(semaphore->mutex);
  if (!semaphore->news.wait_for(lock, std::chrono::milliseconds(milliseconds), [&] { return semaphore->count > 0; })) return false;
  --semaphore->count;
  return true;
}

void Semaphore_Post(Semaphore* semaphore, int count)
{
  const std::lock_guard lock(semaphore->mutex);
  semaphore->count += count;
  semaphore->news.notify_all();
}

struct Mutex
{
  std::mutex mutex;
};

Mutex* Mutex_Create() { return new Mutex; }
void Mutex_Free(Mutex* mutex) { delete mutex; }
void Mutex_Lock(Mutex* mutex) { mutex->mutex.lock(); }
void Mutex_Unlock(Mutex* mutex) { mutex->mutex.unlock(); }
bool Mutex_TryLock(Mutex* mutex) { return mutex->mutex.try_lock(); }

void Sleep(u64 microseconds) { std::this_thread::sleep_for(std::chrono::microseconds(microseconds)); }
u64 GetUSCount() { return u64(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()); }
u64 GetMSCount() { return GetUSCount() / 1000; }

// ---- what is kept: the cartridge's memory. The rest is made anew at each start

void WriteNDSSave(const u8*, u32, u32, u32, void*) { pogue::save::Changed(); }
void WriteGBASave(const u8*, u32, u32, u32, void*) {}
void WriteFirmware(const Firmware&, u32, u32, void*) {}
void WriteDateTime(int, int, int, int, int, int, void*) {}

// ---- wireless

using namespace pogue;

void MP_Begin(void*) { wireless::On(); }
void MP_End(void*) { wireless::Off(); }
int MP_SendPacket(u8* data, int size, u64 time, void*) { return wireless::Send(wireless::FRAME, data, size, time, 0); }
int MP_RecvPacket(u8* data, u64* time, void*) { return wireless::Receive(data, time); }
int MP_SendCmd(u8* data, int size, u64 time, void*) { return wireless::Send(wireless::COMMAND, data, size, time, 0); }
int MP_SendReply(u8* data, int size, u64 time, u16 client, void*) { return wireless::Send(wireless::REPLY, data, size, time, client); }
int MP_SendAck(u8* data, int size, u64 time, void*) { return wireless::Send(wireless::ACKNOWLEDGE, data, size, time, 0); }
int MP_RecvHostPacket(u8* data, u64* time, void*) { return wireless::ReceiveFromHost(data, time); }
u16 MP_RecvReplies(u8* data, u64, u16 mask, void*) { return wireless::ReceiveReplies(data, mask); }

// There is no internet
int Net_SendPacket(u8*, int, void*) { return 0; }
int Net_RecvPacket(u8*, void*) { return 0; }

// ---- the DSi's

void Camera_Start(int, void*) {}
void Camera_Stop(int, void*) {}
void Camera_CaptureFrame(int, u32*, int, int, bool, void*) {}

// ---- microphone, and what goes into the second slot

void Mic_Start(void*) { microphone::Listen(true); }
void Mic_Stop(void*) { microphone::Listen(false); }
int Mic_ReadInput(s16* data, int most, void*) { return microphone::Read(data, most); }

bool Addon_KeyDown(KeyType, void*) { return false; }
void Addon_RumbleStart(u32 length, void*) { input::Rumble(length); }
void Addon_RumbleStop(void*) { input::Rumble(0); }
float Addon_MotionQuery(MotionQueryType, void*) { return 0; }

DynamicLibrary* DynamicLibrary_Load(const char*) { return nullptr; }
void DynamicLibrary_Unload(DynamicLibrary*) {}
void* DynamicLibrary_LoadFunction(DynamicLibrary*, const char*) { return nullptr; }

} // namespace melonDS::Platform
