#include "microphone.h"

#include "common.h"

#include <SDL3/SDL.h>

#include <algorithm>

namespace pogue::microphone {

namespace {

constexpr int RATE = 33513982 / 704; // samples a second, as the core takes them

bool s_real, s_listening, s_blowing;
SDL_AudioStream* s_stream;

// Breath on a microphone: loud noise, most of it low
int16_t Breath()
{
  static uint32_t random = 0x2545F491;
  static float low, swell;
  random ^= random << 13, random ^= random >> 17, random ^= random << 5;
  const float white = float(int32_t(random)) / 2147483648.0f;
  low += (white - low) * 0.12f;
  swell += (white - swell) * 0.0005f;
  return int16_t(std::clamp((low * 2.2f + white * 0.25f) * (0.8f + swell * 4), -1.0f, 1.0f) * 30000);
}

} // namespace

void Open(bool real) { s_real = real; }

void Close()
{
  Listen(false);
  s_real = false;
}

void Blow(bool on) { s_blowing = on; }

void Listen(bool on)
{
  s_listening = on;
  if (on && s_real && !s_stream)
  {
    const SDL_AudioSpec spec{SDL_AUDIO_S16, 1, RATE};
    s_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec, nullptr, nullptr);
    if (s_stream) SDL_ResumeAudioStreamDevice(s_stream), Log("microphone: on");
    else s_real = false, Log("warning no microphone: %s", SDL_GetError());
  }
  if (!on && s_stream)
  {
    SDL_DestroyAudioStream(s_stream);
    s_stream = nullptr;
    Log("microphone: off");
  }
}

int Read(int16_t* samples, int most)
{
  int count = 0;
  if (s_stream)
  {
    // No later than a tenth of a second behind
    if (SDL_GetAudioStreamAvailable(s_stream) > RATE / 10 * 2) SDL_ClearAudioStream(s_stream);
    count = std::max(SDL_GetAudioStreamData(s_stream, samples, most * 2), 0) / 2;
  }
  std::fill(samples + count, samples + most, int16_t(0));
  if (s_blowing)
    for (int i = 0; i < most; ++i) samples[i] = Breath();
  return most;
}

} // namespace pogue::microphone
