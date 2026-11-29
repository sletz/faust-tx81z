// Renders a case with the web engine (web/tx81z-engine.js + the faust-rs WASM
// modules in web/dsp), in Node, for tests/web_parity.py.
// Usage: node tests/render-web.mjs case.json out.f32
// case.json: { values: {endpointId: value}, notes: [[on, off, pitch, vel]],
//              frames, sampleRate } — note frames are multiples of 128.
import { readFileSync, writeFileSync } from "node:fs";
import { TX81ZEngine, blockSize } from "../web/tx81z-engine.js";

const web = new URL("../web/", import.meta.url);
const load = (name) => ({
  module: new WebAssembly.Module(readFileSync(new URL(`dsp/${name}.wasm`, web))),
  json: JSON.parse(readFileSync(new URL(`dsp/${name}.json`, web), "utf8")),
});

const [caseFile, outFile] = process.argv.slice(2);
const spec = JSON.parse(readFileSync(caseFile, "utf8"));
const params = JSON.parse(readFileSync(new URL("tx81z-params.json", web), "utf8"));

const engine = new TX81ZEngine(load("voice"), load("effect"), spec.sampleRate);
for (const p of params) engine.set(p.key, spec.values[p.id] ?? p.init);

const events = [];
for (const [on, off, pitch, vel] of spec.notes) {
  events.push([on, (0x90 << 16) | (pitch << 8) | vel]);
  events.push([off, (0x80 << 16) | (pitch << 8)]);
}
events.sort((a, b) => a[0] - b[0]);

const out = new Float32Array(spec.frames);
const left = new Float32Array(blockSize), right = new Float32Array(blockSize);
let next = 0;
for (let t = 0; t < spec.frames; t += blockSize) {
  while (next < events.length && events[next][0] <= t) engine.midi(events[next++][1]);
  const frames = Math.min(blockSize, spec.frames - t);
  engine.compute(frames, left, right);
  out.set(left.subarray(0, frames), t);
}
writeFileSync(outFile, Buffer.from(out.buffer));
