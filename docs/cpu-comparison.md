# CPU cost: Cmajor TX81Z vs its Faust port

Measured on an Apple M5, macOS 26.7.3, Apple clang 21.0.0, Cmajor 1.0.3209,
2026-11-29. Single thread, single precision, 48 kHz, 512-frame blocks,
30 s of audio per run, best of 5 runs. Figures are **ns of computation per
output frame** (and % of one core in real time). Reproduce with `make bench`
(variables in `bench/run.py` and `bench/variants.py`; `FAUSTPROBE` must be the
libfaust faustprobe, see below).

The table was rerun the same day after the libfaust JIT analysis
([llvm-jit-analysis.md](llvm-jit-analysis.md)): the first run measured the
libfaust JIT at LLVM's `O0` level, faustprobe's default then, which made it
look 3× slower than its C++ (854 and 840 ns at 8 voices). The JIT rows below
use faustprobes with the fixes of that analysis, at `--opt-level -1`.

## Engines

| Label | What runs |
| --- | --- |
| `cmajor-cpp` | `cmaj generate --target=cpp` of the original patch, `clang++ -O3` |
| `cmajfaust-cpp` | the same of the Faust code compiled to Cmajor (see [Faust compiled to Cmajor](#faust-compiled-to-cmajor)) |
| `faust-cpp` | Faust **cert8** (`master-dev-certification-8`, 7bd9b349c, the installed `faust`), default options (`-lang cpp`) |
| `faustopt-cpp` | cert8 with the options found below: `-lang ocpp -ss 8` |
| `faustmd-cpp` | Faust **master-dev** (ba7873735, 2.95.5), default options |
| `faustmdopt-cpp` | master-dev with `-lang ocpp -ss 9 -ls-R 32 -ls-U 4` |
| `faustrs-cpp` | `faust-rs -lang cpp` (0.9.6) |
| `cmajor-jit` | `cmaj render` (LLVM JIT); cost = render(31 s) − render(1 s), so compilation and start-up cancel out (WAV writing remains) |
| `cmajfaust-jit` | the same, on the Faust code compiled to Cmajor |
| `libfaust-llvm` | faustprobe of cert8 (libfaust LLVM JIT, 7bd9b349c + the fixes, now commits b5acf4517, 9d0ce40b9 and 16dbeab18 of `master-dev-certification-8`), `--opt-level -1`, its `--time` compute figure |
| `faustmd-llvm` | the same from master-dev (ba7873735 + the same patch) |
| `faustrs-cranelift`, `faustrs-llvm` | the faust-rs faustprobe (c833b91c, built with `--features llvm`, LLVM 21), Cranelift and LLVM ORC engines at their default levels (0 and -1) |

All Faust C++ variants share one harness (`bench/bench.cpp`): the Faust
`mydsp_poly` with 8 voices, then `effect`; the Cmajor class runs its own
8-voice graph. Both are compiled with `clang++ -std=c++17 -O3` (no fast-math,
no `-march=native`). The output RMS is printed for every run: both engines
render the same sound (1.0741 for Cmajor, 1.0739 to 1.0741 for the Faust
builds, on the 8-voice workload).

## Workloads

- **8-voices** — 8 notes held for the whole run on *Organ 1* (it sustains):
  every voice computes on every sample in both engines, the pure per-voice cost.
- **bass-line** — 4 notes per second, 200 ms each, on *LatelyBass*: mostly
  1–2 voices.
- **idle** — no notes.

The two voices are frozen in `bench/voices.json`, so that the figures stay
comparable: *LatelyBass* is the patch's initial voice (C15 of the factory
bank), *Organ 1* comes from the 16-voice bank the Cmajor patch had until it
took the TX81Z's 128 factory voices (upstream 2e52bf8936).

## Results

| engine | 8-voices | bass-line | idle |
| --- | --- | --- | --- |
| cmajor-cpp | 237 (1.14 %) | 101 (0.49 %) | 77 (0.37 %) |
| faust-cpp (cert8) | 269 (1.29 %) | 79 (0.38 %) | 4 (0.02 %) |
| **faustopt-cpp** (cert8, `-lang ocpp -ss 8`) | **194 (0.93 %)** | **59 (0.28 %)** | 4 (0.02 %) |
| faustmd-cpp (master-dev) | 315 (1.51 %) | 88 (0.42 %) | 3 (0.02 %) |
| faustmdopt-cpp (master-dev, `-lang ocpp -ss 9 -ls-R 32 -ls-U 4`) | 241 (1.16 %) | 73 (0.35 %) | 3 (0.02 %) |
| faustrs-cpp | 301 (1.44 %) | 82 (0.39 %) | 3 (0.02 %) |
| cmajor-jit | 337 (1.62 %) | 104 (0.50 %) | 83 (0.40 %) |
| **libfaust-llvm** (cert8 + fixes, `-1`) | **322 (1.55 %)** | **85 (0.41 %)** | 2 (0.01 %) |
| **faustmd-llvm** (master-dev + fixes, `-1`) | **319 (1.53 %)** | 89 (0.43 %) | 2 (0.01 %) |
| faustrs-cranelift | 672 (3.22 %) | 203 (0.97 %) | 2 (0.01 %) |
| faustrs-llvm | 456 (2.19 %) | 131 (0.63 %) | 2 (0.01 %) |

The first run of the day, with the libfaust faustprobes at their default
`--opt-level 0`, gave 854 / 234 / 5 (cert8) and 840 / 235 / 5 (master-dev).

Run-to-run spread on this machine is a few percent; read differences under
~10 % as ties.

## Reading

- **Ahead-of-time C++, 8 voices sounding.** With its default options Faust is
  13 % slower than the Cmajor C++ (269 vs 237). With the options below, cert8
  is **18 % faster** (194). master-dev's best set reaches 241.
- **Typical playing and idle.** The Faust host computes only sounding voices;
  the Cmajor graph always runs its 8 voices. On the bass line Faust costs 22 %
  (default) to 42 % (tuned) less, and an idle instrument costs ~4 ns/frame
  against 77.
- **JIT.** The libfaust LLVM JIT is now the fastest JIT here: 319–322 ns at
  8 voices, ahead of the Cmajor LLVM JIT (337) and of the faust-rs LLVM engine
  (456). It is level with master-dev's C++ (319 vs 315) and 20 % above cert8's
  (322 vs 269), whose C++ inlines its own `sin` and `fmod` (`faustsin17f`,
  `faustfmodf`), which the LLVM backend does not. faustprobe runs the JIT
  without fast-math, to keep the program's exact samples; a libfaust host with
  default settings gets about 5 % more (293 ns, see the analysis).
  faustprobe takes compiler options (`-ss`…) only without `--nvoices`, so the
  polyphonic JIT rows use default options; `-mcd 0` would save a further
  17 % (245 ns in a `mydsp_poly` host).
- **The DSP itself.** The envelope is a state machine: Cmajor jumps to the
  current stage, a Faust signal graph evaluates every stage's candidate value
  and selects. The voice's activity output costs about 2 % (measured by
  removing it). Making the envelope rates and phase increments event-driven
  instead of per-sample (see the README) took the default cert8 build from
  303 to 256 ns at 8 voices.

