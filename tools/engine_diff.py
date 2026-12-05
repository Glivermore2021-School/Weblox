#!/usr/bin/env python3
"""Diff two engine builds: import surface, exports and file identity.

Usage:
    python3 tools/engine_diff.py OLD NEW
    python3 tools/engine_diff.py old/WC.h new/WC.h
    python3 tools/engine_diff.py old/WebClient.wasm new/WebClient.wasm
    python3 tools/engine_diff.py .cache/engine-static/x-linux-x64 \
                                .cache/gen-749

Each argument is a wasm module, a generated `WC.h`, or a directory containing
one (`WC.h`, `include/WC.h` or `WebClient.wasm`).

Why this exists
---------------
`ENGINE-UPDATE.md` asks two questions that a file hash cannot answer: did the
new client import anything the host does not implement, and did an export the
host calls move or disappear?  `tools/wasm_imports.py` answers the first for
one module; this tool answers both across two builds, and it also accepts the
generated header, which is what the host actually compiles against.

Export names that look like `f<number>` are build-local.  A new client
renumbers them wholesale, so their set is reported as a count only; a *named*
export disappearing is the signal that matters.

Exit status: 0 normally, 1 with --fail-on-change when the import or export set
differs, 2 when an input cannot be read.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from wasm_imports import parse_imports, uleb, unmangle  # noqa: E402

# Require the call parenthesis: the header also has struct bitfields such as
# `data_segment_dropped_w2c_WebClient_d0`, which are not functions.
HEADER_IMPORT = re.compile(r"\bw2c_env_([A-Za-z0-9_]+)\s*\(")
HEADER_EXPORT = re.compile(r"\bw2c_WebClient_([A-Za-z0-9_]+)\s*\(")
NUMERIC_EXPORT = re.compile(r"f\d+")


def sha256(path: str) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def parse_exports(path: str) -> list[str]:
    data = open(path, "rb").read()
    if data[:4] != b"\0asm":
        raise SystemExit(f"{path}: not a wasm module")
    pos = 8
    names: list[str] = []
    while pos < len(data):
        section = data[pos]
        pos += 1
        size, pos = uleb(data, pos)
        end = pos + size
        if section == 7:  # export section
            count, pos = uleb(data, pos)
            for _ in range(count):
                n, pos = uleb(data, pos)
                names.append(data[pos : pos + n].decode("utf-8", "replace"))
                pos += n
                pos += 1  # kind
                _, pos = uleb(data, pos)  # index
        pos = end
    return names


def resolve(path: str) -> str:
    if not os.path.isdir(path):
        if not os.path.isfile(path):
            raise SystemExit(f"{path}: no such file or directory")
        return path
    for rel in ("WC.h", os.path.join("include", "WC.h"), "WebClient.wasm"):
        candidate = os.path.join(path, rel)
        if os.path.isfile(candidate):
            return candidate
    raise SystemExit(f"{path}: no WC.h, include/WC.h or WebClient.wasm in it")


def surface(path: str) -> dict:
    path = resolve(path)
    with open(path, "rb") as f:
        magic = f.read(4)
    info = {
        "path": path,
        "kind": "wasm" if magic == b"\0asm" else "header",
        "size": os.path.getsize(path),
        "sha256": sha256(path),
    }
    if info["kind"] == "wasm":
        imports = parse_imports(path)
        env = {i["name"] for i in imports if i["kind"] == 0 and i["module"] == "env"}
        wasi = {
            i["name"]
            for i in imports
            if i["kind"] == 0 and i["module"] == "wasi_snapshot_preview1"
        }
        exports = set(parse_exports(path))
        info["exports"] = exports
        info["imports"] = env
        info["wasi"] = wasi
        info["wasi_count"] = len(wasi)
    else:
        text = open(path, encoding="utf-8", errors="replace").read()
        info["imports"] = {unmangle(n) for n in HEADER_IMPORT.findall(text)}
        info["imports"].discard("memory")
        info["exports"] = {unmangle(n) for n in HEADER_EXPORT.findall(text)}
        info["wasi_count"] = None
    info["named_exports"] = {n for n in info["exports"] if not NUMERIC_EXPORT.fullmatch(n)}
    info["numeric_exports"] = len(info["exports"]) - len(info["named_exports"])
    return info


def names(values: set[str], limit: int) -> list[str]:
    ordered = sorted(values)
    if limit and len(ordered) > limit:
        return ordered[:limit] + [f"... and {len(ordered) - limit} more"]
    return ordered


def show(label: str, info: dict) -> None:
    print(f"{label:3s} {info['path']}")
    print(
        f"    {info['kind']:6s} {info['size']:,} B  sha256 {info['sha256']}"
    )
    line = f"    imports {len(info['imports'])} env"
    if info["wasi_count"] is not None:
        line += f", {info['wasi_count']} wasi"
    line += (
        f"  exports {len(info['exports'])}"
        f" ({len(info['named_exports'])} named, {info['numeric_exports']} f<number>)"
    )
    print(line)


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Diff the import/export surface of two engine builds."
    )
    parser.add_argument("old", metavar="OLD")
    parser.add_argument("new", metavar="NEW")
    parser.add_argument("--json", action="store_true", help="machine-readable output")
    parser.add_argument(
        "--fail-on-change",
        action="store_true",
        help="exit 1 when the import or export set differs",
    )
    parser.add_argument(
        "--limit",
        type=int,
        default=40,
        help="max names listed per direction (0 = all, default 40)",
    )
    args = parser.parse_args()

    old = surface(args.old)
    new = surface(args.new)
    added_imports = new["imports"] - old["imports"]
    removed_imports = old["imports"] - new["imports"]
    added_exports = new["exports"] - old["exports"]
    removed_exports = old["exports"] - new["exports"]
    added_named = {n for n in added_exports if not NUMERIC_EXPORT.fullmatch(n)}
    removed_named = {n for n in removed_exports if not NUMERIC_EXPORT.fullmatch(n)}
    changed = bool(
        added_imports or removed_imports or added_exports or removed_exports
    )

    report = {
        "old": {k: old[k] for k in ("path", "kind", "size", "sha256")},
        "new": {k: new[k] for k in ("path", "kind", "size", "sha256")},
        "identical": old["sha256"] == new["sha256"],
        "imports": {
            "old": len(old["imports"]),
            "new": len(new["imports"]),
            "added": sorted(added_imports),
            "removed": sorted(removed_imports),
        },
        "exports": {
            "old": len(old["exports"]),
            "new": len(new["exports"]),
            "added": sorted(added_exports),
            "removed": sorted(removed_exports),
            "named_added": sorted(added_named),
            "named_removed": sorted(removed_named),
            "numeric_old": old["numeric_exports"],
            "numeric_new": new["numeric_exports"],
        },
    }

    if args.json:
        print(json.dumps(report, indent=2))
    else:
        show("old", old)
        show("new", new)
        if report["identical"]:
            print("files are byte-identical")
        print(
            f"imports  {len(old['imports'])} -> {len(new['imports'])}"
            f"  (+{len(added_imports)} -{len(removed_imports)})"
        )
        for name in names(added_imports, args.limit):
            print(f"  + {name}")
        for name in names(removed_imports, args.limit):
            print(f"  - {name}")
        print(
            f"exports  {len(old['exports'])} -> {len(new['exports'])}"
            f"  (+{len(added_exports)} -{len(removed_exports)})"
        )
        print(
            f"  named  {len(old['named_exports'])} -> {len(new['named_exports'])}"
            f"  (+{len(added_named)} -{len(removed_named)})"
        )
        for name in names(added_named, args.limit):
            print(f"    + {name}")
        for name in names(removed_named, args.limit):
            print(f"    - {name}")
        if old["numeric_exports"] != new["numeric_exports"]:
            print(
                f"  f<number>  {old['numeric_exports']} -> {new['numeric_exports']}"
                " (renumbered per build; only the count is comparable)"
            )

    if changed and args.fail_on_change:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
