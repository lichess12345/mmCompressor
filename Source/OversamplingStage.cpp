#include "OversamplingStage.h"
#include <cmath>

namespace mmc
{
namespace
{
double besselI0 (double x)
{
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 64; ++k)
    {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
        if (term < sum * 1e-17) break;
    }
    return sum;
}

// Taps je Stufe (N = 4m + 3). Durchlass bis 0.42·fs der Basisrate:
//   Stufe 1 (2x): Übergang 0.21..0.29 fs2  -> 103 Taps
//   Stufe 2 (4x): Übergang 0.105..0.395 fs4 -> 31 Taps
//   Stufe 3 (8x): Übergang 0.0525..0.4475 fs8 -> 23 Taps
constexpr int kTaps[3] = { 103, 31, 23 };
constexpr double kStopbandDb = 125.0;
} // namespace

// ---------------------------------------------------------------------------------------------
void HalfbandStage::design (int numTaps, double stopbandDb)
{
    m = std::max (0, (numTaps - 3) / 4);
    const int N = 4 * m + 3;
    const int c = (N - 1) / 2;  // ungerade
    const double beta = stopbandDb > 50.0 ? 0.1102 * (stopbandDb - 8.7) : 0.5842 * std::pow (stopbandDb - 21.0, 0.4) + 0.07886 * (stopbandDb - 21.0);
    const double i0b = besselI0 (beta);

    std::vector<double> h ((size_t) N, 0.0);
    for (int i = 0; i < N; ++i)
    {
        const int k = i - c;
        if (k == 0) { h[(size_t) i] = 0.5; continue; }
        if (k % 2 == 0) continue;  // Halfband: exakt 0
        const double x = 0.5 * k;
        const double sinc = std::sin (juce::MathConstants<double>::pi * x) / (juce::MathConstants<double>::pi * x);
        const double r = 2.0 * i / (N - 1) - 1.0;
        const double w = besselI0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / i0b;
        h[(size_t) i] = 0.5 * sinc * w;
    }

    // gerade Indizes = volle Phase; auf exakt 0.5 normieren (DC-Verstärkung 1)
    even.clear();
    double sum = 0.0;
    for (int i = 0; i < N; i += 2) sum += h[(size_t) i];
    for (int i = 0; i < N; i += 2) even.push_back ((float) (h[(size_t) i] * 0.5 / sum));

    for (int ch = 0; ch < kChannels; ++ch)
    {
        upHist[ch].init ((int) even.size());
        downEven[ch].init ((int) even.size());
        downOdd[ch].init (m + 2);
    }
}

void HalfbandStage::reset() noexcept
{
    for (int ch = 0; ch < kChannels; ++ch)
    {
        upHist[ch].reset();
        downEven[ch].reset();
        downOdd[ch].reset();
    }
}

void HalfbandStage::up (int ch, const float* in, float* out, int n) noexcept
{
    auto& h = upHist[ch];
    for (int i = 0; i < n; ++i)
    {
        h.push (in[i]);
        const float* x = h.data();
        out[2 * i]     = 2.0f * dot (x);  // gerade Phase
        out[2 * i + 1] = x[m];            // ungerade Phase = nur Mittelkoeffizient (2 · 0.5)
    }
}

void HalfbandStage::down (int ch, const float* in, float* out, int n) noexcept
{
    auto& he = downEven[ch];
    auto& ho = downOdd[ch];
    for (int i = 0; i < n; ++i)
    {
        he.push (in[2 * i]);
        // ho.data()[m] = ungerades Sample von vor m+1 Paaren
        out[i] = dot (he.data()) + 0.5f * ho.data()[m];
        ho.push (in[2 * i + 1]);
    }
}

// ---------------------------------------------------------------------------------------------
void OversamplingStage::prepare (double sampleRate, int maxBlockSize)
{
    baseRate = sampleRate > 1.0 ? sampleRate : 48000.0;
    maxBlockSize = std::max (1, maxBlockSize);

    for (size_t s = 0; s < stages.size(); ++s)
        stages[s].design (kTaps[s], kStopbandDb);

    for (size_t level = 1; level < buffers.size(); ++level)
        for (auto& b : buffers[level])
            b.assign ((size_t) (maxBlockSize << level), 0.0f);

    // Latenz je Einstellung: T = Summe (N_k - 1) · 2^(s-k) im innersten Takt, aufgefüllt auf ein Vielfaches von 2^s
    latencies[0] = 0;
    extraDelay[0] = 0;
    int maxExtra = 0;
    for (int s = 1; s < kNumSettings; ++s)
    {
        int T = 0;
        for (int k = 1; k <= s; ++k)
            T += (stages[(size_t) k - 1].getNumTaps() - 1) << (s - k);
        const int F = 1 << s;
        const int d = (F - (T % F)) % F;
        extraDelay[(size_t) s] = d;
        latencies[(size_t) s] = (T + d) / F;
        maxExtra = std::max (maxExtra, d);
    }
    for (auto& h : alignDelay)
        h.init (maxExtra + 1);

    reset();
}

void OversamplingStage::reset() noexcept
{
    for (auto& s : stages) s.reset();
    for (auto& h : alignDelay) h.reset();
}

void OversamplingStage::setSetting (int index) noexcept
{
    setting = std::clamp (index, 0, kNumSettings - 1);
    reset();
}

int OversamplingStage::getMaxLatencySamples() const noexcept
{
    int m = 0;
    for (auto l : latencies)
        m = std::max (m, l);
    return m;
}
} // namespace mmc
