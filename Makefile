.DEFAULT_GOAL := help

FAUST ?= faust
FAUSTRS ?= faust-rs
FAUSTPROBE ?= faustprobe
CMAJ ?= cmaj
PYTHON ?= python3
PORT ?= 8089

.PHONY: help check parity check-extremes check-jumps check-reinit check-long check-sr check-precision check-robust web web-check web-serve pages bench bench-wasm cpp rust clean

help:
	@printf '%s\n' \
	  'TX81Z — Faust port of the Cmajor TX81Z example' \
	  '' \
	  '  make check        Compile dsp/ with faust and faust-rs, compare the parameters with Cmajor' \
	  '  make parity       Faust (faustprobe) vs the original patch (cmaj render), 111 cases' \
	  '  make check-robust check-extremes, check-jumps, check-reinit, check-long, check-sr and check-precision (faustcheck, faustcheck.json)' \
	  '  make check-extremes  controls at their bounds, all and one by one, 44.1 and 192 kHz' \
	  '  make check-jumps     controls jumping between their bounds during the render, all and one by one' \
	  '  make check-reinit    a second init(), same rate and rate change: equal to a fresh instance' \
	  '  make check-long      2 min at 192 kHz, -single against -double: subnormals, growth, drift' \
	  '  make check-sr        the same sound at 44.1, 96 and 192 kHz: spectrum, level, onset, decay' \
	  '  make check-precision -single against -double, 44.1 to 192 kHz: non-finite, level gap' \
	  '  make web          Compile the WebAssembly modules with faust-rs' \
	  '  make web-check    Web engine (WASM, in Node) vs the original patch, 33 cases' \
	  '  make web-serve    Serve the web version at http://127.0.0.1:$(PORT)/web/' \
	  '  make pages        Rebuild web/dsp and commit web/ to the gh-pages branch (then git push origin gh-pages)' \
	  '  make bench        CPU comparison: Cmajor and Faust, C++ and JIT (test-results/bench.json)' \
	  '  make bench-wasm   CPU cost of the WebAssembly versions in Node (after web and bench)' \
	  '  make cpp | rust   Export the voice and the output stage to generated/' \
	  '  make juce-export  Export the plugin with faust2juce to generated/juce/tx81z' \
	  '  make juce         Build the AU/VST3/standalone plugin with the custom editor' \
	  '  make juce-run     Build and open the standalone application' \
	  '  make juce-snapshot  Play notes offscreen and render the editor to test-results/juce' \
	  '  make clean        Remove generated/, test-results/ and build folders' \
	  '' \
	  'Variables: FAUST=$(FAUST) FAUSTRS=$(FAUSTRS) FAUSTPROBE=$(FAUSTPROBE) CMAJ=$(CMAJ) PORT=$(PORT)' \
	  '  check-* need faustcheck (pip install faustcheck) and a faustprobe of December 2026 or later:' \
	  '  FAUSTCHECK_ARGS="--faustprobe PATH", $$FAUSTPROBE_CPP (the C++ port) or faustprobe on the PATH' \
	  '  bench needs FAUSTPROBE to be the libfaust faustprobe (tools/faustprobe of a Faust build)' \
	  '  bench also takes FAUST_MASTER_DEV / FAUSTPROBE_MASTER_DEV (a Faust built from master-dev)' \
	  '  and FAUSTRS_PROBE (the faust-rs faustprobe, default ../faust-rs/target/release/faustprobe)' \
	  '  bench-wasm needs binaryen and a clang with the wasm32 target: CLANG_WASM=$(CLANG_WASM) WASM_LD=$(WASM_LD)'

check:
	"$(FAUST)" dsp/tx81z.dsp -o /dev/null
	"$(FAUST)" dsp/effect.dsp -o /dev/null
	"$(FAUSTRS)" dsp/tx81z.dsp -o /dev/null
	"$(FAUSTRS)" dsp/effect.dsp -o /dev/null
	FAUSTPROBE="$(FAUSTPROBE)" $(PYTHON) -I scripts/tx81z_params.py

parity:
	CMAJ="$(CMAJ)" FAUSTPROBE="$(FAUSTPROBE)" $(PYTHON) -I tests/parity.py --json test-results/parity.json

