// The console's wireless, between copies of this program: those on this computer and on others, which find each other by themselves.
// Games see the other consoles as if they were in the room.
//
// Everyone who has wireless on is told everything, in order and without gaps, over UDP. The core waits for the others where a
// console would hear from them within microseconds, and so all of them keep the same time.
#pragma once

#include "common.h"

namespace pogue::wireless {

// `on`: not only the name. `peers`: addresses or names that can't be found, with commas between. `name`: the player's, or nothing for one that is drawn,
// which is kept in `folder`. Another copy with the same name nearby gets a number behind it
bool Open(bool on, const std::string& peers, const std::string& name, const fs::path& folder);
void Close();
// What the player is called, for this console's settings; asked once, when it starts
std::string PlayerName();

// At the start of each frame: how long the core may wait in it starts anew
void Frame();
// Playing with others at this moment: the game mustn't be paused, nor states be loaded
bool Linked();
void Report();

// The core's calls (Platform.h). The first four return the length; data is up to 2048 bytes, and a client's reply up to 1024
void On();
void Off();
enum Kind : uint8_t { FRAME = 0, COMMAND = 1, REPLY = 2, ACKNOWLEDGE = 3 };
int Send(Kind kind, const uint8_t* data, int size, uint64_t time, unsigned client);
int Receive(uint8_t* data, uint64_t* time);
// Waits for what comes from the console this one plays with; -1: it is gone
int ReceiveFromHost(uint8_t* data, uint64_t* time);
// Waits for the clients in `mask`; returns the ones that answered. Client N's reply is at (N - 1) * 1024
uint16_t ReceiveReplies(uint8_t* data, uint16_t mask);

} // namespace pogue::wireless
