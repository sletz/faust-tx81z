#!/usr/bin/env python3
"""CPU comparison of the Cmajor TX81Z and its Faust port.

Same three workloads (bench/workload.h) on every engine, 48 kHz, 512-frame
blocks, best of RUNS:

  Ahead-of-time C++ (bench/bench.cpp, clang++ -O3, same harness):
    cmajor-cpp     `cmaj generate --target=cpp`, 8 voices always computed
    faust-cpp      `faust -lang cpp` + Faust mydsp_poly (8 voices)
    faustrs-cpp    `faust-rs -lang cpp` + Faust mydsp_poly (8 voices)
    faustopt-cpp, faustmd-cpp, faustmdopt-cpp   the variants of bench/variants.py
                   (fcautotool's elected options, a Faust built from master-dev)
  JIT:
    cmajor-jit     `cmaj render` (LLVM); cost = render(L2) - render(L1), so
                   the compilation and start-up cancel out (WAV writing stays)
    libfaust-llvm  faustprobe (libfaust LLVM), its `--time` compute figure
    faustrs-cranelift / faustrs-llvm   faust-rs faustprobe, `--time` figure
    faustmd-llvm   $FAUSTPROBE_MASTER_DEV (faustprobe of master-dev), if set
    *-llvm-opt     the same JITs with $FAUSTPROBE_TUNED_OPTS /
                   $FAUSTPROBE_MASTER_DEV_TUNED_OPTS (faustprobe takes -ss, -vec, -mcd...)

Writes test-results/bench.json and prints a Markdown table.
Usage: bench/run.py [--seconds 30] [--runs 5] [--skip-build]
"""

import argparse
import json
import os
import pathlib
import platform
import re
import shlex
import subprocess
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
BENCH = ROOT / "bench"
sys.path.insert(0, str(ROOT / "scripts"))
sys.path.insert(0, str(ROOT / "tests"))
from tx81z_params import cmajor_parameters, faust_path  # noqa: E402
from wavio import write_midi  # noqa: E402
import parity  # noqa: E402  (patched_cmajor)
sys.path.insert(0, str(ROOT / "bench"))
from variants import faust_variants  # noqa: E402

RATE, BLOCK = 48000, 512
CMAJ = os.environ.get("CMAJ", "cmaj")
FAUST = os.environ.get("FAUST", "faust")
FAUSTPROBE = os.environ.get("FAUSTPROBE", "faustprobe")
FAUST_MASTER_DEV = os.environ.get("FAUST_MASTER_DEV")
FAUSTPROBE_MASTER_DEV = os.environ.get("FAUSTPROBE_MASTER_DEV")
FAUSTRS_PROBE = os.environ.get("FAUSTRS_PROBE", str(
    ROOT.parent / "faust-rs" / "target" / "release" / "faustprobe"))
PROGRAMS = json.loads((ROOT / "presets" / "programs.json").read_text())
PARAMS = cmajor_parameters()


def workloads(frames):
    """The note sequences of bench/workload.h: (name, program, [(frame, on, note, vel)])."""
    full = [(0, True, 48 + 3 * k, 100) for k in range(8)]
    bass, pattern = [], [36, 36, 48, 43, 36, 46, 48, 41]
    step, hold = RATE // 4, RATE // 5
    t, i = 0, 0
    while t + hold < frames:
        note = pattern[i % 8]
        bass += [(t, True, note, 80 + 40 * (i % 2)), (t + hold, False, note, 0)]
        t, i = t + step, i + 1
    return [("8-voices", 5, full), ("bass-line", 1, bass), ("idle", 1, [])]


def build_cpp():
    subprocess.run([sys.executable, "-I", str(BENCH / "gen_bench.py")], check=True, cwd=ROOT)
    include = subprocess.run([FAUST, "--includedir"], check=True, capture_output=True,
                             text=True).stdout.strip()
    (BENCH / "build").mkdir(exist_ok=True)
    common = ["clang++", "-std=c++17", "-O3", "-I", str(BENCH)]
    subprocess.run(common + ["-DENGINE_CMAJOR", str(BENCH / "bench.cpp"), "-o",
                             str(BENCH / "build" / "bench-cmajor")], check=True)
    for tag in cpp_tags()[1:]:
        subprocess.run(common + ["-DENGINE_FAUST", f"-DFAUST_TAG={tag}", "-DFAUSTFLOAT=float",
                                 "-I", include, str(BENCH / "bench.cpp"), "-o",
                                 str(BENCH / "build" / f"bench-{tag}")], check=True)


def cpp_tags():
    return ["cmajor"] + [tag for tag, _, _ in faust_variants()]


def run_cpp(seconds, runs):
    rows = []
    for tag in cpp_tags():
        out = subprocess.run([str(BENCH / "build" / f"bench-{tag}"), str(seconds), str(runs)],
                             check=True, capture_output=True, text=True).stdout
        rows += [json.loads(line) for line in out.splitlines() if line.startswith("{")]
    return rows


