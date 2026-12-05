// The one rule every guest access depends on: guest_ptr() must accept exactly
// the bytes inside linear memory and reject everything else, including a
// zero-length view past the end.  Run by ctest as `guest_bounds`.
#include "guest.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static unsigned char arena[64];

int main(void) {
  memset(arena, 0, sizeof arena);
  // g_mem.data is an atomic pointer in WABT's shared-memory type.
  g_mem.data = (_Atomic volatile uint8_t*)arena;
  g_mem.size = sizeof arena;

  assert(guest_ptr(0, 0) == arena);
  assert(guest_ptr(0, sizeof arena) == arena);
  assert(guest_ptr(sizeof arena - 1, 1) == arena + sizeof arena - 1);
  assert(guest_ptr(sizeof arena, 0) == arena + sizeof arena);
  assert(guest_ptr(sizeof arena, 1) == NULL);
  assert(guest_ptr(sizeof arena + 1, 0) == NULL);
  assert(guest_ptr(0, sizeof arena + 1) == NULL);

  memcpy(arena, "hello", 6);
  assert(strcmp(guest_str(0), "hello") == 0);
  assert(strcmp(guest_str(6), "") == 0);
  // An unterminated string is not a string: guest_str returns "".
  arena[63] = 'x';
  assert(strcmp(guest_str(63), "") == 0);

  guest_put_u32(60, 0x12345678u);
  u32 roundtrip = 0;
  memcpy(&roundtrip, arena + 60, sizeof roundtrip);
  assert(roundtrip == 0x12345678u);

  // 62 + 4 crosses the end: nothing may be written.
  arena[62] = 0xaa;
  arena[63] = 0xbb;
  guest_put_u32(62, 0xffffffffu);
  assert(arena[62] == 0xaa);
  assert(arena[63] == 0xbb);

  guest_put_u64(60, 0);
  assert(arena[60] == 0x78);

  puts("guest bounds OK");
  return 0;
}
