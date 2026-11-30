#!/usr/bin/env python3
"""CPU cost of the WebAssembly versions of the TX81Z, in Node (V8).

Rows (8-voices workload of bench/workload.h, 48 kHz, 30 s, best of RUNS;
docs/cpu-comparison.md, section "WebAssembly"):

  web-engine.mjs, the web engine (web/tx81z-engine.js, 128-frame blocks) on:
    faustrs-wasm          web/dsp, `faust-rs -lang wasm` (what the web version runs)
    faustrs-wasm-opt      the same after `wasm-opt -O3`
    faust-wasm            `faust -lang wasm` (cert8)
    *-wasm-mathin         env._sinf and env._fmodf merged into the module
                          (envmath.c, wasm-merge then wasm-opt -O3): no call to JS
  cpp-engine.mjs, the C++ of bench/generated compiled to wasm by clang -O3
  (engine.cpp, 8 voices + output stage, 128-frame blocks):
    TAG-clangwasm         sinf, expf, powf... imported from JS
    TAG-clangwasm-sinin   sinf computed in the module (sin_in_wasm.h)
    for TAG in faustrs, faust, faustopt (bench/variants.py)

The web-engine rows also run the bass-line and idle workloads.
Needs `make web` and `make bench` (bench/generated) first, binaryen
(wasm-merge, wasm-opt), and a clang with the wasm32 target and wasm-ld
($CLANG_WASM, $WASM_LD; Apple's clang has no wasm32 target).

Writes test-results/bench-wasm.json and prints a Markdown table.
Usage: bench/wasm/run.py [--seconds 30] [--runs 5]
"""

import argparse
import json
import os
import pathlib
import platform
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent.parent
HERE = ROOT / "bench" / "wasm"
BUILD = ROOT / "bench" / "build" / "wasm"
GENERATED = ROOT / "bench" / "generated"
NODE = os.environ.get("NODE", "node")
FAUST = os.environ.get("FAUST", "faust")
CLANG = os.environ.get("CLANG_WASM", "clang++")
CC = os.environ.get("CC_WASM", CLANG)
WASM_LD = os.environ.get("WASM_LD", "wasm-ld")
WASM_MERGE = os.environ.get("WASM_MERGE", "wasm-merge")
WASM_OPT = os.environ.get("WASM_OPT", "wasm-opt")
# Features of the Faust modules (trunc_sat...); multimemory: envmath.c keeps
# its own (unused) memory after the merge.
FEATURES = ["--enable-nontrapping-float-to-int", "--enable-sign-ext", "--enable-mutable-globals",
            "--enable-bulk-memory", "--enable-multimemory"]
CPP_TAGS = ["faustrs", "faust", "faustopt"]


def run(cmd, **kw):
    return subprocess.run([str(c) for c in cmd], check=True, **kw)


def node(script, *args):
    out = run([NODE, HERE / script, *args], capture_output=True, text=True, cwd=ROOT).stdout
    return [json.loads(line) for line in out.splitlines() if line.strip()]


def copy_json(src, dst):
    for name in ("voice", "effect"):
        (dst / f"{name}.json").write_text((src / f"{name}.json").read_text())


