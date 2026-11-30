#!/usr/bin/env python3
"""Create a clang VFS overlay that supplies real atomic wait/notify.

The generated header comes in two shapes:

* old (the f807 bundle): static inline no-op wait/notify stubs, calls pass
  (base, size, address, expected, timeout), and the 31 atomic
  ``*_shared_default32`` aliases have to be stripped.  The non-atomic
  load/store aliases stay; they are valid wrappers.
* new (WABT 1.0.42 + tools/patches/0001..0003): external
  ``wasm_rt_atomic_*`` declarations, calls pass (memory, address, expected,
  timeout), and there are no aliases.  ``src/atomics.c`` implements the
  declared functions, so no redirect is needed.

The overlay redirects only the old shape to the host's real atomics in
``src/atomics.c`` without editing the released header.

With --trap-trace, TRAP() is also redirected to log the generated C source line
of every wasm trap.  This keeps O3 builds fast while making trap PCs readable.

Usage: make_overlay.py <path/to/WC-impl.h> <output-dir> [--trap-trace]
Prints the path of the overlay JSON file.
"""

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

# Shared-memory ops that were redirected to their non-atomic counterparts in
# the old header.  The new header has none; a zero count is valid.
NONATOMIC_ALIAS = re.compile(
    rb"^#define i(?:32|64)_atomic_[^\r\n]*_shared_default32\([^\r\n]*\r?\n",
    re.MULTILINE,
)

# The old header defines the helpers; the new header only declares them.
OLD_ATOMIC_HELPERS = re.compile(
    rb"static\s+inline[^;{]*wasm_rt_atomic_wait32"
)

OLD_REDIRECTS = b"""
/* Build-time fix: redirect the old no-op stubs to the host's real atomics. */
u32 weblox_atomic_notify(wasm_rt_shared_memory_t* mem, u32 address, u32 count);
u32 weblox_atomic_wait32(wasm_rt_shared_memory_t* mem, u32 address, u32 expected, u64 timeout);
u32 weblox_atomic_wait64(wasm_rt_shared_memory_t* mem, u32 address, u64 expected, u64 timeout);
extern wasm_rt_shared_memory_t g_mem;
#define wasm_rt_atomic_notify(base, size, address, count) \\
  weblox_atomic_notify(&g_mem, (address), (count))
#define wasm_rt_atomic_wait32(base, size, address, expected, timeout) \\
  weblox_atomic_wait32(&g_mem, (address), (expected), (timeout))
#define wasm_rt_atomic_wait64(base, size, address, expected, timeout) \\
  weblox_atomic_wait64(&g_mem, (address), (expected), (timeout))
"""

TRAP_TRACE = b"""
/* Diagnostic: report the generated C source line of every wasm trap. */
#include <stdio.h>
static inline void weblox_trap_site(const char* file, int line, int code) {
  fprintf(stderr, "[trapsite] %s:%d code=%d\\n", file, line, code);
  wasm_rt_trap((wasm_rt_trap_t)code);
}
#undef TRAP
#define TRAP(x) (weblox_trap_site(__FILE__, __LINE__, WASM_RT_TRAP_##x), 0)
"""


def main() -> int:
    args = [a for a in sys.argv[1:] if a != "--trap-trace"]
    trap_trace = "--trap-trace" in sys.argv[1:]
    if len(args) != 2:
        print("usage: make_overlay.py WC-impl.h OUTPUT_DIR [--trap-trace]",
              file=sys.stderr)
        return 2
    source = Path(args[0]).resolve()
    out_dir = Path(args[1]).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)

    original = source.read_bytes()
    data, count = NONATOMIC_ALIAS.subn(b"", original)
    old_header = OLD_ATOMIC_HELPERS.search(original) is not None

    data = data.rstrip() + b"\n"
    if old_header:
        data += OLD_REDIRECTS
    if trap_trace:
        data += b"\n" + TRAP_TRACE

    corrected = out_dir / "WC-impl-atomic.h"
    corrected.write_bytes(data)
    overlay = out_dir / "atomic-headers.json"
    overlay.write_text(
        json.dumps(
            {
                "version": 0,
                "roots": [
                    {
                        "type": "file",
                        "name": source.as_posix(),
                        "external-contents": corrected.as_posix(),
                    }
                ],
            }
        ),
        encoding="utf-8",
    )
    shape = "old no-op" if old_header else "new declared"
    print(f"stripped {count} atomic aliases ({shape} atomic header)",
          file=sys.stderr)
    print(overlay.as_posix())
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
