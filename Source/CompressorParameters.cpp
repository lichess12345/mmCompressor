#include "CompressorParameters.h"

namespace mmc::params
{
juce::StringArray typeChoices()          { return { "Digital", "VCA", "FET", "Opto", "Tube", "PWM" }; }
juce::StringArray directionChoices()     { return { "Down", "Up", "Dual" }; }
juce::StringArray topologyChoices()      { return { "FeedForward", "FeedBack" }; }
juce::StringArray stereoModeChoices()    { return { "Classic", "MS" }; }
juce::StringArray autoGainSpeedChoices() { return { "Fast", "Med", "Slow" }; }
juce::StringArray oversamplingChoices()  { return { "Off", "2x", "4x", "8x" }; }
juce::StringArray msTargetChoices()      { return { "M+S", "Mid", "Side" }; }
juce::StringArray scSourceChoices()      { return { "Internal", "External" }; }
juce::StringArray lookaheadChoices()     { return { "Off", "0.5 ms", "1 ms", "2 ms" }; }

namespace
{
using Range = juce::NormalisableRange<float>;
using FloatAttr = juce::AudioParameterFloatAttributes;

// Echte logarithmische Abbildung (min * (max/min)^t)
Range logRange (float lo, float hi)
{
    return Range (lo, hi,
        [] (float s, float e, float t) { return s * std::pow (e / s, t); },
        [] (float s, float e, float v) { return std::log (v / s) / std::log (e / s); },
        [] (float s, float e, float v) { return juce::jlimit (s, e, v); });
}

juce::String fmtDb (float v, int)   { return juce::String (v, 1) + " dB"; }
juce::String fmtMs (float v, int)
{
    if (v < 1.0f)    return juce::String (v, 2) + " ms";
    if (v < 100.0f)  return juce::String (v, 1) + " ms";
    if (v < 1000.0f) return juce::String (juce::roundToInt (v)) + " ms";
    return juce::String (v / 1000.0f, 2) + " s";
}
juce::String fmtHz (float v, int)
{
    if (v >= 1000.0f) return juce::String (v / 1000.0f, v >= 10000.0f ? 1 : 2) + " kHz";
    return juce::String (juce::roundToInt (v)) + " Hz";
}
juce::String fmtRatio (float v, int) { return juce::String (v, v < 10.0f ? 2 : 1) + ":1"; }
juce::String fmtPct (float v, int)   { return juce::String (juce::roundToInt (v)) + " %"; }
juce::String fmtQ (float v, int)     { return juce::String (v, 2); }
juce::String fmtBlend (float v, int)
{
    if (v <= 0.001f) return "Peak";
    if (v >= 0.999f) return "RMS";
    return juce::String (juce::roundToInt (v * 100.0f)) + " % RMS";
}

float parseNumber (const juce::String& t) { return t.retainCharacters ("0123456789.-").getFloatValue(); }
float parseHz (const juce::String& t)
{
    const float v = parseNumber (t);
    return t.containsIgnoreCase ("k") ? v * 1000.0f : v;
}
float parseMs (const juce::String& t)
{
    const float v = parseNumber (t);
    return (t.trim().endsWithIgnoreCase (" s") || (t.endsWithIgnoreCase ("s") && ! t.containsIgnoreCase ("ms"))) ? v * 1000.0f : v;
}

std::unique_ptr<juce::AudioParameterFloat> makeFloat (const char* pid, const char* name, Range range, float def,
                                                      juce::String (*fmt) (float, int),
                                                      float (*parse) (const juce::String&), const char* label)
{
    return std::make_unique<juce::AudioParameterFloat> (
        juce::ParameterID { pid, 1 }, name, range, def,
        FloatAttr().withLabel (label)
                   .withStringFromValueFunction (fmt)
                   .withValueFromStringFunction (parse));
}

std::unique_ptr<juce::AudioParameterChoice> makeChoice (const char* pid, const char* name,
                                                        const juce::StringArray& choices, int def)
{
    return std::make_unique<juce::AudioParameterChoice> (juce::ParameterID { pid, 1 }, name, choices, def);
}

std::unique_ptr<juce::AudioParameterBool> makeBool (const char* pid, const char* name, bool def)
{
    return std::make_unique<juce::AudioParameterBool> (juce::ParameterID { pid, 1 }, name, def);
}
} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    const Range dbRange24 (-24.0f, 24.0f, 0.0f);

