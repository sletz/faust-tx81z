// The TX81Z polyphonic host: 8 Faust voices and the shared output stage,
// driven by raw MIDI messages. No browser dependency: runs in the
// AudioWorklet (tx81z-processor.js) and in Node (tests/web-check.mjs).
//
// MIDI handling follows the Cmajor patch, which the DSP itself cannot do:
// - voice allocation: std::voices::VoiceAllocator (std_library_voices.cmajor):
//   a note goes to the voice freed longest ago, or steals the oldest held
//   note; a released voice may be reused while its release still sounds;
// - sustain pedal (CC 64): note-offs are held while it is down;
// - pitch wheel: std::midi::MPEConverter maps it to ±48 semitones; the voice's
//   "Pitch Bend" control takes semitones and is limited to ±2 (README).
// One deliberate deviation: unused voices do not start with pitch 0, so a
// note-off for MIDI note 0 does not "free" them (a Cmajor allocator quirk).
import { FaustWasmDsp } from "./faust-wasm-dsp.js";

export const blockSize = 128;
const bendRange = 48;

export class TX81ZEngine {
  /**
   * @param {{module: WebAssembly.Module, json: Object}} voice compiled dsp/tx81z.dsp
   * @param {{module: WebAssembly.Module, json: Object}} effect compiled dsp/effect.dsp
   * @param {number} sampleRate
   * @param {number} voiceCount 8 in the Cmajor patch
   */
  constructor(voice, effect, sampleRate, voiceCount = 8) {
    this.effect = new FaustWasmDsp(effect, sampleRate, blockSize);
    this.voices = [];
    for (let i = 0; i < voiceCount; i += 1) {
      this.voices.push({
        dsp: new FaustWasmDsp(voice, sampleRate, blockSize),
        active: false,       // holds a note (VoiceState.isActive)
        releasing: false,    // its note-off waits for the pedal
        channel: -1, pitch: -1, age: 0,
        sounding: false,     // its activity output was 1 in the last block
        retrigger: false,    // stolen: the gate must fall for one frame first
      });
    }
    this.nextActiveTime = 0x70000000;
    this.nextInactiveTime = 1;
    this.sustain = new Array(16).fill(false);
    this.controls = new Map();
  }

  /** Sets a control by its Faust key (address without the DSP name). */
  set(key, value) {
    this.controls.set(key, value);
    this.effect.set(key, value);
    for (const v of this.voices) v.dsp.set(key, value);
  }

  /** A 3-byte MIDI message packed as (status << 16) | (data1 << 8) | data2. */
  midi(message) {
    const status = (message >> 16) & 0xf0, channel = (message >> 16) & 0x0f;
    const d1 = (message >> 8) & 0x7f, d2 = message & 0x7f;
    if (status === 0x90 && d2 > 0) this.noteOn(channel, d1, d2);
    else if (status === 0x80 || status === 0x90) this.noteOff(channel, d1);
    else if (status === 0xe0) this.set("Pitch_Bend", Math.max(-2, Math.min(2,
      (bendRange / 8192) * (((d2 << 7) | d1) - 8192))));
    else if (status === 0xb0 && d1 === 64) this.setSustain(channel, d2 >= 64);
    else if (status === 0xb0 && (d1 === 120 || d1 === 123)) this.panic();
  }

  noteOn(channel, pitch, velocity) {
    let oldest = 0;
    for (let i = 1; i < this.voices.length; i += 1)
      if (this.voices[i].age < this.voices[oldest].age) oldest = i;
    const v = this.voices[oldest];
    // Cmajor sends the stolen voice a note-off, then the note-on, in the same
    // frame: the gate falls for one frame here, so the Faust voice sees it.
    v.retrigger = v.active;
    Object.assign(v, { active: true, releasing: false, channel, pitch, age: ++this.nextActiveTime });
    v.dsp.set("key", pitch);
    v.dsp.set("gain", velocity / 127);
    v.dsp.set("gate", v.retrigger ? 0 : 1);
    v.sounding = true;
  }

  noteOff(channel, pitch) {
    for (const v of this.voices) {
      if (!v.active || v.channel !== channel || v.pitch !== pitch) continue;
      if (this.sustain[channel]) v.releasing = true;
      else this.free(v);
    }
  }

  setSustain(channel, down) {
    this.sustain[channel] = down;
    if (!down)
      for (const v of this.voices)
        if (v.active && v.releasing && v.channel === channel) this.free(v);
  }

  free(v) {
    v.active = false;
    v.releasing = false;
    v.age = ++this.nextInactiveTime;
    v.dsp.set("gate", 0);
  }

  /** All notes off and silence at once (Escape / "Stop"). */
  panic() {
    for (const v of this.voices) {
      if (v.active) this.free(v);
      v.dsp.exports.instanceClear(0);
      v.sounding = false;
    }
    this.effect.exports.instanceClear(0);
    this.sustain.fill(false);
  }

  /** Renders `frames` (≤ blockSize) into left/right; returns { active, peak }. */
  compute(frames, left, right) {
    const mix = this.effect.input(0), activity = this.effect.input(1);
    mix.fill(0, 0, frames);
    activity.fill(0, 0, frames);
    let active = 0;
    for (const v of this.voices) {
      // An idle voice outputs silence and its state does not move: skipping it
      // is exact, and is what keeps an idle instrument nearly free.
      if (!v.sounding && !v.active) continue;
      if (v.retrigger) {
        // One frame with the gate low, then the rest of the block.
        v.dsp.compute(1);
        mix[0] += v.dsp.output(0)[0];
        v.dsp.set("gate", 1);
        v.dsp.compute(frames - 1);
        const out = v.dsp.output(0), act = v.dsp.output(1);
        for (let i = 1; i < frames; i += 1) mix[i] += out[i - 1];
        v.sounding = act[frames - 2] > 0 || v.active;
        v.retrigger = false;
      } else {
        v.dsp.compute(frames);
        const out = v.dsp.output(0), act = v.dsp.output(1);
        for (let i = 0; i < frames; i += 1) mix[i] += out[i];
        v.sounding = act[frames - 1] > 0;
      }
      if (v.sounding) active += 1;
    }
    this.effect.compute(frames);
    const l = this.effect.output(0), r = this.effect.output(1);
    let peak = 0;
    for (let i = 0; i < frames; i += 1) {
      left[i] = l[i];
      right[i] = r[i];
      peak = Math.max(peak, Math.abs(l[i]));
    }
    return { active, peak };
  }
}