## Faust compiled to Cmajor

Faust also generates Cmajor. `bench/gen_bench.py` compiles `dsp/tx81z.dsp`
and `dsp/effect.dsp` with `faust -lang cmajor-poly` (cert8), and puts the two
processors in a graph with the endpoints of the original patch (same IDs,
types and annotations) and its `std::voices::VoiceAllocator (8)`, which
gives each voice its note as the Faust `key`, `gain` and `gate`
(`bench/generated/cmajfaust`). The same harness and the same `cmaj render`
measurement then run it: `cmajfaust-cpp` is its `cmaj generate
--target=cpp`, `cmajfaust-jit` its `cmaj render`. Measured on 2026-12-01,
same machine and protocol (30 s, best of 5; `bench/run.py --only ...`, and
`FAUST_TUNED_OPTS="-lang ocpp -ss 8"` for the faustopt row), with the
reference rows rerun in the same session:

| engine | 8-voices | bass-line | idle |
| --- | --- | --- | --- |
| cmajor-cpp (the original patch) | 234 (1.12 %) | 100 (0.48 %) | 76 (0.36 %) |
| **cmajfaust-cpp** (Faust → Cmajor → C++) | **394 (1.89 %)** | **238 (1.14 %)** | **213 (1.02 %)** |
| faust-cpp (cert8) | 262 (1.26 %) | 77 (0.37 %) | 4 (0.02 %) |
| faustopt-cpp (cert8, `-lang ocpp -ss 8`) | 194 (0.93 %) | 59 (0.28 %) | 4 (0.02 %) |
| faustrs-cpp | 291 (1.40 %) | 81 (0.39 %) | 3 (0.01 %) |
| cmajor-jit (the original patch) | 323 (1.55 %) | 111 (0.54 %) | 71 (0.34 %) |
| **cmajfaust-jit** (Faust → Cmajor, `cmaj render`) | **567 (2.72 %)** | **311 (1.49 %)** | **264 (1.27 %)** |

