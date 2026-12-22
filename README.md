# TX81Z — a Faust port of the Cmajor TX81Z example

A 4-operator FM synthesiser — 8 algorithms, 8 waveshapes, a TX81Z-style
envelope per operator, 8 voices — ported from the
[TX81Z example of the Cmajor toolkit](https://cmajor.dev/docs/Examples/TX81Z/)
to Faust, with:

- `dsp/` — the instrument in Faust (`tx81z.dsp`: one voice; `effect`: the
  shared output stage), with the 51 parameters of the Cmajor patch under the
  same names, ranges and defaults;
- `presets/` — the patch's preset bank, the TX81Z's 128 factory voices
  (banks A–D, A01 to D32), shared by every host;
- `web/` — a WebAssembly version (built with faust-rs) that runs the original
  Cmajor panel and worker unchanged on a Faust engine;
- `juce/` — an AU / VST3 / standalone plugin built with `faust2juce` and a
  native JUCE editor modelled on the Cmajor panel;
- `tests/` — differential tests against the original patch rendered by
  `cmaj render`, and `bench/` — a CPU comparison of the Cmajor and Faust
  engines.

**Play it in the browser:** <https://sletz.github.io/faust-tx81z/web/>

![The web version: the original Cmajor TX81Z panel running on the Faust engine](docs/images/web-interface.jpg)

The method follows [faust-aether](https://github.com/sletz/faust-aether): a
plan first (`docs/porting-plan.md`), then the DSP, an independent check
(here the original engine itself), then the hosts.

## Requirements

`faust` and `faust2juce` (a recent master-dev build), `faust-rs`,
`faustprobe`, `cmaj` (for the parity tests and the benchmark), Python 3
(standard library only; [faustcheck](https://github.com/grame-cncm/faustcheck)
and numpy for `make check-robust`: `python3 -m pip install faustcheck`),
Node.js (web tests), CMake and a C++17 compiler (JUCE plugin, benchmark).

```sh
make help          # the list of targets
make check         # compile dsp/ with faust and faust-rs, compare parameters with Cmajor
make parity        # Faust vs the original patch, 335 cases
make web-check     # the web engine vs the original patch, 257 cases
make check-robust  # the port as a Faust program: extremes, jumps, reinit, long, sr, precision (faustcheck)
make web-serve     # http://127.0.0.1:8089/web/
make bench         # CPU comparison
make bench-wasm    # CPU cost of the WebAssembly versions, in Node
```

## Port

`docs/porting-plan.md` lists the rules of `TX81Z.cmajor` the port keeps,
sample for sample:

- **Envelope** — the Cmajor `Envelope` processor is a sequence of loops
  (attack, decay 1, decay 2, release). The Faust version is the same state
  machine as a recursion on (stage, value, killed): a linear attack, two
  exponential decays, decay 2 ending the note below 1e-4 (the Cmajor
  `active = false`), the release, and an attack from 0 for a note-on during
  the release. Key velocity scaling is latched at note-on.
- **Oscillator** — the phase advances only while the envelope is above 0 and
  is reset at note-on; the feedback memory is never reset; the waveshape
  argument is wrapped with C `fmod`, negative values included, as in Cmajor.
  The 8 waveshapes are pieces `A + B·sin(X·K)`: the port selects (A, B, X, K)
  and calls `sin` once per operator, with the same arguments as the Cmajor
  branches.
- **Algorithm matrix** — Cmajor stream writes accumulate; the modulators
  reach the oscillators one sample late (the `[1]` of the `Voice` graph),
  which is the delay of the Faust `~`.
- **Derived values** — Cmajor recomputes envelope rates and phase increments
  in event handlers. The port computes them from the controls (once per
  block) and samples them at note-on and when one of their parameters
  changes, so no `pow`/`exp` runs per sample.
- **Output** — `std::filters::dcblocker` (R = 0.996) and `dBtoGain(volume)`
  run once on the sum of the voices, in `effect`.

The voice has a second output, 1 while one of its envelopes is active, that
`effect` discards. Faust polyphonic hosts free a released voice after one
block under −90 dB, and waveshapes 3–8 are silent half of each period: at low
pitches a whole block could be 0 in mid-release and cut the voice. The channel
keeps each voice exactly as long as its envelopes.

## Validation

`tests/parity.py` renders the original `reference/cmajor/TX81Z.cmajor` with
`cmaj render` (its defaults rewritten per case, notes in a MIDI file) and
`dsp/tx81z.dsp` with faustprobe (8 voices, same notes), both in single
precision at 48 kHz, and compares the samples: **335 / 335 cases pass, 315
within −60 dB** of the reference peak (most between −80 and −130 dB) **and 20
chaotic voices with the same envelope and spectrum** (below). Cases: the 128
factory voices (a phrase and a 5-note chord each), the 8 algorithms × 8 waveshapes,
feedback, fixed frequencies, ratios, transpose, volume, velocity and rate
scaling, release during the attack, retriggers, a note ended by decay 2, a
held decay-1 level, negative phases, 8 voices, extreme notes. One case,
feedback 7 on all four operators, crosses a period-doubling transient that
amplifies float rounding to −43 dB for about ten samples (rms −84 dB) and has
its own bound.

**Chaotic voices.** Among the factory voices, those with OP4 at feedback 7 and
a high level or ratio (PumpOrgan, Voices, SqncrBass, MalibuNite, FM Hi-Hats,
Snare 2…) amplify float rounding until the waveform itself changes: moving
OP4's frequency by 4 ulps (2⁻²¹) makes `cmaj render` miss the −60 dB bound
against itself, by as much as Faust does against it (up to +5 dB on
MalibuNite, which is noise). For these, sample equality means nothing; a case
that misses the bound passes as *chaos* when Cmajor moved by 4 ulps misses it
too, and Faust is as close to Cmajor as that moved Cmajor in loudness
(20 ms RMS envelope) and in spectrum (third octaves), with floors of 0.5 and
1 dB: the same sound, not the same samples. 20 cases, 13 voices, all with
OP4 feedback 7; the largest differences are 0.7 dB of envelope and 3.4 dB of
spectrum (MalibuNite's chord, Cmajor moved: 3.4 dB). The parity output prints
both measures for each.

`tests/web_parity.py` runs the web engine (the WASM modules and the
JavaScript voice host) in Node against the same reference: **257 / 257 pass,
213 within −60 dB and 44 chaotic** (the JavaScript `Math.sin` of the
WASM engine computes in double, so more voices diverge), plus one
informative voice-stealing case (below).

Two behaviours of `cmaj render` itself shape the test grid: it drops a MIDI
event that falls exactly on the start of one of its 512-frame blocks, and
delays one at frame 0. Note times avoid both. Reported as
[cmajor-lang/cmajor#148](https://github.com/cmajor-lang/cmajor/issues/148).

**As a Faust program.** `make check-robust` runs the six suites of
[faustcheck](https://github.com/grame-cncm/faustcheck) on the voice and the
output stage (`faustcheck.json`), each with the inputs at zero (sr and
precision excepted) and every button (the gate) pressed for the first half of the render: every
control at its minimum and maximum, all together then one at a time, at 44.1
and 192 kHz (220 renders: the output must stay finite and within 100 times
the default peak); the same controls jumping between their bounds during the
render (110 renders: within 100 times the default and held peaks); a second
`init()` at the same rate and after a rate change, equal to a fresh
instance; two minutes at 192 kHz in single and double precision, per second
(non-finite samples, growth, subnormal outputs, a single/double gap that
grows); and two seconds at 44.1, 96 and 192 kHz, the inputs and noises a
multisine that is the same signal at every rate, whose octave bands, level,
onset and decay must not move; and one second in single and in double
precision at 44.1, 48, 88.2, 96, 176.4 and 192 kHz, whose outputs must be
finite and whose RMS levels must agree within 1e-3 (the voice's worst gap is
7.7e-4). Their first run, in December 2026, found the
subnormal outputs of a held note with Decay Level 0 (below). Two deviations
are accepted, each with its reason: in `tests/long-baseline.json`, the
voice's activity output falls to 0 70 ms apart in single and double
precision, at the end of that note; in `tests/sr-baseline.json`, the output
stage's DC blocker is the original's, a pole of 0.996 at every rate, at
28 Hz at 44.1 kHz and 122 Hz at 192 kHz. `make check-robust` needs
faustcheck 0.4 (`precision`) and takes any faustprobe of December 2026 or later:
`FAUSTCHECK_ARGS="--faustprobe PATH"`, `$FAUSTPROBE_CPP` (the C++ port of
the Faust repository) or `faustprobe` on the `PATH`; the three
implementations give the same verdicts.

### Known differences with the Cmajor patch

| Area | Cmajor | Port |
| --- | --- | --- |
| Pitch wheel | ±48 semitones (MPE converter); a voice's bend is reset at note-on | ±2 semitones (the TX81Z default and the range of the Cmajor GUI's wheel); a global control |
| Voice stealing | note-off and note-on in one frame: the envelope keeps its level, the phase restarts | the gate falls for one frame: the attack restarts from 0 |
| Allocation | `std::voices::VoiceAllocator`: the voice freed longest ago | web: the same rule; Faust plugin hosts (`mydsp_poly`): the first free voice |
| Sustain pedal | in the allocator | in the web host and the JUCE bridge (not in Faust's `mydsp_poly`) |
| Note 0 | unused voices start with pitch 0, so a note-off for note 0 frees all of them | not reproduced |
| Mid-note changes | transpose and rate scaling are taken at note-on only | they are read again when a ratio/fixed/bend (resp. a rate) changes during the note |
| Decay Level 0 | decay 1 multiplies the value until it rounds to 0, through the subnormal floats: a held note gives subnormal outputs in single precision from about 40 s (default voice, 192 kHz), a cost on hosts that do not flush them | the value is set to 0 below −400 dB, then the envelope ends as Cmajor's does at 0: the held default voice ends after 24.5 s (70 ms apart in single and double), its output at 1e-20 |

## Web version

```sh
make web           # web/dsp/voice.wasm and effect.wasm, built by faust-rs
make web-serve     # http://127.0.0.1:8089/web/  (PORT=… to change)
make pages         # rebuild, then commit web/ to the gh-pages branch
git push origin gh-pages
```

The published build, <https://sletz.github.io/faust-tx81z/web/>, is served by
GitHub Pages from the `gh-pages` branch, which holds only `web/` with its
compiled modules (ignored on `main`); it is updated by hand with `make pages`.

`web/gui/` and `web/worker/` are the Cmajor view and worker, unchanged except
the wordmark (`faust-wordmark.js`). `web/faust-patch-connection.js`
implements the part of the Cmajor `PatchConnection` they use — parameters,
status, stored state, the `midiIn` endpoint — on top of an AudioWorklet
(`tx81z-processor.js`, `tx81z-engine.js`). So everything the Cmajor panel
does works: knobs and faders with the LCD read-out, the algorithm chart, the
voice list and name editing on the LCD, the PROGRAM buttons (MIDI program
changes, handled by the Cmajor worker), the pitch wheel, the mouse and
computer keyboard. **MIDI** asks for Web MIDI inputs (no SysEx), **Stop** or
Escape silences everything. Parameters, voice name and program are kept in
the browser's local storage. Idle voices are not computed.

## CPU comparison

See [`docs/cpu-comparison.md`](docs/cpu-comparison.md), with the cost of the
WebAssembly version (8 sounding voices: 8 % of a core in V8, 5.8× the native
C++ of faust-rs) and of the Faust code compiled to Cmajor (`faust -lang
cmajor-poly` in the original patch's graph: 1.5× Faust's C++, 1.7× the
original patch).

## JUCE plugin

![The JUCE editor on A18, 16 8 4 2 F](docs/images/juce-editor.png)

```sh
make juce-export              # faust2juce -nvoices 8 -effect auto -midi -presets → generated/juce/tx81z
make juce JUCE_DIR=~/JUCE     # AU, VST3 and standalone in generated/juce/build/TX81Z_artefacts/Release
make juce-run                 # build and open the standalone application
make juce-snapshot            # offscreen checks, editor PNGs in test-results/juce
```

`scripts/juce_presets.py` turns `presets/programs.json` into
`presets/juce-presets.json`, keyed by Faust label, which `faust2juce -presets`
exposes as host programs: "Default", then the 128 factory voices, so host
program N is Cmajor program N (A01 is 1, D32 is 128); the plugin starts on
C15 LatelyBass, as the patch does. A voice does not set the volume: the
PROGRAM buttons, the voice list (one tab per bank) and MIDI program changes
leave it where it is, as the Cmajor worker does, but a host's program menu
goes through the export's `setCurrentProgram`, which resets it to −6 dB. The project builds with `juce/CMakeLists.txt` and JUCE 8
instead of Projucer; without `JUCE_DIR`, CMake downloads JUCE 8.0.10. Pass
`-DTX81Z_INSTALL_PLUGINS=ON` to copy the AU and VST3 to
`~/Library/Audio/Plug-Ins` after each build.

The export is used unmodified. `FAUST_CUSTOM_EDITOR` replaces the generic
interface with a native editor modelled on the Cmajor view
(`reference/cmajor/gui`): master section with the PROGRAM buttons and the
wheels, the 2×16 dot-matrix LCD (click it for the voice list), the clickable
algorithm chart, four operator strips with their envelope curves, and a 61-key
keyboard (click lower for louder; computer keys `A W S E D F T G Y H U J K`,
`Z`/`X` for the octave). Knobs and faders: drag, shift-drag for fine control,
double-click to reset. The modulation wheel is display-only: the patch has no
LFO.

`TX81ZBridge` does in MIDI what the Cmajor patch does around its voices: the
sustain pedal holds note-offs until it is released, and a MIDI program change
selects that program, whether or not the editor is open (for that,
`juce/Source/TX81ZProcessor.cpp` wraps the export's `createPluginFilter` to
hand the processor to the bridge). The pitch wheel drives the
`Pitch Bend [midi:pitchwheel]` control, ±2 semitones. This needs Faust from
`master-dev` (`FAUST_CUSTOM_EDITOR`); CMake stops with an error on an export
without it.

`make juce-snapshot` plays a chord through the processor, steps through the
programs (buttons, wrap-around, MIDI program changes), checks the sustain pedal
and the pitch wheel, and renders the editor to PNG; it exits 1 if a check
fails. Control changes reach the voices at the processor's 25 Hz GUI update
(the `mydsp_poly` voice group copies them there). Not done: renaming a voice by
double-clicking the LCD. Not yet checked in a DAW: host automation and state
recall; no auval or pluginval run.

## Layout

```text
dsp/            tx81z.dsp (voice + effect), effect.dsp (the effect alone)
presets/        programs.json: the 128 factory voices of the Cmajor preset bank
reference/      the Cmajor patch, as published (GPLv3), and its upstream commit
tests/          parity.py, web_parity.py, render-web.mjs, *-baseline.json (faustcheck)
faustcheck.json the cases of make check-robust
bench/          bench.cpp (C++ harness), run.py, gen_bench.py, workload.h,
                wasm/ (the WebAssembly versions in Node)
web/            the web version
juce/           the plugin
scripts/        parameter table, WAV/MIDI helpers, preset export, web server
docs/           porting plan, CPU comparison
```

## License

GPL-3.0-or-later, as the Cmajor example it ports (`LICENSE`). The Cmajor patch
in `reference/cmajor/` and the view in `web/gui/` are © 2024 Cmajor Software
Ltd, under the GPLv3 option of their dual license.
