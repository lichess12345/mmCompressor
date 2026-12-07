#pragma once
// Biquad filters (RBJ) and the detector filter path: model emphasis -> 3-band detector EQ (design spec v3.4, 8).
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

struct Biquad
{
    BiquadCoeffs c;
    float z1 = 0.0f, z2 = 0.0f;

    void reset() noexcept { z1 = z2 = 0.0f; }

    inline float process (float x) noexcept
    {
        const float y = c.b0 * x + z1;
        z1 = c.b1 * x - c.a1 * y + z2;
        z2 = c.b2 * x - c.a2 * y;
        if (! std::isfinite (y)) { reset(); return 0.0f; }  // NaN/Inf guard
        z1 = flushDenormal (z1);
        z2 = flushDenormal (z2);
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
BiquadCoeffs emphasisFor (CompressorType type, double sampleRate) noexcept;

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
    struct ChannelFilters { Biquad emphasis, low, mid, high; };
    ChannelFilters filters[kMaxChannels];
    double sampleRate = 48000.0;
    CompressorType lastType = CompressorType::Digital;
    DetectorEqSettings lastEq;
    bool initialised = false;
};
} // namespace mmc
