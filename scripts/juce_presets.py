"""Writes presets/juce-presets.json, the preset bank in the faust2juce format.

`faust2juce -presets` takes `{"preset name": {"control": value, ...}, ...}`
and the plugin matches each control against the ID (Faust shortname) or the
name (Faust label) of a host parameter (`findParameter()` in the Faust
architecture `juce/juce-plugin.cpp`). The labels of `dsp/tx81z.dsp` are the
Cmajor endpoint names ("Osc 1 Waveshape", "Volume"...), so the presets are
keyed by label, read from the Cmajor annotations through `tx81z_params.py`.

The 128 factory voices keep their order: the plugin lists them as host
programs 1-128 after program 0, "Default", so host program N is the Cmajor
program N, A01 to D32 (`reference/cmajor/gui/presets/presetBank.js`). A voice
does not set the volume.

Usage: python3 scripts/juce_presets.py [output.json]
"""

import json
import pathlib
import sys

from tx81z_params import ROOT, cmajor_parameters


def juce_presets():
    labels = {p["id"]: p["name"] for p in cmajor_parameters()}
    programs = json.loads((ROOT / "presets" / "programs.json").read_text())
    presets = {}
    for program in programs:
        unknown = sorted(set(program["values"]) - set(labels))
        if unknown:
            raise SystemExit(f"{program['name']}: unknown endpoints {unknown}")
        if program["name"] in presets:
            raise SystemExit(f"duplicate program name {program['name']}")
        presets[program["name"]] = {labels[endpoint]: value
                                    for endpoint, value in program["values"].items()}
    return presets


if __name__ == "__main__":
    output = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "presets" / "juce-presets.json"
    presets = juce_presets()
    output.write_text(json.dumps(presets, indent=2) + "\n")
    print(f"wrote {len(presets)} presets to {output}")
