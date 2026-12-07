#pragma once
// Classic L/R, M/S matrix, side HPF and mono/stereo routing (design spec v3.4, 9).

#include "DspCommon.h"
#include "SidechainEQ.h"

namespace mmc::stereo
{
inline void encodeMS (float l, float r, float& mid, float& side) noexcept
{
    mid  = 0.5f * (l + r);
    side = 0.5f * (l - r);
}

inline void decodeMS (float mid, float side, float& l, float& r) noexcept
{
    l = mid + side;
    r = mid - side;
}

// Mono -> stereo: processed mono signal identical on L and R
void upmixMonoToStereo (float* const* channels, int numSamples) noexcept;

// Stereo -> mono: 0.5*(L+R) after processing, result in channel 0
void downmixStereoToMono (float* const* channels, int numSamples) noexcept;

class StereoProcessor
{
public:
    void prepare (double sampleRate) noexcept;
    void reset() noexcept { sideHpf.reset(); }

    // Elliptical side HPF: 2-pole Butterworth, 12 dB/oct, 20-300 Hz (per block)
    void setSideHpf (float freqHz) noexcept;

    // In place: L/R -> M/S including the side HPF (side only, before compression)
    void encode (float* left, float* right, int numSamples) noexcept;

    // In place: M/S -> L/R
    static void decode (float* mid, float* side, int numSamples) noexcept;

private:
    double sampleRate = 48000.0;
    float lastFreq = -1.0f;
    Biquad sideHpf;
};
} // namespace mmc::stereo
