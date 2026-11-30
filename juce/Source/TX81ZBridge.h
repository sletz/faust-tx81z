// State shared between the faust2juce processor and the custom editor: the
// FaustEditorBridge of the Faust JUCE architecture (see FaustCustomEditor.h).
// The processor owns one bridge: the audio thread feeds it (scope, peak, load,
// voice count) and drains the on-screen keyboard and pitch wheel; the editor
// only reads or posts requests, so closing and reopening the window loses
// nothing.
//
// It also does in MIDI what the Cmajor patch does around its voices, and Faust's
// mydsp_poly does not:
// - the sustain pedal (CC 64) holds note-offs and sends them when it is
//   released, as std::voices::VoiceAllocator does in TX81Z.cmajor;
// - a program change selects that host program, whether or not the editor is
//   open, as reference/cmajor/worker/worker.js loads a voice.
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>

#include <array>
#include <atomic>
#include <map>
#include <vector>

struct TX81ZBridge : private juce::AsyncUpdater
{
    static constexpr int scopeSize = 2048;

    // Notes played with the mouse or the computer keyboard. It also tracks host
    // MIDI, so incoming notes light the keys.
    juce::MidiKeyboardState keyboard;
    juce::AudioProcessLoadMeasurer load;

    std::atomic<int> numVoices { 0 };
    std::atomic<int> activeVoices { 0 };
    std::atomic<float> peak { 0.0f };
    std::atomic<double> sampleRate { 0.0 };
    // Bumped for every note and program change, for the panel's MIDI light.
    std::atomic<int> midiActivity { 0 };
    // Bumped whenever a program is loaded (also when the current one is reloaded),
    // so the editor keeps the parameter changes that follow off the LCD.
    std::atomic<int> programLoads { 0 };
    // Notes whose note-off the pedal is holding, and the pedal itself (display).
    std::atomic<int> sustainedNotes { 0 };
    std::atomic<bool> pedalDown { false };

    std::array<std::atomic<float>, scopeSize> scope {};
    std::atomic<int> writePosition { 0 };

    TX81ZBridge() { scratch.ensureSize (8192); }
    ~TX81ZBridge() override { cancelPendingUpdate(); }

    //==============================================================================
    // Message thread. Called by createPluginFilter (TX81ZProcessor.cpp) once the
    // processor exists: the architecture gives the bridge no processor, and a
    // program change must reach it even when no editor is open. presetsJson is
    // the faust2juce -presets bank (gFaustPresets), parsed with the rules of the
    // architecture's loadPrograms(): program 0 is "Default", then the presets.
    void attach (juce::AudioProcessor& owner, const char* presetsJson)
    {
        processor = &owner;
        programs.clear();
        programs.push_back ({ "Default", {} });
        const auto bank = juce::JSON::parse (juce::String::fromUTF8 (presetsJson));
        if (auto* object = bank.getDynamicObject())
            for (const auto& preset : object->getProperties())
            {
                Program program { preset.name.toString(), {} };
                if (auto* values = preset.value.getDynamicObject())
                    for (const auto& value : values->getProperties())
                        program.values[value.name.toString()] = float (value.value);
                programs.push_back (std::move (program));
            }

        // Start on C15 LatelyBass, as the Cmajor patch does (presetBank.js
        // initialProgramNumber; its values are the DSP defaults). A restored
        // session sets its own program afterwards.
        if (processor->getCurrentProgram() == 0 && int (programs.size()) > initialProgram)
            processor->setCurrentProgram (initialProgram);
    }

    // The 128 factory voices, banks A-D of 32: host program n is voice n
    // (presetBank.js getProgramLabel), A01 to D32; program 0 is "Default".
    static constexpr int voicesPerBank = 32;
    static constexpr int initialProgram = 2 * voicesPerBank + 15; // C15 LatelyBass

