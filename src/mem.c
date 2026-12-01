#include "host.h"

// The instance the library's modules reach through host.h.  It is defined here,
// not in the demo executable, because libwebloxhost.a references it: a consumer
// that links the archive must not be required to define it.
w2c_WebClient* weblox_instance;

void* weblox_mem_base(void) { return (void*)g_mem.data; }

uint64_t weblox_mem_size(void) { return g_mem.size; }
