# CPU cost: Cmajor TX81Z vs its Faust port

Measured on an Apple M5, macOS 26.7.3, Apple clang 21.0.0, Cmajor 1.0.3209,
2026-11-29. Single thread, single precision, 48 kHz, 512-frame blocks,
30 s of audio per run, best of 5 runs. Figures are **ns of computation per
output frame** (and % of one core in real time). Reproduce with `make bench`
(variables in `bench/run.py` and `bench/variants.py`).

## Engines

| Label | What runs |
| --- | --- |
| `cmajor-cpp` | `cmaj generate --target=cpp` of the original patch, `clang++ -O3` |
| `faust-cpp` | Faust **cert8** (`master-dev-certification-8`, f12cba381, the installed `faust`), default options (`-lang cpp`) |
| `faustopt-cpp` | cert8 with the options found below: `-lang ocpp -ss 8` |
| `faustmd-cpp` | Faust **master-dev** (ba7873735, 2.95.5), default options |
| `faustmdopt-cpp` | master-dev with `-lang ocpp -ss 9 -ls-R 32 -ls-U 4` |
| `faustrs-cpp` | `faust-rs -lang cpp` (0.9.6) |
| `cmajor-jit` | `cmaj render` (LLVM JIT); cost = render(31 s) − render(1 s), so compilation and start-up cancel out (WAV writing remains) |
| `libfaust-llvm` | faustprobe of cert8 (libfaust LLVM JIT), its `--time` compute figure |
| `faustmd-llvm` | faustprobe built from master-dev |
| `faustrs-cranelift`, `faustrs-llvm` | the faust-rs faustprobe, Cranelift and LLVM ORC engines |

All Faust C++ variants share one harness (`bench/bench.cpp`): the Faust
`mydsp_poly` with 8 voices, then `effect`; the Cmajor class runs its own
8-voice graph. Both are compiled with `clang++ -std=c++17 -O3` (no fast-math,
no `-march=native`). The output RMS is printed for every run: both engines
render the same sound (1.0740 vs 1.0740 on the 8-voice workload).

## Workloads

- **8-voices** — 8 notes held for the whole run on *Organ 1* (it sustains):
  every voice computes on every sample in both engines, the pure per-voice cost.
- **bass-line** — 4 notes per second, 200 ms each, on *LatelyBass*: mostly
  1–2 voices.
- **idle** — no notes.

## Results

| engine | 8-voices | bass-line | idle |
| --- | --- | --- | --- |
| cmajor-cpp | 238 (1.14 %) | 101 (0.48 %) | 77 (0.37 %) |
| faust-cpp (cert8) | 268 (1.29 %) | 80 (0.39 %) | 4 (0.02 %) |
| **faustopt-cpp** (cert8, `-lang ocpp -ss 8`) | **195 (0.94 %)** | **59 (0.28 %)** | 4 (0.02 %) |
| faustmd-cpp (master-dev) | 320 (1.54 %) | 90 (0.43 %) | 3 (0.02 %) |
| faustmdopt-cpp (master-dev, `-lang ocpp -ss 9 -ls-R 32 -ls-U 4`) | 263 (1.26 %) | 75 (0.36 %) | 3 (0.02 %) |
| faustrs-cpp | 306 (1.47 %) | 83 (0.40 %) | 3 (0.02 %) |
| cmajor-jit | 369 (1.77 %) | 111 (0.53 %) | 73 (0.35 %) |
| libfaust-llvm (cert8) | 854 (4.10 %) | 234 (1.12 %) | 5 (0.03 %) |
| faustmd-llvm (master-dev) | 840 (4.03 %) | 235 (1.13 %) | 5 (0.03 %) |
| faustrs-cranelift | 669 (3.21 %) | 196 (0.94 %) | 2 (0.01 %) |
| faustrs-llvm | 452 (2.17 %) | 130 (0.62 %) | 2 (0.01 %) |

Run-to-run spread on this machine is a few percent; read differences under
~10 % as ties.

## Reading

- **Ahead-of-time C++, 8 voices sounding.** With its default options Faust is
  12 % slower than the Cmajor C++ (268 vs 238). With the options below, cert8
  is **18 % faster** (195). master-dev's best set reaches 263.
- **Typical playing and idle.** The Faust host computes only sounding voices;
  the Cmajor graph always runs its 8 voices. On the bass line Faust costs 20 %
  (default) to 42 % (tuned) less, and an idle instrument costs ~4 ns/frame
  against 77.
- **JIT.** The Cmajor LLVM JIT is close to its C++ output (369 vs 238); the
  libfaust LLVM JIT is about 3× slower than the C++ of the same compiler, on
  both cert8 and master-dev. The faust-rs LLVM engine is the fastest Faust JIT
  here (452). faustprobe takes compiler options (`-ss`…) only without
  `--nvoices`, so the polyphonic JIT rows use default options.
