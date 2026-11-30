// Writes presets/programs.json from the Cmajor preset bank
// (reference/cmajor/gui/presets/presetBank.js), so that every host — the
// parity tests, the web view and the JUCE plugin — loads the same voices: the
// TX81Z's 128 factory voices, banks A-D, A01 to D32, in the order of MIDI
// program changes 1-128. A voice does not set the volume (volumeIn).
import * as bank from "../reference/cmajor/gui/presets/presetBank.js";
import { writeFileSync } from "node:fs";

const programs = [];
for (let n = 1; n <= bank.numPrograms; ++n)
    programs.push({ label: bank.getProgramLabel(n), name: bank.getProgramName(n),
                    values: bank.getProgramParameterValues(n) });

writeFileSync(new URL("../presets/programs.json", import.meta.url), JSON.stringify(programs, null, 1) + "\n");
console.log(`wrote ${programs.length} programs`);
