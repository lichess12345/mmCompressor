#pragma once
// Pro Audio-Block genau ein konsistenter Snapshot (Bauplan v3.4, 2.1).
// Prozentwerte (channelLink, dryWet) liegen hier normiert in 0..1 vor.

#include "DspCommon.h"

namespace mmc
{
struct ParameterSnapshot
{
    int type = (int) CompressorType::VCA;
    int direction = (int) Direction::Down;
    int topology = (int) Topology::FeedForward;
    int stereoMode = (int) StereoMode::Classic;
    int oversampling = 1; // 0=Off, 1=2x, 2=4x, 3=8x
    int scSource = (int) ScSource::Internal;
    bool scListen = false, diff = false, autoGainEnabled = false;
    int autoGainSpeed = (int) AutoGainSpeed::Med;
    int msTarget = 0;              // nur M/S: 0 = M+S, 1 = nur Mid, 2 = nur Side
    float sideThreshold = 0.0f;    // nur M/S: Side-Threshold = Threshold + Offset (dB)
    int lookahead = 0;             // index into kLookaheadMs (0 = off)

    float ellipticalFreq = 80.0f, threshold = -18.0f, ratio = 4.0f, knee = 6.0f, attack = 5.0f, release = 80.0f;
    float peakRms = 0.3f, channelLink = 1.0f, upwardFloor = -60.0f, upwardRatio = 2.0f;
    float inputGain = 0.0f, outputTrim = 0.0f, dryWet = 1.0f;

    float eqLowFreq = 80.0f, eqLowGain = 0.0f;
    float eqMidFreq = 2000.0f, eqMidQ = 1.0f, eqMidGain = 0.0f;
    float eqHighFreq = 8000.0f, eqHighGain = 0.0f;

    // Defensive Begrenzung beim Einlesen (2.1): jeder Wert landet sicher im erlaubten Bereich.
    ParameterSnapshot sanitized() const noexcept
    {
        const ParameterSnapshot d {};
        ParameterSnapshot s = *this;
        auto ci = [] (int v, int hi) { return std::clamp (v, 0, hi); };
        auto cf = [] (float v, float lo, float hi, float def) { return std::clamp (sanitize (v, def), lo, hi); };

        s.type          = ci (s.type, 5);
        s.direction     = ci (s.direction, 2);
        s.topology      = ci (s.topology, 1);
        s.stereoMode    = ci (s.stereoMode, 1);
        s.oversampling  = ci (s.oversampling, 3);
        s.scSource      = ci (s.scSource, 1);
        s.autoGainSpeed = ci (s.autoGainSpeed, 2);
        s.msTarget      = ci (s.msTarget, 2);
        s.sideThreshold = cf (s.sideThreshold, -24.0f, 24.0f, 0.0f);
        s.lookahead     = ci (s.lookahead, kNumLookahead - 1);

        s.ellipticalFreq = cf (s.ellipticalFreq, 20.0f, 300.0f, d.ellipticalFreq);
        s.threshold      = cf (s.threshold, -60.0f, 0.0f, d.threshold);
        s.ratio          = cf (s.ratio, kMinRatio, kMaxRatio, d.ratio);
        s.knee           = cf (s.knee, 0.0f, 24.0f, d.knee);
        s.attack         = cf (s.attack, 0.01f, 100.0f, d.attack);
        s.release        = cf (s.release, 1.0f, 2000.0f, d.release);
        s.peakRms        = cf (s.peakRms, 0.0f, 1.0f, d.peakRms);
        s.channelLink    = cf (s.channelLink, 0.0f, 1.0f, d.channelLink);
        s.upwardFloor    = cf (s.upwardFloor, -80.0f, -30.0f, d.upwardFloor);
        s.upwardRatio    = cf (s.upwardRatio, kMinRatio, kMaxRatio, d.upwardRatio);
        s.inputGain      = cf (s.inputGain, -24.0f, 24.0f, d.inputGain);
        s.outputTrim     = cf (s.outputTrim, -12.0f, 12.0f, d.outputTrim);
        s.dryWet         = cf (s.dryWet, 0.0f, 1.0f, d.dryWet);
        s.eqLowFreq      = cf (s.eqLowFreq, 20.0f, 500.0f, d.eqLowFreq);
        s.eqLowGain      = cf (s.eqLowGain, -24.0f, 24.0f, d.eqLowGain);
        s.eqMidFreq      = cf (s.eqMidFreq, 60.0f, 10000.0f, d.eqMidFreq);
        s.eqMidQ         = cf (s.eqMidQ, 0.3f, 8.0f, d.eqMidQ);
        s.eqMidGain      = cf (s.eqMidGain, -24.0f, 24.0f, d.eqMidGain);
        s.eqHighFreq     = cf (s.eqHighFreq, 1000.0f, 16000.0f, d.eqHighFreq);
        s.eqHighGain     = cf (s.eqHighGain, -24.0f, 24.0f, d.eqHighGain);
        return s;
    }
};
} // namespace mmc
