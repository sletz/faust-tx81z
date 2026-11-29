#!/usr/bin/env python3
"""Differential test: Faust port vs the original Cmajor patch.

For every case, the original `TX81Z.cmajor` is rendered with `cmaj render`
(its parameter defaults rewritten to the case's settings, notes given as a
MIDI file) and `dsp/tx81z.dsp` with faustprobe (same settings through --set, same
notes through --note, 8 voices, effect.dsp on the mix). Both run in single
precision at 48 kHz. A case passes when the largest sample difference stays
60 dB under the reference peak (one documented case has its own bound).

Usage: tests/parity.py [-k SUBSTRING] [--keep DIR] [--tolerance-db -60]
Environment: CMAJ, FAUSTPROBE (default: from PATH).
"""

import argparse
import json
import math
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
from tx81z_params import cmajor_parameters, faust_path, check_faust_params  # noqa: E402
from wavio import read_wav, write_midi  # noqa: E402

RATE = 48000
CMAJ = os.environ.get("CMAJ", "cmaj")
FAUSTPROBE = os.environ.get("FAUSTPROBE", "faustprobe")
PARAMS = cmajor_parameters()
PROGRAMS = json.loads((ROOT / "presets" / "programs.json").read_text())

# MIDI timing: 500 ticks per quarter at 0.5 s per quarter = one tick per
# millisecond, 48 frames at 48 kHz, which cmaj converts without rounding (a
# finer grid lands some notes one frame early). Note times are snapped to this
# grid for both engines. cmaj render also delays events at tick 0, so notes
# start later.
TICKS_PER_QUARTER, TEMPO_US, FRAMES_PER_TICK = 500, 500000, 48


def avoid_cmaj_block_starts(frame, step):
    """cmaj render drops a MIDI event that falls exactly on the start of one of
    its 512-frame blocks (and delays one at frame 0): move it by one grid step."""
    return frame + step if frame % 512 == 0 else frame


def snap(notes):
    grid = lambda f: avoid_cmaj_block_starts(int(round(f / FRAMES_PER_TICK)) * FRAMES_PER_TICK,
                                             FRAMES_PER_TICK)
    return [(grid(on), grid(off), pitch, vel) for on, off, pitch, vel in notes]


def ops(setting, values):
    """{osc1<setting>In: v1, ...} for a list of four operator values."""
    return {f"osc{i + 1}{setting}In": v for i, v in enumerate(values)}


def all_ops(setting, value):
    return ops(setting, [value] * 4)


def build_cases():
    cases = []
    phrase = [(1600, 30000, 48, 100), (33600, 52000, 55, 70), (56000, 76000, 60, 127)]
    chord = [(1600, 40000, p, 96) for p in (48, 52, 55, 59, 62)]

    for n, program in enumerate(PROGRAMS, start=1):
        cases.append((f"program{n:02d}-{program['name']}", program["values"], phrase + [
            (80000, 110000, 36, 80)], 136000))
        cases.append((f"program{n:02d}-chord", program["values"], chord, 72000))

    for algorithm in range(1, 9):
        for wave in range(1, 9):
            settings = {"algorithmIn": algorithm, **all_ops("Waveshape", wave),
                        **ops("Feedback", [0, 0, 0, 5])}
            cases.append((f"alg{algorithm}-wave{wave}", settings,
                          [(1600, 14000, 57, 110)], 24000))

    cases += [
        # Feedback 7 on every operator crosses a period-doubling transient during
        # the attack: for about ten samples it amplifies float rounding
        # differences (sin/pow implementations) to -43 dB, then both engines
        # reconverge (rms error -84 dB). Hence its own bound.
        ("feedback-all-7", {"algorithmIn": 8, **all_ops("Feedback", 7)}, [(1600, 30000, 45, 100)], 48000,
         {"max_error_db": -40.0, "rms_error_db": -80.0}),
        ("fixed-frequencies", {"algorithmIn": 1, **ops("Fixed", [0, 110.5, 440, 37.2])},
         [(1600, 30000, 60, 100)], 48000),
        ("ratios", {"algorithmIn": 1, **ops("FreqMultiplier", [1, 3.5, 7.13, 0])},
         [(1600, 30000, 60, 100)], 48000),
        ("transpose+24", {"pitchOffsetIn": 24}, [(1600, 20000, 40, 100)], 30000),
        ("transpose-24", {"pitchOffsetIn": -24}, [(1600, 20000, 90, 100)], 30000),
        ("volume-48", {"volumeIn": -48}, [(1600, 20000, 50, 100)], 30000),
        ("velocity-kvs7", {**all_ops("KVS", 7)}, [(1600, 12000, 50, 20), (16000, 28000, 50, 64),
                                                   (32000, 44000, 50, 127)], 52000),
        ("rate-scaling-3", {**all_ops("RateScaling", 3), **all_ops("DecayRate1", 12)},
         [(1600, 20000, 20, 100), (24000, 42000, 64, 100), (46000, 64000, 116, 100)], 80000),
        ("slow-attack-early-release", {**all_ops("AttackRate", 6)},
         [(1600, 9000, 52, 100)], 60000),
        ("retrigger-in-release", {**all_ops("ReleaseRate", 2)},
         [(1600, 9000, 52, 100), (14000, 22000, 52, 100), (26000, 34000, 52, 100)], 70000),
        ("decay2-ends-held-note", {**all_ops("DecayRate1", 25), **all_ops("DecayRate2", 28),
                                   **all_ops("DecayLevel", 6)}, [(1600, 60000, 50, 100)], 70000),
        ("decay1-hold-sustain", {**all_ops("DecayRate1", 0), **all_ops("DecayLevel", 15)},
         [(1600, 30000, 50, 100)], 50000),
        ("negative-phase-wave3", {"algorithmIn": 1, **all_ops("Waveshape", 3),
                                  **ops("Level", [99, 99, 99, 99])}, [(1600, 30000, 45, 127)], 40000),
        ("eight-voices", {}, [(1600 + 800 * k, 40000, 40 + 5 * k, 100) for k in range(8)], 60000),
        ("extreme-notes", {"pitchOffsetIn": 0}, [(1600, 12000, 1, 100), (16000, 26000, 127, 100)], 36000),
    ]
    return cases


