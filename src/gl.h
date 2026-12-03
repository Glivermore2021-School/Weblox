// WebGL/GLES import layer.  SDL3 creates the context; every import dispatches
// to a real function pointer from SDL_GL_GetProcAddress, or to GLAD's resolved
// global when GLAD is built.  Missing entry points return an error/invalid GL
// value instead of fabricated capabilities.
#ifndef WEBLOX_GL_H
#define WEBLOX_GL_H

#include "host.h"
#include "window.h"

#include <stdbool.h>

#if defined(WEBLOX_HAVE_GLAD_GLES2)
#include <glad/gles2.h>
#endif

bool gl_init(weblox_gl_proc_fn loader);
bool gl_ready(void);

// The driver strings cached at gl_init(), for read_host_info_*().  They fall
// back to the old browser-style values before the context exists.
const char* gl_vendor_string(void);
const char* gl_renderer_string(void);
void gl_shutdown(void);

// Call once per frame after the engine has drawn (no-op: GL is immediate).
void gl_flush(void);

// Read the default framebuffer into a binary P6 PPM.  Diagnostics only: it
// answers "did the frame reach the drawable", which draw counters cannot.
bool gl_capture_ppm(const char* path);

#endif
