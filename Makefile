.DEFAULT_GOAL := help

FAUST ?= faust
FAUSTRS ?= faust-rs
FAUSTPROBE ?= faustprobe
CMAJ ?= cmaj
PYTHON ?= python3
PORT ?= 8089

.PHONY: help check parity web web-check web-serve bench cpp rust clean

help:
	@printf '%s\n' \
	  'TX81Z — Faust port of the Cmajor TX81Z example' \
	  '' \
	  '  make check        Compile dsp/ with faust and faust-rs, compare the parameters with Cmajor' \
	  '  make parity       Faust (faustprobe) vs the original patch (cmaj render), 111 cases' \
	  '  make web          Compile the WebAssembly modules with faust-rs' \
	  '  make web-check    Web engine (WASM, in Node) vs the original patch, 33 cases' \
	  '  make web-serve    Serve the web version at http://127.0.0.1:$(PORT)/web/' \
	  '  make bench        CPU comparison: Cmajor and Faust, C++ and JIT (test-results/bench.json)' \
	  '  make cpp | rust   Export the voice and the output stage to generated/' \
	  '  make juce-export  Export the plugin with faust2juce to generated/juce/tx81z' \
	  '  make juce         Build the AU/VST3/standalone plugin with the custom editor' \
	  '  make juce-run     Build and open the standalone application' \
	  '  make juce-snapshot  Play notes offscreen and render the editor to test-results/juce' \
	  '  make clean        Remove generated/, test-results/ and build folders' \
	  '' \
	  'Variables: FAUST=$(FAUST) FAUSTRS=$(FAUSTRS) FAUSTPROBE=$(FAUSTPROBE) CMAJ=$(CMAJ) PORT=$(PORT)' \
	  '  bench also takes FAUST_MASTER_DEV / FAUSTPROBE_MASTER_DEV (a Faust built from master-dev)' \
	  '  and FAUSTRS_PROBE (the faust-rs faustprobe, default ../faust-rs/target/release/faustprobe)'

check:
	"$(FAUST)" dsp/tx81z.dsp -o /dev/null
	"$(FAUST)" dsp/effect.dsp -o /dev/null
	"$(FAUSTRS)" dsp/tx81z.dsp -o /dev/null
	"$(FAUSTRS)" dsp/effect.dsp -o /dev/null
	FAUSTPROBE="$(FAUSTPROBE)" $(PYTHON) -I scripts/tx81z_params.py

parity:
	CMAJ="$(CMAJ)" FAUSTPROBE="$(FAUSTPROBE)" $(PYTHON) -I tests/parity.py --json test-results/parity.json

web: web/dsp/voice.wasm web/dsp/effect.wasm

web/dsp/voice.wasm: dsp/tx81z.dsp
	mkdir -p web/dsp
	"$(FAUSTRS)" -lang wasm -single --timeout 0 dsp/tx81z.dsp -o $@

web/dsp/effect.wasm: dsp/tx81z.dsp dsp/effect.dsp
	mkdir -p web/dsp
	"$(FAUSTRS)" -lang wasm -single --timeout 0 dsp/effect.dsp -o $@

web-check: web
	CMAJ="$(CMAJ)" $(PYTHON) -I tests/web_parity.py

web-serve: web
	$(PYTHON) -I scripts/web_serve.py $(PORT)

bench:
	CMAJ="$(CMAJ)" FAUST="$(FAUST)" FAUSTRS="$(FAUSTRS)" FAUSTPROBE="$(FAUSTPROBE)" $(PYTHON) -I bench/run.py

cpp rust:
	mkdir -p generated
	"$(FAUST)" -lang $@ dsp/tx81z.dsp -o generated/tx81z.$(if $(filter rust,$@),rs,cpp)
	"$(FAUST)" -lang $@ dsp/effect.dsp -o generated/effect.$(if $(filter rust,$@),rs,cpp)

clean:
	rm -rf generated test-results bench/build bench/generated juce/build
