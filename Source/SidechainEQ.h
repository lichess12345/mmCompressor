#pragma once
// Detector filter path: model emphasis -> 3-band detector EQ (design spec v3.4, 8).
// BiquadCoeffs (RBJ) describe the responses and are used by the GUI to draw them; the audio runs
// through the equivalent TPT state variable filters (Svf) below.
// Coefficients are computed per block (allocation free); filter states are
// not reset on parameter changes.

#include "DspCommon.h"

namespace mmc
{
struct BiquadCoeffs
{
    float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;

    static BiquadCoeffs identity() noexcept { return {}; }
    static BiquadCoeffs lowShelf (double sr, double freq, double gainDb, double q = 0.70710678) noexcept;
    static BiquadCoeffs highShelf (double sr, double freq, double gainDb, double q = 0.70710678) noexcept;
    static BiquadCoeffs peak (double sr, double freq, double q, double gainDb) noexcept;
    static BiquadCoeffs highPass (double sr, double freq, double q = 0.70710678) noexcept;  // 2-pole, 12 dB/oct
    static BiquadCoeffs highPass1 (double sr, double freq) noexcept;                        // 1-pole, 6 dB/oct

    bool operator== (const BiquadCoeffs& o) const noexcept
    {
        return b0 == o.b0 && b1 == o.b1 && b2 == o.b2 && a1 == o.a1 && a2 == o.a2;
    }
};

// Topology-preserving-transform state variable filter (A. Simper / Cytomic "SvfLinearTrapOptimised2",
// V. Zavalishin "The Art of VA Filter Design"). Same frequency responses as the RBJ biquads above
// (both are bilinear with pre-warping), but the state stays well behaved when the coefficients
// jump between blocks (automation, model change), so no zipper transients in the detector path.
struct SvfCoeffs
{
    // y = m0 * input + m1 * band + m2 * low; onePole uses the TPT one-pole high pass instead
    float a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;
    float m0 = 1.0f, m1 = 0.0f, m2 = 0.0f;
    float g1 = 0.0f;          // one-pole: g / (1 + g)
    bool onePole = false;
    bool bypass = true;

    static SvfCoeffs identity() noexcept { return {}; }
    static SvfCoeffs lowShelf (double sr, double freq, double gainDb, double q = 0.70710678) noexcept;
    static SvfCoeffs highShelf (double sr, double freq, double gainDb, double q = 0.70710678) noexcept;
    static SvfCoeffs peak (double sr, double freq, double q, double gainDb) noexcept;
    static SvfCoeffs highPass (double sr, double freq, double q = 0.70710678) noexcept;  // 2-pole, 12 dB/oct
    static SvfCoeffs highPass1 (double sr, double freq) noexcept;                        // 1-pole, 6 dB/oct
};

struct Svf
{
    SvfCoeffs c;
    float ic1 = 0.0f, ic2 = 0.0f;

    void reset() noexcept { ic1 = ic2 = 0.0f; }

    inline float process (float x) noexcept
    {
        if (c.bypass)
            return x;

        float y;
        if (c.onePole)
        {
            const float v = (x - ic1) * c.g1;
            const float low = v + ic1;
            ic1 = low + v;
            y = x - low;
        }
        else
        {
            const float v3 = x - ic2;
            const float v1 = c.a1 * ic1 + c.a2 * v3;
            const float v2 = ic2 + c.a2 * ic1 + c.a3 * v3;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            y = c.m0 * x + c.m1 * v1 + c.m2 * v2;
        }

        if (! std::isfinite (y)) { reset(); return 0.0f; }  // NaN/Inf guard
        ic1 = flushDenormal (ic1);
        ic2 = flushDenormal (ic2);
        return y;
    }
};

struct DetectorEqSettings
{
    float lowFreq = 80.0f, lowGain = 0.0f;
    float midFreq = 2000.0f, midQ = 1.0f, midGain = 0.0f;
    float highFreq = 8000.0f, highGain = 0.0f;
};

// Model emphasis in the detector path (spec 6)
BiquadCoeffs emphasisFor (CompressorType type, double sampleRate) noexcept;   // for drawing
SvfCoeffs emphasisSvfFor (CompressorType type, double sampleRate) noexcept;    // for processing

class SidechainEQ
{
public:
    void prepare (double sampleRate) noexcept;
    void reset() noexcept;

    // Per block: recomputes coefficients only on changes
    void update (CompressorType type, const DetectorEqSettings& eq) noexcept;

    // Order: model emphasis -> low shelf -> bell -> high shelf
    inline float process (int ch, float x) noexcept
    {
        auto& f = filters[ch];
        x = f.emphasis.process (x);
        x = f.low.process (x);
        x = f.mid.process (x);
        return f.high.process (x);
    }

private:
    struct ChannelFilters { Svf emphasis, low, mid, high; };
    ChannelFilters filters[kMaxChannels];
    double sampleRate = 48000.0;
    CompressorType lastType = CompressorType::Digital;
    DetectorEqSettings lastEq;
    bool initialised = false;
};
} // namespace mmc