    static juce::String programLabel (int program)
    {
        if (program < 1 || program > 4 * voicesPerBank)
            return "---";
        return juce::String::charToString (juce::juce_wchar ('A' + (program - 1) / voicesPerBank))
             + juce::String ((program - 1) % voicesPerBank + 1).paddedLeft ('0', 2);
    }

    int getNumVoicePrograms() const { return int (programs.size()) - 1; }

    // Message thread. Loads a host program. Selecting the current one again
    // reloads it (the processor's setCurrentProgram ignores that), since the
    // Cmajor worker reloads a voice on every program change. A voice leaves
    // the controls it does not set (the volume) where they are, as the Cmajor
    // worker does; the processor's setCurrentProgram, which a host's program
    // menu calls, resets them to their defaults, so they are put back here.
    void selectProgram (int index)
    {
        if (processor == nullptr || ! juce::isPositiveAndBelow (index, int (programs.size())))
            return;
        ++programLoads;
        const auto& values = programs[size_t (index)].values;
        auto find = [&] (juce::RangedAudioParameter& ranged) {
            auto it = values.find (ranged.getParameterID());
            return it != values.end() ? it : values.find (ranged.getName (1024));
        };
        std::vector<std::pair<juce::RangedAudioParameter*, float>> kept;
        for (auto* parameter : processor->getParameters())
            if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (parameter))
                if (index > 0 && find (*ranged) == values.end())
                    kept.emplace_back (ranged, ranged->getValue());
        if (index != processor->getCurrentProgram())
            processor->setCurrentProgram (index);
        else
            for (auto* parameter : processor->getParameters())
                if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (parameter))
                {
                    // "Default" sets every control to its default.
                    const auto it = find (*ranged);
                    if (it == values.end() && index > 0)
                        continue;
                    ranged->beginChangeGesture();
                    ranged->setValueNotifyingHost (it != values.end() ? ranged->convertTo0to1 (it->second) : ranged->getDefaultValue());
                    ranged->endChangeGesture();
                }
        for (auto& [ranged, value] : kept)
            if (! juce::approximatelyEqual (ranged->getValue(), value))
            {
                ranged->beginChangeGesture();
                ranged->setValueNotifyingHost (value);
                ranged->endChangeGesture();
            }
    }

    // Any thread. Pitch wheel position in [-1, 1], sent to the DSP as MIDI at the
    // next block so it takes the same path as a hardware wheel: the "Pitch Bend
    // [midi:pitchwheel]" slider, whose MidiUI converter puts 0 at 8191.
    void sendPitchWheel (float position)
    {
        position = juce::jlimit (-1.0f, 1.0f, position);
        const int value = 8191 + juce::roundToInt (position * (position > 0.0f ? 8192.0f : 8191.0f));
        pendingPitchWheel = juce::jlimit (0, 16383, value);
    }

    //==============================================================================
    // Audio thread. Called by the processor in prepareToPlay.
    void prepare (double rate, int blockSize, int voices)
    {
        sampleRate = rate;
        numVoices = voices;
        load.reset (rate, blockSize);
        scratch.ensureSize (8192);
    }

    // Audio thread. Called at the start of each block, before Faust decodes the
    // MIDI events.
    void processMidi (juce::MidiBuffer& midi, int numSamples)
    {
        blockStart = juce::Time::getMillisecondCounterHiRes();
        keyboard.processNextMidiBuffer (midi, 0, numSamples, true);
        if (const int wheel = pendingPitchWheel.exchange (-1); wheel >= 0)
            midi.addEvent (juce::MidiMessage::pitchWheel (1, wheel), 0);

        scratch.clear();
        for (const auto metadata : midi)
        {
            const auto message = metadata.getMessage();
            const int position = metadata.samplePosition;
            const int channel = juce::jlimit (1, 16, message.getChannel()) - 1;

            if (message.isNoteOff())
            {
                ++midiActivity;
                auto& held = deferred[size_t (channel)][size_t (message.getNoteNumber())];
                if (sustain[size_t (channel)] && held < 255)
                {
                    ++held; // released with the pedal
                    continue;
                }
            }
            else if (message.isNoteOn())
            {
                ++midiActivity;
            }
            else if (message.isSustainPedalOn())
            {
                sustain[size_t (channel)] = true;
            }
            else if (message.isSustainPedalOff() || message.isResetAllControllers())
            {
                scratch.addEvent (message, position);
                sustain[size_t (channel)] = false;
                releaseDeferred (channel, position);
                continue;
            }
            else if (message.isAllNotesOff() || message.isAllSoundOff())
            {
                // The voices are released anyway: forget the held note-offs.
                deferred[size_t (channel)].fill (0);
            }
            else if (message.isProgramChange())
            {
                ++midiActivity;
                pendingProgram = message.getProgramChangeNumber();
                triggerAsyncUpdate();
            }
            scratch.addEvent (message, position);
        }
        midi.swapWith (scratch);

        int held = 0;
        bool anyPedal = false;
        for (size_t c = 0; c < 16; ++c)
        {
            anyPedal = anyPedal || sustain[c];
            for (auto count : deferred[c])
                held += count;
        }
        sustainedNotes = held;
        pedalDown = anyPedal;
    }

    // Audio thread. Called once the DSP has written the block: mono scope feed,
    // peak, voices and load.
    template <typename FloatType>
    void processAudio (const juce::AudioBuffer<FloatType>& buffer, int voicesSounding)
    {
        activeVoices = voicesSounding;
        const int channels = juce::jmin (2, buffer.getNumChannels());
        if (channels > 0)
        {
            int position = writePosition.load (std::memory_order_relaxed);
            float blockPeak = 0.0f;
            for (int i = 0; i < buffer.getNumSamples(); ++i)
            {
                float mono = 0.0f;
                for (int c = 0; c < channels; ++c)
                    mono += float (buffer.getSample (c, i));
                mono /= float (channels);
                blockPeak = juce::jmax (blockPeak, std::abs (mono));
                scope[size_t (position)].store (mono, std::memory_order_relaxed);
                position = (position + 1) % scopeSize;
            }
            writePosition.store (position, std::memory_order_release);

            // Keep the maximum since the editor last read it.
            float previous = peak.load();
            while (blockPeak > previous && ! peak.compare_exchange_weak (previous, blockPeak)) {}
        }
        load.registerRenderTime (juce::Time::getMillisecondCounterHiRes() - blockStart, buffer.getNumSamples());
    }

