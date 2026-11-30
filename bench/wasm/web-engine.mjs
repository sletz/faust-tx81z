// CPU cost of the web engine (web/tx81z-engine.js + the WASM modules) on the
// workloads of bench/workload.h, in Node (V8, the engine of Chrome).
// Same protocol as bench/bench.cpp: 48 kHz, 30 s of audio, best of 5 runs on
// a fresh engine, ns of computation per output frame, RMS of the left channel.
// The web engine computes 128-frame blocks (the AudioWorklet quantum).
//
// Usage: node bench/wasm/web-engine.mjs [seconds] [runs] [dsp-dir] [label]
//   dsp-dir holds voice.wasm/json and effect.wasm/json (default web/dsp)
import { readFileSync } from "node:fs";
import { resolve } from "node:path";
import { pathToFileURL } from "node:url";
import { TX81ZEngine, blockSize } from "../../web/tx81z-engine.js";

const rate = 48000;
const seconds = Number(process.argv[2] ?? 30);
const runs = Number(process.argv[3] ?? 5);
const dspDir = pathToFileURL(resolve(process.argv[4] ?? "web/dsp") + "/");
const label = process.argv[5] ?? "faustrs-wasm";
const frames = Math.round(seconds * rate);

const web = new URL("../../web/", import.meta.url);
const load = (name) => ({
  module: new WebAssembly.Module(readFileSync(new URL(`${name}.wasm`, dspDir))),
  json: JSON.parse(readFileSync(new URL(`${name}.json`, dspDir), "utf8")),
});
const voice = load("voice"), effect = load("effect");
const params = JSON.parse(readFileSync(new URL("tx81z-params.json", web), "utf8"));
const programs = JSON.parse(readFileSync(new URL("../../presets/programs.json", import.meta.url), "utf8"));

// bench/workload.h, events as [frame, packed MIDI message].
function workloads() {
  const full = [];
  for (let k = 0; k < 8; k += 1) full.push([0, (0x90 << 16) | ((48 + 3 * k) << 8) | 100]);
  const bass = [], pattern = [36, 36, 48, 43, 36, 46, 48, 41];
  const step = rate / 4, hold = rate / 5;
  for (let t = 0, i = 0; t + hold < frames; t += step, i += 1) {
    const note = pattern[i % 8];
    bass.push([t, (0x90 << 16) | (note << 8) | (80 + 40 * (i % 2))]);
    bass.push([t + hold, (0x80 << 16) | (note << 8)]);
  }
  bass.sort((a, b) => a[0] - b[0]);
  return [
    ["8-voices", "8 notes held, Organ 1 (sustains)", 5, full],
    ["bass-line", "bass line, 4 notes/s, LatelyBass", 1, bass],
    ["idle", "no notes", 1, []],
  ];
}

const left = new Float32Array(blockSize), right = new Float32Array(blockSize);
for (const [name, description, program, events] of workloads()) {
  const values = programs[program - 1].values;
  let best = Infinity, rms = 0;
  for (let run = 0; run < runs; run += 1) {
    const engine = new TX81ZEngine(voice, effect, rate);
    for (const p of params) engine.set(p.key, values[p.id] ?? p.init);
    let next = 0, sum = 0;
    const start = process.hrtime.bigint();
    for (let t = 0; t < frames; t += blockSize) {
      // Events land on block boundaries, like the C++ harness delivers them.
      while (next < events.length && events[next][0] < t + blockSize) engine.midi(events[next++][1]);
      const n = Math.min(blockSize, frames - t);
      engine.compute(n, left, right);
      for (let i = 0; i < n; i += 1) sum += left[i] * left[i];
    }
    const elapsed = Number(process.hrtime.bigint() - start) * 1e-9;
    best = Math.min(best, elapsed);
    rms = Math.sqrt(sum / frames);
  }
  console.log(JSON.stringify({
    engine: label, workload: name, description,
    ns_per_frame: +(best / frames * 1e9).toFixed(2),
    core_percent: +(100 * best / seconds).toFixed(3),
    rms: +rms.toFixed(6),
  }));
}
