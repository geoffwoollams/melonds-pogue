// The wireless alone, without a console: a host asks its clients as games do, and counts what comes back.
// usage: wireless host|client FOLDER SECONDS CLIENTS [NUMBER, for a client]
#include "../src/wireless.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <thread>
#include <unistd.h>

namespace pogue {
void Log(const char* format, ...)
{
  va_list args;
  va_start(args, format);
  std::vfprintf(stderr, format, args);
  va_end(args);
  std::fputc('\n', stderr);
}
} // namespace pogue

using namespace pogue;
using Clock = std::chrono::steady_clock;

namespace {

constexpr int PER_FRAME = 2; // commands
constexpr std::chrono::microseconds FRAME(16715);

// A frame as the core sends it: 12 bytes with the length of the rest at 10, a header, and what `number` makes of the rest
int Make(uint8_t* data, int size, uint16_t control, uint32_t number)
{
  std::memset(data, 0, size_t(size));
  data[10] = uint8_t(size - 12), data[11] = uint8_t((size - 12) >> 8);
  data[12] = uint8_t(control), data[13] = uint8_t(control >> 8);
  std::memcpy(data + 36, &number, 4);
  for (int i = 40; i < size; ++i) data[i] = uint8_t(number * 31 + uint32_t(i));
  return size;
}

bool Good(const uint8_t* data, int size, uint32_t* number)
{
  std::memcpy(number, data + 36, 4);
  for (int i = 40; i < size; ++i)
    if (data[i] != uint8_t(*number * 31 + uint32_t(i))) return false;
  return true;
}

} // namespace

int main(int argc, char** argv)
{
  if (argc < 5) return 2;
  const bool host = !std::strcmp(argv[1], "host");
  const double seconds = std::atof(argv[3]);
  const int clients = std::atoi(argv[4]), own = argc > 5 ? std::atoi(argv[5]) : 0;
  const char* peers = std::getenv("PEERS");
  if (!wireless::Open(true, peers ? peers : "", "", argv[2])) return 1;
  std::printf("name %s\n", wireless::PlayerName().c_str());
  wireless::On();
  static uint8_t data[2048], replies[15 * 1024];
  uint64_t time = 0;
  long wrong = 0, commands = 0, answered = 0, frames = 0, late = 0;
  double longest = 0;
  const auto start = Clock::now(), end = start + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(seconds));
  auto due = start;
  uint32_t number = 0;
  if (host)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(1500));
    due = Clock::now();
    // Takes them in
    Make(data, 60, 0x0010, 0);
    data[12 + 24 + 4] = 1;
    wireless::Frame();
    wireless::Send(wireless::FRAME, data, 60, 1, 0);
    const uint16_t mask = uint16_t(((1 << clients) - 1) << 1);
    for (; Clock::now() < end; ++frames)
    {
      const auto began = Clock::now();
      wireless::Frame();
      for (int i = 0; i < PER_FRAME; ++i)
      {
        ++number, ++commands;
        wireless::Send(wireless::COMMAND, data, Make(data, 300, 0x0228, number), number * 1000, 0);
        const uint16_t got = wireless::ReceiveReplies(replies, mask);
        for (int client = 1; client <= clients; ++client)
          if (got >> client & 1)
          {
            uint32_t theirs;
            ++answered;
            if (!Good(replies + (client - 1) * 1024, 200, &theirs) || theirs != number + uint32_t(client)) ++wrong;
          }
        wireless::Send(wireless::ACKNOWLEDGE, data, Make(data, 44, 0x0218, number), number * 1000 + 500, 0);
      }
      const double took = std::chrono::duration<double, std::milli>(Clock::now() - began).count();
      longest = std::max(longest, took);
      if (took > 16.7) ++late;
      due = std::max(due + FRAME, Clock::now());
      std::this_thread::sleep_until(due);
    }
    std::printf("host %ld commands, %.2f %% answered, %ld wrong, %.1f %% of frames late, longest %.1f ms\n", commands,
                100.0 * double(answered) / double(commands * clients), wrong, 100.0 * double(late) / double(frames), longest);
  }
  else
  {
    bool in = false;
    uint32_t last = 0;
    long lost = 0;
    while (Clock::now() < end)
    {
      wireless::Frame();
      if (!in)
      {
        const int size = wireless::Receive(data, &time);
        in = size > 0 && data[12] == 0x10;
        if (!in) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        continue;
      }
      const int size = wireless::ReceiveFromHost(data, &time);
      if (size < 0) break;
      if (!size || data[12] != 0x28) continue;
      if (!Good(data, size, &number)) ++wrong;
      if (last && number != last + 1) ++lost;
      last = number;
      // A computer that is busy with something else for a moment
      static const int stall = std::getenv("STALL") && own == 1 ? std::atoi(std::getenv("STALL")) : 0;
      if (commands++ == 100 && stall) std::this_thread::sleep_for(std::chrono::milliseconds(stall));
      wireless::Send(wireless::REPLY, data, Make(data, 200, 0x0118, number + uint32_t(own)), time + 100, unsigned(own));
    }
    std::printf("client %ld commands, %ld lost, %ld wrong\n", commands, lost, wrong);
  }
  wireless::Report();
  wireless::Close();
}
