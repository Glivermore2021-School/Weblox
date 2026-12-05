#!/usr/bin/env python3
"""Convert `WebClient.fsindex.txt` into the flat asset list `vfs.c` registers.

The web client no longer publishes `data/meta.json` (the 1ef deployment returns
403).  `WasmPlayer.js` fetches `WebClient.fsindex.txt` from the engine base URL
and hands the bytes to `rbx_fs_load_index`, so that file is the authoritative
asset list for a client build.

Format (verified on version-1ef59424f70d4932, 56,239 bytes):

    rbxfsindex 1
    <prefix-bytes>\t<path-suffix>\t<size>\\n
    ...

`prefix-bytes` is how many bytes of the *previous* path are reused; the full
path is that prefix plus `path-suffix`.  Lengths are bytes, not characters, so
every field is handled as bytes.  The result is the `[{"path","size"}]` array
parsed by `src/vfs.c`.

Usage: fsindex_to_meta.py <WebClient.fsindex.txt> <out.json>
Prints `assets=<n> total_bytes=<n>` to stderr.
"""

from __future__ import annotations

import json
import sys
from pathlib import Path

HEADER = b"rbxfsindex 1"


def parse(data: bytes) -> list[dict[str, object]]:
    if not data.startswith(HEADER):
        raise ValueError("not a rbxfsindex file (bad header)")

    pos = data.find(b"\n", len(HEADER))
    if pos < 0:
        raise ValueError("truncated header")
    pos += 1

    assets: list[dict[str, object]] = []
    previous = b""
    end = len(data)
    while pos < end:
        tab = data.find(b"\t", pos)
        if tab < 0:
            raise ValueError(f"truncated record at byte {pos}")
        prefix_field = data[pos:tab]
        if not prefix_field.isdigit():
            raise ValueError(f"malformed prefix at byte {pos}")

        start = tab + 1
        tab = data.find(b"\t", start)
        if tab < 0:
            raise ValueError(f"truncated path at byte {start}")
        suffix = data[start:tab]

        start = tab + 1
        nl = data.find(b"\n", start)
        if nl < 0:
            nl = end
        size_field = data[start:nl].rstrip(b"\r")
        if not size_field.isdigit():
            raise ValueError(f"malformed size at byte {start}")

        prefix = int(prefix_field)
        if prefix > len(previous):
            raise ValueError(f"prefix {prefix} exceeds previous path at byte {pos}")
        path = previous[:prefix] + suffix
        assets.append({"path": path.decode("utf-8"), "size": int(size_field)})
        previous = path
        pos = nl + 1

    return assets


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: fsindex_to_meta.py <WebClient.fsindex.txt> <out.json>",
              file=sys.stderr)
        return 2
    source, out = Path(sys.argv[1]), Path(sys.argv[2])
    assets = parse(source.read_bytes())
    if not assets:
        print("error: index contains no assets", file=sys.stderr)
        return 1
    out.parent.mkdir(parents=True, exist_ok=True)
    # Bytes, not write_text: on Windows text mode translates "\n" to CRLF,
    # while .gitattributes checks data/meta.json out with LF.  Run 47532587605
    # failed the Windows asset-index comparison for exactly that reason.
    out.write_bytes((json.dumps(assets, separators=(",", ":")) + "\n").encode())
    total = sum(int(a["size"]) for a in assets)
    print(f"assets={len(assets)} total_bytes={total}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
