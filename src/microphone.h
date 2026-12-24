// What the console's microphone hears: the player blowing, by a button, and a real one if the player wants that.
#pragma once

#include <cstdint>

namespace pogue::microphone {

// `real`: the computer's own microphone too. It is only open while a game listens
void Open(bool real);
void Close();
void Blow(bool on);

// For the core
void Listen(bool on);
int Read(int16_t* samples, int most);

} // namespace pogue::microphone