    l.add (makeChoice (id::type, "Compressor Type", typeChoices(), 1));
    l.add (makeChoice (id::direction, "Direction", directionChoices(), 0));
    l.add (makeChoice (id::topology, "Topology", topologyChoices(), 0));
    l.add (makeChoice (id::stereoMode, "Stereo Mode", stereoModeChoices(), 0));
    l.add (makeFloat (id::ellipticalFreq, "Elliptical Side-HPF", logRange (20.0f, 300.0f), 80.0f, fmtHz, parseHz, "Hz"));
    l.add (makeFloat (id::threshold, "Threshold", Range (-60.0f, 0.0f, 0.0f), -18.0f, fmtDb, parseNumber, "dB"));
    l.add (makeFloat (id::ratio, "Ratio", logRange (1.0f, 20.0f), 4.0f, fmtRatio, parseNumber, ":1"));
    l.add (makeFloat (id::knee, "Knee / Curve Trim", Range (0.0f, 24.0f, 0.0f), 6.0f, fmtDb, parseNumber, "dB"));
    l.add (makeFloat (id::attack, "Attack", logRange (0.01f, 100.0f), 5.0f, fmtMs, parseMs, "ms"));
    l.add (makeFloat (id::release, "Release", logRange (1.0f, 2000.0f), 80.0f, fmtMs, parseMs, "ms"));
    l.add (makeFloat (id::peakRms, "Peak/RMS Blend", Range (0.0f, 1.0f, 0.0f), 0.3f, fmtBlend, parseNumber, ""));
    l.add (makeFloat (id::channelLink, "Channel Link", Range (0.0f, 100.0f, 0.0f), 100.0f, fmtPct, parseNumber, "%"));
    l.add (makeFloat (id::upwardFloor, "Upward Floor", Range (-80.0f, -30.0f, 0.0f), -60.0f, fmtDb, parseNumber, "dB"));
    l.add (makeFloat (id::inputGain, "Input Gain", dbRange24, 0.0f, fmtDb, parseNumber, "dB"));
    l.add (makeFloat (id::outputTrim, "Output Trim", Range (-12.0f, 12.0f, 0.0f), 0.0f, fmtDb, parseNumber, "dB"));
    l.add (makeBool (id::autoGainEnabled, "Auto-Gain Active", false));
    l.add (makeChoice (id::autoGainSpeed, "Auto-Gain Speed", autoGainSpeedChoices(), 1));
    l.add (makeFloat (id::dryWet, "Dry/Wet Mix", Range (0.0f, 100.0f, 0.0f), 100.0f, fmtPct, parseNumber, "%"));
    l.add (makeChoice (id::oversampling, "Oversampling", oversamplingChoices(), 1));
    l.add (makeChoice (id::scSource, "Sidechain Source", scSourceChoices(), 0));
    l.add (makeBool (id::scListen, "SC Listen", false));
    l.add (makeFloat (id::eqLowFreq, "Detector EQ Low Freq", logRange (20.0f, 500.0f), 80.0f, fmtHz, parseHz, "Hz"));
    l.add (makeFloat (id::eqLowGain, "Detector EQ Low Gain", dbRange24, 0.0f, fmtDb, parseNumber, "dB"));
    l.add (makeFloat (id::eqMidFreq, "Detector EQ Mid Freq", logRange (60.0f, 10000.0f), 2000.0f, fmtHz, parseHz, "Hz"));
    l.add (makeFloat (id::eqMidQ, "Detector EQ Mid Q", logRange (0.3f, 8.0f), 1.0f, fmtQ, parseNumber, ""));
    l.add (makeFloat (id::eqMidGain, "Detector EQ Mid Gain", dbRange24, 0.0f, fmtDb, parseNumber, "dB"));
    l.add (makeFloat (id::eqHighFreq, "Detector EQ High Freq", logRange (1000.0f, 16000.0f), 8000.0f, fmtHz, parseHz, "Hz"));
    l.add (makeFloat (id::eqHighGain, "Detector EQ High Gain", dbRange24, 0.0f, fmtDb, parseNumber, "dB"));
    l.add (makeBool (id::diff, "Delta Listen", false));
    l.add (makeFloat (id::upwardRatio, "Upward Ratio", logRange (1.0f, 20.0f), 2.0f, fmtRatio, parseNumber, ":1"));
    l.add (makeChoice (id::msTarget, "M/S Target", msTargetChoices(), 0));
    l.add (makeFloat (id::sideThreshold, "Side Threshold Offset", Range (-24.0f, 24.0f, 0.0f), 0.0f, fmtDb, parseNumber, "dB"));
    l.add (makeChoice (id::lookahead, "Lookahead", lookaheadChoices(), 0));
    return l;
}

void ParameterReader::bind (juce::AudioProcessorValueTreeState& state)
{
    for (size_t i = 0; i < kAllIds.size(); ++i)
    {
        raw[i] = state.getRawParameterValue (kAllIds[i]);
        jassert (raw[i] != nullptr);
    }
}

ParameterSnapshot ParameterReader::read() const noexcept
{
    float v[kAllIds.size()];
    for (size_t i = 0; i < raw.size(); ++i)
        v[i] = raw[i] != nullptr ? raw[i]->load (std::memory_order_relaxed) : 0.0f;

    auto ri = [] (float f) { return (int) std::lround (f); };

    ParameterSnapshot s;
    s.type            = ri (v[0]);
    s.direction       = ri (v[1]);
    s.topology        = ri (v[2]);
    s.stereoMode      = ri (v[3]);
    s.ellipticalFreq  = v[4];
    s.threshold       = v[5];
    s.ratio           = v[6];
    s.knee            = v[7];
    s.attack          = v[8];
    s.release         = v[9];
    s.peakRms         = v[10];
    s.channelLink     = v[11] * 0.01f;
    s.upwardFloor     = v[12];
    s.inputGain       = v[13];
    s.outputTrim      = v[14];
    s.autoGainEnabled = v[15] > 0.5f;
    s.autoGainSpeed   = ri (v[16]);
    s.dryWet          = v[17] * 0.01f;
    s.oversampling    = ri (v[18]);
    s.scSource        = ri (v[19]);
    s.scListen        = v[20] > 0.5f;
    s.eqLowFreq       = v[21];
    s.eqLowGain       = v[22];
    s.eqMidFreq       = v[23];
    s.eqMidQ          = v[24];
    s.eqMidGain       = v[25];
    s.eqHighFreq      = v[26];
    s.eqHighGain      = v[27];
    s.diff            = v[28] > 0.5f;
    s.upwardRatio     = v[29];
    s.msTarget        = ri (v[30]);
    s.sideThreshold   = v[31];
    s.lookahead       = ri (v[32]);
    return s.sanitized();
}
} // namespace mmc::params
