// Audio input for Neon (see audio.h), on miniaudio: file playback (WAV, MP3, FLAC, Ogg Vorbis) through the default
// output device, or WASAPI loopback capture of the PC's own output. Whatever is heard is mixed to mono into a ring;
// each frame the newest 2048 samples become Neon's 20 band levels.
//
// Neon's input (sub_92438B50 reads it): 20 levels 0..1, low to high; its own no-audio fallback fills them with
// (sin + 1) * 0.5. On the console they came from the system music player; what it computed exactly is unknown,
// so the bands here are log-spaced 50 Hz - 16 kHz, each normalised to its own recent peak.

#include "audio.h"

#include "miniaudio.h"

#ifdef __APPLE__
#include "mac_audio.h"   // (the collection's src/: the macOS port's system audio tap)
#endif

#include <rex/cvar.h>
#include <rex/logging.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

REXCVAR_DEFINE_STRING(neon_audio, "", "Neon",
                      "Music for Neon: a WAV / MP3 / FLAC / OGG file or a folder of them (played in order, "
                      "looping), \"fake\" for a test signal, or empty to listen to whatever the PC is playing");
REXCVAR_DEFINE_INT32(neon_audio_volume, 100, "Neon", "File playback volume, percent");

namespace neon_audio {
namespace {

constexpr uint32_t PlaybackRate = 48000;
constexpr uint32_t RingSize = 1 << 16;  // mono samples, a power of two
constexpr uint32_t FftSize = 2048;
constexpr double LowestHz = 50.0, HighestHz = 16000.0;

enum class Mode { Fake, Loopback, Files };
std::atomic<Mode> g_mode{Mode::Fake};

// Mono samples: the audio thread writes, the render thread reads the newest FftSize.
float g_ring[RingSize];
std::atomic<uint64_t> g_written{0};
std::atomic<uint32_t> g_sample_rate{PlaybackRate};

void PushFrames(const float* frames, uint32_t count, uint32_t channels) {
  const uint64_t written = g_written.load(std::memory_order_relaxed);
  for (uint32_t i = 0; i < count; ++i) {
    float sum = 0.0f;
    for (uint32_t c = 0; c < channels; ++c)
      sum += frames[i * channels + c];
    g_ring[(written + i) & (RingSize - 1)] = sum / float(channels);
  }
  g_written.store(written + count, std::memory_order_release);
}

ma_device g_device;
bool g_device_started = false;

std::mutex g_now_playing_mutex;
std::string g_now_playing;

void SetNowPlaying(std::string text) {
  std::lock_guard lock(g_now_playing_mutex);
  g_now_playing = std::move(text);
}

// ---- Loopback capture -------------------------------------------------------------------------------------

void CaptureCallback(ma_device*, void*, const void* input, ma_uint32 frames) {
  if (input != nullptr)
    PushFrames(static_cast<const float*>(input), frames, 2);
}

#ifdef __APPLE__
void TapSink(const float* frames, uint32_t count) { PushFrames(frames, count, 2); }
#endif

bool StartLoopback() {
#ifdef __APPLE__
  // macOS (the port): what the Mac plays, through the collection's Core Audio process tap (needs the user's
  // "System Audio Recording" permission; refused, it hears silence)
  uint32_t rate = 0;
  std::string why;
  if (!mac_audio::StartTap(TapSink, &rate, &why)) {
    REXLOG_ERROR("neon audio: system audio tap unavailable: {}", why);
    return false;
  }
  g_sample_rate = rate;
  REXLOG_INFO("neon audio: listening to the Mac's output (system audio tap, {} Hz)", rate);
  SetNowPlaying("whatever the Mac is playing");
  return true;
#else
  ma_device_config config = ma_device_config_init(ma_device_type_loopback);
  config.capture.format = ma_format_f32;
  config.capture.channels = 2;
  config.sampleRate = 0;  // the output device's own rate
  config.dataCallback = CaptureCallback;
  const ma_backend backends[] = {ma_backend_wasapi};  // loopback is WASAPI-only
  if (ma_device_init_ex(backends, 1, nullptr, &config, &g_device) != MA_SUCCESS) {
    REXLOG_ERROR("neon audio: loopback capture unavailable");
    return false;
  }
  g_sample_rate = g_device.sampleRate;
  if (ma_device_start(&g_device) != MA_SUCCESS) {
    REXLOG_ERROR("neon audio: loopback capture failed to start");
    ma_device_uninit(&g_device);
    return false;
  }
  g_device_started = true;
  REXLOG_INFO("neon audio: listening to the PC's output ({}, {} Hz)", g_device.capture.name, g_device.sampleRate);
  SetNowPlaying("whatever the PC is playing");
  return true;
#endif
}

// ---- File playback ----------------------------------------------------------------------------------------

// Paths in the log and on screen: UTF-8 (path::string() would throw on a name the ANSI code page can't spell).
std::string Utf8(const std::filesystem::path& path) {
  const std::u8string text = path.u8string();
  return std::string(text.begin(), text.end());
}

std::mutex g_playlist_mutex;  // the playlist and track: the next-track thread and PlayFiles
std::vector<std::filesystem::path> g_playlist;
size_t g_track = 0;
std::mutex g_decoder_mutex;  // the playback callback only try_locks it
// Heap-allocated and never copied: a decoder points into itself (its resampler's state), so a copy of an
// initialised one reads freed memory once it resamples - files not at 48 kHz crashed with a divide by zero.
ma_decoder* g_decoder = nullptr;
std::atomic<bool> g_track_ended{false};
float g_volume = 1.0f;

void PlaybackCallback(ma_device*, void* output, const void*, ma_uint32 frames) {
  float* out = static_cast<float*>(output);
  ma_uint64 got = 0;
  if (g_decoder_mutex.try_lock()) {
    const bool open = g_decoder != nullptr;
    if (open)
      ma_decoder_read_pcm_frames(g_decoder, out, frames, &got);
    g_decoder_mutex.unlock();
    if (open && got < frames)
      g_track_ended = true;
  }
  std::memset(out + got * 2, 0, (frames - got) * 2 * sizeof(float));
  PushFrames(out, frames, 2);  // analysed at full level, whatever the volume
  for (ma_uint32 i = 0; i < frames * 2; ++i)
    out[i] *= g_volume;
}

// Makes `decoder` (or nothing) the one playing and frees the previous one.
void SwapDecoder(ma_decoder* decoder) {
  ma_decoder* old;
  {
    std::lock_guard lock(g_decoder_mutex);
    old = std::exchange(g_decoder, decoder);
    g_track_ended = false;
  }
  if (old != nullptr) {
    ma_decoder_uninit(old);
    delete old;
  }
}

// With g_playlist_mutex held.
bool OpenTrack(size_t index) {
  const auto& path = g_playlist[index];
  auto* decoder = new ma_decoder;
  const ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 2, PlaybackRate);
  if (
#ifdef _WIN32
      ma_decoder_init_file_w(path.wstring().c_str(), &config, decoder)
#else
      ma_decoder_init_file(path.c_str(), &config, decoder)
#endif
       != MA_SUCCESS) {
    delete decoder;
    REXLOG_WARN("neon audio: can't decode {}", Utf8(path));
    return false;
  }
  SwapDecoder(decoder);
  g_track = index;
  REXLOG_INFO("neon audio: playing {} ({}/{})", Utf8(path.filename()), index + 1, g_playlist.size());
  SetNowPlaying(Utf8(path.stem()));
  return true;
}

// Opens the next playable track after `index` (wrapping round); false if none can be decoded. With
// g_playlist_mutex held.
bool OpenNextTrack(size_t index) {
  for (size_t tries = 0; tries < g_playlist.size(); ++tries) {
    index = (index + 1) % g_playlist.size();
    if (OpenTrack(index))
      return true;
  }
  return false;
}

bool IsMusicFile(const std::filesystem::path& path) {
  std::string ext = Utf8(path.extension());
  std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  return ext == ".wav" || ext == ".mp3" || ext == ".flac" || ext == ".ogg";
}

// What to play from `sources`, in order: files as given (whatever their extension - the decoder has the final
// say), folders searched recursively for music files, each folder's sorted.
std::vector<std::filesystem::path> CollectMusic(const std::vector<std::filesystem::path>& sources) {
  std::vector<std::filesystem::path> files;
  for (const auto& source : sources) {
    std::error_code error;
    if (std::filesystem::is_directory(source, error)) {
      std::vector<std::filesystem::path> found;
      for (auto it = std::filesystem::recursive_directory_iterator(source, error);
           !error && it != std::filesystem::recursive_directory_iterator(); it.increment(error)) {
        if (it->is_regular_file(error) && IsMusicFile(it->path()))
          found.push_back(it->path());
      }
      std::sort(found.begin(), found.end());
      files.insert(files.end(), found.begin(), found.end());
    } else if (std::filesystem::is_regular_file(source, error)) {
      files.push_back(source);
    }
  }
  return files;
}

bool StartPlaybackDevice() {
  g_volume = std::clamp(REXCVAR_GET(neon_audio_volume), 0, 100) / 100.0f;
  ma_device_config config = ma_device_config_init(ma_device_type_playback);
  config.playback.format = ma_format_f32;
  config.playback.channels = 2;
  config.sampleRate = PlaybackRate;
  config.dataCallback = PlaybackCallback;
  if (ma_device_init(nullptr, &config, &g_device) != MA_SUCCESS) {
    REXLOG_ERROR("neon audio: no audio output device");
    return false;
  }
  if (ma_device_start(&g_device) != MA_SUCCESS) {
    REXLOG_ERROR("neon audio: the audio output device won't start");
    ma_device_uninit(&g_device);
    return false;
  }
  g_device_started = true;
  g_sample_rate = PlaybackRate;

  // Next track when one ends (decoders are opened here, not on the audio thread).
  static std::once_flag next_track_thread;
  std::call_once(next_track_thread, [] {
    std::thread([] {
      for (;;) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (!g_track_ended.exchange(false))
          continue;
        std::lock_guard lock(g_playlist_mutex);
        if (!OpenNextTrack(g_track)) {
          REXLOG_ERROR("neon audio: nothing left that can be played");
          SwapDecoder(nullptr);  // silence, until something else is chosen
        }
      }
    }).detach();
  });
  return true;
}

