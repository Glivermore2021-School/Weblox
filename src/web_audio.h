// Minimal SDL3 audio backend for the wasm2c WebClient engine.
//
// The browser drives FMOD through an AudioWorklet / ScriptProcessor.  In 0.749
// the audio thread calls `FMOD_JS_MixFunction(frames)` and then asm-const
// 9185137 hands the mixed interleaved Float32 PCM back to the page.  Here we
// call the mix function from the host loop and feed an SDL audio stream from
// the resulting ring buffer.
#ifndef WEBLOX_WEB_AUDIO_H
#define WEBLOX_WEB_AUDIO_H

#include "host.h"

#include <stdbool.h>

// Open the default playback device at 48 kHz stereo Float32.  Idempotent.
bool weblox_audio_init(void);

// Called from asm-const 9185137 with the guest pointer to interleaved f32 PCM.
void weblox_audio_write(const unsigned char* guest_base, u32 ptr, u32 frames,
                        u32 channels);

// Set by asm-const 9185073 (ScriptProcessor buffer size) and 9185412/9185819
// (device ready).  The host must not call the mix export before this.
void weblox_audio_set_ready(u32 frames);
bool weblox_audio_ready(void);

// Call from the host loop: tops up the ring by running one mix quantum.
void weblox_audio_service(w2c_WebClient* inst);

// Diagnostics: frames written / played / underruns.
void weblox_audio_stats(u64* written, u64* played, u64* underruns);

#endif