def patched_cmajor(settings, folder):
    """Copies the patch with its init annotations replaced by the case's settings."""
    source = (ROOT / "reference" / "cmajor" / "TX81Z.cmajor").read_text()
    for endpoint, value in settings.items():
        pattern = re.compile(r"(input event (?:float|int)\s+" + endpoint + r"\s+\[\[.*?init:\s*)(-?[\d.]+)")
        source, count = pattern.subn(lambda m: m.group(1) + repr(value), source)
        if count != 1:
            raise ValueError(f"unknown endpoint {endpoint}")
    (folder / "TX81Z.cmajor").write_text(source)
    manifest = json.loads((ROOT / "reference" / "cmajor" / "TX81Z.cmajorpatch").read_text())
    manifest.pop("view", None)
    manifest.pop("worker", None)
    (folder / "TX81Z.cmajorpatch").write_text(json.dumps(manifest))
    return folder / "TX81Z.cmajorpatch"


def render_cmajor(settings, notes, frames, folder):
    patch = patched_cmajor(settings, folder)
    events = []
    for on, off, pitch, vel in notes:
        events += [(on // FRAMES_PER_TICK, [0x90, pitch, vel]),
                   (off // FRAMES_PER_TICK, [0x80, pitch, 0])]
    write_midi(folder / "notes.mid", events, TICKS_PER_QUARTER, TEMPO_US)
    out = folder / "cmajor.wav"
    subprocess.run([CMAJ, "render", f"--length={frames}", f"--rate={RATE}", "--channels=1",
                    f"--midi={folder / 'notes.mid'}", f"--output={out}", str(patch)],
                   check=True, capture_output=True)
    return read_wav(out)[1][0]


def faust_command(settings, notes, frames, out):
    command = [FAUSTPROBE, "--nvoices", "8", "--effect", str(ROOT / "dsp" / "effect.dsp"),
               "--sr", str(RATE), "-n", str(frames), "--quiet", "--out", str(out)]
    by_id = {p["id"]: p for p in PARAMS}
    for endpoint, value in settings.items():
        command += ["--set", f"{faust_path(by_id[endpoint])}={value}"]
    for on, off, pitch, vel in notes:
        command += ["--note", f"{pitch}:{vel}@{on}..{off}"]
    return command + [str(ROOT / "dsp" / "tx81z.dsp")]


def render_faust(settings, notes, frames, folder):
    out = folder / "faust.wav"
    subprocess.run(faust_command(settings, notes, frames, out), check=True, capture_output=True,
                   cwd=ROOT)
    return read_wav(out)[1][0]


def compare(reference, candidate):
    n = min(len(reference), len(candidate))
    peak = max(abs(x) for x in reference[:n])
    errors = [abs(a - b) for a, b in zip(reference[:n], candidate[:n])]
    worst = max(errors)
    where = errors.index(worst)
    rms = math.sqrt(sum(e * e for e in errors) / n)
    db = (lambda x: 20 * math.log10(x / peak) if x > 0 and peak > 0 else -math.inf)
    return {"peak": peak, "max_error_db": db(worst), "rms_error_db": db(rms), "worst_frame": where}


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("-k", default="", help="only run cases whose name contains this")
    parser.add_argument("--keep", type=pathlib.Path, help="keep the renders in this folder")
    parser.add_argument("--tolerance-db", type=float, default=-60.0)
    parser.add_argument("--json", type=pathlib.Path, help="write the results as JSON")
    args = parser.parse_args()

    mismatches = check_faust_params(FAUSTPROBE)
    if mismatches:
        print("parameter mismatch:\n  " + "\n  ".join(mismatches))
        return 1

    results, failures = [], 0
    for name, settings, notes, frames, *bounds in build_cases():
        bound = bounds[0] if bounds else {"max_error_db": args.tolerance_db}
        if args.k not in name:
            continue
        notes = snap(notes)
        with tempfile.TemporaryDirectory() as tmp:
            folder = pathlib.Path(tmp)
            ref = render_cmajor(settings, notes, frames, folder)
            got = render_faust(settings, notes, frames, folder)
            result = {"case": name, **compare(ref, got)}
            if args.keep:
                target = args.keep / name
                target.mkdir(parents=True, exist_ok=True)
                for f in ("cmajor.wav", "faust.wav", "notes.mid"):
                    shutil.copy(folder / f, target / f)
        ok = result["peak"] > 1e-4 and all(result[k] <= v for k, v in bound.items())
        failures += not ok
        results.append({**result, "pass": ok})
        print(f"{'ok  ' if ok else 'FAIL'} {name:34s} peak {result['peak']:.3f}  "
              f"max err {result['max_error_db']:7.1f} dB  rms err {result['rms_error_db']:7.1f} dB"
              f"  (frame {result['worst_frame']})", flush=True)

    if args.json:
        args.json.parent.mkdir(parents=True, exist_ok=True)
        args.json.write_text(json.dumps(results, indent=1))
    print(f"\n{len(results) - failures}/{len(results)} cases within {args.tolerance_db} dB")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
