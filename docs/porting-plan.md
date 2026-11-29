# Porting plan: Cmajor TX81Z → Faust

Source: `reference/cmajor/` — the TX81Z example of the Cmajor repository
(`examples/patches/TX81Z`, commit in `reference/cmajor/UPSTREAM_COMMIT`),
GPLv3. This port is therefore GPLv3 as well.

## 1. Scope

| Cmajor part | Faust port |
| --- | --- |
| `Instrument` graph, 51 parameters | `dsp/tx81z.dsp`, same parameter names, ranges and defaults |
| `Voice` graph (4 × `Oscillator` + 4 × `Envelope` + `AlgorithmMatrix`) | one Faust polyphonic voice (`key`, `gain`, `gate`) |
| `std::voices::VoiceAllocator(8)` | host voice allocation, `declare nvoices "8"` |
| `OutputFilter` (DC blocker × volume) | `effect` (runs once on the voice sum) |
| `worker/worker.js` + `presetBank.js` (16 voices) | `presets/programs.json`, loaded by every host |
| `gui/` (web view) | web: the same view on a Faust/WASM `PatchConnection`; JUCE: a native editor modelled on it |

## 2. Semantics to preserve

Per sample, as written in `TX81Z.cmajor`:

1. **Envelope** — a state machine idle → attack (linear) → decay 1
   (exponential, until the decay-1 level) → decay 2 (exponential, ends the
   note below 1e-4) → release. A note-on during the release restarts from 0;
   the output is `keyScaling × value`, and nothing (0) when idle.
   `keyScaling` (velocity curve) and the rate-scaling offset are latched at
   note-on; the rates follow their controls live.
2. **Oscillator** — the phase only advances while the amplitude is > 0; it is
   reset at note-on. Feedback uses the last un-gained value, which is never
   reset. The phase argument is wrapped with C `fmod` (negative results kept),
   as in Cmajor — not the floor-based wrap of the GUI's copy.
3. **Transpose** (`Pitch Offset`) is latched at note-on; ratio and fixed
   frequency apply live.
4. **Algorithm matrix** — stream writes accumulate; the modulators reach the
   oscillators one sample late (`[1]` delay in `Voice`), which Faust gets from
   its `~` recursion.
5. **Output** — `dcblocker` (R = 0.996) then `dBtoGain(volume)`; mono,
   duplicated to two channels for plugin hosts.

## 3. Deliverables and pass criteria

| Phase | Deliverable | Pass criterion |
| --- | --- | --- |
| P1 | `dsp/tx81z.dsp` | compiles with `faust` and `faust-rs`; parameter list identical to the Cmajor annotations (checked by a script) |
| P2 | `tests/parity.py` | Faust (faustprobe) vs `cmaj render` of the original patch on a MIDI corpus: every program, all 8 algorithms × 8 waveshapes, velocity and rate scaling, release, retrigger, chords. Pass: error ≤ −60 dB relative to the reference peak, per case |
| P3 | `tests/bench/` | CPU cost of the Cmajor-generated C++, the Faust-generated C++, `cmaj` (LLVM JIT) and Faust (faustprobe) on the same note sequence; report in `docs/cpu-comparison.md` |
| P4 | `web/` | WASM built by `faust-rs`; the Cmajor view unchanged except its wordmark; `make web-check` compares WASM with faustprobe |
| P5 | `juce/` | `faust2juce` export + `FAUST_CUSTOM_EDITOR`; AU/VST3/standalone build; offscreen snapshot renders and a non-silent chord |

## 4. Known, accepted differences

Recorded in the README once measured:

- Pitch-bend range: Cmajor's MPE converter maps the wheel to ±48 semitones;
  the port uses ±2 (the TX81Z default, and the range the Cmajor GUI's wheel
  restricts itself to). Cmajor also resets the bend of a voice at note-on;
  in Faust the bend is a global control.
- Voice allocation and stealing follow the host (Faust `mydsp_poly`, or the
  web voice manager), not `std::voices::VoiceAllocator`. Overlap-free notes and
  chords within 8 voices are allocation-independent and are what parity tests.
- The sustain pedal (CC 64), handled by the Cmajor allocator, is implemented
  in the JUCE bridge and the web host, outside the DSP.
