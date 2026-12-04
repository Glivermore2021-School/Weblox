#!/usr/bin/env python3
"""Map every wasm `env` import to its JS body and its C definition.

The loader passes one object (`We`) as both the `env` and the WASI namespace, so
the JS implementation of import X is the value of `We.X`, usually a minified
function name.  `WC.h` declares the same imports with wasm2c's encoding
(`_` -> `0x5F`).  This tool joins the two and prints one row per import:

    import  js_bytes  js_file:line  c_file:line  c_bytes  ratio

`--md` writes a Markdown table plus the JS bodies; `--min` filters by JS body
size so the large (candidate-divergence) bodies can be read first.  It is a
mapping tool: equal bodies are not a parity proof, and a small C body is only a
reason to read both.

Usage (use the WC.h the build actually compiles against, not a stale cache):
  python3 tools/import_map.py build/deno-old/mirror/files/WebClient.js \
      build-749/engine/include/WC.h
  python3 tools/import_map.py ... --md docs/IMPORT-MAP.md --min 250
"""

from __future__ import annotations

import argparse
import hashlib
import os
import re
import sys

IDENT = r"[A-Za-z_$][\w$]*"


def read(path: str) -> str:
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


def js_exports(src: str) -> dict[str, str]:
    """Parse the loader's single import object: name -> minified value."""
    start = src.find("We={")
    if start < 0:
        raise SystemExit("WebClient.js: no `We={` import object found")
    end = src.find("}", start)
    if end < 0:
        raise SystemExit("WebClient.js: unterminated `We` object")
    entries: dict[str, str] = {}
    for part in src[start + 4 : end].split(","):
        name, sep, value = part.partition(":")
        if not sep:
            continue
        name, value = name.strip(), value.strip()
        if re.fullmatch(IDENT, name) and re.fullmatch(IDENT, value):
            entries[name] = value
    return entries


def function_body(src: str, start: int) -> str:
    """Return the text of the function that starts at `start` (a `function` or
    an arrow body), using a brace matcher that skips strings and comments."""
    brace = src.find("{", start)
    if brace < 0 or brace - start > 400:
        return ""
    depth = 0
    i = brace
    quote = ""
    while i < len(src):
        ch = src[i]
        if quote:
            if ch == "\\":
                i += 2
                continue
            if ch == quote:
                quote = ""
        elif ch in "\"'`":
            quote = ch
        elif ch == "/" and i + 1 < len(src) and src[i + 1] == "/":
            nl = src.find("\n", i)
            i = len(src) if nl < 0 else nl
            continue
        elif ch == "/" and i + 1 < len(src) and src[i + 1] == "*":
            close = src.find("*/", i + 2)
            i = len(src) if close < 0 else close + 1
        elif ch == "{":
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                return src[brace : i + 1]
        i += 1
    return src[brace : brace + 4000]


def js_definition(src: str, ident: str, entries: dict[str, str]) -> tuple[str, str]:
    """Resolve `ident` through alias chains; return (final_name, body)."""
    seen: set[str] = set()
    current = ident
    for _ in range(12):
        if current in seen:
            return current, ""
        seen.add(current)
        # `function name(`, `name = function`, `name = () =>`, `name=...`.
        patterns = [
            (rf"function\s+{re.escape(current)}\s*\(", "function"),
            (rf"(?<![\w$.]){re.escape(current)}\s*=\s*function\b", "assign"),
            (rf"(?<![\w$.]){re.escape(current)}\s*=\s*\(", "arrow"),
            (rf"(?<![\w$.]){re.escape(current)}\s*=\s*{IDENT}\s*=>", "arrow"),
            (rf"(?<![\w$.]){re.escape(current)}\s*=\s*{IDENT}", "alias"),
            (rf"(?<![\w$.]){re.escape(current)}\s*=\s*", "assign"),
        ]
        found = None
        for pattern, kind in patterns:
            for match in re.finditer(pattern, src):
                # Skip the import-object entry `name:value` and strings.
                before = src[max(0, match.start() - 1) : match.start()]
                if before in (":", '"', "'", "`"):
                    continue
                found = (match, kind)
                break
            if found:
                break
        if not found:
            return current, ""
        match, kind = found
        if kind == "alias":
            current = match.group(0).rsplit("=", 1)[1].strip()
            continue
        if kind == "arrow":
            rest = src[match.end() - 1 :]
            close = rest.find("=>")
            if close < 0:
                return current, rest[:4000]
            after = match.end() - 1 + close + 2
            while after < len(src) and src[after] == " ":
                after += 1
            if src[after : after + 1] == "{":
                return current, function_body(src, after)
            end = src.find(",", after)
            return current, src[after : end if end >= 0 else after + 4000]
        return current, function_body(src, match.start())
    return current, ""


def c_definitions(src_root: str) -> dict[str, tuple[str, int]]:
    """short import name -> (file, line) of a hand-written or macro definition."""
    found: dict[str, tuple[str, int]] = {}
    files = sorted(
        n
        for n in os.listdir(src_root)
        if n.endswith((".c", ".h"))
    )
    for name in files:
        if not name.endswith((".c", ".h")):
            continue
        path = os.path.join(src_root, name)
        if name in {"WC.h", "WC-impl.h"}:
            continue
        text = read(path)
        base = os.path.basename(path)
        for line_no, line in enumerate(text.splitlines(), 1):
            for fn in re.finditer(r"w2c_env_[0-9A-Za-z_$]+", line):
                short = fn.group(0)[len("w2c_env_") :].replace("0x5F", "_")
                found.setdefault(short, (base, line_no))
            for fn in re.finditer(r"w2c_wasi__snapshot__preview1_(\w+)", line):
                found.setdefault(fn.group(1), (base, line_no))
            # Callback setters are generated by macros; record the macro line.
            for fn in re.finditer(
                r"(?:WIN_REGISTER|WIN_REGISTER_GAMEPAD|WS_SETTER)\s*\(\s*(\w+)",
                line,
            ):
                found.setdefault(fn.group(1), (base, line_no))
            for fn in re.finditer(r"#define\s+(?:WIN_REGISTER|WS_SETTER)\s*\(", line):
                del fn
    return found


