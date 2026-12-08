// mac_audio.mm - see mac_audio.h. Core Audio process tap -> private aggregate device -> IOProc -> Sink.
#include "mac_audio.h"

#import <CoreAudio/AudioHardware.h>
#import <CoreAudio/AudioHardwareTapping.h>
#import <CoreAudio/CATapDescription.h>
#import <Foundation/Foundation.h>
#include <unistd.h>

#include <algorithm>
#include <mutex>
#include <thread>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace mac_audio {
namespace {

AudioObjectID g_tap = kAudioObjectUnknown;
AudioObjectID g_agg = kAudioObjectUnknown;
AudioDeviceIOProcID g_proc = nullptr;
Sink g_sink = nullptr;
std::mutex g_lock;              // the IOProc's set-up (its own thread) against Stop
std::vector<float> g_scratch;   // interleaving non-interleaved buffers (sized before start)

// MAC_AUDIO_DEBUG=1: the peak level heard, about once a second (silence all along = no permission).
bool g_debug = false;
uint64_t g_debug_frames = 0;
float g_debug_peak = 0;
void Deliver(const float* f, uint32_t n) {
  if (g_debug) {
    for (uint32_t i = 0; i < n * 2; ++i) g_debug_peak = std::max(g_debug_peak, std::fabs(f[i]));
    if ((g_debug_frames += n) >= 48000) {
      fprintf(stderr, "mac_audio: peak %.4f\n", g_debug_peak);
      g_debug_frames = 0;
      g_debug_peak = 0;
    }
  }
  g_sink(f, n);
}

template <typename T> OSStatus Get(AudioObjectID obj, AudioObjectPropertySelector sel, T* out, UInt32 qsize = 0,
                                   const void* qdata = nullptr) {
  AudioObjectPropertyAddress a{sel, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
  UInt32 size = sizeof(T);
  return AudioObjectGetPropertyData(obj, &a, qsize, qdata, &size, out);
}

std::string Status(const char* what, OSStatus st) {
  char buf[96];
  snprintf(buf, sizeof buf, "%s failed (OSStatus %d)", what, int(st));
  return buf;
}

}  // namespace

bool StartTap(Sink sink, uint32_t* rate, std::string* why) {
  if (@available(macOS 14.2, *)) {
  } else {
    *why = "the system audio tap needs macOS 14.2 or later";
    return false;
  }
  @autoreleasepool {
    // everything playing, except ourselves (no audio object yet = nothing to leave out)
    NSMutableArray<NSNumber*>* exclude = [NSMutableArray array];
    pid_t pid = getpid();
    AudioObjectID self_obj = kAudioObjectUnknown;
    if (Get(kAudioObjectSystemObject, kAudioHardwarePropertyTranslatePIDToProcessObject, &self_obj, sizeof pid, &pid) ==
            noErr &&
        self_obj != kAudioObjectUnknown)
      [exclude addObject:@(self_obj)];
    CATapDescription* desc = [[CATapDescription alloc] initStereoGlobalTapButExcludeProcesses:exclude];
    // nor video calls (macOS 26: by bundle id, also ones started later): the lights follow the music, not the voices
    // of a call that Lightsynth Camera may be showing them in
    if (@available(macOS 26.0, *))
      desc.bundleIDs = @[ @"us.zoom.xos", @"com.apple.FaceTime", @"com.microsoft.teams2", @"com.microsoft.teams",
                          @"com.cisco.webexmeetingsapp", @"Cisco-Systems.Spark", @"com.hnc.Discord",
                          @"com.tinyspeck.slackmacgap" ];
    desc.name = @"Lightsynth Collection";
    desc.privateTap = YES;
    desc.muteBehavior = CATapUnmuted;
    OSStatus st = AudioHardwareCreateProcessTap(desc, &g_tap);
    if (st != noErr) {
      *why = Status("AudioHardwareCreateProcessTap", st);
      g_tap = kAudioObjectUnknown;
      return false;
    }
    AudioStreamBasicDescription fmt{};
    if ((st = Get(g_tap, kAudioTapPropertyFormat, &fmt)) != noErr) {
      *why = Status("reading the tap's format", st);
      Stop();
      return false;
    }

    // the aggregate device: the default output as its clock, the tap as its input
    AudioObjectID out_dev = kAudioObjectUnknown;
    CFStringRef out_uid = nullptr;
    Get(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultSystemOutputDevice, &out_dev);
    if (out_dev != kAudioObjectUnknown) Get(out_dev, kAudioDevicePropertyDeviceUID, &out_uid);
    NSMutableDictionary* agg = [@{
      @kAudioAggregateDeviceNameKey : @"Lightsynth Collection tap",
      @kAudioAggregateDeviceUIDKey : [[NSUUID UUID] UUIDString],
      @kAudioAggregateDeviceIsPrivateKey : @YES,
      @kAudioAggregateDeviceIsStackedKey : @NO,
      @kAudioAggregateDeviceTapAutoStartKey : @YES,
      @kAudioAggregateDeviceTapListKey : @[ @{
        @kAudioSubTapUIDKey : desc.UUID.UUIDString,
        @kAudioSubTapDriftCompensationKey : @YES,
      } ],
    } mutableCopy];
    if (out_uid) {
      NSString* uid = (__bridge_transfer NSString*)out_uid;
      agg[@kAudioAggregateDeviceMainSubDeviceKey] = uid;
      agg[@kAudioAggregateDeviceSubDeviceListKey] = @[ @{@kAudioSubDeviceUIDKey : uid} ];
    }
    if ((st = AudioHardwareCreateAggregateDevice((__bridge CFDictionaryRef)agg, &g_agg)) != noErr) {
      *why = Status("AudioHardwareCreateAggregateDevice", st);
      g_agg = kAudioObjectUnknown;
      Stop();
      return false;
    }

    g_sink = sink;
    g_debug = std::getenv("MAC_AUDIO_DEBUG") != nullptr;
    const bool interleaved = !(fmt.mFormatFlags & kAudioFormatFlagIsNonInterleaved);
    const bool is_float = (fmt.mFormatFlags & kAudioFormatFlagIsFloat) && fmt.mBitsPerChannel == 32;
    if (!is_float) {
      *why = "the tap's format isn't 32-bit float";
      Stop();
      return false;
    }
    g_scratch.assign(16384 * 2, 0.0f);
    // The IOProc on a thread of its own: while macOS's permission prompt for this app is open, creating it waits
    // (in coreaudiod) until the user answers - on the main thread that froze the launcher with a black window.
    *rate = uint32_t(fmt.mSampleRate);
    std::thread([interleaved] {
    std::lock_guard lock(g_lock);
    if (g_agg == kAudioObjectUnknown) return;   // (stopped meanwhile)
    OSStatus st = AudioDeviceCreateIOProcIDWithBlock(
        &g_proc, g_agg, nullptr,
        ^(const AudioTimeStamp*, const AudioBufferList* in, const AudioTimeStamp*, AudioBufferList*,
          const AudioTimeStamp*) {
          if (!in || in->mNumberBuffers == 0 || !g_sink) return;
          const AudioBuffer& b0 = in->mBuffers[0];
          if (interleaved || in->mNumberBuffers == 1) {
            const UInt32 ch = std::max<UInt32>(1, b0.mNumberChannels);
            const UInt32 frames = b0.mDataByteSize / (sizeof(float) * ch);
            const float* src = static_cast<const float*>(b0.mData);
            if (ch == 2) {
              Deliver(src, frames);
            } else {   // mono / more channels: the first two (or the one twice)
              const UInt32 n = std::min<UInt32>(frames, UInt32(g_scratch.size() / 2));
              for (UInt32 i = 0; i < n; ++i) {
                g_scratch[i * 2] = src[i * ch];
                g_scratch[i * 2 + 1] = src[i * ch + (ch > 1 ? 1 : 0)];
              }
              Deliver(g_scratch.data(), n);
            }
          } else {   // one buffer per channel
            const AudioBuffer& b1 = in->mBuffers[in->mNumberBuffers > 1 ? 1 : 0];
            const UInt32 frames = std::min<UInt32>(b0.mDataByteSize / sizeof(float), UInt32(g_scratch.size() / 2));
            const float* l = static_cast<const float*>(b0.mData);
            const float* r = static_cast<const float*>(b1.mData);
            for (UInt32 i = 0; i < frames; ++i) {
              g_scratch[i * 2] = l[i];
              g_scratch[i * 2 + 1] = r[i];
            }
            Deliver(g_scratch.data(), frames);
          }
        });
    if (st != noErr) {
      fprintf(stderr, "mac_audio: %s\n", Status("AudioDeviceCreateIOProcIDWithBlock", st).c_str());
      g_proc = nullptr;
      return;
    }
    if ((st = AudioDeviceStart(g_agg, g_proc)) != noErr)
      fprintf(stderr, "mac_audio: %s\n", Status("AudioDeviceStart", st).c_str());
    }).detach();
    return true;
  }
}

void Stop() {
  std::lock_guard lock(g_lock);
  if (g_agg != kAudioObjectUnknown && g_proc) {
    AudioDeviceStop(g_agg, g_proc);
    AudioDeviceDestroyIOProcID(g_agg, g_proc);
  }
  g_proc = nullptr;
  if (g_agg != kAudioObjectUnknown) AudioHardwareDestroyAggregateDevice(g_agg);
  g_agg = kAudioObjectUnknown;
  if (g_tap != kAudioObjectUnknown) {
    if (@available(macOS 14.2, *)) AudioHardwareDestroyProcessTap(g_tap);
  }
  g_tap = kAudioObjectUnknown;
  g_sink = nullptr;
}

}  // namespace mac_audio
