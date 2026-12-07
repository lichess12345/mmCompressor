#pragma once
// Zentrale Parameter-IDs, Bereiche, Defaults und APVTS-Layout (Bauplan v3.4, 12).
// Die 29 IDs des Bauplans sind unveränderlich; upwardRatio (v1.1) ist angehängt. Keine DSP-Logik.

#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include "ParameterSnapshot.h"

namespace mmc::params
{
namespace id
{
inline constexpr const char* type            = "type";
inline constexpr const char* direction       = "direction";
inline constexpr const char* topology        = "topology";
inline constexpr const char* stereoMode      = "stereoMode";
inline constexpr const char* ellipticalFreq  = "ellipticalFreq";
inline constexpr const char* threshold       = "threshold";
inline constexpr const char* ratio           = "ratio";
inline constexpr const char* knee            = "knee";
inline constexpr const char* attack          = "attack";
inline constexpr const char* release         = "release";
inline constexpr const char* peakRms         = "peakRms";
inline constexpr const char* channelLink     = "channelLink";
inline constexpr const char* upwardFloor     = "upwardFloor";
inline constexpr const char* inputGain       = "inputGain";
inline constexpr const char* outputTrim      = "outputTrim";
inline constexpr const char* autoGainEnabled = "autoGainEnabled";
inline constexpr const char* autoGainSpeed   = "autoGainSpeed";
inline constexpr const char* dryWet          = "dryWet";
inline constexpr const char* oversampling    = "oversampling";
inline constexpr const char* scSource        = "scSource";
inline constexpr const char* scListen        = "scListen";
inline constexpr const char* eqLowFreq       = "eqLowFreq";
inline constexpr const char* eqLowGain       = "eqLowGain";
inline constexpr const char* eqMidFreq       = "eqMidFreq";
inline constexpr const char* eqMidQ          = "eqMidQ";
inline constexpr const char* eqMidGain       = "eqMidGain";
inline constexpr const char* eqHighFreq      = "eqHighFreq";
inline constexpr const char* eqHighGain      = "eqHighGain";
inline constexpr const char* diff            = "diff";
inline constexpr const char* upwardRatio     = "upwardRatio";  // v1.1: eigene Upward-Ratio im Dual-Modus
inline constexpr const char* msTarget        = "msTarget";     // v1.2: M/S-Ziel M+S / Mid / Side
inline constexpr const char* sideThreshold   = "sideThreshold";// v1.2: Side-Threshold relativ zu Mid
inline constexpr const char* lookahead       = "lookahead";    // look-ahead time (choice), added in release 1.1.0
} // namespace id

inline constexpr std::array<const char*, 33> kAllIds {
    id::type, id::direction, id::topology, id::stereoMode, id::ellipticalFreq, id::threshold, id::ratio,
    id::knee, id::attack, id::release, id::peakRms, id::channelLink, id::upwardFloor, id::inputGain,
    id::outputTrim, id::autoGainEnabled, id::autoGainSpeed, id::dryWet, id::oversampling, id::scSource,
    id::scListen, id::eqLowFreq, id::eqLowGain, id::eqMidFreq, id::eqMidQ, id::eqMidGain, id::eqHighFreq,
    id::eqHighGain, id::diff, id::upwardRatio, id::msTarget, id::sideThreshold, id::lookahead
};

juce::StringArray typeChoices();
juce::StringArray directionChoices();
juce::StringArray topologyChoices();
juce::StringArray stereoModeChoices();
juce::StringArray autoGainSpeedChoices();
juce::StringArray oversamplingChoices();
juce::StringArray scSourceChoices();
juce::StringArray msTargetChoices();
juce::StringArray lookaheadChoices();

juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

// Liest pro Block alle Rohwerte genau einmal (2.1)
class ParameterReader
{
public:
    void bind (juce::AudioProcessorValueTreeState& state);
    ParameterSnapshot read() const noexcept;

private:
    std::array<std::atomic<float>*, kAllIds.size()> raw {};
};
} // namespace mmc::params
