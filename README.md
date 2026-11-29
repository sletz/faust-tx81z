# TX81Z — a Faust port of the Cmajor TX81Z example

A 4-operator FM synthesiser — 8 algorithms, 8 waveshapes, a TX81Z-style
envelope per operator, 8 voices — ported from the
[TX81Z example of the Cmajor toolkit](https://cmajor.dev/docs/Examples/TX81Z/)
to Faust, with:

- `dsp/` — the instrument in Faust (`tx81z.dsp`: one voice; `effect`: the
  shared output stage), with the 51 parameters of the Cmajor patch under the
  same names, ranges and defaults;
- `web/` — a WebAssembly version (built with faust-rs) that runs the original
  Cmajor panel and worker unchanged on a Faust engine;
- `juce/` — an AU / VST3 / standalone plugin built with `faust2juce` and a
  native JUCE editor modelled on the Cmajor panel;
- `tests/` — differential tests against the original patch rendered by
  `cmaj render`, and `bench/` — a CPU comparison of the Cmajor and Faust
  engines.

The method follows [faust-aether](https://github.com/sletz/faust-aether): a
plan first (`docs/porting-plan.md`), then the DSP, an independent check
(here the original engine itself), then the hosts.

## Requirements

`faust` and `faust2juce` (a recent master-dev build), `faust-rs`,
`faustprobe`, `cmaj` (for the parity tests and the benchmark), Python 3
(standard library only), Node.js (web tests), CMake and a C++17 compiler
(JUCE plugin, benchmark).

```sh
make help          # the list of targets
make check         # compile dsp/ with faust and faust-rs, compare parameters with Cmajor
make parity        # Faust vs the original patch, 111 cases
make web-check     # the web engine vs the original patch, 33 cases
make web-serve     # http://127.0.0.1:8089/web/
make bench         # CPU comparison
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
precision at 48 kHz, and compares the samples: **111 / 111 cases within
−60 dB** of the reference peak (most between −80 and −130 dB). Cases: the 16
programs (a phrase and a 5-note chord each), the 8 algorithms × 8 waveshapes,
feedback, fixed frequencies, ratios, transpose, volume, velocity and rate
scaling, release during the attack, retriggers, a note ended by decay 2, a
held decay-1 level, negative phases, 8 voices, extreme notes. One case,
feedback 7 on all four operators, crosses a period-doubling transient that
amplifies float rounding to −43 dB for about ten samples (rms −84 dB) and has
its own bound.

`tests/web_parity.py` runs the web engine (the WASM modules and the
JavaScript voice host) in Node against the same reference: **33 / 33 within
−60 dB**, plus one informative voice-stealing case (below).

Two behaviours of `cmaj render` itself shape the test grid: it drops a MIDI
event that falls exactly on the start of one of its 512-frame blocks, and
delays one at frame 0. Note times avoid both.

### Known differences with the Cmajor patch

| Area | Cmajor | Port |
| --- | --- | --- |
| Pitch wheel | ±48 semitones (MPE converter); a voice's bend is reset at note-on | ±2 semitones (the TX81Z default and the range of the Cmajor GUI's wheel); a global control |
| Voice stealing | note-off and note-on in one frame: the envelope keeps its level, the phase restarts | the gate falls for one frame: the attack restarts from 0 |
| Allocation | `std::voices::VoiceAllocator`: the voice freed longest ago | web: the same rule; Faust plugin hosts (`mydsp_poly`): the first free voice |
| Sustain pedal | in the allocator | in the web host and the JUCE bridge (not in Faust's `mydsp_poly`) |
| Note 0 | unused voices start with pitch 0, so a note-off for note 0 frees all of them | not reproduced |
| Mid-note changes | transpose and rate scaling are taken at note-on only | they are read again when a ratio/fixed/bend (resp. a rate) changes during the note |

## Web version

```sh
make web           # web/dsp/voice.wasm and effect.wasm, built by faust-rs
make web-serve     # http://127.0.0.1:8089/web/  (PORT=… to change)
```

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

See [`docs/cpu-comparison.md`](docs/cpu-comparison.md).

## JUCE plugin

See the JUCE section below.

## Layout

```text
dsp/            tx81z.dsp (voice + effect), effect.dsp (the effect alone)
presets/        programs.json: the 16 programs of the Cmajor preset bank
reference/      the Cmajor patch, as published (GPLv3), and its upstream commit
tests/          parity.py, web_parity.py, render-web.mjs
bench/          bench.cpp (C++ harness), run.py, gen_bench.py, workload.h
web/            the web version
juce/           the plugin
scripts/        parameter table, WAV/MIDI helpers, preset export, web server
docs/           porting plan, CPU comparison
```

## License

GPL-3.0-or-later, as the Cmajor example it ports (`LICENSE`). The Cmajor patch
in `reference/cmajor/` and the view in `web/gui/` are © 2024 Cmajor Software
Ltd, under the GPLv3 option of their dual license.