// ---- Analysis ---------------------------------------------------------------------------------------------

void Fft(std::vector<std::complex<float>>& a) {
  const size_t n = a.size();
  for (size_t i = 1, j = 0; i < n; ++i) {
    size_t bit = n >> 1;
    for (; j & bit; bit >>= 1)
      j ^= bit;
    j ^= bit;
    if (i < j)
      std::swap(a[i], a[j]);
  }
  for (size_t len = 2; len <= n; len <<= 1) {
    const float angle = -2.0f * 3.14159265358979f / float(len);
    const std::complex<float> step(std::cos(angle), std::sin(angle));
    for (size_t i = 0; i < n; i += len) {
      std::complex<float> w(1.0f, 0.0f);
      for (size_t k = 0; k < len / 2; ++k) {
        const std::complex<float> u = a[i + k], v = a[i + k + len / 2] * w;
        a[i + k] = u + v;
        a[i + k + len / 2] = u - v;
        w *= step;
      }
    }
  }
}

struct Analyser {
  std::vector<float> window, samples;
  std::vector<std::complex<float>> spectrum;
  uint32_t band_rate = 0;
  int band_lo[BandCount] = {}, band_hi[BandCount] = {};
  float peak_db[BandCount] = {}, level[BandCount] = {};
  double last_seconds = 0.0;

