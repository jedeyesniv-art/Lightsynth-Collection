// linux_audio.h - the Linux port's ears: what the PC is playing, for music.cpp (Windows: WASAPI loopback).
// PulseAudio, or PipeWire's PulseAudio server, gives every output a "monitor" source; "@DEFAULT_MONITOR@" is the
// default output's, and the sound server moves the stream along when the user picks another output.
// LIGHTSYNTH_AUDIO_INPUT=<source name> (pactl list short sources) listens to that source instead.
#pragma once
#ifdef __linux__

#include <cstdio>
#include <cstdlib>

#include "miniaudio.h"

namespace linux_audio {

// Opens and starts a stereo float capture of the monitor. *why says what failed.
inline bool StartMonitor(ma_device* device, ma_device_data_proc callback, const char** why) {
  static ma_context ctx;   // (the device keeps using it)
  static bool have_ctx = false;
  const ma_backend backends[] = {ma_backend_pulseaudio};
  if (!have_ctx) {
    ma_context_config cc = ma_context_config_init();
    cc.pulse.pApplicationName = "Lightsynth Collection";
    if (ma_context_init(backends, 1, &cc, &ctx) != MA_SUCCESS) {
      *why = "no PulseAudio or PipeWire-Pulse server";
      return false;
    }
    have_ctx = true;
  }
  const char* want = std::getenv("LIGHTSYNTH_AUDIO_INPUT");
  ma_device_id id{};
  std::snprintf(id.pulse, sizeof id.pulse, "%s", want && *want ? want : "@DEFAULT_MONITOR@");
  ma_device_config config = ma_device_config_init(ma_device_type_capture);
  config.capture.pDeviceID = &id;
  config.capture.format = ma_format_f32;
  config.capture.channels = 2;
  config.sampleRate = 48000;
  config.dataCallback = callback;
  config.pulse.pStreamNameCapture = "Music for the light synths";
  if (ma_device_init(&ctx, &config, device) != MA_SUCCESS) {
    *why = "the output's monitor can't be opened";
    return false;
  }
  if (ma_device_start(device) != MA_SUCCESS) {
    ma_device_uninit(device);
    *why = "the monitor capture failed to start";
    return false;
  }
  return true;
}

}  // namespace linux_audio

#endif
