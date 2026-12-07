#include "Presets.h"
#include "CompressorParameters.h"

namespace mmc::presets
{
namespace
{
void setParam (juce::AudioProcessorValueTreeState& state, const juce::String& pid, float value)
{
    if (auto* p = state.getParameter (pid))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (value));
        p->endChangeGesture();
    }
}

void setDefault (juce::AudioProcessorValueTreeState& state, const juce::String& pid)
{
    if (auto* p = state.getParameter (pid))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->getDefaultValue());
        p->endChangeGesture();
    }
}
} // namespace

const std::vector<FactoryPreset>& factory()
{
    using namespace params::id;
    // Type: 0 Digital, 1 VCA, 2 FET, 3 Opto, 4 Tube, 5 PWM
    static const std::vector<FactoryPreset> list {
        { "Init", {} },
        { "Vocal Leveler", { { type, 3 }, { threshold, -24 }, { ratio, 3 }, { knee, 10 }, { attack, 10 }, { release, 300 },
                             { peakRms, 0.6f }, { autoGainEnabled, 1 }, { eqMidFreq, 3000 }, { eqMidGain, 2 } } },
        { "Drum Bus Punch", { { type, 1 }, { threshold, -20 }, { ratio, 4 }, { knee, 4 }, { attack, 30 }, { release, 120 },
                              { peakRms, 0.2f }, { eqLowGain, -6 }, { eqLowFreq, 120 } } },
        { "Snare Smash", { { type, 2 }, { threshold, -30 }, { ratio, 12 }, { knee, 2 }, { attack, 0.2f }, { release, 60 },
                           { peakRms, 0.0f }, { dryWet, 60 }, { autoGainEnabled, 1 } } },
        { "Mix Glue", { { type, 4 }, { threshold, -16 }, { ratio, 2 }, { knee, 12 }, { attack, 30 }, { release, 400 },
                        { peakRms, 0.8f }, { oversampling, 2 } } },
        { "Upward Detail", { { type, 0 }, { direction, 1 }, { threshold, -30 }, { ratio, 2 }, { knee, 6 }, { attack, 5 },
                             { release, 150 }, { upwardFloor, -55 }, { peakRms, 0.7f }, { upwardRatio, 2 } } },
        { "Dual Leveler", { { type, 0 }, { direction, 2 }, { threshold, -22 }, { ratio, 2.5f }, { knee, 8 }, { attack, 8 },
                            { release, 250 }, { upwardFloor, -50 }, { peakRms, 0.8f }, { upwardRatio, 2.5f } } },
        { "Parallel Crush", { { type, 2 }, { threshold, -40 }, { ratio, 20 }, { knee, 0 }, { attack, 0.05f }, { release, 80 },
                              { dryWet, 35 }, { outputTrim, 4 } } },
        { "M/S Master", { { type, 0 }, { stereoMode, 1 }, { threshold, -14 }, { ratio, 1.6f }, { knee, 10 }, { attack, 20 },
                          { release, 200 }, { channelLink, 100 }, { ellipticalFreq, 120 }, { peakRms, 1.0f }, { oversampling, 2 } } },
        { "Peak Catcher", { { type, 5 }, { threshold, -6 }, { ratio, 10 }, { knee, 2 }, { attack, 0.05f }, { release, 40 },
                            { peakRms, 0.0f }, { lookahead, 2 } } },
        { "De-Esser (FET)", { { type, 2 }, { threshold, -30 }, { ratio, 6 }, { knee, 4 }, { attack, 0.5f }, { release, 60 },
                              { peakRms, 0.0f }, { eqLowGain, -24 }, { eqLowFreq, 500 }, { eqMidFreq, 7000 }, { eqMidGain, 12 },
                              { eqMidQ, 2 } } },
        { "Feedback Smooth", { { type, 3 }, { topology, 1 }, { threshold, -20 }, { ratio, 3 }, { knee, 12 }, { attack, 15 },
                               { release, 500 }, { peakRms, 0.5f } } },
    };
    return list;
}

void applyFactory (juce::AudioProcessorValueTreeState& state, const FactoryPreset& preset)
{
    for (auto* pid : params::kAllIds)
        setDefault (state, pid);
    for (const auto& v : preset.values)
        setParam (state, v.id, v.value);
}

juce::File userPresetFolder()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
               .getChildFile ("mmCompressor Presets");
}

juce::Array<juce::File> userPresetFiles()
{
    auto files = userPresetFolder().findChildFiles (juce::File::findFiles, false, juce::String ("*") + kExtension);
    files.sort();
    return files;
}

bool saveUserPreset (juce::AudioProcessorValueTreeState& state, const juce::File& file)
{
    auto target = file.hasFileExtension (kExtension) ? file : file.withFileExtension (kExtension);
    target.getParentDirectory().createDirectory();
    if (auto xml = state.copyState().createXml())
        return xml->writeTo (target);
    return false;
}

bool loadUserPreset (juce::AudioProcessorValueTreeState& state, const juce::File& file)
{
    auto xml = juce::XmlDocument::parse (file);
    if (xml == nullptr || ! xml->hasTagName (state.state.getType()))
        return false;

    const auto tree = juce::ValueTree::fromXml (*xml);
    for (auto* pid : params::kAllIds)
    {
        auto* p = state.getParameter (pid);
        if (p == nullptr) continue;
        // The APVTS stores one child <PARAM id=".." value=".."/> per parameter
        const auto child = tree.getChildWithProperty ("id", juce::String (pid));
        if (child.isValid())
            setParam (state, pid, (float) child.getProperty ("value"));
        else
            setDefault (state, pid);
    }
    return true;
}
} // namespace mmc::presets