def c_imports(header: str) -> list[tuple[str, str]]:
    """(JS import name, wasm2c function name) for every w2c_env function."""
    rows: list[tuple[str, str]] = []
    for line in header.splitlines():
        match = re.search(r"\b(w2c_env_(0x5F)*[\w$]+)\s*\(struct w2c_env\*", line)
        if not match:
            continue
        fn = match.group(1)
        if fn in ("w2c_env_memory", "w2c_env_instance"):
            continue
        short = fn[len("w2c_env_") :]
        js = short.replace("0x5F", "_")
        rows.append((js, fn))
    return rows


def c_name(js_name: str) -> str:
    match = re.fullmatch(r"(?:w2c_env_)?(.*)", js_name)
    raw = match.group(1) if match else js_name
    return "w2c_env_" + raw.replace("_", "0x5F")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("webclient_js")
    ap.add_argument("wc_h")
    ap.add_argument("--src", default="src")
    ap.add_argument("--md")
    ap.add_argument("--min", type=int, default=0, help="only rows with a JS body at least this large")
    ap.add_argument("--limit", type=int, default=0)
    args = ap.parse_args()

    src = read(args.webclient_js)
    header = read(args.wc_h)
    entries = js_exports(src)
    cdefs = c_definitions(args.src)

    rows = []
    missing_js = []
    missing_c = []
    for js_name, fn in c_imports(header):
        if js_name not in entries:
            missing_js.append(js_name)
            continue
        final, body = js_definition(src, entries[js_name], entries)
        short = fn[len("w2c_env_") :].replace("0x5F", "_")
        cplace = cdefs.get(short)
        if not cplace:
            cplace = cdefs.get(short.lstrip("_"))
        if not cplace:
            cplace = cdefs.get(js_name)
        if not cplace:
            missing_c.append(js_name)
        cbytes = 0
        if cplace:
            text = read(os.path.join(args.src, cplace[0]))
            lines = text.splitlines()
            snippet = "\n".join(lines[cplace[1] - 1 : cplace[1] + 60])
            brace = snippet.find("{")
            if brace >= 0:
                cbytes = len(function_body(snippet, 0))
        rows.append(
            {
                "import": js_name,
                "value": entries[js_name],
                "final": final,
                "body": body,
                "js_bytes": len(body),
                "c_file": cplace[0] if cplace else "-",
                "c_line": cplace[1] if cplace else 0,
                "c_name": c_name(js_name),
                "c_bytes": cbytes,
            }
        )

    rows.sort(key=lambda r: (-r["js_bytes"], r["import"]))
    table_rows = rows
    if args.min:
        rows = [r for r in rows if r["js_bytes"] >= args.min]
    if args.limit:
        rows = rows[: args.limit]

    if args.md:
        def digest(path: str) -> str:
            return hashlib.sha256(read(path).encode("utf-8")).hexdigest()

        out = [
            "# Import map",
            "",
            f"Generated by `tools/import_map.py` from `{args.webclient_js}` and",
            f"`{args.wc_h}`. `js` is the resolved JS body; `c` is the C body at the",
            "recorded line (macro-generated setters report the macro call). Byte",
            "sizes only order the reading: they are not a fidelity score.",
            "",
            f"- `WebClient.js`: {len(src):,} B, SHA-256 `{digest(args.webclient_js)}`",
            f"- `WC.h`: {len(header):,} B, SHA-256 `{digest(args.wc_h)}`",
            f"- rows: {len(table_rows)} `env` functions; JS bodies shown for the",
            f"  {len(rows)} at least {args.min} B",
            "",
            "| Import | JS bytes | JS value | C | C bytes |",
            "| --- | ---: | --- | --- | ---: |",
        ]
        for r in table_rows:
            out.append(
                f"| `{r['import']}` | {r['js_bytes']} | `{r['final']}` | "
                f"`{r['c_file']}:{r['c_line']}` `{r['c_name']}` | {r['c_bytes']} |"
            )
        out += ["", "## JS bodies", ""]
        for r in rows:
            out += [f"### `{r['import']}` ({r['js_bytes']} B)", "", "```js", r["body"], "```", ""]
        with open(args.md, "w", encoding="utf-8") as f:
            f.write("\n".join(out))
        print(f"wrote {args.md}: {len(rows)} rows")

    width = max((len(r["import"]) for r in rows), default=10)
    for r in rows:
        ratio = (r["js_bytes"] / r["c_bytes"]) if r["c_bytes"] else 0
        print(
            f"{r['import']:<{width}}  {r['js_bytes']:>6}  "
            f"{r['c_file']}:{r['c_line']:<5} {r['c_bytes']:>5}  {ratio:5.1f}x  "
            f"{r['value']}->{r['final']}"
        )

    if missing_js:
        print(f"\nnot in the JS import object ({len(missing_js)}): {', '.join(missing_js)}")
    if missing_c:
        print(f"\nno C definition found ({len(missing_c)}): {', '.join(missing_c)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
