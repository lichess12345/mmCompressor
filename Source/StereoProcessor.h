#pragma once
// Classic L/R, M/S-Matrix, Side-HPF sowie Mono/Stereo-Routing (Bauplan v3.4, 9).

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

// Mono->Stereo: verarbeitetes Mono-Signal identisch auf L und R
void upmixMonoToStereo (float* const* channels, int numSamples) noexcept;

// Stereo->Mono: 0,5·(L+R) nach der Verarbeitung, Ergebnis in Kanal 0
void downmixStereoToMono (float* const* channels, int numSamples) noexcept;

class StereoProcessor
{
public:
    void prepare (double sampleRate) noexcept;
    void reset() noexcept { sideHpf.reset(); }

    // Elliptical Side-HPF: 2-Pol-Butterworth, 12 dB/Okt., 20–300 Hz (blockweise)
    void setSideHpf (float freqHz) noexcept;

    // In-place: L/R -> M/S inkl. Side-HPF (nur Side, vor der Kompression)
    void encode (float* left, float* right, int numSamples) noexcept;

    // In-place: M/S -> L/R
    static void decode (float* mid, float* side, int numSamples) noexcept;

private:
    double sampleRate = 48000.0;
    float lastFreq = -1.0f;
    Biquad sideHpf;
};
} // namespace mmc::stereo
