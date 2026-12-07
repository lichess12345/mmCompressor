#pragma once
// I/O auto gain (design spec v3.4, 11): matches the output level to the input level.
// Measurement window Fast/Med/Slow = 150/500/1500 ms, boost max. +18 dB, cut max. -12 dB,
// frozen below -50 dBFS input RMS.

#include "DspCommon.h"

namespace mmc
{
class AutoGain
{
public:
    void prepare (double sampleRate) noexcept;
    void reset() noexcept;
    void setSpeed (AutoGainSpeed speed) noexcept;

    // inPower/outPower: mean power across channels (x^2). Returns the linear factor.
    inline float process (float inPower, float outPower) noexcept
    {
        inAvg  = flushDenormal (windowCoeff * inAvg  + (1.0f - windowCoeff) * sanitize (inPower));
        outAvg = flushDenormal (windowCoeff * outAvg + (1.0f - windowCoeff) * sanitize (outPower));

        frozen = inAvg < kFreezePower;
        if (! frozen)
        {
            const float ratio = std::sqrt ((inAvg + 1.0e-12f) / (outAvg + 1.0e-12f));
            target = std::clamp (sanitize (ratio, 1.0f), kMinGain, kMaxGain);
        }
        current = smoothCoeff * current + (1.0f - smoothCoeff) * target;
        return current;
    }

    float getGainDb() const noexcept { return linToDb (current); }
    bool isFrozen() const noexcept { return frozen; }

private:
    static constexpr float kFreezePower = 1.0e-5f;                // -50 dBFS (power)
    static constexpr float kMinGain = 0.25118864f;               // -12 dB
    static constexpr float kMaxGain = 7.9432823f;                // +18 dB

    double sampleRate = 48000.0;
    float windowCoeff = 0.0f, smoothCoeff = 0.0f;
    float inAvg = 0.0f, outAvg = 0.0f;
    float target = 1.0f, current = 1.0f;
    bool frozen = true;
};
} // namespace mmc
