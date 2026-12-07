// SDL3 playback for the 0.749 wasm2c WebClient engine.
//
// The browser's ScriptProcessor calls FMOD_JS_MixFunction(frames) and the mix
// routine then invokes asm-const 9185137(ptr, offset, frames, channels) to copy
// interleaved Float32 samples into Web Audio.  We emulate that handoff with a
// ring buffer: the host loop calls the mix export, the asm const fills the
// ring, and SDL's audio callback drains it.  Silence is written on underrun so
// a late engine turn never produces a device error.
//
// The ring is a single-producer / single-consumer (SPSC) lock-free queue:
// the main thread produces, the SDL audio callback consumes.  Atomic indices
// with acquire/release ordering replace the mutex, removing lock contention
// from the audio callback path (matching Chrome's AudioWorklet data transfer).
#include "web_audio.h"

#include "guest.h"

#include <SDL3/SDL.h>

#include <stdatomic.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define WEBLOX_AUDIO_RATE 48000
#define WEBLOX_AUDIO_CHANNELS 2
#define WEBLOX_AUDIO_RING_FRAMES 4096 /* ~85 ms of stereo at 48 kHz */
#define WEBLOX_AUDIO_MIX_FRAMES 512

static SDL_AudioStream* g_stream;
static float g_ring[WEBLOX_AUDIO_RING_FRAMES * WEBLOX_AUDIO_CHANNELS];
/* SPSC indices in sample units (not frames). */
static _Atomic size_t g_write_idx;
static _Atomic size_t g_read_idx;
static const size_t g_capacity = WEBLOX_AUDIO_RING_FRAMES * WEBLOX_AUDIO_CHANNELS;
static u64 g_written, g_played, g_underruns;
static u32 g_mix_frames = WEBLOX_AUDIO_MIX_FRAMES;
static bool g_ready;

static void audio_callback(void* userdata, SDL_AudioStream* stream,
                           int additional_amount, int total_amount) {
  (void)userdata;
  (void)total_amount;
  const size_t want_frames =
      (size_t)(additional_amount / (int)(WEBLOX_AUDIO_CHANNELS * sizeof(float)));
  if (!want_frames) return;

  float buf[2048 * WEBLOX_AUDIO_CHANNELS];
  size_t frames = want_frames;
  if (frames > 2048) frames = 2048;

  size_t r = atomic_load_explicit(&g_read_idx, memory_order_relaxed);
  size_t w = atomic_load_explicit(&g_write_idx, memory_order_acquire);
  size_t avail = (w >= r) ? (w - r) : (g_capacity - r + w);
  size_t n = frames * WEBLOX_AUDIO_CHANNELS;
  if (n > avail) n = avail;
  /* Round down to whole frames. */
  n = (n / WEBLOX_AUDIO_CHANNELS) * WEBLOX_AUDIO_CHANNELS;

  for (size_t i = 0; i < n; ++i) {
    buf[i] = g_ring[(r + i) % g_capacity];
  }
  size_t new_r = (r + n) % g_capacity;
  atomic_store_explicit(&g_read_idx, new_r, memory_order_release);
  g_played += n / WEBLOX_AUDIO_CHANNELS;
  if (n / WEBLOX_AUDIO_CHANNELS < frames) ++g_underruns;

  if (n / WEBLOX_AUDIO_CHANNELS < frames)
    memset(buf + n, 0,
           (frames - n / WEBLOX_AUDIO_CHANNELS) * WEBLOX_AUDIO_CHANNELS *
               sizeof(float));
  SDL_PutAudioStreamData(stream, buf,
                         (int)(frames * WEBLOX_AUDIO_CHANNELS * sizeof(float)));
}

bool weblox_audio_init(void) {
  if (g_stream) return true;
  if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return false;

  SDL_AudioSpec spec;
  memset(&spec, 0, sizeof spec);
  spec.format = SDL_AUDIO_F32;
  spec.channels = WEBLOX_AUDIO_CHANNELS;
  spec.freq = WEBLOX_AUDIO_RATE;
  g_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec,
                                       audio_callback, NULL);
  if (!g_stream) {
    fprintf(stderr, "[audio] SDL_OpenAudioDeviceStream failed: %s\n",
            SDL_GetError());
    return false;
  }
  if (!SDL_ResumeAudioDevice(SDL_GetAudioStreamDevice(g_stream))) {
    fprintf(stderr, "[audio] SDL_ResumeAudioDevice failed: %s\n",
            SDL_GetError());
    return false;
  }
  fprintf(stderr, "[audio] SDL3 stream ready: %d Hz %dch f32\n", spec.freq,
          spec.channels);
  return true;
}

void weblox_audio_write(const unsigned char* guest_base, u32 ptr, u32 frames,
                        u32 channels) {
  if (!frames) return;
  static int logged;
  if (!logged) {
    logged = 1;
    fprintf(stderr, "[audio] first mix handoff: ptr=%u frames=%u channels=%u\n",
            ptr, frames, channels);
  }
  const float* src = (const float*)(guest_base + ptr);
  if (!guest_ptr(ptr, (size_t)frames * channels * sizeof(float))) return;

  size_t w = atomic_load_explicit(&g_write_idx, memory_order_relaxed);
  size_t r = atomic_load_explicit(&g_read_idx, memory_order_acquire);

  for (u32 frame = 0; frame < frames; ++frame) {
    /* Check if ring is full: advancing write by channels would collide with read. */
    size_t next_w = (w + WEBLOX_AUDIO_CHANNELS) % g_capacity;
    if (next_w == r) break; /* full */
    if (channels == 1) {
      g_ring[w % g_capacity] = src[frame];
      g_ring[(w + 1) % g_capacity] = src[frame];
    } else {
      g_ring[w % g_capacity] = src[frame * channels];
      g_ring[(w + 1) % g_capacity] =
          src[frame * channels + (channels > 1 ? 1 : 0)];
    }
    w = next_w;
  }
  atomic_store_explicit(&g_write_idx, w, memory_order_release);
  g_written += frames;
}

void weblox_audio_set_ready(u32 frames) {
  if (frames >= 64 && frames <= 8192) g_mix_frames = frames;
  g_ready = true;
  fprintf(stderr, "[audio] engine ready: mix_frames=%u\n", g_mix_frames);
}

bool weblox_audio_ready(void) { return g_ready; }

void weblox_audio_service(w2c_WebClient* inst) {
  if (!g_stream || !inst || !g_ready) return;
  size_t w = atomic_load_explicit(&g_write_idx, memory_order_relaxed);
  size_t r = atomic_load_explicit(&g_read_idx, memory_order_relaxed);
  size_t avail = (w >= r) ? (w - r) : (g_capacity - r + w);
  size_t level_frames = avail / WEBLOX_AUDIO_CHANNELS;
  /* Keep the ring at ~2 quanta so playback latency stays low. */
  if (level_frames >= (size_t)g_mix_frames * 2) return;
  size_t room_frames = (g_capacity / WEBLOX_AUDIO_CHANNELS) - level_frames;
  if (room_frames < g_mix_frames) return;
  w2c_WebClient_FMOD_JS_MixFunction(inst, g_mix_frames);
}

void weblox_audio_stats(u64* written, u64* played, u64* underruns) {
  if (written) *written = g_written;
  if (played) *played = g_played;
  if (underruns) *underruns = g_underruns;
}
