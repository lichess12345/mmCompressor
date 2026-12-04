#include "StereoProcessor.h"

namespace mmc::stereo
{
void upmixMonoToStereo (float* const* ch, int n) noexcept
{
    for (int i = 0; i < n; ++i)
        ch[1][i] = ch[0][i];
}

void downmixStereoToMono (float* const* ch, int n) noexcept
{
    for (int i = 0; i < n; ++i)
        ch[0][i] = 0.5f * (ch[0][i] + ch[1][i]);
}

void StereoProcessor::prepare (double sr) noexcept
{
    sampleRate = sr > 1.0 ? sr : 48000.0;
    lastFreq = -1.0f;
    setSideHpf (80.0f);
    reset();
}

void StereoProcessor::setSideHpf (float freqHz) noexcept
{
    freqHz = std::clamp (sanitize (freqHz, 80.0f), 20.0f, 300.0f);
    if (freqHz == lastFreq)
        return;
    sideHpf.c = BiquadCoeffs::highPass (sampleRate, freqHz);
    lastFreq = freqHz;
}

void StereoProcessor::encode (float* l, float* r, int n) noexcept
{
    for (int i = 0; i < n; ++i)
    {
        float m, s;
        encodeMS (l[i], r[i], m, s);
        l[i] = m;
        r[i] = sideHpf.process (s);
    }
}

void StereoProcessor::decode (float* m, float* s, int n) noexcept
{
    for (int i = 0; i < n; ++i)
    {
        float l, r;
        decodeMS (m[i], s[i], l, r);
        m[i] = l;
        s[i] = r;
    }
}
} // namespace mmc::stereo
