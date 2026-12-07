#pragma once
// Factory presets and user presets (files in the folder "Documents/mmCompressor Presets").
// Loading/saving runs on the message thread only.

#include <juce_audio_processors/juce_audio_processors.h>
#include <utility>
#include <vector>

namespace mmc::presets
{
struct PresetValue
{
    const char* id;
    float value;  // in display units (dB, ms, %, choice index)
};

struct FactoryPreset
{
    const char* name;
    std::vector<PresetValue> values;
};

const std::vector<FactoryPreset>& factory();

// Sets every parameter to its default, then the preset values (the host is notified)
void applyFactory (juce::AudioProcessorValueTreeState& state, const FactoryPreset& preset);

juce::File userPresetFolder();
juce::Array<juce::File> userPresetFiles();
bool saveUserPreset (juce::AudioProcessorValueTreeState& state, const juce::File& file);
bool loadUserPreset (juce::AudioProcessorValueTreeState& state, const juce::File& file);

inline constexpr const char* kExtension = ".mmcpreset";
} // namespace mmc::presets