def faust_modules():
    """(label, folder) of each set of voice/effect modules for web-engine.mjs."""
    web = ROOT / "web" / "dsp"
    if not (web / "voice.wasm").exists():
        sys.exit("web/dsp/voice.wasm is missing: run `make web` first")
    sets = [("faustrs-wasm", web)]
    cert8 = BUILD / "faust"
    cert8.mkdir(parents=True, exist_ok=True)
    run([FAUST, "-lang", "wasm", ROOT / "dsp" / "tx81z.dsp", "-o", cert8 / "voice.wasm"])
    run([FAUST, "-lang", "wasm", ROOT / "dsp" / "effect.dsp", "-o", cert8 / "effect.wasm"])
    envmath = BUILD / "envmath.wasm"
    run([CC, "--target=wasm32", "-O3", "-nostdlib", "-x", "c", "-Wl,--no-entry",
         f"-fuse-ld={WASM_LD}", HERE / "envmath.c", "-o", envmath])
    opt = BUILD / "faustrs-opt"
    opt.mkdir(exist_ok=True)
    for name in ("voice", "effect"):
        run([WASM_OPT, *FEATURES, "-O3", web / f"{name}.wasm", "-o", opt / f"{name}.wasm"])
    copy_json(web, opt)
    sets.append(("faustrs-wasm-opt", opt))
    sets.append(("faust-wasm", cert8))
    for label, src in (("faustrs-wasm-mathin", web), ("faust-wasm-mathin", cert8)):
        dst = BUILD / label
        dst.mkdir(exist_ok=True)
        for name in ("voice", "effect"):
            merged = dst / f"{name}.merged.wasm"
            run([WASM_MERGE, *FEATURES, "--skip-export-conflicts",
                 src / f"{name}.wasm", "dsp", envmath, "env", "-o", merged])
            run([WASM_OPT, *FEATURES, "-O3", merged, "-o", dst / f"{name}.wasm"])
            merged.unlink()
        copy_json(src, dst)
        sets.append((label, dst))
    return sets


def clang_modules():
    """(label, module) of engine.cpp built from each bench/generated voice."""
    if not (GENERATED / "programs.h").exists():
        sys.exit("bench/generated is missing: run `make bench` first")
    resource = run([CLANG, "-print-resource-dir"], capture_output=True, text=True).stdout.strip()
    out = []
    for tag in CPP_TAGS:
        for suffix, defines in (("", []), ("-sinin", ["-DSIN_IN_WASM"])):
            module = BUILD / f"{tag}-clangwasm{suffix}.wasm"
            run([CLANG, "--target=wasm32", "-O3", "-std=c++17", "-nostdlib", "-nostdinc",
                 "-isystem", HERE / "inc", "-isystem", pathlib.Path(resource) / "include",
                 "-fno-exceptions", "-fno-rtti", "-fbracket-depth=1024", "-w",
                 f"-DGEN={GENERATED}", f"-DTAG={tag}", *defines,
                 "-Wl,--no-entry", "-Wl,--export-memory", "-Wl,--allow-undefined",
                 f"-fuse-ld={WASM_LD}", HERE / "engine.cpp", "-o", module])
            out.append((f"{tag}-clangwasm{suffix}", module))
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--seconds", type=float, default=30.0)
    parser.add_argument("--runs", type=int, default=5)
    args = parser.parse_args()
    BUILD.mkdir(parents=True, exist_ok=True)
    timing = [str(args.seconds), str(args.runs)]
    rows = []
    for label, folder in faust_modules():
        rows += node("web-engine.mjs", *timing, folder, label)
        print(f"{label} done", file=sys.stderr, flush=True)
    for label, module in clang_modules():
        rows += node("cpp-engine.mjs", module, label, "128", *timing)
        print(f"{label} done", file=sys.stderr, flush=True)
    node_version = run([NODE, "--version"], capture_output=True, text=True).stdout.strip()
    result = {"machine": f"{platform.machine()} {platform.mac_ver()[0]}", "node": node_version,
              "seconds": args.seconds, "runs": args.runs, "rows": rows}
    out = ROOT / "test-results" / "bench-wasm.json"
    out.parent.mkdir(exist_ok=True)
    out.write_text(json.dumps(result, indent=1) + "\n")
    workloads = ["8-voices", "bass-line", "idle"]
    print("| engine | " + " | ".join(workloads) + " | RMS (8-voices) |")
    print("| --- | " + " | ".join("---" for _ in workloads) + " | --- |")
    for engine in dict.fromkeys(r["engine"] for r in rows):
        cells, rms = [], ""
        for w in workloads:
            r = next((r for r in rows if r["engine"] == engine and r["workload"] == w), None)
            cells.append(f"{r['ns_per_frame']:.0f} ({r['core_percent']:.2f} %)" if r else "")
            if r and w == "8-voices":
                rms = f"{r['rms']:.6f}"
        print(f"| {engine} | " + " | ".join(cells) + f" | {rms} |")


if __name__ == "__main__":
    main()
