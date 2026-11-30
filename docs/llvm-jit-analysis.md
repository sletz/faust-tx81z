# Why the libfaust LLVM JIT looked 2.6× slower than the C++ on the TX81Z

Measured on 2026-11-29 on an Apple M5 (4 performance cores), macOS 26.7.3,
Apple clang 21.0.0 (clang-2100.4.1.1) and MacPorts clang 23.1.6. All figures
are for the 8-voice workload of `bench/workload.h` (8 notes held, *Organ 1*,
48 kHz, 512-frame blocks) and are **ns of computation per output frame**,
unless stated otherwise.

## Summary

The JIT itself is not slow. **93 % of the gap is a default option of the
probe**: faustprobe compiles with `--opt-level 0` unless told otherwise, and
`bench/run.py` does not pass the option. libfaust then runs LLVM's `O0`
pass pipeline, so the IR is not optimised at all. At `--opt-level -1` the
same faustprobe gives 338 ns instead of 804 ns, against 302 ns for the C++.

The remaining 36 ns have three causes, all measured:

1. **`fmod` is a libm call in the IR when fast-math is off.** faustprobe
   turns libfaust's fast-math flags off (`FAUST_OPT=FAUST_LLVM_NO_FM`).
   clang compiles the C++ `std::fmod` to `frem`, which the AArch64 code
   generator expands inline for a divisor of 1 (`frintz`, `fsub`, a sign
   copy). The libfaust IR calls `fmodf` through a stub instead. A prototype
   that emits `frem` gives 338 → 316 ns, with bit-identical output.
2. **faustprobe's host code** (per-block vectors of doubles, conversions,
   per-voice RMS): about 9 ns.
3. **clang's default FMA contraction** (`-ffp-contract=on`) on the C++ side:
   about 4 ns.

The following were measured and are **not** causes: the JIT compiler (MCJIT
gives the same speed as clang `-O3` compiling the same IR ahead of time), the
missing TargetMachine in the JIT's pass pipeline (no effect on scalar code),
the bitcode reload of `FAUST_LLVM_RELOAD`, and `mydsp_poly` (8 JIT voices
cost 8 × one voice).

With its default fast-math flags (any libfaust host other than faustprobe),
the master-dev JIT at `-O3` runs **faster than the C++** of the same
compiler: 290 vs 302 ns.

