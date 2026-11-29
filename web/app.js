// Page host: shows the original Cmajor TX81Z view, runs its worker (program
// changes), and connects both to the Faust engine running in an AudioWorklet.
import createPatchView from "./gui/index.js";
import runWorker from "./worker/worker.js";
import { FaustPatchConnection } from "./faust-patch-connection.js";

const $ = (id) => document.getElementById(id);
const status = (text, error = false) => { $("status").textContent = text; $("status").classList.toggle("error", error); };

const params = await (await fetch("tx81z-params.json")).json();
const connection = new FaustPatchConnection(params);
$("panel").appendChild(createPatchView(connection));
runWorker(connection);

let context = null, starting = null;

async function compile(name) {
  const [module, json] = await Promise.all([
    WebAssembly.compileStreaming(fetch(`dsp/${name}.wasm`)),
    fetch(`dsp/${name}.json`).then((r) => r.json()),
  ]);
  return { module, json };
}

async function startAudio() {
  if (context) { await context.resume(); return; }
  context = new AudioContext({ latencyHint: "interactive" });
  try {
    const [voice, effect] = await Promise.all([compile("voice"), compile("effect"),
      context.audioWorklet.addModule("tx81z-processor.js")]);
    const node = new AudioWorkletNode(context, "tx81z", {
      numberOfInputs: 0, outputChannelCount: [2],
      processorOptions: { voice, effect, controls: connection.controlValues() },
    });
    node.port.onmessage = ({ data: m }) => {
      if (m.type === "error") status(`Engine error: ${m.message}`, true);
      if (m.type === "stats")
        status(`${(context.sampleRate / 1000).toFixed(1)} kHz · ${m.active}/8 voices · ` +
               `load ${m.load.toFixed(1)} % · peak ${m.peak > 0 ? (20 * Math.log10(m.peak)).toFixed(1) : "−∞"} dB`);
    };
    node.connect(context.destination);
    connection.attach(node);
    await context.resume();
    $("audio").classList.add("on");
    $("audio").textContent = "Audio on";
    status("Audio on — play the keyboard (mouse, or A W S E D F T G Y H U J K)");
  } catch (e) {
    status(`Could not start audio: ${e.message}`, true);
    context = null;
    throw e;
  }
}

const ensureAudio = () => (starting ??= startAudio().finally(() => { starting = null; }));
$("audio").addEventListener("click", ensureAudio);
// A first click on the panel is the user gesture that may start audio.
$("panel").addEventListener("pointerdown", () => { if (!context) ensureAudio(); }, { capture: true });
$("stop").addEventListener("click", () => connection.panic());
window.addEventListener("keydown", (e) => { if (e.key === "Escape") connection.panic(); });

$("midi").addEventListener("click", async () => {
  if (!navigator.requestMIDIAccess) { status("Web MIDI is not available in this browser", true); return; }
  try {
    const access = await navigator.requestMIDIAccess({ sysex: false });
    const bind = () => {
      const names = [];
      for (const input of access.inputs.values()) {
        names.push(input.name);
        input.onmidimessage = ({ data }) => {
          if (data.length < 2 || data[0] >= 0xf0) return;
          ensureAudio();
          connection.sendMIDIInputEvent("midiIn", (data[0] << 16) | (data[1] << 8) | (data[2] ?? 0));
        };
      }
      status(names.length ? `MIDI: ${names.join(", ")}` : "MIDI: no input found");
    };
    access.onstatechange = bind;
    bind();
    $("midi").classList.add("on");
  } catch (e) {
    status(`MIDI refused: ${e.message}`, true);
  }
});
