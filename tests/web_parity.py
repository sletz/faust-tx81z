#!/usr/bin/env python3
"""Differential test of the web version against the original Cmajor patch.

Renders cases with the web engine in Node (tests/render-web.mjs: the WASM
modules built by faust-rs, hosted by web/tx81z-engine.js with its Cmajor-style
voice allocation) and with `cmaj render`, and compares them like
tests/parity.py. Note times sit on a 384-frame grid: whole 128-frame web
blocks and whole 1 ms MIDI ticks, never on a 512-frame cmaj block start.

Usage: tests/web_parity.py [-k SUBSTRING] [--tolerance-db -60]
"""

import argparse
import array
import json
import os
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))
import parity  # noqa: E402

NODE = os.environ.get("NODE", "node")
GRID = 384


def cases():
    snap = lambda f: parity.avoid_cmaj_block_starts(int(round(f / GRID)) * GRID, GRID)
    phrase = [(1536, 30000, 48, 100), (33600, 52000, 55, 70), (56000, 76000, 60, 127),
              (80000, 110000, 36, 80)]
    chord = [(1536, 40000, p, 96) for p in (48, 52, 55, 59, 62)]
    out = []
    for n, program in enumerate(parity.PROGRAMS, start=1):
        out.append((f"program{n:02d}-{program['name']}", program["values"], phrase, 136000))
        out.append((f"program{n:02d}-chord", program["values"], chord, 72000))
    # More notes than voices. The stolen voice is the one Cmajor picks, but
    # Cmajor sends it note-off and note-on in one frame, so its envelope keeps
    # its level; a Faust voice needs the gate to fall, which restarts the
    # attack from 0. A documented difference: reported, not required.
    out.append(("info:ten-notes-stealing", parity.PROGRAMS[0]["values"],
                [(1536 + 4608 * k, 60000, 40 + 3 * k, 100) for k in range(10)], 80000))
    out.append(("same-note-repeated", parity.PROGRAMS[1]["values"],
                [(1536 + 9600 * k, 7680 + 9600 * k, 60, 100) for k in range(6)], 72000))
    return [(name, values, [(snap(a), snap(b), p, v) for a, b, p, v in notes], frames)
            for name, values, notes, frames in out]


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("-k", default="")
    parser.add_argument("--tolerance-db", type=float, default=-60.0)
    args = parser.parse_args()
    failures = total = 0
    for name, values, notes, frames in cases():
        if args.k not in name:
            continue
        total += 1
        with tempfile.TemporaryDirectory() as tmp:
            folder = pathlib.Path(tmp)
            ref = parity.render_cmajor(values, notes, frames, folder)
            (folder / "case.json").write_text(json.dumps(
                {"values": values, "notes": notes, "frames": frames, "sampleRate": parity.RATE}))
            subprocess.run([NODE, str(ROOT / "tests" / "render-web.mjs"), str(folder / "case.json"),
                            str(folder / "web.f32")], check=True, cwd=ROOT)
            got = array.array("f")
            got.frombytes((folder / "web.f32").read_bytes())
        result = parity.compare(ref, got)
        ok = result["peak"] > 1e-4 and result["max_error_db"] <= args.tolerance_db
        informative = name.startswith("info:")
        if informative:
            total -= 1
        else:
            failures += not ok
        label = "info" if informative else "ok  " if ok else "FAIL"
        print(f"{label} {name:34s} peak {result['peak']:.3f}  "
              f"max err {result['max_error_db']:7.1f} dB  rms err {result['rms_error_db']:7.1f} dB"
              f"  (frame {result['worst_frame']})", flush=True)
    print(f"\n{total - failures}/{total} cases within {args.tolerance_db} dB")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
