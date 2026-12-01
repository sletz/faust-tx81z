#!/usr/bin/env python3
"""Differential test: Faust port vs the original Cmajor patch.

For every case, the original `TX81Z.cmajor` is rendered with `cmaj render`
(its parameter defaults rewritten to the case's settings, notes given as a
MIDI file) and `dsp/tx81z.dsp` with faustprobe (same settings through --set, same
notes through --note, 8 voices, effect.dsp on the mix). Both run in single
precision at 48 kHz. A case passes when the largest sample difference stays
60 dB under the reference peak (one documented case has its own bound).

Some factory voices are chaotic: OP4 at feedback 7 with a high level or
ratio amplifies float rounding until the waveform is no longer the same,
in Cmajor itself as much as between the engines (see chaos_check). Such a
voice passes as "chaos" when Cmajor, with OP4's frequency moved by 4 ulps,
misses the sample bound too, and Faust stays as close to Cmajor as that
moved Cmajor does in loudness (20 ms RMS envelope) and in spectrum (third
octaves): the same sound, not the same samples.

With --cmajor-patch, the candidate is that Cmajor patch rendered by `cmaj
render` instead of the Faust code run by faustprobe: bench/generated/cmajfaust,
the Faust code compiled to Cmajor (bench/gen_bench.py), has the same endpoints.

Usage: tests/parity.py [-k SUBSTRING] [--keep DIR] [--tolerance-db -60] [--cmajor-patch PATCH]
Environment: CMAJ, FAUSTPROBE (default: from PATH).
"""

import argparse
import cmath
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

    # The 128 factory voices, A01 to D32.
    for program in PROGRAMS:
        cases.append((f"{program['label']}-{program['name']}", program["values"], phrase + [
            (80000, 110000, 36, 80)], 136000))
        cases.append((f"{program['label']}-chord", program["values"], chord, 72000))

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


def patched_cmajor(settings, folder, patch=ROOT / "reference" / "cmajor" / "TX81Z.cmajorpatch"):
    """Copies a patch (the original by default) with the init annotations of its
    endpoints replaced by the case's settings; without its view and worker."""
    manifest = json.loads(patch.read_text())
    sources = manifest["source"] if isinstance(manifest["source"], list) else [manifest["source"]]
    texts = {name: (patch.parent / name).read_text() for name in sources}
    for endpoint, value in settings.items():
        pattern = re.compile(r"(input event (?:float|int)\s+" + endpoint + r"\s+\[\[.*?init:\s*)(-?[\d.]+)")
        count = 0
        for name, text in texts.items():
            texts[name], n = pattern.subn(lambda m: m.group(1) + repr(value), text)
            count += n
        if count != 1:
            raise ValueError(f"unknown endpoint {endpoint}")
    for name, text in texts.items():
        (folder / name).write_text(text)
    manifest.pop("view", None)
    manifest.pop("worker", None)
    (folder / patch.name).write_text(json.dumps(manifest))
    return folder / patch.name


def render_cmajor(settings, notes, frames, folder, patch=None):
    patch = patched_cmajor(settings, folder, *([patch] if patch else []))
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


# Statistical comparison of chaotic voices: a 20 ms RMS envelope (windows
# within 40 dB of the loudest) and a third-octave spectrum averaged over 16
# Hann windows of 4096 frames (bands within 40 dB of the strongest).
ENVELOPE_WINDOW = 960
CHAOS_NUDGE = 2.0 ** -21        # 4 ulps of a float32 frequency setting
CHAOS_FLOOR = {"envelope_db": 0.5, "spectrum_db": 1.0}


def _fft(x):
    if len(x) == 1:
        return x
    even, odd = _fft(x[0::2]), _fft(x[1::2])
    half = len(x) // 2
    twiddled = [cmath.exp(-2j * math.pi * k / len(x)) * odd[k] for k in range(half)]
    return [even[k] + twiddled[k] for k in range(half)] + [even[k] - twiddled[k] for k in range(half)]


def envelope(x):
    w = ENVELOPE_WINDOW
    return [math.sqrt(sum(v * v for v in x[i:i + w]) / w) for i in range(0, len(x) - w + 1, w)]


