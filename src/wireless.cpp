#include "wireless.h"

#include "names.h"
#include "net.h"

#include <sys/random.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <ctime>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

namespace pogue::wireless {

namespace {

using net::Address;
using Bytes = std::vector<uint8_t>;

constexpr uint32_t MARK = 0x5753444D; // MDSW
constexpr uint8_t VERSION = 2;
constexpr int64_t MS = 1000, SECOND = 1000 * MS; // times are in microseconds

constexpr size_t MOST_PEERS = 15;
constexpr size_t LONGEST = 2000;       // the core has 2048 bytes for a frame, and moves it by up to 28 in there
constexpr size_t LONGEST_REPLY = 1024;
constexpr uint32_t WINDOW = 512;       // messages on the way to one copy
constexpr size_t INBOX = 512;
constexpr int64_t GONE = 4 * SECOND;   // without a word from it
constexpr int64_t KEEP_UP = 250 * MS;  // a word to each that is known
constexpr int64_t HELLO = SECOND;      // and to all that may be there
constexpr int MOST_ANSWERS = 200;      // to greetings, in a tenth of a second
constexpr int64_t PATIENCE = 25 * MS;  // the core waits this long for the others, and longer where they are further away
constexpr int64_t A_FRAME = 100 * MS;  // but in all no longer than this for each of its frames, so that the window goes on

enum Message : uint8_t { HELLO_ALL = 1, HELLO_ONE = 2, DATA = 3, GOT = 4, BYE = 5 };
constexpr uint8_t TURNED_ON = 16, TURNED_OFF = 17; // beside Kind, in the stream of messages

int64_t Now()
{
  timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return int64_t(now.tv_sec) * SECOND + now.tv_nsec / 1000;
}

template <typename T> T Random()
{
  T number{};
  while (!number)
    if (getrandom(&number, sizeof number, 0) != sizeof number) number = T(Now() * 2654435761);
  return number;
}

struct Out
{
  uint32_t number;
  Bytes body;
  int64_t sent, due;
  int tries;
};

struct Peer
{
  uint64_t id = 0;
  Address at{};
  int nearness = 0;
  uint64_t word = 0; // what it wants to hear back
  uint32_t mine = Random<uint32_t>(), theirs = 0; // both ends' numbers for this connection; a new one starts anew
  bool joined = false;                            // it knows mine too
  bool on = false;
  int64_t heard = 0, greeted = 0;
  std::deque<Out> out;
  uint32_t next_out = 1, next_in = 1;
  std::map<uint32_t, Bytes> early; // came ahead of one that was lost
  double trip = 0, varies = 0;     // there and back
  uint32_t answered = 0;           // the last command it replied to
  int missed = 0;                  // in a row
};

struct In
{
  uint64_t from;
  Kind kind;
  uint32_t command;
  uint64_t time;
  Bytes data;
};

std::thread s_thread;
std::atomic<bool> s_stop;
std::mutex s_mutex; // for all below
std::condition_variable s_news;
std::map<uint64_t, Peer> s_peers;
std::deque<In> s_inbox;
uint64_t s_id;
const uint64_t s_secret[] = {Random<uint64_t>(), Random<uint64_t>()}; // nobody else knows it
int s_answers;
bool s_on, s_strange;
int64_t s_opened, s_sleeps_until;

uint64_t s_host;            // whom this one follows, as a client
uint32_t s_host_command;    // the last one of its that the core got
int s_asked_in_vain;        // how often the core asked for anyone's since it asked for the host's
int64_t s_host_heard;
uint32_t s_command;         // this one's own, as a host
int64_t s_commanded, s_replied;
std::array<Bytes, 16> s_replies;
std::array<uint64_t, 16> s_clients;
int64_t s_left;             // of what the core may wait in this frame

struct
{
  long commands, missed, sent, again, frames;
  int64_t waited_replies, waited_host, longest;
} s_count;

net::Writer Head(Message kind)
{
  net::Writer out;
  out.Put(MARK).Put(VERSION).Put(uint8_t(kind)).Put(s_id);
  return out;
}

// What only one who gets the messages for that address can know (SipHash-2-4 of the address and the id). A copy is believed there once
// it says it back: so nobody else can take its place by repeating its greetings
uint64_t Word(const Address& at, uint64_t id)
{
  uint64_t a = s_secret[0] ^ 0x736F6D6570736575, b = s_secret[1] ^ 0x646F72616E646F6D, c = s_secret[0] ^ 0x6C7967656E657261, d = s_secret[1] ^ 0x7465646279746573;
  const auto turn = [](uint64_t x, int by) { return x << by | x >> (64 - by); };
  const auto mix = [&](int times) {
    while (times--)
    {
      a += b, b = turn(b, 13) ^ a, a = turn(a, 32), c += d, d = turn(d, 16) ^ c;
      a += d, d = turn(d, 21) ^ a, c += b, b = turn(b, 17) ^ c, c = turn(c, 32);
    }
  };
  for (const uint64_t each : {uint64_t(at.sin_addr.s_addr) << 16 | at.sin_port, id, uint64_t(16) << 56}) d ^= each, mix(2), a ^= each;
  c ^= 0xFF;
  mix(4);
  const uint64_t word = a ^ b ^ c ^ d;
  return word ? word : 1;
}

// To all, or to one at that address
Bytes Hello(uint64_t to = 0, const Address& at = {}, uint64_t word = 0, uint64_t back = 0, uint32_t mine = 0, uint32_t theirs = 0)
{
  net::Writer out = Head(to ? HELLO_ONE : HELLO_ALL);
  if (to) out.Put(to).Put(at.sin_addr.s_addr).Put(at.sin_port).Put(word).Put(back).Put(mine).Put(theirs);
  uint8_t names[NAMES_MESSAGE];
  const size_t size = names_say(names);
  out.Put(uint8_t(size));
  out.data.insert(out.data.end(), names, names + size);
  return out.data;
}

int64_t Again(const Peer& peer, int tries)
{
  const int64_t time = peer.trip ? int64_t(peer.trip * 1.25 + peer.varies * 4) + 2 * MS : 30 * MS;
  return std::clamp(time, 4 * MS, 200 * MS) << std::min(tries - 1, 3);
}

void Transmit(Peer& peer, Out& each, int64_t now)
{
  net::Writer out = Head(DATA);
  out.Put(peer.theirs).Put(each.number).Put(uint32_t(now));
  out.data.insert(out.data.end(), each.body.begin(), each.body.end());
  each.sent = now;
  each.due = now + Again(peer, ++each.tries);
  ++(each.tries > 1 ? s_count.again : s_count.sent);
  net::Send(peer.at, out.data);
}

void Give(Peer& peer, const Bytes& body)
{
  if (!peer.joined || peer.out.size() >= WINDOW) return;
  const int64_t now = Now();
  peer.out.push_back({peer.next_out++, body, 0, 0, 0});
  Transmit(peer, peer.out.back(), now);
  if (peer.out.back().due < s_sleeps_until) net::Wake();
}

Bytes Body(uint8_t kind, uint8_t client = 0, uint32_t command = 0, uint64_t time = 0, const uint8_t* data = nullptr, size_t size = 0)
{
  net::Writer out;
  out.Put(kind).Put(client).Put(command).Put(time);
  out.data.insert(out.data.end(), data, data + size);
  return out.data;
}

void Restart(Peer& peer)
{
  peer.out.clear(), peer.early.clear();
  peer.next_out = peer.next_in = 1;
  peer.on = false, peer.joined = false, peer.answered = 0;
}

void Forget(uint64_t id, const char* why)
{
  Log("wireless: %016llx is gone: %s", static_cast<unsigned long long>(id), why);
  s_peers.erase(id);
  s_news.notify_all();
}

// One whole message from another copy, in its order
void Take(Peer& peer, const Bytes& body)
{
  net::Reader in(body);
  const auto kind = in.Get<uint8_t>(), client = in.Get<uint8_t>();
  const auto command = in.Get<uint32_t>();
  const auto time = in.Get<uint64_t>();
  if (!in.Good()) return;
  if (kind == TURNED_ON || kind == TURNED_OFF)
  {
    peer.on = kind == TURNED_ON;
    s_news.notify_all();
    return;
  }
  if (kind > ACKNOWLEDGE || !s_on) return;
  const uint8_t* data = in.Rest();
  const size_t size = in.Left();
  const bool blank = kind == REPLY && !size && !client;
  // The core believes the length that is in a frame
  if (!blank && (size < 12 + 24 || size > (kind == REPLY ? LONGEST_REPLY : LONGEST) || size_t(data[10] | data[11] << 8) != size - 12)) return;
  if (kind == REPLY)
  {
    if (client > 15 || (!client && !blank)) return;
    // Late, but it is there again after a break: from now on it is waited for, or it would be late every time
    if (const uint32_t behind = s_command - command; behind && behind < 100000) peer.missed = 0;
    if (command != s_command) return;
    peer.answered = command;
    peer.missed = 0;
    s_replied = Now();
    if (client) s_replies[client].assign(data, data + size), s_clients[client] = peer.id;
    s_news.notify_all();
    return;
  }
  if (s_inbox.size() >= INBOX)
  {
    const auto old = std::find_if(s_inbox.begin(), s_inbox.end(), [](const In& each) { return each.kind == FRAME; });
    s_inbox.erase(old == s_inbox.end() ? s_inbox.begin() : old);
  }
  if (peer.id == s_host) s_host_heard = Now();
  s_inbox.push_back({peer.id, Kind(kind), command, time, Bytes(data, data + size)});
  s_news.notify_all();
}

bool Better(const Peer& peer, const Address& from, int64_t now)
{
  return net::Nearness(from) > peer.nearness || now - peer.heard > SECOND;
}

// One that is believed at that address. `theirs` and `mine` are the connection's numbers, as it says them
Peer* Meet(uint64_t id, const Address& from, int64_t now, uint32_t theirs, uint32_t mine)
{
  auto it = s_peers.find(id);
  if (it == s_peers.end())
  {
    if (s_peers.size() >= MOST_PEERS) return nullptr;
    it = s_peers.emplace(id, Peer()).first;
    it->second.id = id, it->second.at = from, it->second.nearness = net::Nearness(from), it->second.heard = now;
    static constexpr const char* WHERE[] = {"further away", "on this network", "on this computer"};
    Log("wireless: found %016llx, %s", static_cast<unsigned long long>(id), WHERE[it->second.nearness]);
  }
  Peer& peer = it->second;
  // It may be heard by several ways: the nearest is taken, and another when that is silent. While they are connected, only one who
  // knows the connection's numbers can be the same copy. Of two ways that are as near, the one of the copy with the lower id
  // counts, so that both have the same
  if (!net::Same(peer.at, from))
  {
    const bool knows = theirs == peer.theirs && mine == peer.mine;
    if (peer.joined && !knows && now - peer.heard <= SECOND) return nullptr;
    const int nearness = net::Nearness(from);
    if (!Better(peer, from, now) && (nearness < peer.nearness || id > s_id)) return nullptr;
    peer.at = from, peer.nearness = nearness, peer.trip = peer.varies = 0;
  }
  peer.heard = now;
  return &peer;
}

void Greet(Peer& peer, int64_t now)
{
  peer.greeted = now;
  net::Send(peer.at, Hello(peer.id, peer.at, Word(peer.at, peer.id), peer.word, peer.mine, peer.theirs));
}

// To one that isn't believed yet at that address: what it is to say back
void Ask(uint64_t id, const Address& at, uint64_t back)
{
  if (++s_answers <= MOST_ANSWERS) net::Send(at, Hello(id, at, Word(at, id), back));
}

void Hear(const Bytes& message, const Address& from, int64_t now)
{
  net::Reader in(message);
  if (in.Get<uint32_t>() != MARK) return;
  const auto version = in.Get<uint8_t>(), kind = in.Get<uint8_t>();
  const auto id = in.Get<uint64_t>();
  if (!in.Good() || !id || id == s_id) return;
  if (version != VERSION)
  {
    if (!s_strange) Log("wireless: another version of this program is there, which this one can't play with");
    s_strange = true;
    return;
  }
  if (kind == HELLO_ALL || kind == HELLO_ONE)
  {
    if (kind == HELLO_ALL)
    {
      // Anyone can say this. One that is known by this way or a better one is greeted anyway
      const auto known = s_peers.find(id);
      if (known == s_peers.end() ? s_peers.size() < MOST_PEERS : !net::Same(known->second.at, from) && Better(known->second, from, now)) Ask(id, from, 0);
      return;
    }
    if (in.Get<uint64_t>() != s_id) return;
    // Where it was sent to: here, or somebody passes on what was said to them. (Further away a router may have changed the address)
    Address to{};
    to.sin_addr.s_addr = in.Get<uint32_t>(), to.sin_port = in.Get<uint16_t>();
    if (net::Nearness(from) && (net::Nearness(to) != 2 || ntohs(to.sin_port) != net::Port())) return;
    const auto word = in.Get<uint64_t>(), back = in.Get<uint64_t>();
    const auto theirs = in.Get<uint32_t>(), mine = in.Get<uint32_t>();
    const size_t names = in.Get<uint8_t>();
    if (!in.Good() || in.Left() != names || names > NAMES_MESSAGE || !word) return;
    if (back != Word(from, id)) return Ask(id, from, word);
    Peer* peer = Meet(id, from, now, theirs, mine);
    if (!peer) return;
    peer->word = word;
    names_hear(id, in.Rest(), names);
    if (!theirs)
    {
      // It doesn't believe this one yet
      if (!peer->joined) Greet(*peer, now);
      return;
    }
    if (peer->theirs != theirs)
    {
      // Its first word, or it had forgotten this one
      if (peer->theirs) peer->mine = Random<uint32_t>();
      Restart(*peer);
      peer->theirs = theirs;
    }
    if (mine == peer->mine && !peer->joined)
    {
      peer->joined = true;
      Greet(*peer, now); // so that it knows that too
      Give(*peer, Body(s_on ? TURNED_ON : TURNED_OFF));
    }
    else if (mine != peer->mine) Greet(*peer, now);
    return;
  }
  const auto it = s_peers.find(id);
  if (it == s_peers.end() || in.Get<uint32_t>() != it->second.mine) return;
  Peer& peer = it->second;
  if (!net::Same(peer.at, from)) return;
  peer.heard = now;
  if (kind == BYE) Forget(id, "it was closed");
  else if (kind == DATA)
  {
    const auto number = in.Get<uint32_t>(), sent = in.Get<uint32_t>();
    if (!in.Good() || !in.Left()) return;
    const uint32_t ahead = number - peer.next_in;
    if (ahead < WINDOW)
    {
      Bytes body(in.Rest(), in.Rest() + in.Left());
      if (ahead) peer.early.emplace(number, std::move(body));
      else
      {
        Take(peer, body);
        ++peer.next_in;
        for (auto next = peer.early.find(peer.next_in); next != peer.early.end(); next = peer.early.find(peer.next_in))
        {
          Take(peer, next->second);
          peer.early.erase(next);
          ++peer.next_in;
        }
      }
    }
    else if (ahead < 0x80000000u) return; // not possible
    // What is there: all before one number, and some of the 32 after it
    uint32_t after = 0;
    for (const auto& [have, body] : peer.early)
      if (have - peer.next_in - 1 < 32) after |= 1u << (have - peer.next_in - 1);
    net::Writer out = Head(GOT);
    out.Put(peer.theirs).Put(peer.next_in).Put(after).Put(sent);
    net::Send(peer.at, out.data);
  }
  else if (kind == GOT)
  {
    const auto next = in.Get<uint32_t>(), after = in.Get<uint32_t>(), sent = in.Get<uint32_t>();
    if (!in.Good() || next - 1 >= peer.next_out) return;
    const double trip = double(uint32_t(now) - sent);
    if (trip < 2.0 * SECOND)
    {
      if (!peer.trip) peer.trip = trip, peer.varies = trip / 4;
      peer.varies += (std::abs(trip - peer.trip) - peer.varies) / 8;
      peer.trip += (trip - peer.trip) / 8;
    }
    peer.out.erase(std::remove_if(peer.out.begin(), peer.out.end(), [&](const Out& each) {
      return each.number < next || (each.number > next && each.number - next - 1 < 32 && after >> (each.number - next - 1) & 1);
    }), peer.out.end());
    // Later ones are there, so this one was lost
    for (Out& each : peer.out)
      if (after && each.number == next && each.tries == 1) Transmit(peer, each, now);
  }
}

void Run()
{
  Bytes message;
  Address from;
  int64_t asked = 0, near_asked = 0;
  while (!s_stop)
  {
    int64_t wait;
    {
      const std::lock_guard lock(s_mutex);
      for (int count = 0; count < 64 && net::Receive(&message, &from); ++count) Hear(message, from, Now());
      const int64_t now = Now();
      int64_t next = now + 100 * MS;
      for (auto it = s_peers.begin(); it != s_peers.end();)
      {
        Peer& peer = it++->second;
        if (now - peer.heard > GONE)
        {
          Forget(peer.id, "nothing was heard of it");
          continue;
        }
        if (now - peer.greeted > (peer.joined ? KEEP_UP : 50 * MS)) Greet(peer, now);
        for (Out& each : peer.out)
        {
          if (each.due <= now) Transmit(peer, each, now);
          next = std::min(next, each.due);
        }
      }
      if (now - asked >= 95 * MS)
      {
        asked = now;
        s_answers = 0;
        const bool near = now - s_opened < SECOND || now - near_asked >= (s_peers.empty() ? HELLO / 2 : HELLO);
        if (near) near_asked = now;
        net::SendToAll(Hello(), near, !s_peers.empty());
      }
      s_sleeps_until = next;
      wait = std::max<int64_t>(next - now, 0);
    }
    net::Wait(wait);
  }
}

bool ThereAndOn(uint64_t id)
{
  const auto it = s_peers.find(id);
  return it != s_peers.end() && it->second.on;
}

bool LinkedNow()
{
  const int64_t now = Now();
  return s_on && ((s_host && now - s_host_heard < 3 * SECOND) || (now - s_commanded < SECOND && now - s_replied < 3 * SECOND));
}

int Copy(const In& from, uint8_t* data, uint64_t* time)
{
  std::memcpy(data, from.data.data(), from.data.size());
  *time = from.time;
  return int(from.data.size());
}

} // namespace

bool Open(bool on, const std::string& peers, const std::string& name, const fs::path& folder)
{
  s_id = Random<uint64_t>();
  const std::string place = folder.string();
  std::string given = name.substr(0, NAMES_LONGEST);
  while (!given.empty() && given.back() == ' ') given.pop_back();
  NamesSetup setup{given.c_str(), place.c_str(), s_id, 1, [](const char* line) { Log("name: %s", line); }};
  names_start(&setup);
  if (!on) return true;
  if (!net::Open(peers)) return false;
  s_opened = Now();
  s_stop = false;
  s_thread = std::thread(Run);
  return true;
}

void Close()
{
  if (!s_thread.joinable()) return;
  s_stop = true;
  net::Wake();
  s_thread.join();
  for (const auto& [id, peer] : s_peers)
    if (peer.joined)
    {
      net::Writer out = Head(BYE);
      out.Put(peer.theirs);
      for (int i = 0; i < 2; ++i) net::Send(peer.at, out.data);
    }
  s_peers.clear();
  net::Close();
}

std::string PlayerName()
{
  // Others answer at once where there are any, there and back twice, and by now the window took about that long to open
  if (net::IsOpen())
    if (const int64_t left = s_opened + 250 * MS - Now(); left > 0) std::this_thread::sleep_for(std::chrono::microseconds(left));
  char name[NAMES_LONGEST + 1];
  names_player(1, name);
  names_told();
  return name;
}

void Frame()
{
  const std::lock_guard lock(s_mutex);
  s_left = A_FRAME;
  ++s_count.frames;
  names_playing(LinkedNow());
}

bool Linked()
{
  const std::lock_guard lock(s_mutex);
  return LinkedNow();
}

void Report()
{
  const std::lock_guard lock(s_mutex);
  double trip = 0;
  for (const auto& [id, peer] : s_peers) trip = std::max(trip, peer.trip);
  const double frames = double(std::max(s_count.frames, 1L));
  Log("wireless: %s, %d others, %.2f ms there and back; %ld commands, %ld replies missed; %ld messages, %ld again; waited %.2f ms a frame "
      "for replies, %.2f ms for the host, at most %.1f ms",
      !s_on ? "off" : s_host ? "client" : Now() - s_commanded < SECOND ? "host" : "on", int(s_peers.size()), trip / MS, s_count.commands,
      s_count.missed, s_count.sent, s_count.again, double(s_count.waited_replies) / MS / frames, double(s_count.waited_host) / MS / frames,
      double(s_count.longest) / MS);
  s_count = {};
}

void On()
{
  const std::lock_guard lock(s_mutex);
  Log("wireless: on");
  s_on = true;
  s_inbox.clear();
  s_host = 0;
  for (auto& [id, peer] : s_peers) Give(peer, Body(TURNED_ON));
}

void Off()
{
  const std::lock_guard lock(s_mutex);
  Log("wireless: off");
  s_on = false;
  s_inbox.clear();
  s_host = 0;
  for (auto& [id, peer] : s_peers) Give(peer, Body(TURNED_OFF));
}

int Send(Kind kind, const uint8_t* data, int size, uint64_t time, unsigned client)
{
  if (size < 0 || size_t(size) > (kind == REPLY ? LONGEST_REPLY : LONGEST)) return 0;
  const std::lock_guard lock(s_mutex);
  if (kind == REPLY)
  {
    if (const auto it = s_peers.find(s_host); it != s_peers.end() && it->second.on)
      Give(it->second, Body(kind, uint8_t(size ? client : 0), s_host_command, time, data, size_t(size)));
    return size;
  }
  if (kind == COMMAND)
  {
    ++s_command, ++s_count.commands;
    s_commanded = Now();
    for (Bytes& reply : s_replies) reply.clear();
  }
  const Bytes body = Body(kind, 0, s_command, time, data, size_t(size));
  for (auto& [id, peer] : s_peers)
    if (peer.on) Give(peer, body);
  return size;
}

int Receive(uint8_t* data, uint64_t* time)
{
  const std::lock_guard lock(s_mutex);
  // The core only asks for this again and again when it doesn't follow a host any more
  if (s_host && ++s_asked_in_vain > 16) s_host = 0;
  while (!s_inbox.empty())
  {
    const In in = std::move(s_inbox.front());
    s_inbox.pop_front();
    // Another match in the room is none of this one's business
    if (s_host ? in.from != s_host : in.kind != FRAME) continue;
    // Taken in by a host: from here on it is the one to follow
    const bool taken_in = in.kind == FRAME && in.data[12] == 0x10 && in.data.size() >= 12 + 24 + 6 && (in.data[12 + 24 + 4] | in.data[12 + 24 + 5]) &&
                          !(in.data[16] & 1);
    if (taken_in) s_host = in.from, s_host_heard = Now(), s_asked_in_vain = 0;
    if (in.kind == COMMAND) s_host_command = in.command;
    return Copy(in, data, time);
  }
  return 0;
}

int ReceiveFromHost(uint8_t* data, uint64_t* time)
{
  std::unique_lock lock(s_mutex);
  s_asked_in_vain = 0;
  const int64_t start = Now();
  const auto peer = s_peers.find(s_host);
  const int64_t until = start + std::min(s_left, PATIENCE + (peer == s_peers.end() ? 0 : int64_t(peer->second.trip * 2)));
  int size = 0;
  for (;;)
  {
    while (!s_inbox.empty() && !size)
    {
      const In in = std::move(s_inbox.front());
      s_inbox.pop_front();
      if (s_host ? in.from != s_host : in.kind != COMMAND) continue;
      s_host = in.from;
      if (in.kind == COMMAND) s_host_command = in.command;
      size = Copy(in, data, time);
    }
    if (size) break;
    if (s_host && !ThereAndOn(s_host))
    {
      s_host = 0;
      return -1;
    }
    const int64_t now = Now();
    if (now >= until) break;
    s_news.wait_for(lock, std::chrono::microseconds(until - now));
  }
  const int64_t took = Now() - start;
  s_left = std::max<int64_t>(s_left - took, 0);
  s_count.waited_host += took, s_count.longest = std::max(s_count.longest, took);
  return size;
}

uint16_t ReceiveReplies(uint8_t* data, uint16_t mask)
{
  std::unique_lock lock(s_mutex);
  const int64_t start = Now();
  double trip = 0;
  for (const auto& [id, peer] : s_peers)
    if (peer.on) trip = std::max(trip, peer.trip);
  const int64_t until = start + std::min(s_left, PATIENCE + int64_t(trip * 3));
  // One that didn't answer a few times has stopped for a while: it isn't waited for until it does again
  const auto expected = [](const Peer& peer) { return peer.on && peer.answered != s_command && peer.missed < 8; };
  const auto waits = [&] {
    for (int client = 1; client < 16; ++client)
    {
      if (!(mask >> client & 1) || !s_replies[size_t(client)].empty()) continue;
      const auto it = s_peers.find(s_clients[size_t(client)]);
      if (it != s_peers.end() ? expected(it->second)
                              : std::any_of(s_peers.begin(), s_peers.end(), [&](const auto& each) { return expected(each.second); }))
        return true;
    }
    return false;
  };
  while (waits())
  {
    const int64_t now = Now();
    if (now >= until) break;
    s_news.wait_for(lock, std::chrono::microseconds(until - now));
  }
  uint16_t answered = 0;
  for (int client = 1; client < 16; ++client)
  {
    const Bytes& reply = s_replies[size_t(client)];
    if (!reply.empty()) std::memcpy(data + (client - 1) * LONGEST_REPLY, reply.data(), reply.size()), answered |= uint16_t(1 << client);
    else if (mask >> client & 1)
    {
      ++s_count.missed;
      if (const auto it = s_peers.find(s_clients[size_t(client)]); it != s_peers.end() && it->second.answered != s_command) ++it->second.missed;
    }
  }
  const int64_t took = Now() - start;
  s_left = std::max<int64_t>(s_left - took, 0);
  s_count.waited_replies += took, s_count.longest = std::max(s_count.longest, took);
  return answered;
}

} // namespace pogue::wireless
