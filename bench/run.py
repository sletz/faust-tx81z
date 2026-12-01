#!/usr/bin/env python3
"""CPU comparison of the Cmajor TX81Z and its Faust port.

Same three workloads (bench/workload.h) on every engine, 48 kHz, 512-frame
blocks, best of RUNS:

  Ahead-of-time C++ (bench/bench.cpp, clang++ -O3, same harness):
    cmajor-cpp     `cmaj generate --target=cpp`, 8 voices always computed
    cmajfaust-cpp  the same of the Faust code compiled to Cmajor (`faust -lang
                   cmajor-poly`, in a graph with the original's endpoints and voice
                   allocator: bench/generated/cmajfaust), 8 voices always computed
    faust-cpp      `faust -lang cpp` + Faust mydsp_poly (8 voices)
    faustrs-cpp    `faust-rs -lang cpp` + Faust mydsp_poly (8 voices)
    faustopt-cpp, faustmd-cpp, faustmdopt-cpp   the variants of bench/variants.py
                   (fcautotool's elected options, a Faust built from master-dev)
  JIT:
    cmajor-jit     `cmaj render` (LLVM); cost = render(L2) - render(L1), so
                   the compilation and start-up cancel out (WAV writing stays)
    cmajfaust-jit  the same, on bench/generated/cmajfaust
    libfaust-llvm  $FAUSTPROBE, the faustprobe of libfaust (tools/faustprobe of the
                   Faust repository), at `--opt-level -1`; its `--time` compute figure
    faustrs-cranelift / faustrs-llvm   faust-rs faustprobe at its engines' default
                   levels, `--time` figure (the llvm row is skipped when that build
                   has no LLVM engine)
    faustmd-llvm   $FAUSTPROBE_MASTER_DEV (faustprobe of master-dev), if set, `-1`
    *-llvm-opt     the same JITs with $FAUSTPROBE_TUNED_OPTS /
                   $FAUSTPROBE_MASTER_DEV_TUNED_OPTS (faustprobe takes -ss, -vec, -mcd...)

The libfaust faustprobe is passed `--opt-level -1` explicitly: its builds up to
Faust 2.95.5 default to 0, LLVM's `O0` pipeline, about 2.5x slower on this voice
(docs/llvm-jit-analysis.md). The faust-rs faustprobe has the same name and
options: $FAUSTPROBE is refused unless its `--version` names LLVM, as libfaust's does.

Writes test-results/bench.json and prints a Markdown table.
Usage: bench/run.py [--seconds 30] [--runs 5] [--skip-build] [--only ENGINE,...]
  --only runs the named engines only (cmajor-cpp,cmajfaust-cpp,cmajfaust-jit...).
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
PROGRAMS = json.loads((ROOT / "bench" / "voices.json").read_text())  # see workload.h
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
    return [("8-voices", 2, full), ("bass-line", 1, bass), ("idle", 1, [])]


def build_cpp():
    subprocess.run([sys.executable, "-I", str(BENCH / "gen_bench.py")], check=True, cwd=ROOT)
    include = subprocess.run([FAUST, "--includedir"], check=True, capture_output=True,
                             text=True).stdout.strip()
    (BENCH / "build").mkdir(exist_ok=True)
    common = ["clang++", "-std=c++17", "-O3", "-I", str(BENCH)]
    for tag in CMAJOR_TAGS:
        subprocess.run(common + ["-DENGINE_CMAJOR", f"-DCMAJOR_TAG={tag}", str(BENCH / "bench.cpp"), "-o",
                                 str(BENCH / "build" / f"bench-{tag}")], check=True)
    for tag in cpp_tags()[len(CMAJOR_TAGS):]:
        subprocess.run(common + ["-DENGINE_FAUST", f"-DFAUST_TAG={tag}", "-DFAUSTFLOAT=float",
                                 "-I", include, str(BENCH / "bench.cpp"), "-o",
                                 str(BENCH / "build" / f"bench-{tag}")], check=True)


# The Cmajor patches: the original, and the Faust code compiled to Cmajor
# (bench/generated/cmajfaust, same endpoints).
CMAJOR_TAGS = ["cmajor", "cmajfaust"]
CMAJOR_PATCHES = {"cmajor": ROOT / "reference" / "cmajor" / "TX81Z.cmajorpatch",
                  "cmajfaust": BENCH / "generated" / "cmajfaust" / "TX81Z.cmajorpatch"}


def cpp_tags():
    return CMAJOR_TAGS + [tag for tag, _, _ in faust_variants()]


def run_cpp(seconds, runs, wanted=lambda engine: True):
    rows = []
    for tag in [t for t in cpp_tags() if wanted(f"{t}-cpp")]:
        out = subprocess.run([str(BENCH / "build" / f"bench-{tag}"), str(seconds), str(runs)],
                             check=True, capture_output=True, text=True).stdout
        rows += [json.loads(line) for line in out.splitlines() if line.startswith("{")]
    return rows


def cmajor_jit(tag, name, program, events, seconds, runs):
    with tempfile.TemporaryDirectory() as tmp:
        folder = pathlib.Path(tmp)
        patch = parity.patched_cmajor(PROGRAMS[program - 1]["values"], folder, CMAJOR_PATCHES[tag])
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
    return {"engine": f"{tag}-jit", "workload": name,
            "ns_per_frame": elapsed / (long_ - short) * 1e9,
            "core_percent": 100 * elapsed / seconds}


# What every libfaust faustprobe is given: the full LLVM pipeline, whatever its default.
LIBFAUST_PROBE_OPTS = ["--opt-level", "-1"]


def probe_version(probe):
    """The first line of `probe --version`, or the error that prevented it."""
    try:
        out = subprocess.run([probe, "--version"], capture_output=True, text=True, check=True)
    except (OSError, subprocess.CalledProcessError) as error:
        return f"unavailable: {error}"
    return (out.stdout + out.stderr).strip().splitlines()[0]


def check_libfaust_probe(probe, variable):
    """The libfaust faustprobe prints `faustprobe <version> (LLVM <version>)`; the
    faust-rs one, installed under the same name, prints `faustprobe <version>`."""
    version = probe_version(probe)
    if "(LLVM" not in version:
        sys.exit(f"{variable}={probe} is not the libfaust faustprobe ({version!r}): "
                 "point it to tools/faustprobe/faustprobe of a Faust build")
    return version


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
        out = subprocess.run(command, capture_output=True, text=True, cwd=ROOT)
        text = out.stdout + out.stderr
        if out.returncode != 0:
            if "engine is not in this build" in text:
                print(f"{engine}: skipped, {text.strip()}", file=sys.stderr)
                return None
            raise RuntimeError(f"{engine}: exit {out.returncode}\n{text}")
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
    parser.add_argument("--only", help="comma-separated engines to run, all by default")
    args = parser.parse_args()
    only = set(args.only.split(",")) if args.only else None
    wanted = lambda engine: only is None or engine in only

    probes = {}
    if wanted("libfaust-llvm") or wanted("libfaust-llvm-opt"):
        probes["FAUSTPROBE"] = check_libfaust_probe(FAUSTPROBE, "FAUSTPROBE")
    if FAUSTPROBE_MASTER_DEV:
        probes["FAUSTPROBE_MASTER_DEV"] = check_libfaust_probe(FAUSTPROBE_MASTER_DEV,
                                                               "FAUSTPROBE_MASTER_DEV")
    if pathlib.Path(FAUSTRS_PROBE).exists():
        probes["FAUSTRS_PROBE"] = probe_version(FAUSTRS_PROBE)
    if not args.skip_build:
        build_cpp()
    rows = run_cpp(args.seconds, args.runs, wanted)
    frames = int(RATE * args.seconds)
    for name, program, events in workloads(frames):
        for tag in [t for t in CMAJOR_TAGS if wanted(f"{t}-jit")]:
            rows.append(cmajor_jit(tag, name, program, events, args.seconds, args.runs))
        jits = [("libfaust-llvm", FAUSTPROBE, LIBFAUST_PROBE_OPTS)]
        if os.environ.get("FAUSTPROBE_TUNED_OPTS"):
            jits.append(("libfaust-llvm-opt", FAUSTPROBE,
                         LIBFAUST_PROBE_OPTS + shlex.split(os.environ["FAUSTPROBE_TUNED_OPTS"])))
        if FAUSTPROBE_MASTER_DEV:
            jits.append(("faustmd-llvm", FAUSTPROBE_MASTER_DEV, LIBFAUST_PROBE_OPTS))
            if os.environ.get("FAUSTPROBE_MASTER_DEV_TUNED_OPTS"):
                jits.append(("faustmd-llvm-opt", FAUSTPROBE_MASTER_DEV,
                             LIBFAUST_PROBE_OPTS
                             + shlex.split(os.environ["FAUSTPROBE_MASTER_DEV_TUNED_OPTS"])))
        if pathlib.Path(FAUSTRS_PROBE).exists():
            jits += [(f"faustrs-{engine}", FAUSTRS_PROBE, ["--engine", engine])
                     for engine in ("cranelift", "llvm")]
        for engine, probe, extra in [j for j in jits if wanted(j[0])]:
            row = faustprobe_jit(engine, probe, extra, name, program, events, args.seconds, args.runs)
            if row is not None:
                rows.append(row)

    machine = f"{platform.machine()} {platform.mac_ver()[0] or platform.platform()}"
    result = {"machine": machine, "seconds": args.seconds, "runs": args.runs, "probes": probes,
              "rows": rows}
    target = ROOT / "test-results" / ("bench.json" if only is None else "bench-only.json")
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