private:
    struct Program
    {
        juce::String name;
        std::map<juce::String, float> values;
    };

    // MIDI program n selects voice n + 1 (host program n + 1, after "Default"):
    // program changes 1-128 select A01-D32, whatever their channel (worker.js).
    void handleAsyncUpdate() override
    {
        const int program = pendingProgram.exchange (-1);
        if (program >= 0 && program < getNumVoicePrograms())
            selectProgram (program + 1);
    }

    void releaseDeferred (int channel, int position)
    {
        for (int note = 0; note < 128; ++note)
            for (auto& held = deferred[size_t (channel)][size_t (note)]; held > 0; --held)
                scratch.addEvent (juce::MidiMessage::noteOff (channel + 1, note), position);
    }

    juce::AudioProcessor* processor = nullptr; // message thread only
    std::vector<Program> programs;              // written by attach, then read-only
    std::atomic<int> pendingProgram { -1 };
    std::atomic<int> pendingPitchWheel { -1 };

    // Audio thread only.
    double blockStart = 0.0;
    juce::MidiBuffer scratch;
    std::array<bool, 16> sustain {};
    // Note-offs held by the pedal, counted: mydsp_poly releases the oldest voice
    // playing a pitch on each note-off, so a note struck again while held gets
    // one release per strike.
    std::array<std::array<juce::uint8, 128>, 16> deferred {};
};
