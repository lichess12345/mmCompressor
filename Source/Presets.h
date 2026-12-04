#pragma once
// Werkspresets und Benutzerpresets (Dateien im Ordner "Dokumente\mmCompressor Presets").
// Laden/Speichern läuft ausschließlich im Message-Thread.

#include <juce_audio_processors/juce_audio_processors.h>
#include <utility>
#include <vector>

namespace mmc::presets
{
struct PresetValue
{
    const char* id;
    float value;  // in Anzeigeeinheiten (dB, ms, %, Auswahlindex)
};

struct FactoryPreset
{
    const char* name;
    std::vector<PresetValue> values;
};

const std::vector<FactoryPreset>& factory();

// Setzt alle Parameter auf Default, danach die Presetwerte (Host wird benachrichtigt)
void applyFactory (juce::AudioProcessorValueTreeState& state, const FactoryPreset& preset);

juce::File userPresetFolder();
juce::Array<juce::File> userPresetFiles();
bool saveUserPreset (juce::AudioProcessorValueTreeState& state, const juce::File& file);
bool loadUserPreset (juce::AudioProcessorValueTreeState& state, const juce::File& file);

inline constexpr const char* kExtension = ".mmcpreset";
} // namespace mmc::presets
