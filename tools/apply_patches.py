#!/usr/bin/env python3
"""Apply `tools/patches/*.patch` to a WABT source tree, idempotently.

Used by `tools/wasm2c/CMakeLists.txt` as FetchContent's PATCH_COMMAND and by
CI.  Re-running it on an already patched tree is a no-op, which matters because
FetchContent can re-populate a source directory without re-running the stamp.

Usage:
    apply_patches.py <source-dir> <patch-dir> [--check]

`--check` reports whether every patch is either already applied or applies
cleanly, without modifying anything.  Exits non-zero on the first patch that
neither state holds, printing the failing hunks.
"""

from __future__ import annotations

import shutil
import subprocess
import sys
from pathlib import Path


def run(cmd: list[str], cwd: Path) -> subprocess.CompletedProcess[str]:
    return subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, text=True)


def git_tool() -> str | None:
    return shutil.which("git")


def patch_tool() -> str | None:
    return shutil.which("patch")


def reverse_check(tool: str, patch: Path, cwd: Path) -> bool:
    if tool == "git":
        return run(["git", "apply", "--reverse", "--check", str(patch)],
                   cwd).returncode == 0
    return run(["patch", "-p1", "-R", "--dry-run", "-f", "-i", str(patch)],
               cwd).returncode == 0


def forward_check(tool: str, patch: Path, cwd: Path) -> subprocess.CompletedProcess[str]:
    if tool == "git":
        return run(["git", "apply", "--check", str(patch)], cwd)
    return run(["patch", "-p1", "--dry-run", "-f", "-i", str(patch)], cwd)


def apply(tool: str, patch: Path, cwd: Path) -> subprocess.CompletedProcess[str]:
    if tool == "git":
        return run(["git", "apply", "--whitespace=nowarn", str(patch)], cwd)
    return run(["patch", "-p1", "-f", "-i", str(patch)], cwd)


def main() -> int:
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    check_only = "--check" in sys.argv[1:]
    if len(args) != 2:
        print("usage: apply_patches.py <source-dir> <patch-dir> [--check]",
              file=sys.stderr)
        return 2

    source, patch_dir = Path(args[0]).resolve(), Path(args[1]).resolve()
    patches = sorted(patch_dir.glob("*.patch"))
    if not patches:
        print(f"error: no patches in {patch_dir}", file=sys.stderr)
        return 1
    if not (source / "CMakeLists.txt").is_file():
        print(f"error: {source} is not a WABT source tree", file=sys.stderr)
        return 1

    tool = "git" if git_tool() else ("patch" if patch_tool() else None)
    if tool is None:
        print("error: neither git nor patch is available", file=sys.stderr)
        return 1

    for patch in patches:
        if reverse_check(tool, patch, source):
            print(f"{patch.name}: already applied")
            continue
        probe = forward_check(tool, patch, source)
        if probe.returncode != 0:
            print(f"{patch.name}: does not apply to {source}", file=sys.stderr)
            print(probe.stdout, file=sys.stderr)
            return 1
        if check_only:
            print(f"{patch.name}: applies cleanly")
            continue
        result = apply(tool, patch, source)
        if result.returncode != 0:
            print(f"{patch.name}: apply failed", file=sys.stderr)
            print(result.stdout, file=sys.stderr)
            return 1
        print(f"{patch.name}: applied")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
