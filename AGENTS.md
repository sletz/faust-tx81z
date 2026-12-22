# Agent instructions for faust-tx81z

This repository ports the TX81Z example of the Cmajor toolkit to Faust:
`dsp/tx81z.dsp` (one voice) and `dsp/effect.dsp` (the output stage on the
sum of the voices) are the product; the web version, the JUCE plugin and the
benchmark are hosts of it. `reference/cmajor/` is the original patch, as
published: the port is checked against it, sample for sample.

This file is the operational summary. `README.md` describes the port, its
validation and its known differences with Cmajor; `docs/porting-plan.md`
lists the rules of `TX81Z.cmajor` the port keeps; `docs/cpu-comparison.md`
the benchmark.

## Commands

```bash
make check        # compile dsp/ with faust and faust-rs, compare the parameters with Cmajor
make parity       # dsp/ (faustprobe, 8 voices + effect) vs cmaj render, 335 cases, -60 dB or chaos
make web          # the WebAssembly modules with faust-rs (web/dsp, not tracked)
make web-check    # the web engine in Node vs cmaj render, 257 cases
make check-robust # faustcheck 0.4 (pip install faustcheck): check-extremes, check-jumps, check-reinit, check-long, check-sr, check-precision
make bench        # CPU comparison (FAUSTPROBE: the libfaust faustprobe)
make juce-export  # faust2juce export to generated/juce/tx81z (not tracked); make juce JUCE_DIR=~/JUCE
make help         # every target and variable
```

`faustcheck.json` lists the cases of `make check-robust`. `test-results/`,
`generated/`, `web/dsp/` and the build folders are outputs, never committed.

## Rules for the DSP

1. **Cmajor is the reference.** Every per-sample rule follows a Cmajor
   processor, and the comment of each definition names the processor or
   function it ports. Parameters keep the Cmajor endpoint's name, range and
   default: the web version runs the Cmajor panel and worker unchanged on
   them, and `presets/` and `scripts/tx81z_params.py` depend on them.
2. **A change of `dsp/` runs `make check` and `make parity`** before it is
   committed, and `make web-check` when it can change what the web engine
   renders; report the counts (passed, within −60 dB, chaotic) in the commit
   message, and update the README's counts when they move. A deliberate
   departure from Cmajor goes into the README's *Known differences* table,
   with what Cmajor does and what the port does.
3. **Tolerances are not loosened to pass.** The −60 dB bound and the chaos
   criterion (Cmajor moved by 4 ulps of OP4's frequency misses the bound too,
   and Faust is as close in envelope and spectrum) are justified in the
   README; a case that fails is a bug of the port, of the test grid (the
   `cmaj render` event timing, cmajor-lang/cmajor#148) or of a compiler, to
   be found, not hidden.
4. **Check it as a Faust program too**: `make check-robust` (faustcheck:
   controls at their bounds, jumping between them, a second `init()`, two
   minutes at 192 kHz in single and double, the same sound at 44.1, 96 and
   192 kHz, single against double from 44.1 to 192 kHz) runs with `make parity` on a change of `dsp/`. It found the
   subnormal outputs of a held note with Decay Level 0 (December 2026). Its
   baselines (`tests/*-baseline.json`) accept a deviation only with its
   reason, written by hand; never add or loosen an entry to silence a
   failure you caused, and remove an entry a fix makes unnecessary.
5. **The same voice everywhere.** The web version, the JUCE plugin and the
   benchmark compile `dsp/` as it is; a host-specific fix goes into the host
   (`web/app.js`, `juce/Source/`), never into a copy of the DSP.

## Git

- Commit only when the user asks; one commit per coherent change, with a
  subject in the style of the history (`bench: ...`, `README: ...`, or a
  sentence for a change of the port).
- Name the files you stage, never `git add -A` or `git commit -a`.
- Never push, and never run `make pages` (it commits `web/` to `gh-pages`)
  unless the user asks: the web version is published from there.
- `reference/cmajor/` changes only when following an upstream update of the
  Cmajor example, recorded in `reference/cmajor/UPSTREAM_COMMIT`.
