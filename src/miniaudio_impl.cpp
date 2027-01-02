// The one translation unit holding the miniaudio implementation (third_party/miniaudio, 0.11.21, as in our Neon
// port): WASAPI loopback capture of the PC's output (music.cpp) and WAV / MP3 / FLAC decoding for tests.
#define MA_ENABLE_ONLY_SPECIFIC_BACKENDS
#define MA_ENABLE_WASAPI
#ifdef __linux__
#define MA_ENABLE_PULSEAUDIO   // (the Linux port: linux_audio.h)
#endif
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MINIAUDIO_IMPLEMENTATION
#include "miniaudio.h"
