// The faust2juce processor, compiled unmodified from the export folder.
//
// The FAUST_CUSTOM_EDITOR contract hands the bridge to the editor only, but a
// MIDI program change has to load a program even when no editor is open (the
// Cmajor worker runs whether or not its GUI does). So this translation unit
// renames the architecture's createPluginFilter, and the real one gives the
// bridge its processor and the -presets bank (gFaustPresets, from
// FaustPresets.h) before handing the processor to the host.
#define createPluginFilter faustCreatePluginFilter
#include "FaustPluginProcessor.cpp"
#undef createPluginFilter

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter();

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    auto* processor = static_cast<FaustPlugInAudioProcessor*> (faustCreatePluginFilter());
    processor->fEditorBridge.attach (*processor, gFaustPresets);
    return processor;
}
