#!/usr/bin/env python3
"""Create a clang VFS overlay that fixes generated WC-impl.h atomics.

The published generated header contains non-atomic aliases for shared-memory
operations and three no-op static inline wait/notify helpers.  We never edit
the Release asset: a corrected copy is written into the build directory and a
clang VFS overlay maps the original path to it.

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

# Shared-memory ops that were redirected to their non-atomic counterparts.
NONATOMIC_ALIAS = re.compile(
    rb"^#define i(?:32|64)_atomic_[^\r\n]*_shared_default32\([^\r\n]*\r?\n",
    re.MULTILINE,
)

REDIRECTS = b"""
/* Build-time fix: redirect WABT's no-op atomic wait/notify stubs. */
extern wasm_rt_shared_memory_t g_mem;
u32 weblox_atomic_notify(wasm_rt_shared_memory_t* mem, u32 address, u32 count);
u32 weblox_atomic_wait32(wasm_rt_shared_memory_t* mem, u32 address, u32 value, u64 timeout);
u32 weblox_atomic_wait64(wasm_rt_shared_memory_t* mem, u32 address, u64 value, u64 timeout);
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

    data, count = NONATOMIC_ALIAS.subn(b"", source.read_bytes())
    if count == 0:
        raise SystemExit(f"no non-atomic aliases found in {source}")
    data = data.rstrip() + b"\n" + REDIRECTS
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
    print(f"stripped {count} non-atomic aliases", file=sys.stderr)
    print(overlay.as_posix())
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
