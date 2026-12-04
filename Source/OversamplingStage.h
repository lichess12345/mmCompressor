#pragma once
// Oversampling Off/2x/4x/8x (Bauplan v3.4, 10).
//
// Dokumentierte Abweichung: Statt juce::dsp::Oversampling wird eine eigene linearphasige
// Halfband-FIR-Kaskade (Kaiser-Fenster, ca. 125 dB Sperrdämpfung) verwendet. Messung mit
// JUCE 8.0.4: 4x/8x haben halbzahlige Latenzen (59.5 / 64.25 Samples); die Option
// "useIntegerLatency" rundet über ein Thiran-Allpass, das bei hohen Frequenzen die Phase
// verschiebt (Residual -37 dB bei 5 kHz), und die Durchlass-Welligkeit liegt bei ca. -84 dB.
// Der verbindliche Diff-Nulltest (< -90 dBFS) ist damit nicht erreichbar.
// Hier ist jede Stufe streng linearphasig; eine ganzzahlige Zusatzverzögerung im
// überabgetasteten Takt macht die Gesamtlatenz exakt ganzzahlig (kein Allpass, keine Interpolation).
//
// Der Wrapper verarbeitet 4 Kanäle: Audio L/R und den Gain-Verlauf L/R. Gain und Audio
// laufen durch identische Filter und bleiben im überabgetasteten Bereich exakt zeitgleich.
// Alle Puffer werden in prepare() angelegt; process() ist allokationsfrei.

#include <juce_dsp/juce_dsp.h>
#include <array>
#include <vector>

namespace mmc
{
// Doppelt gespeicherter Ringpuffer: data()[j] = j Samples zurück, zusammenhängend lesbar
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

// Halfband-FIR mit N = 4m + 3 Taps (Mitte = 0.5, gerade Abstände zur Mitte = 0)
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
    std::vector<float> even;  // h[0], h[2], ... (2m + 2 Taps)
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

    void setSetting (int index) noexcept;   // 0..3, setzt den Filterzustand zurück
    int getSetting() const noexcept { return setting; }
    int getFactor() const noexcept { return 1 << setting; }
    double getProcessingRate() const noexcept { return baseRate * getFactor(); }

    int getLatencySamples (int index) const noexcept { return latencies[(size_t) index]; }
    int getMaxLatencySamples() const noexcept;

    // fn (juce::dsp::AudioBlock<float>& block) arbeitet auf dem (über)abgetasteten Block.
    // block: kNumChannels Kanäle, höchstens maxBlockSize Samples. Danach enthalten die
    // Audio-Kanäle 0/1 das heruntergetastete Ergebnis.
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

        // ganzzahlige Zusatzverzögerung im überabgetasteten Takt (macht die Latenz ganzzahlig)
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
    std::array<std::array<std::vector<float>, kNumChannels>, 4> buffers;  // je Stufe (Index = log2 Faktor)
    std::array<History, 2> alignDelay;
    std::array<int, kNumSettings> latencies {}, extraDelay {};
    double baseRate = 48000.0;
    int setting = 0;
};
} // namespace mmc
