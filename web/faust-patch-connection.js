// A Cmajor-style PatchConnection backed by the Faust/WASM engine, so the
// original Cmajor view (gui/index.js) and worker (worker/worker.js) run
// unchanged. It implements the part of the cmaj_api PatchConnection they use:
// parameters (values, listeners, gestures), status (endpoint annotations),
// stored state, the "midiIn" endpoint, and utilities.midi.
//
// Parameters are identified by their Cmajor endpoint IDs (osc1LevelIn...);
// tx81z-params.json maps them to the Faust controls ("Osc_1_Level"...) and
// carries the Cmajor annotations (name, min, max, step, init).

const storageKey = "faust-tx81z-state";

const midi = {
  getMessageType: (m) => (m >> 16) & 0xf0,
  getChannel0to15: (m) => (m >> 16) & 0x0f,
  isNoteOn: (m) => ((m >> 16) & 0xf0) === 0x90 && (m & 0x7f) !== 0,
  isNoteOff: (m) => ((m >> 16) & 0xf0) === 0x80 || (((m >> 16) & 0xf0) === 0x90 && (m & 0x7f) === 0),
  getNoteNumber: (m) => (m >> 8) & 0x7f,
  getVelocity: (m) => m & 0x7f,
  isProgramChange: (m) => ((m >> 16) & 0xf0) === 0xc0,
  getProgramChangeNumber: (m) => (m >> 8) & 0x7f,
  isController: (m) => ((m >> 16) & 0xf0) === 0xb0,
  getControllerNumber: (m) => (m >> 8) & 0x7f,
  getControllerValue: (m) => m & 0x7f,
  isPitchWheel: (m) => ((m >> 16) & 0xf0) === 0xe0,
  get14BitValue: (m) => (m & 0x7f) * 128 + ((m >> 8) & 0x7f),
};

export class FaustPatchConnection {
  /** @param {Array<{id, key, name, min, max, step, init}>} params */
  constructor(params) {
    this.params = new Map(params.map((p) => [p.id, p]));
    this.values = new Map(params.map((p) => [p.id, p.init]));
    this.parameterListeners = new Set();
    this.statusListeners = new Set();
    this.stateListeners = new Set();
    this.endpointListeners = new Map();
    this.utilities = { midi };
    this.node = null;
    this.state = {};
    try {
      this.state = JSON.parse(localStorage.getItem(storageKey) ?? "{}");
      // Restore the last session's parameters (a Cmajor host does this too).
      for (const [id, v] of Object.entries(this.state.parameters ?? {}))
        if (this.params.has(id)) this.values.set(id, v);
    } catch {
      this.state = {};
    }
    this.state.parameters ??= {};
  }

  /** Faust control values, for the engine's initial state. */
  controlValues() {
    return [...this.values].map(([id, v]) => [this.params.get(id).key, v]);
  }

  /** Attaches the AudioWorkletNode once audio is enabled. */
  attach(node) {
    this.node = node;
  }

  // --- parameters ---------------------------------------------------------
  addAllParameterListener(f) { this.parameterListeners.add(f); }
  removeAllParameterListener(f) { this.parameterListeners.delete(f); }
  addParameterListener(id, f) { this.addEndpointListener(id, f); }
  removeParameterListener(id, f) { this.removeEndpointListener(id, f); }

  requestParameterValue(id) {
    if (this.values.has(id)) queueMicrotask(() => this.notifyParameter(id));
  }

  sendEventOrValue(id, value) {
    const p = this.params.get(id);
    if (!p || typeof value !== "number" || !Number.isFinite(value)) return;
    value = Math.min(p.max, Math.max(p.min, value));
    this.values.set(id, value);
    this.node?.port.postMessage({ type: "control", key: p.key, value });
    this.state.parameters[id] = value;
    this.save();
    this.notifyParameter(id);
  }

  sendParameterGestureStart() {}
  sendParameterGestureEnd() {}

  notifyParameter(id) {
    const event = { endpointID: id, value: this.values.get(id) };
    for (const f of this.parameterListeners) f(event);
    for (const f of this.endpointListeners.get(id) ?? []) f(event.value);
  }

  // --- status ---------------------------------------------------------------
  addStatusListener(f) { this.statusListeners.add(f); }
  removeStatusListener(f) { this.statusListeners.delete(f); }

  requestStatusUpdate() {
    const inputs = [...this.params.values()].map((p) => ({
      endpointID: p.id, endpointType: "event",
      annotation: { name: p.name, min: p.min, max: p.max, step: p.step || undefined, init: p.init },
    }));
    inputs.push({ endpointID: "midiIn", endpointType: "event", annotation: { name: "MIDI input" } });
    const status = { connected: true, loaded: true, details: { name: "TX81Z", inputs, outputs: [] } };
    queueMicrotask(() => { for (const f of this.statusListeners) f(status); });
  }

  // --- stored state -----------------------------------------------------------
  addStoredStateValueListener(f) { this.stateListeners.add(f); }
  removeStoredStateValueListener(f) { this.stateListeners.delete(f); }

  sendStoredStateValue(key, value) {
    this.state[key] = value;
    this.save();
    for (const f of this.stateListeners) f({ key, value });
  }

  requestStoredStateValue(key) {
    if (key in this.state) queueMicrotask(() => {
      for (const f of this.stateListeners) f({ key, value: this.state[key] });
    });
  }

  save() {
    try { localStorage.setItem(storageKey, JSON.stringify(this.state)); } catch { /* private mode */ }
  }

  // --- endpoints ----------------------------------------------------------------
  addEndpointListener(endpoint, f) {
    if (!this.endpointListeners.has(endpoint)) this.endpointListeners.set(endpoint, new Set());
    this.endpointListeners.get(endpoint).add(f);
  }

  removeEndpointListener(endpoint, f) { this.endpointListeners.get(endpoint)?.delete(f); }

  /** A short MIDI message into the patch, as (status << 16) | (d1 << 8) | d2. */
  sendMIDIInputEvent(endpoint, message) {
    this.node?.port.postMessage({ type: "midi", message });
    for (const f of this.endpointListeners.get(endpoint) ?? []) f({ message });
  }

  panic() { this.node?.port.postMessage({ type: "panic" }); }
}
