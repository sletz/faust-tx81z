// Runs engine.cpp compiled to wasm (bench/wasm/run.py) on the 8-voices
// workload of bench/workload.h, in Node: 48 kHz, 30 s, best of 5 runs.
// The math functions the module imports are JavaScript's, as for the Faust
// wasm modules. Prints one JSON object.
// Usage: node bench/wasm/cpp-engine.mjs module.wasm label [block] [seconds] [runs]
import { readFileSync } from "node:fs";

const [file, label, blockArg, secondsArg, runsArg] = process.argv.slice(2);
const block = Number(blockArg ?? 128), rate = 48000;
const seconds = Number(secondsArg ?? 30), runs = Number(runsArg ?? 5), frames = seconds * rate;
const env = {
  sinf: Math.sin, cosf: Math.cos, expf: Math.exp, exp2f: (x) => 2 ** x, powf: Math.pow,
  fmodf: (a, b) => a % b, logf: Math.log, log10f: Math.log10, tanf: Math.tan,
  fmaf: (a, b, c) => a * b + c, remainderf: (a, b) => a - Math.round(a / b) * b,
};
const module = new WebAssembly.Module(readFileSync(file));
let best = Infinity, rms = 0;
for (let r = 0; r < runs; r += 1) {
  const dsp = new WebAssembly.Instance(module, { env }).exports;
  dsp.setup(2, rate);                                   // Organ 1 (bench/voices.json)
  for (let k = 0; k < 8; k += 1) dsp.keyOn(k, 48 + 3 * k, 100);
  let sum = 0;
  const start = process.hrtime.bigint();
  for (let t = 0; t < frames; t += block) sum += dsp.render(Math.min(block, frames - t));
  best = Math.min(best, Number(process.hrtime.bigint() - start) * 1e-9);
  rms = Math.sqrt(sum / frames);
}
console.log(JSON.stringify({
  engine: label, workload: "8-voices", description: "8 notes held, Organ 1 (sustains)",
  ns_per_frame: +(best / frames * 1e9).toFixed(2), core_percent: +(100 * best / seconds).toFixed(3),
  rms: +rms.toFixed(6),
}));