- **The same DSP code costs 1.5× more through Cmajor than in Faust's C++**:
  394 against 262 ns at 8 voices (cert8, default options), and 1.7× the
  original Cmajor patch (234). The JIT keeps the ratio: 567 against 323 for
  the original.
- **Every voice always computes.** A Cmajor graph runs its 8 voices on every
  sample, played or not, where `mydsp_poly` skips the silent ones: idle costs
  213 ns (about 27 ns per voice computing silence) against 4. The original
  patch, which also runs its 8 voices, idles at 76 ns.
- Per voice, 8 sounding voices cost about 49 ns each through Cmajor against
  33 in the Faust C++. The generated processor computes one sample per `loop`
  iteration, with a test of its control-change flag (`fUpdated`) on every
  sample, and Cmajor's code generation instead of clang on Faust's C++ loop;
  likely causes, not measured one by one.

**The sound.** `tests/parity.py --cmajor-patch bench/generated/cmajfaust/TX81Z.cmajorpatch`
runs the parity suite on this patch instead of the Faust code
(`test-results/parity-cmajfaust.json`): 304 / 335 cases pass, 228 within
−60 dB and 76 chaotic with the same envelope and spectrum. Of the 31 others,
28 differ by −13 to −59 dB sample by sample with the same envelope and
spectrum (within 0.03 dB): a drift that grows over a held note (A06's chord,
op 4 at a fixed 80 Hz: −64 dB after 4000 frames, −51 dB after 12 000, then
steady), a phase computed with a slightly different rounding in the code
Cmajor generates from Faust's, which faustprobe and the Faust C++ do not
have. The last three are chaotic cases that this drift moves further than
the criterion allows (`velocity-kvs7`, B29's chord, `feedback-all-7`). On the
benchmark's 8-voice workload the output RMS is that of `faust-cpp`
(1.073975).

## WebAssembly

The web version runs the voice and the output stage as WebAssembly modules
built by faust-rs, hosted by `web/tx81z-engine.js` (8 voices, 128-frame
blocks, the AudioWorklet quantum). Measured in Node 22.12 (V8, the engine of
Chrome) on 2026-11-30, same machine, same workloads and protocol (30 s, best
of 5). Reproduce with `make bench-wasm` (after `make web` and `make bench`;
`bench/wasm/run.py`, `test-results/bench-wasm.json`). Safari (JavaScriptCore)
and Firefox (SpiderMonkey) were not measured.

| engine | 8-voices | bass-line | idle |
| --- | --- | --- | --- |
| **faustrs-wasm** (`faust-rs -lang wasm`, what the web version runs) | **1682 (8.08 %)** | **455 (2.18 %)** | 4 (0.02 %) |
| faustrs-wasm, then `wasm-opt -O3` | 1746 (8.38 %) | 455 (2.19 %) | 3 (0.02 %) |
| faust-wasm (cert8, `faust -lang wasm`) | 1497 (7.18 %) | 379 (1.82 %) | 5 (0.03 %) |

The native rows rerun in the same session gave, at 8 voices: faustopt-cpp
185, cmajor-cpp 226, faust-cpp 256, faustrs-cpp 290. **The web version costs
5.8× the C++ of the same compiler** (1682 vs 290), and 9× the best native
build. In absolute terms, 8 % of a core for 8 sounding voices: real time with
a wide margin. Every WebAssembly row renders the same sound (RMS 1.074136 at
8 voices, the value of faustrs-cpp).

### Where the factor comes from

The Faust wasm backends import the transcendental functions from JavaScript
(`env._sinf`, `_fmodf`, `_expf`, `_powf`). At 8 voices a frame makes 32 calls
of `_sinf` (one per operator) and 64 of `_fmodf` (the phase wraps); counted by
wrapping the imports. Replacing them with empty functions (a wrong sound, for
timing only) saves about 450 ns for `sin` and 145 ns for `fmod`: about 14 ns
and 2 ns per call, the crossing from wasm to JavaScript included. The C++
backends inline both (`faustsin17f`, `faustfmodf`).

Two experiments separate the remaining parts:

- **sin and fmod inside the module.** `bench/wasm/envmath.c` implements
  `_sinf` (reduction by π in double, odd polynomial of degree 15, error
  < 1e-9) and `_fmodf` (`a - trunc(a / b) * b` in double, exact for the only
  divisor here, 1), and `wasm-merge` resolves the modules' imports with them,
  then `wasm-opt -O3` inlines them.
- **The C++ of `bench/generated` compiled to wasm by clang -O3**
  (`bench/wasm/engine.cpp`, the 8 voices and the output stage, without libc;
  the math functions it calls are imported from JavaScript like the Faust
  modules', or `sinf` is computed in the module with the same polynomial,
  `-DSIN_IN_WASM`). LLVM inlines `fmodf(x, 1.0f)` itself: these modules never
  import `fmodf`. 8-voices workload only.

| engine, 8 voices | sin, fmod from JS | sin, fmod in the module | native C++ |
| --- | --- | --- | --- |
| faust-rs wasm backend | 1682 | 793 | |
| cert8 wasm backend | 1497 | 535 | |
| clang → wasm, faustrs C++ | 886 | 411 | 290 |
| clang → wasm, faust C++ (cert8) | 824 | 430 | 256 |
| clang → wasm, faustopt C++ (`-lang ocpp -ss 8`) | 747 | 367 | 185 |

(The clang rows compute only `sinf` in the module; their fmod is already
inline.)

So, at 8 voices:

- **V8 itself** costs 1.4 to 2× native on LLVM-optimised wasm (411 vs 290,
  430 vs 256, 367 vs 185); likely causes, not measured one by one: no fused
  multiply-add in wasm, guarded memory accesses, a JIT that optimises less
  than clang's back end. The best
  measured wasm, 367 ns, is level with the libfaust LLVM JIT (322) and the
  Cmajor JIT (337).
- **sin and fmod called in JavaScript** cost a factor 2.1 (clang modules) to
  2.8 (cert8 backend). Computing them in the module is the largest gain
  available to the Faust wasm backends: the web version would go from 1682 to
  793 ns with no other change.
- **The wasm code of the backends**, once the calls are gone: cert8 is 1.3×
  the clang-compiled C++ (535 vs 430) and faust-rs 1.9× (793 vs 411), or 1.5×
  cert8. `wasm-opt -O3` does not recover it (1746 vs 1682: Binaryen does not
  do the scheduling and scalar replacement clang does on the C++).
- The JavaScript host (the mix of the voices, one `compute` call per voice
  and block) is negligible: timed apart, the 8 voices' `compute` calls alone
  cost 1665 ns.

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