- **The DSP itself.** The envelope is a state machine: Cmajor jumps to the
  current stage, a Faust signal graph evaluates every stage's candidate value
  and selects. The voice's activity output costs about 2 % (measured by
  removing it). Making the envelope rates and phase increments event-driven
  instead of per-sample (see the README) took the default cert8 build from
  303 to 256 ns at 8 voices.

## Choosing the options: fcautotool, then the real workload

`fcautotool --full dsp/tx81z.dsp` elected, with its C++ judge set to the
benchmark flags (`FCBENCH_CXXFLAGS="-O3 -fbracket-depth=1024"`,
`FCBENCH_ARCH_FLAGS=""`; logs in `test-results/fcautotool/`):

| compiler | jury | winner | its time | `-lang cpp` |
| --- | --- | --- | --- | --- |
| cert8 | 22 candidates | `-lang ocpp -ss 8` | 14.7 ns | 21.4 ns |
| master-dev | 27 candidates | `-lang ocpp -lazyselect` | 16.2 ns | 24.1 ns |

Its judge times **one voice without notes** — an idle voice — which is not
what costs here. `bench/options_sweep.py` re-times the leading candidates on
the real workloads (8 voices in `mydsp_poly`, playing; 10 s, best of 3;
`test-results/options-sweep.json`):

| compiler | options | 8-voices | bass-line | output RMS |
| --- | --- | --- | --- | --- |
| cert8 | default (`-lang cpp`) | 264 | 76 | 1.073975 |
| cert8 | `-lang ocpp` | 238 | 69 | 1.073975 |
| cert8 | **`-lang ocpp -ss 8`** | **191** | **57** | 1.073975 |
| cert8 | `-lang ocpp -ss 9 -ls-R 2 -ls-U 4` | 209 | 64 | 1.073975 |
| cert8 | `-lang cpp -mcd 0` | 211 | 64 | 1.073975 |
| cert8 | `-lang ocpp -lazyselect` | 275 | 77 | **0.182542 — wrong** |
| cert8 | `-lang ocpp -gatequiv -lazyselect` | 284 | 80 | **0.182542 — wrong** |
| master-dev | default (`-lang cpp`) | 309 | 84 | 1.074042 |
| master-dev | `-lang ocpp` | 268 | 69 | 1.074042 |
| master-dev | `-lang ocpp -lazyselect` (elected) | 261 | 68 | 1.074042 |
| master-dev | `-lang ocpp -gatequiv` | 249 | 67 | 1.074042 |
| master-dev | **`-lang ocpp -ss 9 -ls-R 32 -ls-U 4`** | **240** | 69 | 1.074042 |
| master-dev | `-lang ocpp -ss 8` | 241 | 70 | 1.074042 |
| master-dev | `-lang cpp -mcd 0` | 253 | 69 | 1.074042 |

So the election picked the right winner for cert8 and not for master-dev
(`-lazyselect` wins on an idle voice, where most selects stay on one branch,
and loses 9 % to the scheduling options once the voices play).

**cert8 (f12cba381) miscompiled this DSP with `-lang ocpp -lazyselect`**:
the 8-voice render had an RMS of 0.18 instead of 1.07 (the two "wrong" rows
above). `-lazyselect` is read by the `-lang ocpp` backend only, so `-lang cpp`
was unaffected; master-dev's `-lang ocpp -lazyselect` rendered the right sound.
The lazy-select guards were remapped instead of recomputed after `shareSums`;
fixed on `master-dev-certification-8` in c2c57dad1, with the impulse test
`lazyselect_sharesums` (7bd9b349c). fcautotool's correctness gate compares
impulse responses of a voice whose gate stays at 0 — silence for every
candidate — so it could not see this; a gate that plays a note would.

The sweep rerun with the fixed compiler (7bd9b349c; same protocol):

| compiler | options | 8-voices | bass-line | output RMS |
| --- | --- | --- | --- | --- |
| cert8 fixed | default (`-lang cpp`) | 277 | 80 | 1.073975 |
| cert8 fixed | **`-lang ocpp -ss 8`** | **194** | **58** | 1.073975 |
| cert8 fixed | `-lang ocpp -ss 9 -ls-R 2 -ls-U 4` | 212 | 63 | 1.073975 |
| cert8 fixed | `-lang cpp -mcd 0` | 209 | 67 | 1.073975 |
| cert8 fixed | `-lang ocpp -lazyselect` | 297 | 90 | 1.073975 |
| cert8 fixed | `-lang ocpp -gatequiv -lazyselect` | 294 | 79 | 1.073975 |
| cert8 fixed | `-lang ocpp -lazyselect -ss 8` | 252 | 70 | 1.073975 |

Every option set now renders the same sound. `-lazyselect` is correct but
slower on this DSP (297 against 245 for `-lang ocpp` alone in the same run):
the envelope's selects switch branch from sample to sample once voices play.
`-lang ocpp -ss 8` stays the best choice, and the figures of the main table
are unchanged by the fix.