# The port checked as a Faust program by faustcheck (faustcheck.json; the
# accepted deviations, each with its reason, in tests/*-baseline.json).
FAUSTCHECK ?= $(PYTHON) -m faustcheck
FAUSTCHECK_ARGS ?=

check-extremes check-jumps check-reinit check-long check-sr check-precision:
	mkdir -p test-results
	$(FAUSTCHECK) $(@:check-%=%) faustcheck.json --json test-results/$(@:check-%=%).json $(FAUSTCHECK_ARGS)

check-robust: check-extremes check-jumps check-reinit check-long check-sr check-precision

web: web/dsp/voice.wasm web/dsp/effect.wasm

web/dsp/voice.wasm: dsp/tx81z.dsp
	mkdir -p web/dsp
	"$(FAUSTRS)" -lang wasm -single --timeout 0 dsp/tx81z.dsp -o $@

# faust-rs keys the metadata of an imported library by its absolute path
# (faust uses the name given to library()): strip the checkout's location so
# the published JSON does not carry it.
web/dsp/effect.wasm: dsp/tx81z.dsp dsp/effect.dsp
	mkdir -p web/dsp
	"$(FAUSTRS)" -lang wasm -single --timeout 0 dsp/effect.dsp -o $@
	sed -i.bak 's|$(CURDIR)/dsp/||g' web/dsp/effect.json && rm -f web/dsp/effect.json.bak

web-check: web
	CMAJ="$(CMAJ)" $(PYTHON) -I tests/web_parity.py

web-serve: web
	$(PYTHON) -I scripts/web_serve.py $(PORT)

pages:
	$(MAKE) -B web
	sh scripts/publish_pages.sh

bench:
	CMAJ="$(CMAJ)" FAUST="$(FAUST)" FAUSTRS="$(FAUSTRS)" FAUSTPROBE="$(FAUSTPROBE)" $(PYTHON) -I bench/run.py

CLANG_WASM ?= clang++
WASM_LD ?= wasm-ld

bench-wasm: web
	FAUST="$(FAUST)" CLANG_WASM="$(CLANG_WASM)" WASM_LD="$(WASM_LD)" $(PYTHON) -I bench/wasm/run.py

cpp rust:
	mkdir -p generated
	"$(FAUST)" -lang $@ dsp/tx81z.dsp -o generated/tx81z.$(if $(filter rust,$@),rs,cpp)
	"$(FAUST)" -lang $@ dsp/effect.dsp -o generated/effect.$(if $(filter rust,$@),rs,cpp)

clean:
	rm -rf generated test-results bench/build bench/generated

# JUCE export: faust2juce writes <dsp name>/ next to the .dsp and deletes any
# existing entry with that name, so it runs on a copy inside generated/juce.
JUCE_DIR ?=
FAUST2JUCE ?= faust2juce
JUCE_BUILD = generated/juce/build
JUCE_APP = $(JUCE_BUILD)/TX81Z_artefacts/Release/Standalone/TX81Z.app
.PHONY: juce-export juce juce-run juce-snapshot

# The preset bank keyed by Faust label, as faust2juce -presets matches controls.
presets/juce-presets.json: presets/programs.json scripts/juce_presets.py scripts/tx81z_params.py reference/cmajor/TX81Z.cmajor
	$(PYTHON) scripts/juce_presets.py $@

juce-export: generated/juce/tx81z/FaustPluginProcessor.cpp

generated/juce/tx81z/FaustPluginProcessor.cpp: dsp/tx81z.dsp presets/juce-presets.json
	mkdir -p generated/juce
	cp dsp/tx81z.dsp generated/juce/tx81z.dsp
	cd generated/juce && "$(FAUST2JUCE)" -nvoices 8 -effect auto -midi -presets ../../presets/juce-presets.json tx81z.dsp

juce: juce-export
	cmake -S juce -B $(JUCE_BUILD) -DCMAKE_BUILD_TYPE=Release $(if $(JUCE_DIR),-DJUCE_DIR="$(JUCE_DIR)")
	cmake --build $(JUCE_BUILD) --config Release --parallel

juce-run: juce
	open "$(JUCE_APP)"

juce-snapshot: juce
	cmake --build $(JUCE_BUILD) --config Release --parallel --target TX81ZSnapshot
	$(JUCE_BUILD)/TX81ZSnapshot_artefacts/Release/TX81ZSnapshot test-results/juce