  Analyser() : window(FftSize), samples(FftSize), spectrum(FftSize) {
    for (uint32_t i = 0; i < FftSize; ++i)
      window[i] = 0.5f - 0.5f * std::cos(2.0f * 3.14159265358979f * float(i) / float(FftSize - 1));
    std::fill(std::begin(peak_db), std::end(peak_db), -60.0f);
  }

  // FFT bins of each band: log-spaced edges, at least one bin per band.
  void SetBands(uint32_t rate) {
    band_rate = rate;
    const double hi_hz = std::min(HighestHz, rate * 0.45);
    for (int b = 0; b < BandCount; ++b) {
      const double f0 = LowestHz * std::pow(hi_hz / LowestHz, double(b) / BandCount);
      const double f1 = LowestHz * std::pow(hi_hz / LowestHz, double(b + 1) / BandCount);
      band_lo[b] = std::max(1, int(f0 * FftSize / rate));
      band_hi[b] = std::max(band_lo[b] + 1, int(f1 * FftSize / rate));
    }
  }

  void Run(float out[BandCount], double seconds) {
    const double dt = std::clamp(seconds - last_seconds, 0.0, 0.1);
    last_seconds = seconds;
    if (const uint32_t rate = g_sample_rate.load(); rate != band_rate)
      SetBands(rate);

    // the newest FftSize samples
    const uint64_t written = g_written.load(std::memory_order_acquire);
    double sum_squares = 0.0;
    for (uint32_t i = 0; i < FftSize; ++i) {
      const uint64_t index = written + i - FftSize;
      const float s = written >= FftSize ? g_ring[index & (RingSize - 1)] : 0.0f;
      sum_squares += double(s) * s;
      spectrum[i] = std::complex<float>(s * window[i], 0.0f);
    }
    const bool silent = std::sqrt(sum_squares / FftSize) < 1e-4;  // below -80 dBFS
    Fft(spectrum);

    // band power in dB; each band against its own recent peak (falling 6 dB/s), but never more than 24 dB below
    // the loudest band's, so faint bands stay faint
    constexpr float RangeDb = 30.0f, PeakFallDbPerSecond = 6.0f, MaxBelowLoudestDb = 24.0f;
    float db[BandCount], loudest = -200.0f;
    for (int b = 0; b < BandCount; ++b) {
      double power = 0.0;
      for (int k = band_lo[b]; k < band_hi[b]; ++k)
        power += std::norm(spectrum[k]);
      db[b] = float(10.0 * std::log10(power / (band_hi[b] - band_lo[b]) + 1e-12));
      peak_db[b] = std::max(db[b], peak_db[b] - float(PeakFallDbPerSecond * dt));
      loudest = std::max(loudest, peak_db[b]);
    }
    // release: fall to the new level with a 0.12 s time constant; rise at once
    const float release = float(std::exp(-dt / 0.12));
    for (int b = 0; b < BandCount; ++b) {
      const float reference = std::max(peak_db[b], loudest - MaxBelowLoudestDb);
      const float target = silent ? 0.0f : std::clamp((db[b] - (reference - RangeDb)) / RangeDb, 0.0f, 1.0f);
      level[b] = target >= level[b] ? target : target + (level[b] - target) * release;
      out[b] = level[b];
    }
  }
};

