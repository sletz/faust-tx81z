// Offscreen check of the plugin: plays a chord through the processor, checks the
// host programs, MIDI program changes, the sustain pedal and the pitch wheel,
// then renders the editor to PNG files. Prints every measurement and exits
// with 1 if a check fails. Usage: TX81ZSnapshot <output folder>
#include "TX81ZEditor.h"

#include <iostream>

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

namespace
{
constexpr double sampleRate = 48000.0;
constexpr int blockSize = 512;
int failures = 0;

void check (bool condition, const juce::String& what)
{
    std::cout << (condition ? "  PASS  " : "  FAIL  ") << what << "\n";
    failures += condition ? 0 : 1;
}

template <typename Type>
Type* findChild (juce::Component& root, const juce::String& name)
{
    for (auto* child : root.getChildren())
    {
        if (auto* typed = dynamic_cast<Type*> (child); typed != nullptr && typed->getName() == name)
            return typed;
        if (auto* found = findChild<Type> (*child, name))
            return found;
    }
    return nullptr;
}

void pump (int milliseconds)
{
    juce::MessageManager::getInstance()->runDispatchLoopUntil (milliseconds);
}

// Renders `seconds` of audio, the events of `midi` at the start; returns the
// peak and the RMS of the last 50 ms.
struct Level
{
    float peak = 0.0f, tailRms = 0.0f;
};

Level render (juce::AudioProcessor& processor, juce::MidiBuffer midi, double seconds)
{
    juce::AudioBuffer<float> buffer (2, blockSize);
    const int blocks = juce::jmax (1, juce::roundToInt (seconds * sampleRate / blockSize));
    const int tailBlocks = juce::jmax (1, juce::roundToInt (0.05 * sampleRate / blockSize));
    Level level;
    double sum = 0.0;
    int count = 0;
    for (int i = 0; i < blocks; ++i)
    {
        buffer.clear();
        processor.processBlock (buffer, midi);
        midi.clear();
        level.peak = juce::jmax (level.peak, buffer.getMagnitude (0, buffer.getNumSamples()));
        if (i >= blocks - tailBlocks)
            for (int s = 0; s < buffer.getNumSamples(); ++s, ++count)
                sum += double (buffer.getSample (0, s)) * buffer.getSample (0, s);
    }
    level.tailRms = float (std::sqrt (sum / juce::jmax (1, count)));
    return level;
}

juce::MidiBuffer events (std::initializer_list<juce::MidiMessage> messages)
{
    juce::MidiBuffer midi;
    for (const auto& message : messages)
        midi.addEvent (message, 0);
    return midi;
}

juce::RangedAudioParameter* parameter (juce::AudioProcessor& processor, const juce::String& name)
{
    for (auto* p : processor.getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p); ranged != nullptr && ranged->getName (1024) == name)
            return ranged;
    return nullptr;
}

float value (juce::AudioProcessor& processor, const juce::String& name)
{
    auto* p = parameter (processor, name);
    return p != nullptr ? p->convertFrom0to1 (p->getValue()) : std::nanf ("");
}

// In group mode, mydsp_poly copies the controls to the voices in GUI::updateAllGuis(),
// which the processor's timer calls 25 times a second on the message thread: let
// it run after changing parameters, as a host's message loop would.
void selectProgram (juce::AudioProcessor& processor, int program)
{
    processor.setCurrentProgram (program);
    pump (100);
}

void silence (juce::AudioProcessor& processor)
{
    render (processor, events ({ juce::MidiMessage::allSoundOff (1), juce::MidiMessage::controllerEvent (1, 64, 0) }), 0.5);
}