def third_octaves(x, size=4096, windows=16):
    hann = [0.5 - 0.5 * math.cos(2 * math.pi * i / size) for i in range(size)]
    power = [0.0] * (size // 2)
    for n in range(windows):
        start = round(n * (len(x) - size) / (windows - 1))
        spectrum = _fft([complex(x[start + i] * hann[i]) for i in range(size)])
        for k in range(size // 2):
            power[k] += abs(spectrum[k]) ** 2
    edges = [50 * 2 ** (i / 3) for i in range(30)]   # 50 Hz to 20 kHz
    return [sum(power[k] for k in range(size // 2) if lo <= k * RATE / size < hi)
            for lo, hi in zip(edges, edges[1:])]


def distances(reference, candidate):
    """Largest level differences, in dB, of the envelopes and the spectra."""
    def worst(a, b, floor, scale):
        top = max(a)
        return max((abs(scale * math.log10(max(p, 1e-30) / max(q, 1e-30)))
                    for p, q in zip(a, b) if max(p, q) > top * floor), default=0.0)
    return {"envelope_db": worst(envelope(reference), envelope(candidate), 0.01, 20),
            "spectrum_db": worst(third_octaves(reference), third_octaves(candidate), 1e-4, 10)}


def chaos_check(settings, notes, frames, folder, reference, candidate, tolerance_db, render=None):
    """For a case that misses the sample bound: renders Cmajor again with OP4's
    frequency moved by CHAOS_NUDGE. Returns the measures and whether the case
    passes as chaotic (see the module's docstring)."""
    moved = dict(settings)
    key = "osc4FreqMultiplierIn" if settings.get("osc4FreqMultiplierIn", 1.0) else "osc4FixedIn"
    moved[key] = settings.get(key, next(p["init"] for p in PARAMS if p["id"] == key)) * (1 + CHAOS_NUDGE)
    nudged = render_cmajor(moved, notes, frames, folder)
    self_error = compare(reference, nudged)["max_error_db"]
    own, engines = distances(reference, nudged), distances(reference, candidate)
    ok = self_error > tolerance_db and all(
        engines[k] <= max(CHAOS_FLOOR[k], 2 * own[k]) for k in CHAOS_FLOOR)
    return ok, {"cmajor_nudged_max_error_db": self_error,
                **{k: engines[k] for k in CHAOS_FLOOR},
                **{"cmajor_nudged_" + k: own[k] for k in CHAOS_FLOOR}}


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("-k", default="", help="only run cases whose name contains this")
    parser.add_argument("--keep", type=pathlib.Path, help="keep the renders in this folder")
    parser.add_argument("--tolerance-db", type=float, default=-60.0)
    parser.add_argument("--json", type=pathlib.Path, help="write the results as JSON")
    parser.add_argument("--cmajor-patch", type=pathlib.Path,
                        help="compare this Cmajor patch (with the same endpoints) instead of the Faust code")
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
            if args.cmajor_patch:
                candidate = folder / "candidate"
                candidate.mkdir()
                got = render_cmajor(settings, notes, frames, candidate, args.cmajor_patch.resolve())
                shutil.copy(candidate / "cmajor.wav", folder / "faust.wav")
            else:
                got = render_faust(settings, notes, frames, folder)
            result = {"case": name, **compare(ref, got)}
            ok = result["peak"] > 1e-4 and all(result[k] <= v for k, v in bound.items())
            chaotic = False
            if not ok and result["peak"] > 1e-4 and not bounds:
                chaotic, measures = chaos_check(settings, notes, frames, folder, ref, got,
                                                args.tolerance_db)
                result.update(measures)
                ok = chaotic
            if args.keep:
                target = args.keep / name
                target.mkdir(parents=True, exist_ok=True)
                for f in ("cmajor.wav", "faust.wav", "notes.mid"):
                    shutil.copy(folder / f, target / f)
        failures += not ok
        results.append({**result, "pass": ok, "chaotic": chaotic})
        label = "FAIL" if not ok else "chaos" if chaotic else "ok"
        line = (f"{label:5s} {name:34s} peak {result['peak']:.3f}  "
                f"max err {result['max_error_db']:7.1f} dB  rms err {result['rms_error_db']:7.1f} dB"
                f"  (frame {result['worst_frame']})")
        if "envelope_db" in result:
            line += (f"\n      Cmajor moved 4 ulps: max err {result['cmajor_nudged_max_error_db']:6.1f} dB;"
                     f" envelope {result['envelope_db']:.2f} dB (Cmajor moved {result['cmajor_nudged_envelope_db']:.2f}),"
                     f" spectrum {result['spectrum_db']:.2f} dB (Cmajor moved {result['cmajor_nudged_spectrum_db']:.2f})")
        print(line, flush=True)

    if args.json:
        args.json.parent.mkdir(parents=True, exist_ok=True)
        args.json.write_text(json.dumps(results, indent=1))
    chaotic = sum(r["chaotic"] for r in results)
    print(f"\n{len(results) - failures}/{len(results)} cases pass: {len(results) - failures - chaotic} within "
          f"{args.tolerance_db} dB, {chaotic} chaotic voices with the same envelope and spectrum")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