// The bring-up test signal: a 120 bpm kick in the low bands, an off-beat hat in the high bands, a slow swell.
void FakeBands(float out[BandCount], double seconds) {
  const double beat = std::fmod(seconds * 2.0, 1.0);
  const double kick = std::exp(-beat * 6.0);
  const double hat = std::exp(-std::fmod(beat + 0.5, 1.0) * 12.0);
  const double swell = 0.5 + 0.5 * std::sin(seconds * 0.7);
  for (int i = 0; i < BandCount; ++i) {
    const double t = i / double(BandCount - 1);
    out[i] = float((1.0 - t) * kick * 0.9 + t * hat * 0.6 + 0.3 * swell * std::sin(3.14159 * t));
  }
}

Analyser* g_analyser = nullptr;

}  // namespace

void Start() {
  const std::string source = REXCVAR_GET(neon_audio);
  g_analyser = new Analyser();
  if (source == "fake") {
    g_mode = Mode::Fake;
    REXLOG_INFO("neon audio: test signal");
  } else if (source.empty()) {
    g_mode = StartLoopback() ? Mode::Loopback : Mode::Fake;
  } else if (!PlayFiles({PathFromUtf8(source)})) {
    g_mode = Mode::Fake;
  }
  if (g_mode == Mode::Fake && source != "fake")
    REXLOG_WARN("neon audio: falling back to the test signal");
  if (g_mode == Mode::Fake)
    SetNowPlaying("test signal");
}

bool PlayFiles(const std::vector<std::filesystem::path>& sources) {
  std::vector<std::filesystem::path> files = CollectMusic(sources);
  if (files.empty()) {
    std::string names;
    for (const auto& source : sources)
      names += (names.empty() ? "" : ", ") + Utf8(source);
    REXLOG_WARN("neon audio: no WAV / MP3 / FLAC / OGG files in {}", names);
    return false;
  }
  std::lock_guard lock(g_playlist_mutex);
  std::vector<std::filesystem::path> previous = std::exchange(g_playlist, std::move(files));
  const size_t previous_track = g_track;
  if (!OpenNextTrack(g_playlist.size() - 1)) {
    g_playlist = std::move(previous);
    g_track = previous_track;
    return false;
  }
  if (g_mode != Mode::Files) {
#ifdef __APPLE__
    mac_audio::Stop();   // (the system audio tap, if it was on)
#endif
    if (g_device_started) {  // loopback capture
      ma_device_uninit(&g_device);
      g_device_started = false;
    }
    if (!StartPlaybackDevice()) {
      g_mode = Mode::Fake;
      SetNowPlaying("test signal");
      return false;
    }
    g_mode = Mode::Files;
  }
  return true;
}

bool ListenToPc() {
  std::lock_guard lock(g_playlist_mutex);
  if (g_mode == Mode::Loopback) return true;
  if (g_device_started) {  // the playback device (music files)
    ma_device_uninit(&g_device);
    g_device_started = false;
  }
  if (!StartLoopback()) {
    g_mode = Mode::Fake;
    SetNowPlaying("test signal");
    return false;
  }
  g_mode = Mode::Loopback;
  return true;
}

void GetBands(float out[BandCount], double seconds) {
  if (g_mode == Mode::Fake || g_analyser == nullptr)
    FakeBands(out, seconds);
  else
    g_analyser->Run(out, seconds);
}

std::string NowPlaying() {
  std::lock_guard lock(g_now_playing_mutex);
  return g_now_playing;
}

}  // namespace neon_audio