void save (juce::Component& editor, const juce::File& file)
{
    auto image = editor.createComponentSnapshot (editor.getLocalBounds(), true, 1.0f);
    file.deleteFile();
    juce::FileOutputStream stream (file);
    juce::PNGImageFormat().writeImageToStream (image, stream);
    std::cout << "wrote " << file.getFullPathName() << "\n";
}
} // namespace

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI gui;
    const juce::File folder (argc > 1 ? juce::File::getCurrentWorkingDirectory().getChildFile (argv[1])
                                      : juce::File::getCurrentWorkingDirectory());
    folder.createDirectory();

    std::unique_ptr<juce::AudioProcessor> processor (createPluginFilter());
    processor->setPlayConfigDetails (0, 2, sampleRate, blockSize);
    processor->prepareToPlay (sampleRate, blockSize);
    std::unique_ptr<juce::AudioProcessorEditor> editor (processor->createEditor());
    auto& bridge = dynamic_cast<TX81ZEditor&> (*editor).getBridge();
    editor->setSize (1430, 768);

    std::cout << "programs: " << processor->getNumPrograms() << ", current " << processor->getCurrentProgram()
              << " \"" << processor->getProgramName (processor->getCurrentProgram()) << "\"\n";
    std::cout << "tail " << processor->getTailLengthSeconds() << " s, voices " << bridge.numVoices.load() << "\n";

    std::cout << "Chord\n";
    const float before = render (*processor, {}, 0.2).peak;
    const auto chord = render (*processor, events ({ juce::MidiMessage::noteOn (1, 48, 0.8f), juce::MidiMessage::noteOn (1, 55, 0.8f),
                                                     juce::MidiMessage::noteOn (1, 60, 0.8f), juce::MidiMessage::noteOn (1, 63, 0.8f) }),
                               1.0);
    std::cout << "  peak before notes " << before << ", while playing " << chord.peak << ", active voices "
              << bridge.activeVoices.load() << "\n";
    check (before < 1.0e-6f && chord.peak > 1.0e-2f, "silent before the chord, sounding while it plays");
    check (bridge.activeVoices.load() == 4, "four voices active");

    pump (300);
    save (*editor, folder.getChildFile ("tx81z-program-C15.png"));
    render (*processor, events ({ juce::MidiMessage::allNotesOff (1) }), 0.1);

    std::cout << "Programs\n";
    check (processor->getNumPrograms() == 129 && processor->getCurrentProgram() == 79
               && processor->getProgramName (79) == "LatelyBass",
           "129 host programs (Default + the 128 factory voices), C15 LatelyBass (79) selected at start");
    for (int program : { 1, 18, 79, 128 })
    {
        processor->setCurrentProgram (program);
        std::cout << "    " << program << " " << processor->getProgramName (program) << ": Algorithm "
                  << value (*processor, "Algorithm") << ", Pitch Offset " << value (*processor, "Pitch Offset")
                  << ", Osc 1 Level " << value (*processor, "Osc 1 Level") << ", Osc 4 Freq Multiplier "
                  << value (*processor, "Osc 4 Freq Multiplier") << "\n";
    }
    processor->setCurrentProgram (18);
    std::cout << "  program 18 \"" << processor->getProgramName (18) << "\": Algorithm = " << value (*processor, "Algorithm") << "\n";
    check (processor->getProgramName (18) == "16 8 4 2 F" && juce::approximatelyEqual (value (*processor, "Algorithm"), 8.0f),
           "program 18 is A18 16 8 4 2 F, Algorithm 8");
    pump (300);
    render (*processor, events ({ juce::MidiMessage::noteOn (1, 60, 0.9f), juce::MidiMessage::noteOn (1, 64, 0.9f) }), 0.3);
    pump (600);
    save (*editor, folder.getChildFile ("tx81z-program-A18-organ.png"));
    silence (*processor);

    // The PROGRAM buttons step through the 128 voices and wrap round.
    auto* next = findChild<juce::Button> (*editor, "Program Next");
    auto* previous = findChild<juce::Button> (*editor, "Program Previous");
    check (next != nullptr && previous != nullptr, "program buttons found");
    if (next != nullptr && previous != nullptr)
    {
        next->onClick();
        const int afterNext = processor->getCurrentProgram();
        processor->setCurrentProgram (128);
        next->onClick();
        const int wrappedUp = processor->getCurrentProgram();
        previous->onClick();
        const int wrappedDown = processor->getCurrentProgram();
        std::cout << "  next from 18 -> " << afterNext << ", next from 128 -> " << wrappedUp << ", previous from 1 -> " << wrappedDown << "\n";
        check (afterNext == 19 && wrappedUp == 1 && wrappedDown == 128, "program buttons step and wrap round");
    }

    std::cout << "MIDI program change\n";
    render (*processor, events ({ juce::MidiMessage::programChange (1, 9) }), 0.02);
    pump (100);
    std::cout << "  program change 9 -> host program " << processor->getCurrentProgram() << " \""
              << processor->getProgramName (processor->getCurrentProgram()) << "\", Algorithm " << value (*processor, "Algorithm") << "\n";
    check (processor->getCurrentProgram() == 10, "MIDI program change 9 selects host program 10");
    const float programAlgorithm = value (*processor, "Algorithm");
    if (auto* algorithm = parameter (*processor, "Algorithm"))
        algorithm->setValueNotifyingHost (algorithm->convertTo0to1 (programAlgorithm == 1.0f ? 2.0f : 1.0f));
    render (*processor, events ({ juce::MidiMessage::programChange (3, 9) }), 0.02);
    pump (100);
    std::cout << "  edited Algorithm, program change 9 again (channel 3) -> Algorithm " << value (*processor, "Algorithm") << "\n";
    check (juce::approximatelyEqual (value (*processor, "Algorithm"), programAlgorithm), "a program change to the current program reloads it");
    if (auto* volume = parameter (*processor, "Volume"))
        volume->setValueNotifyingHost (volume->convertTo0to1 (-20.0f));
    render (*processor, events ({ juce::MidiMessage::programChange (1, 127) }), 0.02);
    pump (100);
    std::cout << "  Volume -20, program change 127 -> host program " << processor->getCurrentProgram() << " \""
              << processor->getProgramName (processor->getCurrentProgram()) << "\", Volume " << value (*processor, "Volume") << "\n";
    check (processor->getCurrentProgram() == 128, "program change 127 selects D32, host program 128");
    check (juce::approximatelyEqual (value (*processor, "Volume"), -20.0f), "a voice leaves the volume where it is");
    if (auto* volume = parameter (*processor, "Volume"))
        volume->setValueNotifyingHost (volume->getDefaultValue());

    std::cout << "Sustain pedal (program 18, A18 16 8 4 2 F: full sustain, fast release)\n";
    selectProgram (*processor, 18);
    silence (*processor);
    render (*processor, events ({ juce::MidiMessage::noteOn (1, 60, 0.9f) }), 0.2);
    const auto releasedFree = render (*processor, events ({ juce::MidiMessage::noteOff (1, 60) }), 0.5);
    std::cout << "  no pedal: RMS 0.5 s after note-off " << releasedFree.tailRms << "\n";

    silence (*processor);
    const auto held = render (*processor, events ({ juce::MidiMessage::noteOn (1, 60, 0.9f), juce::MidiMessage::controllerEvent (1, 64, 127) }), 0.2);
    const auto sustained = render (*processor, events ({ juce::MidiMessage::noteOff (1, 60) }), 0.5);
    const int voicesSustained = bridge.activeVoices;
    const int notesHeld = bridge.sustainedNotes;
    const auto releasedPedal = render (*processor, events ({ juce::MidiMessage::controllerEvent (1, 64, 0) }), 0.5);
    std::cout << "  pedal down: RMS while held " << held.tailRms << ", 0.5 s after note-off " << sustained.tailRms << " ("
              << voicesSustained << " voice active, " << notesHeld << " note-off held)\n";
    std::cout << "  pedal up: RMS 0.5 s later " << releasedPedal.tailRms << ", active voices " << bridge.activeVoices.load() << "\n";
    check (releasedFree.tailRms < 1.0e-4f, "without the pedal the note stops");
    check (sustained.tailRms > 0.5f * held.tailRms && voicesSustained == 1 && notesHeld == 1, "with the pedal down the note keeps sounding");
    check (releasedPedal.tailRms < 1.0e-4f && bridge.activeVoices.load() == 0, "releasing the pedal releases the note");

    // A note struck twice under the pedal gets two releases when it is lifted.
    silence (*processor);
    render (*processor, events ({ juce::MidiMessage::controllerEvent (1, 64, 127), juce::MidiMessage::noteOn (1, 62, 0.9f) }), 0.1);
    render (*processor, events ({ juce::MidiMessage::noteOff (1, 62) }), 0.1);
    render (*processor, events ({ juce::MidiMessage::noteOn (1, 62, 0.9f) }), 0.1);
    render (*processor, events ({ juce::MidiMessage::noteOff (1, 62) }), 0.1);
    const int twoVoices = bridge.activeVoices;
    render (*processor, events ({ juce::MidiMessage::controllerEvent (1, 64, 0) }), 0.5);
    std::cout << "  same note struck twice under the pedal: " << twoVoices << " voices, after pedal up " << bridge.activeVoices.load() << "\n";
    check (twoVoices == 2 && bridge.activeVoices.load() == 0, "re-struck note: both voices released with the pedal");

    std::cout << "Pitch wheel\n";
    bridge.sendPitchWheel (1.0f);
    render (*processor, {}, 0.02);
    pump (150);
    const float bendUp = value (*processor, "Pitch Bend");
    bridge.sendPitchWheel (-0.5f);
    render (*processor, {}, 0.02);
    pump (150);
    const float bendDown = value (*processor, "Pitch Bend");
    bridge.sendPitchWheel (0.0f);
    render (*processor, {}, 0.02);
    pump (150);
    const float bendRest = value (*processor, "Pitch Bend");
    std::cout << "  wheel +1 -> Pitch Bend " << bendUp << ", -0.5 -> " << bendDown << ", 0 -> " << bendRest << "\n";
    check (std::abs (bendUp - 2.0f) < 0.01f && std::abs (bendDown + 1.0f) < 0.01f && std::abs (bendRest) < 0.01f,
           "the wheel drives the Pitch Bend control through MIDI");

    std::cout << "Editor\n";
    selectProgram (*processor, 2);
    render (*processor, events ({ juce::MidiMessage::noteOn (1, 57, 0.8f), juce::MidiMessage::noteOn (1, 64, 0.8f) }), 0.4);
    pump (700); // past the quiet time after a program change
    if (auto* waveshape = parameter (*processor, "Osc 2 Waveshape"))
        waveshape->setValueNotifyingHost (waveshape->convertTo0to1 (6.0f));
    pump (200);
    save (*editor, folder.getChildFile ("tx81z-lcd-waveform.png"));
    if (auto* ratio = parameter (*processor, "Osc 4 Freq Multiplier"))
        ratio->setValueNotifyingHost (ratio->convertTo0to1 (3.5f));
    pump (200);
    save (*editor, folder.getChildFile ("tx81z-lcd-bargraph.png"));
    if (auto* cell = findChild<juce::Button> (*editor, "Algorithm 6"))
        cell->onClick();
    pump (200);
    std::cout << "  clicked algorithm 6 -> Algorithm " << value (*processor, "Algorithm") << "\n";
    check (juce::approximatelyEqual (value (*processor, "Algorithm"), 6.0f), "clicking the chart selects the algorithm");
    if (auto* lcd = findChild<juce::Button> (*editor, "LCD"))
        lcd->onClick();
    pump (200);
    save (*editor, folder.getChildFile ("tx81z-voice-list.png"));
    const bool openedOnBankA = findChild<juce::Button> (*editor, "A02 Uprt piano") != nullptr;
    if (auto* tab = findChild<juce::Button> (*editor, "BANK D"))
        tab->onClick();
    pump (200);
    save (*editor, folder.getChildFile ("tx81z-voice-list-bank-D.png"));
    if (auto* item = findChild<juce::Button> (*editor, "D26 Tube Bells"))
        item->onClick();
    pump (200);
    std::cout << "  voice list: bank D, D26 -> host program " << processor->getCurrentProgram() << " \""
              << processor->getProgramName (processor->getCurrentProgram()) << "\"\n";
    check (openedOnBankA, "the voice list opens on the current voice's bank");
    check (processor->getCurrentProgram() == 122, "the voice list selects a program in another bank");
    pump (2000); // the LCD goes back to the voice
    save (*editor, folder.getChildFile ("tx81z-program-D26.png"));
    editor->setSize (1144, 614); // the opening size: the Cmajor manifest's, 0.8 of the design
    pump (200);
    save (*editor, folder.getChildFile ("tx81z-scaled-0.8.png"));
    silence (*processor);

    editor = nullptr;
    processor->releaseResources();
    std::cout << (failures == 0 ? "all checks passed" : juce::String (failures) + " check(s) failed") << "\n";
    return failures == 0 ? 0 : 1;
}