def cmajor_jit(name, program, events, seconds, runs):
    with tempfile.TemporaryDirectory() as tmp:
        folder = pathlib.Path(tmp)
        patch = parity.patched_cmajor(PROGRAMS[program - 1]["values"], folder)
        # 1 ms ticks (48 frames); every workload frame is on that grid.
        midi = [(f // 48, [0x90 if on else 0x80, note, vel]) for f, on, note, vel in events]
        write_midi(folder / "w.mid", midi, 500, 500000)

        def render(frames):
            best = float("inf")
            for _ in range(runs):
                start = time.perf_counter()
                subprocess.run([CMAJ, "render", f"--length={frames}", f"--rate={RATE}", "--channels=1",
                                f"--blockSize={BLOCK}", f"--midi={folder / 'w.mid'}",
                                f"--output={folder / 'out.wav'}", str(patch)], check=True,
                               capture_output=True)
                best = min(best, time.perf_counter() - start)
            return best

        short, long_ = RATE, int(RATE * (seconds + 1))
        elapsed = render(long_) - render(short)
    return {"engine": "cmajor-jit", "workload": name,
            "ns_per_frame": elapsed / (long_ - short) * 1e9,
            "core_percent": 100 * elapsed / seconds}


def faustprobe_jit(engine, probe, extra, name, program, events, seconds, runs):
    frames = int(RATE * seconds)
    values = PROGRAMS[program - 1]["values"]
    command = [probe, *extra, "--nvoices", "8", "--effect", str(ROOT / "dsp" / "effect.dsp"),
               "--block", str(BLOCK), "--sr", str(RATE), "-n", str(frames), "--time", "--quiet"]
    for p in PARAMS:
        command += ["--set", f"{faust_path(p)}={values[p['id']]}"]
    ons = {}
    notes = []
    for f, on, note, vel in events:
        if on:
            ons[note] = (f, vel)
        else:
            start, v = ons.pop(note)
            notes.append((note, v, start, f))
    notes += [(note, v, start, frames) for note, (start, v) in ons.items()]
    for note, vel, start, end in notes:
        command += ["--note", f"{note}:{vel}@{start}..{end}"]
    command.append(str(ROOT / "dsp" / "tx81z.dsp"))
    best = float("inf")
    for _ in range(runs):
        out = subprocess.run(command, check=True, capture_output=True, text=True, cwd=ROOT)
        text = out.stdout + out.stderr
        match = re.search(r"compute ([\d.]+) (ms|s|us)", text)
        if not match:
            raise RuntimeError(f"{engine}: no compute time in\n{text}")
        scale = {"s": 1.0, "ms": 1e-3, "us": 1e-6}[match.group(2)]
        best = min(best, float(match.group(1)) * scale)
    return {"engine": engine, "workload": name, "ns_per_frame": best / frames * 1e9,
            "core_percent": 100 * best / seconds}


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--seconds", type=float, default=30.0)
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("--skip-build", action="store_true")
    args = parser.parse_args()

    if not args.skip_build:
        build_cpp()
    rows = run_cpp(args.seconds, args.runs)
    frames = int(RATE * args.seconds)
    for name, program, events in workloads(frames):
        rows.append(cmajor_jit(name, program, events, args.seconds, args.runs))
        rows.append(faustprobe_jit("libfaust-llvm", FAUSTPROBE, [], name, program, events,
                                   args.seconds, args.runs))
        if os.environ.get("FAUSTPROBE_TUNED_OPTS"):
            rows.append(faustprobe_jit("libfaust-llvm-opt", FAUSTPROBE,
                                       shlex.split(os.environ["FAUSTPROBE_TUNED_OPTS"]),
                                       name, program, events, args.seconds, args.runs))
        if FAUSTPROBE_MASTER_DEV:
            rows.append(faustprobe_jit("faustmd-llvm", FAUSTPROBE_MASTER_DEV, [], name, program, events,
                                       args.seconds, args.runs))
            if os.environ.get("FAUSTPROBE_MASTER_DEV_TUNED_OPTS"):
                rows.append(faustprobe_jit("faustmd-llvm-opt", FAUSTPROBE_MASTER_DEV,
                                           shlex.split(os.environ["FAUSTPROBE_MASTER_DEV_TUNED_OPTS"]),
                                           name, program, events, args.seconds, args.runs))
        if pathlib.Path(FAUSTRS_PROBE).exists():
            for engine in ("cranelift", "llvm"):
                rows.append(faustprobe_jit(f"faustrs-{engine}", FAUSTRS_PROBE, ["--engine", engine],
                                           name, program, events, args.seconds, args.runs))

    machine = f"{platform.machine()} {platform.mac_ver()[0] or platform.platform()}"
    result = {"machine": machine, "seconds": args.seconds, "runs": args.runs, "rows": rows}
    target = ROOT / "test-results" / "bench.json"
    target.parent.mkdir(exist_ok=True)
    target.write_text(json.dumps(result, indent=1))

    engines = list(dict.fromkeys(r["engine"] for r in rows))
    names = list(dict.fromkeys(r["workload"] for r in rows))
    cell = {(r["engine"], r["workload"]): r for r in rows}
    print(f"\n{machine}, {args.seconds:g} s per run, best of {args.runs}; "
          "ns per frame (% of one core at 48 kHz)\n")
    print("| engine | " + " | ".join(names) + " |")
    print("| --- |" + " --- |" * len(names))
    for e in engines:
        print(f"| {e} | " + " | ".join(
            f"{cell[(e, n)]['ns_per_frame']:.0f} ({cell[(e, n)]['core_percent']:.2f} %)"
            if (e, n) in cell else "—" for n in names) + " |")


if __name__ == "__main__":
    main()