**Fixes applied** (on `master-dev-certification-8`; details in "The fixes
as implemented"): faustprobe defaults to `--opt-level -1`, the LLVM
backend emits `frem` for `fmod`, and faustprobe's polyphonic host no longer
allocates per block; `bench/run.py` passes `--opt-level -1` explicitly. The
master-dev faustprobe now gives **315 ns** (825 before) against 309 for the
C++, cert8's 318 (846 before), with byte-identical output. Giving the JIT's
pass pipeline its TargetMachine was dropped: it turns LLVM's vectorisers on
and changes a `-vec` impulse test under fast-math.

cert8 (`master-dev-certification-8`) behaves the same: its
`compiler/generator/llvm` and `tools/faustprobe` are identical to
master-dev's (`git diff master-dev 7bd9b349c -- compiler/generator/llvm
tools/faustprobe` is empty). Every cause above is long-standing, not specific
to master-dev.

## The gap, ranked

master-dev (ba7873735), interleaved runs (best of 3 rounds × 3 runs of 5 s),
load average < 4:

| step | 8-voices | bass-line | share of the 8-voice gap |
| --- | ---: | ---: | ---: |
| faustprobe as `bench/run.py` runs it (`--opt-level` 0, its default) | 804 | 222 | |
| faustprobe `--opt-level -1` | 338 | 91 | **466 ns, 93 %** |
| faustprobe `--opt-level -1` + `frem` prototype | 316 | 86 | **22 ns, 4 %** |
| same JIT code in `mydsp_poly` (bench harness), no fast-math, `frem` | 308 | 82 | **8 ns, 2 %** (faustprobe host) |
| C++ `-lang cpp`, `clang++ -O3` (bench harness) | 302 | 81 | 6 ns, 1 % (FMA contraction, see below) |

Idle costs 2.5 ns (faustprobe, `-1`), 1.4–1.8 ns (JIT in `mydsp_poly`) and
3.3 ns (C++).

All rows render the same samples. The four faustprobe outputs (master-dev at
`-O0` and `-1`, the prototype at `-O0` and `-1`) are bit-identical over 2 s
of the 8-voice workload (`--out x.npy`, compared with `cmp`; the comparison
was checked to fail on a one-byte change). The JIT without fast-math and the
C++ give the same RMS (1.073655, 5 s); with fast-math the RMS moves to
1.073621, as for the C++ built with `-ffast-math`.

## Method

Every comparison below runs in one of two hosts, so that only the code under
test changes:

- **The bench harness** (`bench/bench.cpp`): `mydsp_poly` with 8 voices,
  then the effect, as in `docs/cpu-comparison.md`. Three variants of it
  were built from the same file:
  - `bench-md`: the C++ of `faust -lang cpp` (master-dev), `clang++ -std=c++17
    -O3`, as `bench/run.py` builds it;
  - `jitbench`: the voice and the effect created by
    `createDSPFactoryFromFile(..., opt_level)` of libfaust (LLVM JIT), the
    voice wrapped in the same `mydsp_poly`. Options after the opt level go to
    the compiler (`-ss 8`, `-vec`...). `VOICES=0` runs one voice alone (gate
    held, key 60, program 5);
  - `irbench`: the IR of `faust -lang llvm` (voice and effect), compiled
    ahead of time by `clang-mp-23 -O3 -c`, wrapped as a `dsp` with
    `JSONUIDecoder` as `llvm_dsp` does, in the same `mydsp_poly`.
- **faustprobe** itself, with the exact command line of
  `faustprobe_jit()` in `bench/run.py` (`--nvoices 8 --effect dsp/effect.dsp
  --block 512 --sr 48000 -n N --time --quiet`, the program's `--set` values,
  `--note 48:100@0..N` ... `69:100@0..N`), reading its `compute` figure.

Configurations were run in rotation (A, B, C, A, B, C...) and the minimum per
configuration kept, because other sessions were compiling on the machine:
the first measurements, under a load average of 8–16, were up to 60 % high.
The harness sources, the rotation script and the prototype patch are in the
shared notes folder of this group of sessions
(`side-session-notes/local_04cafcb4-.../llvm-jit-harness/`).

Binaries: master-dev built from ba7873735 (`faust --version`: `Source commit:
ba7873735`) in a separate worktree with `make -j10 benchmark`; the prototype
is the same tree plus the patch at the end. cert8: the installed
`/usr/local/lib/libfaustwithllvm.a` (f12cba381; its LLVM backend and
faustprobe are identical to 7bd9b349c's) and `faust` 7bd9b349c.

### Reproduction of the two figures

```sh
# JIT, the command of bench/run.py, master-dev faustprobe:
faustprobe --nvoices 8 --effect dsp/effect.dsp --block 512 --sr 48000 \
    -n 480000 --time --quiet <--set ... --note ...> dsp/tx81z.dsp
#   compute 387-395 ms for 480000 frames -> 806-823 ns/frame
# C++, same harness as bench/run.py:
faust -lang cpp -cn TxVoice dsp/tx81z.dsp -o md.voice.cpp   # and the effect
clang++ -std=c++17 -O3 -DENGINE_FAUST -DFAUST_TAG=md -DFAUSTFLOAT=float bench.cpp
#   8-voices 302-314 ns/frame
```

Ratio 2.6, as reported.

## (a) The polyphonic host

| | one voice + effect | 8 voices + effect |
| --- | ---: | ---: |
| C++, bench harness (`cpp1`, `bench-md`) | 38.6 | 302–314 |
| JIT `-1`, bench harness (`jitbench`, fast-math) | 37.2 | 299 |
| faustprobe `--opt-level -1` (`--nvoices 0` / `8`) | 41.7 | 338–348 |
| faustprobe `--opt-level 0` (its default) | 103.3 | 804–858 |

`mydsp_poly` adds nothing measurable: 8 voices cost 8 × one voice, in C++ and
in the JIT. faustprobe's own host (`PolyProbe::computeWithInputs`,
`Probe::computeAt`) allocates its buffers on every block, converts every
sample from and to double, and computes each voice's RMS. Its cost is the
difference between faustprobe and the same JIT code without fast-math in
`mydsp_poly` (328.7 vs 337.9; 308 vs 316 with `frem`): about **9 ns at 8
voices (3 %)**, 4.5 ns for one voice. A `sample` profile of faustprobe at
`-1` agrees: 66 % of the samples in JIT code, 17 % in `sinf`, 11 % in
`fmodf`, and 5 % in faustprobe's own functions and `malloc`/`free`.

The comparison of the first measurements (347 vs 299, apparently 49 ns of
host) was wrong: faustprobe turns fast-math off, `jitbench` did not. See (c).

## (b) Code generation

### The pass pipeline: `O0` by default

`tools/faustprobe/cli.h`: `int optLevel = 0;`. libfaust's
`llvm_dynamic_dsp_factory_aux::initJIT()` builds
`PB.buildPerModuleDefaultPipeline(opt_table[fOptLevel])` (LLVM ≥ 17), so `0`
means the `O0` pipeline: no mem2reg, no inlining, no instcombine, no loop
optimisation. The code generator runs at `CodeGenOptLevel::Aggressive`
whatever the level, which is why `O0` is "only" 2.6× slower.

faustprobe's README states the default (`--opt-level` defaults to 0, "as in
faust-rs"; "use `-1` for long renders and with `--time`"). But in faust-rs, 0
is the default of the **Cranelift** engine; its LLVM engine defaults to `-1`
(`crates/cranelift-ffi/src/probe/engine/backend.rs`). So the
`faustrs-llvm` row of `docs/cpu-comparison.md` (452 ns) ran fully optimised
while the `libfaust-llvm` rows ran at `O0`.

Levels, JIT in the bench harness (fast-math on):

| `opt_level` | 0 | 1 | 2 | 3 | -1 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 8-voices | 836 | 377 | 299 | 304 | 306 |
| compile time (voice + effect) | 0.18–0.24 s | 0.22 s | 0.21 s | 0.22–0.30 s | 0.20–0.21 s |

The faustprobe `--time` compile figure moves from 174–202 ms (`0`) to
190–218 ms (`-1`): optimising costs about 20 ms on this program.

### JIT vs ahead-of-time compilation of the same IR

| | fast-math off | fast-math on |
| --- | ---: | ---: |
| libfaust IR, `clang-mp-23 -O3` ahead of time (`irbench`) | 330.9 | 289.8 |
| libfaust IR, JIT `-1` (`jitbench`) | 327.9 | 289.9 |
| C++, clang 23 `-O3` | 299.7 | |
| C++, clang 23 `-O3 -ffp-contract=off` | 303.8 | |
| C++, clang 21 `-O3` (the bench's compiler) | 302.0 | 279.3 (`-ffast-math`) |

The JIT gives exactly what clang `-O3` gives on the same IR. MCJIT, its
`Aggressive` code generator and the host CPU it selects
(`sys::getHostCPUName()`) are not a factor. The difference is in the IR
libfaust emits, against the IR clang makes from the C++: 9 % without
fast-math, 4 % with it (against `-ffast-math` C++).

### The TargetMachine in the pass pipeline

The JIT builds its pipeline with `PassBuilder PB;`, without the
TargetMachine it has just created, so the middle end uses LLVM's generic cost
model (TTI) instead of the AArch64 one. A prototype passes it
(`PassBuilder PB(tm)`, A/B in the same binary through an environment
variable):

| | `PassBuilder()` | `PassBuilder(tm)` |
| --- | ---: | ---: |
| scalar (default) | 287.5 | 288.0 |
| `-vec` | 752.2 | 692.9 |

No effect on this scalar program; 8 % on its `-vec` version, where the loop
vectoriser's cost model matters. The module already carries the AArch64 data
layout when the pipeline starts (`FAUST_DEBUG=FAUST_LLVM1` dump), so the
TargetMachine is the only missing piece. It changes results, though: see
"Why fix 4 was dropped" below.

### The bitcode reload

faustprobe sets `FAUST_LLVM_RELOAD=1` (a workaround for an AArch64 `-O0`
miscompilation, see its README). With and without it, in the bench harness:
294.9 vs 294.2 (`-1`), 815.6 vs 815.6 (`0`). No effect on speed.

## (c) Math functions

master-dev's C++ backend calls the libm for this program, like the JIT: 4
`std::sin` and 8 `std::fmod` per sample per voice (plus `std::pow`/`std::exp`
at block rate). The inline `faustsin17f` and `faustfmodf` exist only in
cert8's C++ output (commit 454fbfa76, `-im`, generators `cpp`, `c`, `ocpp`
only; the LLVM backend has no equivalent). So the math library is not what
separates master-dev's JIT from master-dev's C++, but:

- **`fmod`.** clang compiles `std::fmod(float, float)` to the `frem`
  instruction. With the divisor 1.0 of this program, the AArch64 code
  generator expands it inline: the C++ loop has 8 `frintz` and no `bl _fmodf`
  (`clang++ -O3 -S`). libfaust's IR declares `fmodf` and calls it. With
  fast-math flags (libfaust's default), the `O3` pipeline turns those calls
  into `frem` by itself: the optimised module (`FAUST_DEBUG=FAUST_LLVM2`)
  has 8 `frem` and no `fmodf` call, so the JIT gets the inline code. Without
  them (faustprobe) the module keeps the 8 `fmodf` calls, each through a
  stub. Profile of the IR compiled without fast-math: `fmodf` 9.9 % and
  its stub 8.0 % of the samples; the C++: 0 %.

  | JIT `-1`, bench harness | fast-math off | fast-math on |
  | --- | ---: | ---: |
  | `fmodf` call (master-dev) | 332.8 | 293.8 |
  | `frem` (prototype) | **312.8** | 293.2 |
  | C++ (clang 21) | 308.0 | |

  `frem` is defined as the libm `fmod` (exact, no rounding), and the output
  is bit-identical (see above).

- **`sin`.** `sinf` is a call in both (`llvm.sin.f32` in the C++ IR lowers
  to the same libm call): 13–17 % of the time in both profiles. cert8's
  `faustsin17f` is the only inline sine; the LLVM backend could get one the
  same way, but this is a gain for both backends, not a JIT gap.

- **The other differences** between the two optimised IRs are small: 1767 vs
  1768 instructions in `compute`, the same number of `fmul`, `fadd`, `fdiv`,
  loads and stores; the C++ has 43 more branches and 23 fewer `select`, and
  uses `llvm.exp`/`llvm.sin` intrinsics where libfaust declares `expf`/`sinf`.

- **FMA.** Apple clang contracts `a * b + c` into `fmadd` inside an
  expression by default (`-ffp-contract=on`). libfaust without fast-math
  never contracts. clang 23 with `-ffp-contract=off`: 303.8 instead of 299.7,
  about 4 ns, which accounts for the last row of the ranking.

## (d) Scalar vs `-vec`, scheduling options

8-voices, best of 3 rounds. faustprobe accepts compiler options only without
`--nvoices`, so these use the bench harness (JIT with libfaust's default
fast-math):

| options | C++ (`-lang cpp` unless stated) | JIT `-1` |
| --- | ---: | ---: |
| default | 309.7 | 295.4 |
| `-ss 8` | 311.7 | 299.0 |
| `-ss 9 -ls-R 32 -ls-U 4` | 313.5 | 296.2 |
| `-lang ocpp -ss 9 -ls-R 32 -ls-U 4` | 241.0 | — |
| `-mcd 0` | 254.8 | **244.9** |
| `-vec` | 739.5 | 780.8 |
| `-vec -vs 8` | — | 631.6 |

- The scheduling options alone change nothing: their gain in
  `docs/cpu-comparison.md` comes from the `ocpp` backend, which the JIT does
  not use.
- `-mcd 0` (every delay as a ring buffer, no per-sample copies of the short
  delay lines) saves 17 % in both, and brings the JIT to the level of the
  best `ocpp` build of master-dev.
- `-vec` is 2.1–2.6× slower in both: the voice is a chain of one-sample
  recursions, which vectorisation cannot help, and the vector loops add
  stores and loads between them.

cert8, same harness:

| | 8-voices |
| --- | ---: |
| C++ `-lang cpp` | 267.1 |
| C++ `-lang ocpp -ss 8` | 190.8 |
| JIT `0` | 811.0 |
| JIT `-1` (fast-math) | 286.3 |
| JIT `-1`, no fast-math | 331.4 |
| JIT `-1 -mcd 0` | 239.9 |

The same pattern: `O0` explains the gap; at `-1` cert8's JIT is 7 % slower
than cert8's C++, because cert8's C++ inlines `faustsin17f` and
`faustfmodf`, which its LLVM backend does not.

## (e) Other observations

- **The installed `/usr/local/bin/faustprobe` changed during this
  analysis.** At 19:16 it printed `faustprobe 2.95.5 (LLVM 23.1.6)` (a
  libfaust build of 2026-11-28 23:22); at 19:33 it was replaced by the faust-rs
  faustprobe 0.9.6, whose default engine is Cranelift. `bench/run.py` uses
  `faustprobe` from the `PATH` for the `libfaust-llvm` row: a run would have
  measured faust-rs Cranelift under that label. It now refuses a probe whose
  `--version` does not name LLVM. The cert8 figures above come
  from the installed `libfaustwithllvm.a` (f12cba381), not from that binary.
- **faust-rs LLVM engine (452 ns).** It runs `default<O3>` with a
  TargetMachine for the host CPU, without fast-math flags by default, and
  keeps `fmod` a call (`crates/llvm-ffi/src/lower/mod.rs`, `exact_intrinsic`
  maps only `sqrt`, `fabs`, `min`... to intrinsics). It therefore carries the
  same `fmod` cost, and is still 34 % slower than libfaust's JIT at `-1`
  without fast-math (338): the rest is in the IR faust-rs emits, outside the
  scope of this note. Its release binary is now built without the `llvm`
  feature; a build with it (faust-rs c833b91c, `--features llvm`, LLVM 21, in a
  separate target directory) gives 456 ns in the rerun benchmark, the same as
  before.

## Fixes and their expected gain

| # | change | where | 8-voices | gain |
| --- | --- | --- | ---: | ---: |
| 1 | pass `--opt-level -1` to the libfaust faustprobe | `bench/run.py`, `faustprobe_jit()` (or the variable `FAUSTPROBE_*_TUNED_OPTS`) | 804 → 338 | −58 % |
| 1′ | make `-1` faustprobe's default for its LLVM engine, as faust-rs does | `tools/faustprobe/cli.h` (`optLevel = -1`), its `--help` and README | same, for every user | −58 % |
| 2 | emit `frem` for `fmod`/`fmodf` | `compiler/generator/llvm/llvm_instructions.hh`, `visit(FunCallInst*)` | 338 → 316 (no fast-math); 0 with fast-math | −6.5 % |
| 3 | reuse faustprobe's block buffers, mix in place | `tools/faustprobe/engine.cpp` `computeAt`, `poly.cpp` `computeWithInputs` | 316 → ~308 | −3 % |
| 4 | `PassBuilder PB(tm)` | `compiler/generator/llvm/llvm_dynamic_dsp_aux.cpp`, `initJIT()` | none here; `-vec`: 752 → 693 | 0 / −8 % |
| 5 | `-mcd 0` for this DSP | compiler option (faustprobe takes it without `--nvoices` only) | 290 → 245 (JIT, fast-math) | −17 % |

Fix 2 keeps the `-fm` choice of the user (it is skipped when a fast-math
library replaces the math functions), and would apply as is to faust-rs's
LLVM lowering. Fix 1′ also sidesteps the AArch64 `-O0` miscompilation that
`FAUST_LLVM_RELOAD` works around.

## The fixes as implemented

Fixes 1, 1′, 2 and 3 are implemented; **fix 4 was dropped** (see below).
The Faust changes are three commits of `master-dev-certification-8`, on
top of 7bd9b349c: b5acf4517 (`frem`), 9d0ce40b9 (faustprobe's default) and
16dbeab18 (faustprobe's buffers), 8 files, +84 −34; the same patch was also
measured on master-dev ba7873735. It changes:

- `compiler/generator/llvm/llvm_instructions.hh`: `fmod`/`fmodf` become
  `frem` (fix 2);
- `tools/faustprobe/cli.h`, `cli.cpp`, `README.md`: `--opt-level` defaults to
  `-1` (fix 1′);
- `tools/faustprobe/engine.{h,cpp}`, `poly.{h,cpp}`: `Probe::computeInto()`
  computes into buffers the probe keeps (they only grow), `PolyProbe` keeps
  its mix buffer and mixes each voice where its probe left it, and the render
  loop reuses its input buffers: the polyphonic host allocates nothing after
  the first block (fix 3). The single-voice render loop already did so.

In faust-tx81z, `bench/run.py` passes `--opt-level -1` to every libfaust
faustprobe (fix 1, for builds that still default to 0), refuses a
`FAUSTPROBE` whose `--version` does not name LLVM (the faust-rs faustprobe has
the same name and options, and is now the installed one), skips the
`faustrs-llvm` row when that build has no LLVM engine instead of failing, and
records the probes' versions in `test-results/bench.json`.

### Why fix 4 was dropped

With the TargetMachine, the JIT's loop vectoriser works for the first time:
LLVM's generic cost model reports no vector registers, so without it the
`-vec` module of `table2.dsp` has no vector loop at all
(`FAUST_DEBUG=FAUST_LLVM2`: 0 `vector.body`), and with it 22. Under libfaust's
fast-math flags the vectorised code computes some double results in another
order, and `table2`, whose table index is `fmod` of a float accumulator
(`+(0.1) ~ _`), reads a neighbouring cell: the `llvm` impulse legs
`double/vec/lv1`, `double/vec/lv1/fun`, `double/vec/lv1/vs16`,
`double/vec/vs200`, `double/vec/g` and `double/vec/gfun` failed `table2`,
which pristine master-dev passes. Toggling each change separately showed
that the TargetMachine alone causes it (`frem` alone does not), and that
without fast-math (`FAUST_LLVM_NO_FM`) both pass. The references must not be
regenerated to make a gate pass, so fix 4 needs its own change: it turns the
vectorisers on in every libfaust JIT, and its numerical consequences under
fast-math have to be decided first.

### Tests

Binaries: `faust --version` gives `Source commit: ba7873735-modified` and
`7bd9b349c-modified`; pristine references: master-dev ba7873735 (built in
another worktree), cert8 the installed `faust` 7bd9b349c and
`libfaust{,withllvm}.a` f12cba381 (identical LLVM backend and faustprobe).
Apple clang 21.0.0, Apple M5, macOS 26.7.3, LLVM 23.1.6.

| check | master-dev + fixes | cert8 + fixes |
| --- | --- | --- |
| C++ emitted by `faust` for every program of `tests/impulse-tests/dsp` under 12 option sets of the `cpp`/`ocpp` legs (scalar, `-single`, `-vec`, `-it`, `-mapp`, `-mcd 0`) | 1200 / 1200 byte-identical to pristine | 1308 / 1308 byte-identical |
| Gate 1, `make -C tests/impulse-tests cpp-core ocpp ocpp-float -k -j 8` (run with the build that still had fix 4, whose C++ output is the same) | only failures of TESTING.md's accepted list, plus `math` in `ocpp/float` and `ocpp/float/mcd0` (the emitted C++ calls `isnanf`; pristine emits the same) | not rerun: C++ identical |
| `llvm` impulse legs (19, each run alone with `-k`: the family chains them) | `bs` in every leg, `subcontainer1` (`-it`), `constant` (`-mapp`), `prefix` and `table2` (`-vec -lv 0` legs), `prefix` (other `-vec` legs), `priority1` and `smoothdelay` crash (`-g -fun`): each one checked against the pristine `impulsellvm`, same failure, same bytes | every response (109 programs, scalar and `-vec -lv 1`) byte-identical to the pristine `impulsellvm` |
| `llvm1` impulse legs (13, object-code mode) | `prefix`, `table2` in `-vec` legs, as pristine `dynamic-faust` | the same, plus 21 programs that `dynamic-faust` cannot compile, as the pristine cert8 `dynamic-faust` |
| `make -C tests/compile-tests check-scripts` | target absent on master-dev | 25 scripts, the same 4 fail with pristine (`ubsan` library missing, interpreter build) |
| faustprobe `make test` (unit tests, 68 command checks) | pass | pass |
| faustprobe `--protocol impulse-test --double` on the corpus, `-1` and `0` | 99 / 99 match the references; 99 / 99 byte-identical to pristine at both levels | 87 / 108 match (the same 21 differ with pristine cert8); 108 / 108 byte-identical to pristine at both levels |
| TX81Z, 8 voices, 2 s, faustprobe `--out` | byte-identical to pristine (`-1` and `0`) | |

The 21 cert8 programs (`comb_delay1`, `osc`, `table`, the `waveform*`
programs...) differ from the references, and crash `dynamic-faust`, with
pristine cert8 as with the fixes: a cert8 defect of its own, not studied here.

### Measured after the fixes

Interleaved runs (best of 4 rounds × 3 runs of 5 s), load average ≈ 3:

| | 8-voices | bass-line |
| --- | ---: | ---: |
| master-dev faustprobe before, default (`0`) | 825 | 227 |
| master-dev faustprobe before, `--opt-level -1` | 342 | 92 |
| **master-dev faustprobe after, default (`-1`)** | **315** | **85** |
| master-dev JIT in `mydsp_poly`, no fast-math, before → after (`frem`) | 332 → 310 | 88 → 84 |
| master-dev JIT in `mydsp_poly`, fast-math, after | 293 | 78 |
| master-dev C++ (`-lang cpp`, clang `-O3`) | 309 | 83 |
| cert8 faustprobe before, default (`0`) | 846 | 232 |
| cert8 faustprobe before, `--opt-level -1` | 338 | 91 |
| **cert8 faustprobe after, default (`-1`)** | **318** | **84** |
| cert8 JIT in `mydsp_poly`, no fast-math, before → after | 330 → 312 | 88 → 82 |
| cert8 C++ (`-lang cpp`) | 265 | 77 |

faustprobe now costs 1.6 % (master-dev) and 1.8 % (cert8) more than the
same JIT code in `mydsp_poly`, against about 3 % before fix 3. The master-dev
JIT is level with its C++ (315 vs 309 through faustprobe, without fast-math);
cert8's C++ stays ahead (265) thanks to its inline `faustsin17f` and
`faustfmodf`, which the LLVM backend does not have.

The full benchmark, rerun with these probes, is in
`docs/cpu-comparison.md`.
