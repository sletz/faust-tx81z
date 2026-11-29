// Writes presets/programs.json from the Cmajor preset bank
// (reference/cmajor/gui/presets/presetBank.js), so that every host — the
// parity tests, the web view and the JUCE plugin — loads the same 16 voices.
import * as bank from "../reference/cmajor/gui/presets/presetBank.js";
import { writeFileSync } from "node:fs";

const programs = [];
for (let n = 1; n <= bank.numPrograms; ++n)
    programs.push({ name: bank.getProgramName(n), values: bank.getProgramParameterValues(n) });

writeFileSync(new URL("../presets/programs.json", import.meta.url), JSON.stringify(programs, null, 1) + "\n");
console.log(`wrote ${programs.length} programs`);
