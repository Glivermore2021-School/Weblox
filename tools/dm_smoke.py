#!/usr/bin/env python3
"""Joined-client (DataModel) smoke check for the clean C host.

`ctest`'s `smoke` test only proves that the engine instantiates and prints
SMOKE_OK; it never joins.  This check runs a real join and asserts the four
things that make a frame possible, in order:

  1. the engine's join hook fired              -> `EXPERIENCE JOINED`
  2. the replication schema arrived            -> `Assigned peer id = N`
  3. a DataModel was handed to the services    -> `[onServiceProvider]`
  4. the renderer produced a non-black frame   -> draws > 0 and a capture with
                                                  at least one non-zero pixel

It needs a real session cookie, so it is not a hosted-CI leg: the cookie is
never committed (AGENTS.md) and the browser client cannot be authenticated in
CI.  Run it locally before a release or after a transport change.

    WC_COOKIE_FILE=/path/to/cookie.txt python3 tools/dm_smoke.py
    WC_PLACE=1818 WEBLOX_BIN=./build-749/weblox python3 tools/dm_smoke.py

Exit status is 0 only when every check passes; the missing checks are printed
one per line.  `DM_SMOKE_OK` on success, `DM_SMOKE_FAIL` otherwise.
"""
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def env_default(name, default):
    value = os.environ.get(name)
    return value if value else default


def run_host(binary, run_ms, capture_prefix):
    env = dict(os.environ)
    env["WEBLOX_RUN_MS"] = str(run_ms)
    env["WEBLOX_CAPTURE_PPM"] = capture_prefix
    env["WEBLOX_CAPTURE_EVERY"] = "100"
    # A headless CI box has no display; SDL still needs one for the GLES
    # window.  DISPLAY is inherited when set (the normal local case).
    proc = subprocess.run(
        [binary],
        cwd=ROOT,
        env=env,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        timeout=max(120, run_ms / 1000.0 + 120),
    )
    return proc.returncode, proc.stdout.decode("utf-8", "replace")


def nonblack_pixels(path):
    """Return (pixels, nonblack) for a binary PPM, or (0, 0)."""
    with open(path, "rb") as f:
        magic = f.readline().strip()
        if magic != b"P6":
            return 0, 0
        size = f.readline().split()
        while size and size[0].startswith(b"#"):
            size = f.readline().split()
        width, height = int(size[0]), int(size[1])
        f.readline()  # maxval
        data = f.read()
    pixels = min(len(data) // 3, width * height)
    nonblack = sum(
        1
        for i in range(0, pixels * 3, 3)
        if data[i] or data[i + 1] or data[i + 2]
    )
    return pixels, nonblack


def main():
    cookie = os.environ.get("WC_COOKIE_FILE")
    if not cookie or not os.path.exists(cookie):
        print("DM_SMOKE_FAIL: WC_COOKIE_FILE is unset or missing "
              "(the check needs a real session cookie; never commit it)")
        return 1

    binary = env_default("WEBLOX_BIN", os.path.join(ROOT, "build-749", "weblox"))
    if not os.path.isabs(binary):
        binary = os.path.join(ROOT, binary)
    if not os.path.exists(binary):
        print("DM_SMOKE_FAIL: binary not found: %s" % binary)
        return 1

    run_ms = int(env_default("WEBLOX_RUN_MS", "40000"))
    tmpdir = tempfile.mkdtemp(prefix="dm_smoke_")
    prefix = os.path.join(tmpdir, "frame")
    code, log = run_host(binary, run_ms, prefix)

    checks = []

    def check(name, ok, detail=""):
        checks.append((name, bool(ok), detail))

    check("run", code == 0, "exit=%d" % code)
    check("join", "EXPERIENCE JOINED" in log)
    peer = re.search(r"Assigned peer id = (\d+)", log)
    check("schema", peer is not None, "peer=%s" % (peer.group(1) if peer else ""))
    check("dm", "[onServiceProvider]" in log)

    draws = 0
    m = re.search(r"\[gl\] draws=(\d+)", log)
    if m:
        draws = int(m.group(1))
    check("draws", draws > 0, "draws=%d" % draws)

    pixels = nonblack = 0
    frames = sorted(
        f for f in os.listdir(tmpdir) if f.startswith("frame-") and f.endswith(".ppm")
    )
    for name in frames:
        p, nb = nonblack_pixels(os.path.join(tmpdir, name))
        pixels = max(pixels, p)
        nonblack = max(nonblack, nb)
    check("nonblack", nonblack > 0, "nonblack=%d of %d" % (nonblack, pixels))

    logpath = os.path.join(tmpdir, "host.log")
    with open(logpath, "w") as f:
        f.write(log)

    missing = [c for c in checks if not c[1]]
    if missing:
        print("DM_SMOKE_FAIL: " + ", ".join(c[0] for c in missing))
        for name, _, detail in checks:
            print("  %-8s %s %s" % (name, "ok" if _ else "MISSING", detail))
        print("  log: %s" % logpath)
        print("  frames: %s" % (", ".join(frames) if frames else "none"))
        return 1

    print(
        "DM_SMOKE_OK join=1 schema=1 dm=1 draws=%d nonblack=%d frames=%d"
        % (draws, nonblack, len(frames))
    )
    print("  log: %s" % logpath)
    return 0


if __name__ == "__main__":
    sys.exit(main())
