#!/usr/bin/env python3
"""Times Faust option sets on the real benchmark workloads.

fcautotool elects options on one voice without notes (an idle voice). This
re-times its best candidates in bench/bench.cpp — 8 voices hosted by
mydsp_poly, playing — so the options kept for bench/run.py are the fastest
on the sound the instrument actually makes.

Usage: bench/options_sweep.py --faust PATH --name LABEL "OPTS" ["OPTS" ...]
       [--seconds 10] [--runs 3]
Each OPTS is one quoted option set ("" = the defaults, -lang cpp).
Appends to test-results/options-sweep.json and prints a table.
"""

import argparse
import json
import pathlib
import re
import shlex
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
BENCH = ROOT / "bench"
GEN = BENCH / "generated"


def faust_command(faust, options, source, cls, out):
    options = shlex.split(options)
    lang = [] if "-lang" in options else ["-lang", "cpp"]
    return [faust, *lang, *options, "-cn", cls, str(source), "-o", str(out)]


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--faust", required=True)
    parser.add_argument("--name", required=True, help="label of the compiler, e.g. cert8")
    parser.add_argument("--seconds", type=float, default=10.0)
    parser.add_argument("--runs", type=int, default=3)
    parser.add_argument("options", nargs="+")
    args = parser.parse_args()

    if not (GEN / "programs.h").exists():
        subprocess.run([sys.executable, "-I", str(BENCH / "gen_bench.py")], check=True, cwd=ROOT)
    include = subprocess.run([args.faust, "--includedir"], capture_output=True, text=True).stdout.strip()
    if not include:
        include = subprocess.run(["faust", "--includedir"], capture_output=True, text=True,
                                 check=True).stdout.strip()
    (BENCH / "build").mkdir(exist_ok=True)

    results = []
    for i, options in enumerate(args.options):
        tag = f"sweep_{re.sub(r'[^a-z0-9]', '_', args.name.lower())}_{i}"
        subprocess.run(faust_command(args.faust, options, ROOT / "dsp" / "tx81z.dsp", "TxVoice",
                                     GEN / f"{tag}.voice.cpp"), check=True)
        subprocess.run(faust_command(args.faust, "", ROOT / "dsp" / "effect.dsp", "TxEffect",
                                     GEN / f"{tag}.effect.cpp"), check=True)
        binary = BENCH / "build" / f"bench-{tag}"
        subprocess.run(["clang++", "-std=c++17", "-O3", "-DENGINE_FAUST", f"-DFAUST_TAG={tag}",
                        "-DFAUSTFLOAT=float", "-I", str(BENCH), "-I", include, str(BENCH / "bench.cpp"),
                        "-o", str(binary)], check=True)
        out = subprocess.run([str(binary), str(args.seconds), str(args.runs)], check=True,
                             capture_output=True, text=True).stdout
        rows = {r["workload"]: r for r in map(json.loads, out.splitlines())}
        results.append({"compiler": args.name, "options": options or "(default -lang cpp)",
                        **{w: rows[w]["ns_per_frame"] for w in rows},
                        "rms_8_voices": rows["8-voices"]["rms"]})
        print(f"{args.name:10s} {results[-1]['options']:40s} 8-voices {rows['8-voices']['ns_per_frame']:7.1f}"
              f"  bass-line {rows['bass-line']['ns_per_frame']:6.1f}  idle {rows['idle']['ns_per_frame']:5.1f}"
              f"  rms {rows['8-voices']['rms']:.6f}", flush=True)

    target = ROOT / "test-results" / "options-sweep.json"
    previous = json.loads(target.read_text()) if target.exists() else []
    previous = [r for r in previous if r["compiler"] != args.name]
    target.parent.mkdir(exist_ok=True)
    target.write_text(json.dumps(previous + results, indent=1))


if __name__ == "__main__":
    main()
