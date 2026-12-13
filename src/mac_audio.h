// mac_audio.h - the macOS port's ears: what the Mac is playing, for music.cpp (Windows: WASAPI loopback).
// A Core Audio process tap (macOS 14.2+) on everything playing except this process, read through a private aggregate
// device. The first use asks the user for "System Audio Recording" permission (Privacy & Security); refused, the tap
// delivers silence.
#pragma once
#ifdef __APPLE__

#include <cstdint>
#include <string>

namespace mac_audio {

using Sink = void (*)(const float* interleaved_stereo, uint32_t frames);

// Starts the tap; frames arrive on a Core Audio thread. false + *why when it can't be had (older macOS, ...).
bool StartTap(Sink sink, uint32_t* rate, std::string* why);
void Stop();

}  // namespace mac_audio

#endif
