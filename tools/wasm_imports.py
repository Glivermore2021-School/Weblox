#!/usr/bin/env python3
"""Audit a wasm module's import section against a generated WC.h.

Usage:
    python3 tools/wasm_imports.py WebClient.wasm
    python3 tools/wasm_imports.py WebClient.wasm --diff WC.h
    python3 tools/wasm_imports.py WebClient.wasm --diff WC.h --fail-on-missing

Why this exists
---------------
The wasm import section is the authority for what the client requires.  The
generated header is the authority for what the compiled engine can call.
wasm2c names an import `w2c_env_<name>`, mangling every non-alphanumeric byte
as `0x5F` (so `__asyncjs__rbx_opfs_get` becomes
`w2c_env_0x5F_asyncjs_0x5Frbx_opfs_get`).

A name present in the wasm but absent from the header means the generated C
does not contain that feature, not that the client never uses it.  The known
case was the retired `f807` header: 59 `wgpu*`/`emwgpu*` imports plus
`presentBrowserFrame` and `applyPendingBrowserCanvasResize` are in the wasm and
in WebClient.js but were absent from that WC.h.  The pinned `1ef` header
declares all of them, so this tool should now report 0 missing.

Exit status is 0 unless --fail-on-missing is passed and something is missing.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from collections import Counter


def uleb(data: bytes, i: int) -> tuple[int, int]:
    result = 0
    shift = 0
    while True:
        byte = data[i]
        i += 1
        result |= (byte & 0x7F) << shift
        if not byte & 0x80:
            return result, i
        shift += 7


def parse_imports(path: str) -> list[dict]:
    data = open(path, "rb").read()
    if data[:4] != b"\0asm":
        raise SystemExit(f"{path}: not a wasm module")
    pos = 8
    imports: list[dict] = []
    while pos < len(data):
        section = data[pos]
        pos += 1
        size, pos = uleb(data, pos)
        end = pos + size
        if section == 2:
            count, pos = uleb(data, pos)
            for _ in range(count):
                n, pos = uleb(data, pos)
                module = data[pos : pos + n].decode("utf-8", "replace")
                pos += n
                n, pos = uleb(data, pos)
                name = data[pos : pos + n].decode("utf-8", "replace")
                pos += n
                kind = data[pos]
                pos += 1
                imports.append({"module": module, "name": name, "kind": kind})
                if kind == 0:  # function
                    _, pos = uleb(data, pos)
                elif kind == 1:  # table
                    pos += 1
                    flags, pos = uleb(data, pos)
                    _, pos = uleb(data, pos)
                    if flags & 1:
                        _, pos = uleb(data, pos)
                elif kind == 2:  # memory
                    flags, pos = uleb(data, pos)
                    _, pos = uleb(data, pos)
                    if flags & 1:
                        _, pos = uleb(data, pos)
                elif kind == 3:  # global
                    pos += 2
                elif kind == 4:  # tag
                    _, pos = uleb(data, pos)
                else:
                    raise SystemExit(f"unknown import kind {kind}")
        pos = end
    return imports


def unmangle(name: str) -> str:
    """Turn wasm2c's 0x5F encoding back into the wasm import name."""
    return name.replace("0x5F", "_")


def header_names(path: str) -> set[str]:
    text = open(path, encoding="utf-8", errors="replace").read()
    return {
        unmangle(name)
        for name in re.findall(r"w2c_env_([A-Za-z0-9_]+)", text)
        if name != "memory"
    }


def classify(name: str) -> str:
    lower = name.lower()
    if lower.startswith("gl"):
        return "gl"
    if "gpu" in lower or name in {
        "presentBrowserFrame",
        "applyPendingBrowserCanvasResize",
    }:
        return "webgpu"
    if name.startswith("rbx_wasm_rna"):
        return "webtransport"
    if name.startswith("__asyncjs__rbx_opfs"):
        return "opfs"
    if name.startswith("_embind") or name.startswith("embind"):
        return "embind"
    if name.startswith("emscripten_") or name.startswith("_emscripten"):
        return "emscripten"
    return "other"


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("wasm")
    parser.add_argument("--diff", metavar="WC.h")
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--fail-on-missing", action="store_true")
    args = parser.parse_args()

    imports = parse_imports(args.wasm)
    functions = [i for i in imports if i["kind"] == 0]
    env = [i["name"] for i in functions if i["module"] == "env"]
    wasi = [i["name"] for i in functions if i["module"] == "wasi_snapshot_preview1"]
    memories = [i for i in imports if i["kind"] == 2]

    report = {
        "total": len(imports),
        "env_functions": len(env),
        "wasi_functions": len(wasi),
        "memories": [(i["module"], i["name"]) for i in memories],
        "by_class": dict(Counter(classify(n) for n in env)),
    }

    missing: list[str] = []
    if args.diff:
        declared = header_names(args.diff)
        missing = sorted(set(env) - declared)
        report["declared_in_header"] = len(declared)
        report["missing_from_header"] = len(missing)
        report["missing"] = missing

    if args.json:
        print(json.dumps(report, indent=2))
    else:
        print(f"imports: {report['total']}")
        print(f"  env functions:  {report['env_functions']}")
        print(f"  wasi functions: {report['wasi_functions']}")
        print(f"  memories:       {report['memories']}")
        print("  env by class:")
        for name, count in sorted(report["by_class"].items()):
            print(f"    {name:12s} {count}")
        if args.diff:
            print(f"declared in {args.diff}: {report['declared_in_header']}")
            print(f"missing from header:      {report['missing_from_header']}")
            for name in missing:
                print(f"  - {name}")

    if missing and args.fail_on_missing:
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
