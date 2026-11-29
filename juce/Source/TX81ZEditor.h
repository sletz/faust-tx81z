// Custom editor for the faust2juce export of the TX81Z, modelled on the web view
// of the Cmajor patch (reference/cmajor/gui): master section with the program
// buttons and wheels, the 2x16 dot-matrix LCD, the algorithm chart, four
// operator strips and a playable keyboard. It talks to the DSP only through the
// host parameters that JuceParameterUI creates, plus the TX81ZBridge owned by
// the processor.
#pragma once

#include "TX81ZBridge.h"

#include <memory>

namespace tx81z
{
class PanelLookAndFeel;
class ContentView;
}

class TX81ZEditor : public juce::AudioProcessorEditor
{
public:
    TX81ZEditor (juce::AudioProcessor&, TX81ZBridge&);
    ~TX81ZEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // For the offscreen check (tools/Snapshot.cpp).
    TX81ZBridge& getBridge() { return bridge; }

private:
    TX81ZBridge& bridge;
    std::unique_ptr<tx81z::PanelLookAndFeel> lookAndFeel;
    std::unique_ptr<tx81z::ContentView> content;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TX81ZEditor)
};
