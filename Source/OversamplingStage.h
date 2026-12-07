#pragma once
// Oversampling Off/2x/4x/8x (design spec v3.4, 10).
//
// Documented deviation: instead of juce::dsp::Oversampling a custom linear-phase
// half-band FIR cascade (Kaiser window, about 125 dB stopband attenuation) is used. Measured with
// JUCE 8.0.4: 4x/8x have fractional latencies (59.5 / 64.25 samples); the option
// "useIntegerLatency" rounds via a Thiran allpass that shifts the phase at high frequencies
// (residual -37 dB at 5 kHz), and the passband ripple is about -84 dB.
// The mandatory diff null test (< -90 dBFS) cannot be met that way.
// Here every stage is strictly linear phase; an extra integer delay at the
// oversampled rate makes the total latency an exact integer (no allpass, no interpolation).
//
// The wrapper processes 4 channels: audio L/R and the gain curve L/R. Gain and audio
// pass through identical filters and stay exactly time aligned at the oversampled rate.
// All buffers are allocated in prepare(); process() does not allocate.

#include <juce_dsp/juce_dsp.h>
#include <array>
#include <vector>

namespace mmc
{
// Double-stored ring buffer: data()[j] = j samples back, readable contiguously
struct History
{
    std::vector<float> buf;
    int len = 1, pos = 0;

    void init (int length) { len = std::max (1, length); buf.assign ((size_t) (2 * len), 0.0f); pos = 0; }
    void reset() noexcept { std::fill (buf.begin(), buf.end(), 0.0f); pos = 0; }
    inline void push (float x) noexcept
    {
        if (--pos < 0) pos = len - 1;
        buf[(size_t) pos] = x;
        buf[(size_t) (pos + len)] = x;
    }
    inline const float* data() const noexcept { return buf.data() + pos; }
};

// Half-band FIR with N = 4m + 3 taps (centre = 0.5, even distances from the centre = 0)
class HalfbandStage
{
public:
    static constexpr int kChannels = 4;

    void design (int numTaps, double stopbandDb);
    void reset() noexcept;
    int getNumTaps() const noexcept { return 4 * m + 3; }

    void up (int ch, const float* in, float* out, int n) noexcept;    // n -> 2n
    void down (int ch, const float* in, float* out, int n) noexcept;  // 2n -> n

    const std::vector<float>& getEvenTaps() const noexcept { return even; }

private:
    int m = 0;
    std::vector<float> even;  // h[0], h[2], ... (2m + 2 taps)
    History upHist[kChannels], downEven[kChannels], downOdd[kChannels];

    inline float dot (const float* x) const noexcept
    {
        float acc = 0.0f;
        const int k = (int) even.size();
        for (int j = 0; j < k; ++j)
            acc += even[(size_t) j] * x[j];
        return acc;
    }
};

class OversamplingStage
{
public:
    static constexpr int kNumChannels = 4;  // Audio L, Audio R, Gain L, Gain R
    static constexpr int kNumSettings = 4;  // Off, 2x, 4x, 8x

    void prepare (double sampleRate, int maxBlockSize);
    void reset() noexcept;

    void setSetting (int index) noexcept;   // 0..3, resets the filter state
    int getSetting() const noexcept { return setting; }
    int getFactor() const noexcept { return 1 << setting; }
    double getProcessingRate() const noexcept { return baseRate * getFactor(); }

    int getLatencySamples (int index) const noexcept { return latencies[(size_t) index]; }
    int getMaxLatencySamples() const noexcept;

    // fn (juce::dsp::AudioBlock<float>& block) works on the (over)sampled block.
    // block: kNumChannels channels, at most maxBlockSize samples. Afterwards the
    // audio channels 0/1 hold the downsampled result.
    template <typename Fn>
    void process (juce::dsp::AudioBlock<float>& block, Fn&& fn) noexcept
    {
        if (setting == 0)
        {
            fn (block);
            return;
        }

        const int n = (int) block.getNumSamples();
        for (int ch = 0; ch < kNumChannels; ++ch)
        {
            const float* src = block.getChannelPointer ((size_t) ch);
            for (int level = 1; level <= setting; ++level)
            {
                float* dst = buffers[(size_t) level][(size_t) ch].data();
                stages[(size_t) level - 1].up (ch, src, dst, n << (level - 1));
                src = dst;
            }
        }

        const int inner = n << setting;
        float* ptrs[kNumChannels];
        for (int ch = 0; ch < kNumChannels; ++ch)
            ptrs[ch] = buffers[(size_t) setting][(size_t) ch].data();
        juce::dsp::AudioBlock<float> innerBlock (ptrs, (size_t) kNumChannels, (size_t) inner);
        fn (innerBlock);

        // extra integer delay at the oversampled rate (makes the latency an integer)
        const int d = extraDelay[(size_t) setting];
        if (d > 0)
            for (int ch = 0; ch < 2; ++ch)
            {
                auto& h = alignDelay[(size_t) ch];
                float* p = ptrs[ch];
                for (int i = 0; i < inner; ++i)
                {
                    h.push (p[i]);
                    p[i] = h.data()[d];
                }
            }

        for (int ch = 0; ch < 2; ++ch)
        {
            const float* src = ptrs[ch];
            for (int level = setting; level >= 1; --level)
            {
                float* dst = level == 1 ? block.getChannelPointer ((size_t) ch) : buffers[(size_t) level - 1][(size_t) ch].data();
                stages[(size_t) level - 1].down (ch, src, dst, n << (level - 1));
                src = dst;
            }
        }
    }

private:
    std::array<HalfbandStage, 3> stages;
    std::array<std::array<std::vector<float>, kNumChannels>, 4> buffers;  // per stage (index = log2 factor)
    std::array<History, 2> alignDelay;
    std::array<int, kNumSettings> latencies {}, extraDelay {};
    double baseRate = 48000.0;
    int setting = 0;
};
} // namespace mmc
