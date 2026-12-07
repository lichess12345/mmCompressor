#include <complex>
// Test program (design spec v3.4, 15): formulas, soft knee C1, detector, M/S, saturation, latency,
// diff null test, channels, sidechain, transitions, look-ahead, robustness, real-time allocations, state roundtrip.
//
// MMCTests                 all tests
// MMCTests --bench         CPU measurement
// MMCTests --snapshot f.png  render the editor as PNG

#include <juce_audio_utils/juce_audio_utils.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <random>
#include <tuple>

#include "CompressorModels.h"
#include "CompressorParameters.h"
#include "GainComputer.h"
#include "Lookahead.h"
#include "SidechainEQ.h"
#include "MultiModeCompressorDSP.h"
#include "PluginEditor.h"
#include "PluginProcessor.h"
#include "Presets.h"
#include "StereoProcessor.h"

// =============================================================================================
// Allocation counter (globally replaced operator new), active only in the marked thread section
static thread_local bool tTrack = false;
static std::atomic<long> gAllocs { 0 };

static void* countedAlloc (std::size_t n)
{
    if (tTrack) ++gAllocs;
    if (void* p = std::malloc (n ? n : 1)) return p;
    throw std::bad_alloc();
}
void* operator new (std::size_t n) { return countedAlloc (n); }
void* operator new[] (std::size_t n) { return countedAlloc (n); }
void* operator new (std::size_t n, const std::nothrow_t&) noexcept { if (tTrack) ++gAllocs; return std::malloc (n ? n : 1); }
void* operator new[] (std::size_t n, const std::nothrow_t&) noexcept { if (tTrack) ++gAllocs; return std::malloc (n ? n : 1); }
void operator delete (void* p) noexcept { std::free (p); }
void operator delete[] (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }
void operator delete[] (void* p, std::size_t) noexcept { std::free (p); }
void operator delete (void* p, const std::nothrow_t&) noexcept { std::free (p); }
void operator delete[] (void* p, const std::nothrow_t&) noexcept { std::free (p); }
#if defined(_MSC_VER)
void* operator new (std::size_t n, std::align_val_t a) { if (tTrack) ++gAllocs; if (void* p = _aligned_malloc (n ? n : 1, (size_t) a)) return p; throw std::bad_alloc(); }
void* operator new[] (std::size_t n, std::align_val_t a) { if (tTrack) ++gAllocs; if (void* p = _aligned_malloc (n ? n : 1, (size_t) a)) return p; throw std::bad_alloc(); }
void operator delete (void* p, std::align_val_t) noexcept { _aligned_free (p); }
void operator delete[] (void* p, std::align_val_t) noexcept { _aligned_free (p); }
void operator delete (void* p, std::size_t, std::align_val_t) noexcept { _aligned_free (p); }
void operator delete[] (void* p, std::size_t, std::align_val_t) noexcept { _aligned_free (p); }
#endif

// =============================================================================================
static int gPass = 0, gFail = 0;
static void check (bool ok, const juce::String& what)
{
    if (ok) ++gPass;
    else { ++gFail; std::printf ("  FAIL: %s\n", what.toRawUTF8()); }
}
static void section (const char* name) { std::printf ("\n[%s]\n", name); }
static void info (const juce::String& s) { std::printf ("  %s\n", s.toRawUTF8()); }

using Buffers = std::vector<std::vector<float>>;
constexpr double kSr = 48000.0;

static std::vector<float> sine (int n, float freq, float amp, double sr = kSr, float phase = 0.0f)
{
    std::vector<float> v ((size_t) n);
    for (int i = 0; i < n; ++i)
        v[(size_t) i] = amp * (float) std::sin (2.0 * juce::MathConstants<double>::pi * freq * i / sr + phase);
    return v;
}

static std::vector<float> noise (int n, float amp, unsigned seed = 1)
{
    std::mt19937 rng (seed);
    std::uniform_real_distribution<float> d (-amp, amp);
    std::vector<float> v ((size_t) n);
    for (auto& x : v) x = d (rng);
    return v;
}

static float rmsDb (const std::vector<float>& v, int from, int to)
{
    double s = 0.0;
    for (int i = from; i < to; ++i) s += (double) v[(size_t) i] * v[(size_t) i];
    return mmc::linToDb ((float) std::sqrt (s / std::max (1, to - from)));
}

static float peakDb (const std::vector<float>& v, int from, int to)
{
    float m = 0.0f;
    for (int i = from; i < to; ++i) m = std::max (m, std::abs (v[(size_t) i]));
    return mmc::linToDb (m);
}

static mmc::ParameterSnapshot neutral()
{
    mmc::ParameterSnapshot s;
    s.type = (int) mmc::CompressorType::Digital;
    s.ratio = 1.0f;
    s.oversampling = 0;
    return s;
}

// Processes io in blocks; io is extended to max(numIn,numOut) channels
static Buffers run (mmc::MultiModeCompressorDSP& dsp, const mmc::ParameterSnapshot& s, Buffers io, int numIn, int numOut,
                    const Buffers* sc = nullptr, int block = 256, std::function<int()> blockGen = {})
{
    const int n = (int) io[0].size();
    while ((int) io.size() < std::max (numIn, numOut)) io.push_back (std::vector<float> ((size_t) n, 0.0f));
    for (int pos = 0; pos < n;)
    {
        const int len = std::min (n - pos, blockGen ? blockGen() : block);
        float* ch[2] = { io[0].data() + pos, io.size() > 1 ? io[1].data() + pos : nullptr };
        const float* scp[2] = { nullptr, nullptr };
        const int numSc = sc != nullptr ? (int) sc->size() : 0;
        for (int c = 0; c < numSc; ++c) scp[c] = (*sc)[(size_t) c].data() + pos;
        dsp.process (s, ch, numIn, numOut, numSc > 0 ? scp : nullptr, numSc, len);
        pos += len;
    }
    return io;
}

// =============================================================================================
static void testGainComputer()
{
    section ("Gain-Computer");
    using namespace mmc::gain;

    // Downward (3.2)
    check (std::abs (downwardGainDb (-6.0f, -18.0f, 4.0f, 0.0f) - (-9.0f)) < 1e-5f, "Downward -6/-18/4:1 = -9 dB");
    check (downwardGainDb (-30.0f, -18.0f, 4.0f, 0.0f) == 0.0f, "Downward unter Threshold = 0");
    // Upward (3.3)
    check (std::abs (upwardGainDb (-40.0f, -18.0f, 2.0f, 0.0f, -60.0f) - 11.0f) < 1e-5f, "Upward -40/-18/2:1 = +11 dB");
    check (upwardGainDb (-10.0f, -18.0f, 2.0f, 0.0f, -60.0f) == 0.0f, "Upward ueber Threshold = 0");
    // floor clamp
    const float atFloor = upwardGainDb (-50.0f, -30.0f, 2.0f, 0.0f, -50.0f);
    check (std::abs (atFloor - 10.0f) < 1e-5f && upwardGainDb (-80.0f, -30.0f, 2.0f, 0.0f, -50.0f) == atFloor, "Floor-Klemmung");
    // +18 dB limit
    check (upwardGainDb (-160.0f, 0.0f, 20.0f, 0.0f, -80.0f) == mmc::kMaxUpwardGain, "Upward-Limit +18 dB");

    // Dual: exactly 0 at the threshold
    for (float k : { 0.0f, 6.0f, 24.0f, 48.0f })
        for (float r : { 1.0f, 1.5f, 4.0f, 20.0f })
            for (float t : { -60.0f, -18.0f, 0.0f })
            {
                CurveParams p { t, r, k, -80.0f, mmc::Direction::Dual };
                check (computeGainDb (t, p) == 0.0f, "Dual gainDb(threshold) == 0 (K=" + juce::String (k) + " R=" + juce::String (r) + ")");
            }

    // Dual with its own upward ratio: below 2:1 (+10 dB at -20 dB below threshold), above 4:1 (-7.5 dB at +10 dB)
    {
        CurveParams p { -20.0f, 4.0f, 0.0f, -80.0f, mmc::Direction::Dual, 2.0f };
        check (std::abs (computeGainDb (-40.0f, p) - 10.0f) < 1e-4f, "Dual: Upward-Zweig nutzt upwardRatio (" + juce::String (computeGainDb (-40.0f, p)) + ")");
        check (std::abs (computeGainDb (-10.0f, p) + 7.5f) < 1e-4f, "Dual: Downward-Zweig nutzt ratio (" + juce::String (computeGainDb (-10.0f, p)) + ")");
    }

    // UP: the upward control (upwardRatio) sets the boost, not ratio
    {
        CurveParams p { -20.0f, 4.0f, 0.0f, -80.0f, mmc::Direction::Up, 2.0f };
        check (std::abs (computeGainDb (-40.0f, p) - 10.0f) < 1e-4f, "UP: Anheben nutzt upwardRatio (" + juce::String (computeGainDb (-40.0f, p)) + ")");
    }

    // Ratio 1:1 is neutral everywhere
    bool neutralOk = true;
    for (auto dir : { mmc::Direction::Down, mmc::Direction::Up, mmc::Direction::Dual })
        for (float k : { 0.0f, 6.0f, 48.0f })
            for (float in = -160.0f; in <= 20.0f; in += 0.25f)
                neutralOk &= computeGainDb (in, { -18.0f, 1.0f, k, -60.0f, dir }) == 0.0f;
    check (neutralOk, "Ratio 1:1 -> 0 dB im gesamten Pegelbereich");

    // K = 0 equals the hard knee exactly
    bool hardOk = true;
    for (float in = -100.0f; in <= 20.0f; in += 0.37f)
    {
        const float hd = in > -18.0f ? (-18.0f + (in + 18.0f) / 4.0f) - in : 0.0f;
        hardOk &= std::abs (downwardGainDb (in, -18.0f, 4.0f, 0.0f) - hd) < 1e-4f;
        const float eff = std::max (in, -60.0f);
        const float hu = eff < -18.0f ? std::min ((-18.0f - (-18.0f - eff) / 4.0f) - eff, 18.0f) : 0.0f;
        hardOk &= std::abs (upwardGainDb (in, -18.0f, 4.0f, 0.0f, -60.0f) - hu) < 1e-4f;
    }
    check (hardOk, "K=0 == Hard-Knee-Formel (Down und Up)");

    // Monotonic output curve, correct signs
    bool mono = true, signs = true;
    for (auto dir : { mmc::Direction::Down, mmc::Direction::Up, mmc::Direction::Dual })
        for (float k : { 0.0f, 6.0f, 24.0f, 48.0f })
            for (float r : { 1.0f, 1.5f, 4.0f, 20.0f })
                for (float fl : { -80.0f, -50.0f, -30.0f })
                {
                    CurveParams p { -24.0f, r, k, fl, dir };
                    float prev = -1.0e9f;
                    for (float in = -120.0f; in <= 20.0f; in += 0.05f)
                    {
                        const float gdb = computeGainDb (in, p);
                        const float out = in + gdb;
                        mono &= out >= prev - 1e-4f;
                        prev = out;
                        if (dir == mmc::Direction::Down) signs &= gdb <= 0.0f;
                        if (dir == mmc::Direction::Up)   signs &= gdb >= 0.0f;
                    }
                }
    check (mono, "Ausgangskennlinie monoton");
    check (signs, "Vorzeichen Down <= 0, Up >= 0");

    // NaN/Inf
    bool finite = true;
    for (float bad : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                       -std::numeric_limits<float>::infinity(), 1e30f, -1e30f })
    {
        finite &= std::isfinite (computeGainDb (bad, { -18.0f, 4.0f, 6.0f, -60.0f, mmc::Direction::Dual }));
        finite &= std::isfinite (computeGainDb (-10.0f, { bad, bad, bad, bad, mmc::Direction::Dual }));
        finite &= std::isfinite (mmc::linToDb (bad)) && std::isfinite (mmc::dbToLin (bad));
    }
    check (finite, "keine NaN/Inf bei unzulaessigen Eingaben");
}

static void testSoftKneeC1()
{
    section ("Soft-Knee C1");
    using namespace mmc::gain;
    const float h = 1e-2f;
    float worstValue = 0.0f, worstSlope = 0.0f;
    for (float K : { 1.0f, 6.0f, 12.0f, 24.0f, 48.0f })
        for (float r : { 1.5f, 2.0f, 4.0f, 10.0f, 20.0f })
            for (bool up : { false, true })
                for (float edge : { -K * 0.5f, K * 0.5f })
                {
                    auto f = [&] (float x) { return softKneeGain (x, r, K, up); };
                    const float vL = f (edge - 1e-4f), vR = f (edge + 1e-4f);
                    const float dL = (f (edge) - f (edge - h)) / h;
                    const float dR = (f (edge + h) - f (edge)) / h;
                    const float m = std::abs (up ? 1.0f - 1.0f / r : 1.0f / r - 1.0f);
                    const float curvature = m * h / K;  // expected error of one-sided differences
                    worstValue = std::max (worstValue, std::abs (vL - vR));
                    worstSlope = std::max (worstSlope, std::abs (dL - dR) - curvature);
                }
    info ("max. Wertsprung " + juce::String (worstValue, 7) + " dB, max. Ableitungssprung " + juce::String (worstSlope, 6));
    check (worstValue < 1e-3f, "Knee-Rand wertstetig");
    check (worstSlope < 2e-3f, "Knee-Rand ableitungsstetig (C1)");

    // Dual: left/right derivative equal at the threshold
    for (float K : { 0.0f, 6.0f, 24.0f })
    {
        CurveParams p { -20.0f, 4.0f, K, -80.0f, mmc::Direction::Dual };
        const float dL = (computeGainDb (-20.0f, p) - computeGainDb (-20.0f - h, p)) / h;
        const float dR = (computeGainDb (-20.0f + h, p) - computeGainDb (-20.0f, p)) / h;
        const float tol = K > 0.0f ? 0.75f * h / K * 2.0f + 1e-3f : 1e-3f;
        check (K == 0.0f ? true : std::abs (dL - dR) < tol, "Dual Ableitung am Threshold stetig (K=" + juce::String (K) + ")");
    }
}

static void testDetector()
{
    section ("Detektor");
    const int sr = 48000;
    {
        mmc::LevelDetector d;
        d.prepare (sr);
        d.configure (mmc::CompressorType::Digital, 10.0f, 100.0f);
        const int nA = 10 * sr / 1000;
        float env = 0.0f;
        for (int i = 0; i < nA; ++i) env = d.process (1.0f, 0.0f);
        const float expect = mmc::kMinDb * std::exp (-1.0f);
        info ("Attack 10 ms: Huellkurve nach 10 ms " + juce::String (env, 2) + " dB (Soll " + juce::String (expect, 2) + ")");
        check (std::abs (env - expect) < 1.0f, "Attack-Zeitkonstante");
        for (int i = 0; i < 2 * sr; ++i) d.process (1.0f, 0.0f);
        const int nR = 100 * sr / 1000;
        for (int i = 0; i < nR; ++i) env = d.process (0.0f, 0.0f);
        const float expectR = mmc::kMinDb * (1.0f - std::exp (-1.0f));
        info ("Release 100 ms: " + juce::String (env, 2) + " dB (Soll " + juce::String (expectR, 2) + ")");
        check (std::abs (env - expectR) < 1.5f, "Release-Zeitkonstante");
    }
    {
        mmc::LevelDetector d;
        d.prepare (sr);
        d.configure (mmc::CompressorType::Digital, 0.01f, 2000.0f);
        const auto s = sine (sr, 1000.0f, 1.0f);
        float env = 0.0f;
        for (auto x : s) env = d.process (x, 1.0f);
        info ("RMS (10 ms) eines Sinus 0 dBFS: " + juce::String (env, 2) + " dB");
        check (std::abs (env - (-3.01f)) < 0.35f, "RMS-Pegel -3 dB");
    }
    {
        mmc::LevelDetector d;
        d.prepare (sr);
        d.configure (mmc::CompressorType::FET, 0.01f, 50.0f);
        bool ok = true;
        for (int i = 0; i < sr; ++i) ok &= std::isfinite (d.process (1e-30f * (float) (i % 7), 0.5f));
        check (ok && d.getEnvelopeDb() <= mmc::kMinDb + 1.0f, "Denormal-Eingaben -> kMinDb, endlich");
    }
    // All models: finite and responding
    for (int t = 0; t < mmc::kNumTypes; ++t)
    {
        mmc::LevelDetector d;
        d.prepare (sr);
        d.configure ((mmc::CompressorType) t, 5.0f, 80.0f);
        const auto s = sine (sr / 2, 300.0f, 0.5f);
        float env = -200.0f;
        bool ok = true;
        for (auto x : s) { env = d.process (x, 0.3f); ok &= std::isfinite (env); }
        check (ok && env > -12.0f && env < 0.0f, "Modell " + juce::String (t) + " Detektor plausibel (" + juce::String (env, 1) + " dB)");
    }
    // Channel Link
    check (mmc::linkLevelDb (-20.0f, -10.0f, 0.0f) == -20.0f && mmc::linkLevelDb (-20.0f, -10.0f, 1.0f) == -10.0f
           && std::abs (mmc::linkLevelDb (-20.0f, -10.0f, 0.5f) + 15.0f) < 1e-6f, "Channel Link linear in dB");
}

static void testStereoAndSaturation()
{
    section ("M/S und Saettigung");
    std::mt19937 rng (3);
    std::uniform_real_distribution<float> d (-1.0f, 1.0f);
    float worst = 0.0f;
    for (int i = 0; i < 10000; ++i)
    {
        const float l = d (rng), r = d (rng);
        float m, s, l2, r2;
        mmc::stereo::encodeMS (l, r, m, s);
        mmc::stereo::decodeMS (m, s, l2, r2);
        worst = std::max ({ worst, std::abs (l - l2), std::abs (r - r2) });
    }
    check (worst < 1e-6f, "M/S-Matrix Einheitsverstaerkung (Fehler " + juce::String (worst, 9) + ")");

    using namespace mmc::models;
    for (auto t : { mmc::CompressorType::Digital, mmc::CompressorType::PWM })
    {
        bool id = true;
        for (float x = -8.0f; x <= 8.0f; x += 0.01f) id &= saturationCurve (t, x) == x;
        check (id && ! hasSaturation (t), "Digital/PWM: identity(x)");
    }
    for (auto t : { mmc::CompressorType::VCA, mmc::CompressorType::FET, mmc::CompressorType::Opto, mmc::CompressorType::Tube })
    {
        bool mono = true;
        float prev = -1e9f;
        for (float x = -8.0f; x <= 8.0f; x += 0.001f) { const float y = saturationCurve (t, x); mono &= y > prev; prev = y; }
        check (mono, "Saettigung " + juce::String ((int) t) + " streng monoton");

        SaturationStage st;
        st.prepare (kSr * 2);
        const auto s = sine ((int) kSr * 4, 100.0f, 0.9f, kSr * 2);
        double dc = 0.0, peak = 0.0;
        const int n = (int) s.size();
        for (int i = 0; i < n; ++i)
        {
            const float y = st.process (t, s[(size_t) i]);
            if (i >= n / 2) { dc += y; peak = std::max (peak, (double) std::abs (y)); }
        }
        dc /= (n / 2);
        info ("Typ " + juce::String ((int) t) + ": DC " + juce::String (dc, 7) + ", Peak " + juce::String (peak, 3));
        check (std::abs (dc) < 1e-4 && peak < 1.0, "Saettigung ohne DC-Aufbau und ohne Clipping");
    }
}

static void testLatencyNullMix()
{
    section ("Latenz, Diff-Nulltest, Dry/Wet");
    const int n = (int) kSr;
    for (int os = 0; os < 4; ++os)
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        const int L = dsp.getLatencySamples();

        auto s = neutral();
        s.oversampling = os;
        Buffers in { std::vector<float> ((size_t) n, 0.0f) };
        in[0][1000] = 1.0f;
        auto out = run (dsp, s, in, 1, 1);
        int arg = 0;
        for (int i = 0; i < n; ++i) if (std::abs (out[0][(size_t) i]) > std::abs (out[0][(size_t) arg])) arg = i;
        info ("OS " + juce::String (1 << os) + "x: gemeldete Latenz " + juce::String (L) + ", Impuls-Peak bei +" + juce::String (arg - 1000));
        check (arg - 1000 == L, "Latenz korrekt gemeldet (OS " + juce::String (1 << os) + "x)");

        // Diff null test at 0 dB gain change (Digital, ratio 1:1)
        for (int t : { 0, 5 })
        {
            mmc::MultiModeCompressorDSP d2;
            d2.prepare (kSr, 512);
            auto sd = neutral();
            sd.type = t;
            sd.oversampling = os;
            sd.diff = true;
            // Program-like signal in the audible range (oversampling filters above 0.42 fs by design)
            auto a = sine (n, 1000.0f, 0.4f), b = sine (n, 5000.0f, 0.1f), c = sine (n, 15000.0f, 0.05f, kSr, 0.3f);
            const auto lo = sine (n, 63.0f, 0.3f, kSr, 1.0f);
            for (int i = 0; i < n; ++i) c[(size_t) i] += lo[(size_t) i];
            for (int i = 0; i < n; ++i) a[(size_t) i] += b[(size_t) i] + c[(size_t) i];
            auto res = run (d2, sd, Buffers { a, a }, 2, 2);
            const float r = rmsDb (res[0], n / 2, n);
            info ("  Diff-Residual Typ " + juce::String (t) + ", OS " + juce::String (1 << os) + "x: " + juce::String (r, 1) + " dBFS");
            check (r < -90.0f, "Diff-Nulltest < -90 dBFS (Typ " + juce::String (t) + ", OS " + juce::String (1 << os) + "x)");
        }
    }

    // 0 % wet: exactly dry (even with heavy compression and saturation)
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        const int L = dsp.getLatencySamples();
        mmc::ParameterSnapshot s;
        s.type = (int) mmc::CompressorType::FET;
        s.threshold = -40.0f; s.ratio = 10.0f; s.dryWet = 0.0f; s.oversampling = 2;
        auto x = noise (n, 0.8f);
        auto out = run (dsp, s, Buffers { x }, 1, 1);
        float worst = 0.0f;
        for (int i = L; i < n; ++i) worst = std::max (worst, std::abs (out[0][(size_t) i] - x[(size_t) (i - L)]));
        check (worst == 0.0f, "0 % Wet = exakt verzoegertes Dry (max. Abweichung " + juce::String (worst) + ")");
    }
    // 100 % wet, neutral, OS off: exactly the delayed input
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        const int L = dsp.getLatencySamples();
        auto x = noise (n, 0.8f);
        auto out = run (dsp, neutral(), Buffers { x }, 1, 1);
        float worst = 0.0f;
        for (int i = L; i < n; ++i) worst = std::max (worst, std::abs (out[0][(size_t) i] - x[(size_t) (i - L)]));
        check (worst < 1e-7f, "100 % Wet neutral = verzoegerter Eingang (" + juce::String (worst) + ")");
    }
}

static void testChannelsAndLevels()
{
    section ("Kanaele und Kompressionspegel");
    const int n = (int) kSr;
    auto l = noise (n, 0.5f, 7), r = noise (n, 0.5f, 8);

    struct Cfg { int in, out; };
    for (auto cfg : { Cfg { 1, 1 }, Cfg { 1, 2 }, Cfg { 2, 1 }, Cfg { 2, 2 } })
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        const int L = dsp.getLatencySamples();
        Buffers io { l };
        if (cfg.in == 2) io.push_back (r);
        auto out = run (dsp, neutral(), io, cfg.in, cfg.out);
        float worst = 0.0f;
        for (int i = L; i < n; ++i)
        {
            const size_t j = (size_t) (i - L);
            if (cfg.in == 1 && cfg.out == 1) worst = std::max (worst, std::abs (out[0][(size_t) i] - l[j]));
            if (cfg.in == 1 && cfg.out == 2) worst = std::max ({ worst, std::abs (out[0][(size_t) i] - l[j]), std::abs (out[1][(size_t) i] - l[j]) });
            if (cfg.in == 2 && cfg.out == 1) worst = std::max (worst, std::abs (out[0][(size_t) i] - 0.5f * (l[j] + r[j])));
            if (cfg.in == 2 && cfg.out == 2) worst = std::max ({ worst, std::abs (out[0][(size_t) i] - l[j]), std::abs (out[1][(size_t) i] - r[j]) });
        }
        check (worst < 1e-6f, juce::String (cfg.in) + "->" + juce::String (cfg.out) + " Routing korrekt (" + juce::String (worst) + ")");
    }

    // M/S with identical L=R (side = 0) stays neutral
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        const int L = dsp.getLatencySamples();
        auto s = neutral();
        s.stereoMode = 1;
        auto out = run (dsp, s, Buffers { l, l }, 2, 2);
        float worst = 0.0f;
        for (int i = L; i < n; ++i) worst = std::max (worst, std::abs (out[0][(size_t) i] - l[(size_t) (i - L)]));
        check (worst < 1e-6f, "M/S-Modus neutral bei Mono-Material (" + juce::String (worst) + ")");
    }

    // Downward level: sine -6 dBFS, thr -18, 4:1, hard knee -> output ~ -15 dBFS
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        auto s = neutral();
        s.ratio = 4.0f; s.threshold = -18.0f; s.knee = 0.0f; s.attack = 0.01f; s.release = 2000.0f; s.peakRms = 0.0f;
        auto out = run (dsp, s, Buffers { sine (n, 1000.0f, 0.5f) }, 1, 1);
        const float p = peakDb (out[0], n - n / 5, n);
        info ("Downward: Ausgangspeak " + juce::String (p, 2) + " dBFS (Soll -15.0)");
        check (std::abs (p - (-15.0f)) < 0.5f, "Downward-Kompressionspegel");
    }
    // Upward: sine -26 dBFS, thr -18, 2:1, floor -60 -> +4 dB
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        auto s = neutral();
        s.direction = 1; s.ratio = 2.0f; s.threshold = -18.0f; s.knee = 0.0f; s.attack = 0.01f; s.release = 2000.0f; s.peakRms = 0.0f;
        const float amp = mmc::dbToLin (-26.0f);
        auto out = run (dsp, s, Buffers { sine (n, 1000.0f, amp) }, 1, 1);
        const float p = peakDb (out[0], n - n / 5, n);
        info ("Upward: Ausgangspeak " + juce::String (p, 2) + " dBFS (Soll -22.0)");
        check (std::abs (p - (-22.0f)) < 0.5f, "Upward-Kompressionspegel");
    }
    // All models x directions x topologies: finite, downward reduces
    for (int t = 0; t < mmc::kNumTypes; ++t)
        for (int dir = 0; dir < 3; ++dir)
            for (int topo = 0; topo < 2; ++topo)
            {
                mmc::MultiModeCompressorDSP dsp;
                dsp.prepare (kSr, 512);
                mmc::ParameterSnapshot s;
                s.type = t; s.direction = dir; s.topology = topo; s.threshold = -24.0f; s.ratio = 6.0f; s.oversampling = 1;
                auto x = noise (n / 2, 0.7f, (unsigned) (t * 10 + dir));
                auto out = run (dsp, s, Buffers { x, x }, 2, 2);
                bool fin = true;
                for (auto v : out[0]) fin &= std::isfinite (v) && std::abs (v) < 8.0f;
                const float gr = rmsDb (out[0], n / 4, n / 2) - rmsDb (x, n / 4, n / 2);
                const bool ok = fin && (dir != 0 || gr < -3.0f);
                check (ok, "Typ " + juce::String (t) + " Dir " + juce::String (dir) + " Topo " + juce::String (topo)
                               + ": endlich, Pegelaenderung " + juce::String (gr, 1) + " dB");
            }
}

static void testSidechain()
{
    section ("Sidechain");
    const int n = (int) kSr;
    auto quiet = sine (n, 500.0f, 0.1f);
    auto loud = Buffers { sine (n, 80.0f, 0.9f) };
    auto s = neutral();
    s.scSource = 1; s.threshold = -30.0f; s.ratio = 10.0f; s.knee = 0.0f;
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        auto out = run (dsp, s, Buffers { quiet, quiet }, 2, 2, &loud);
        const float gr = rmsDb (out[0], n / 2, n) - rmsDb (quiet, n / 2, n);
        info ("Externer Mono-SC: Pegelaenderung " + juce::String (gr, 1) + " dB");
        check (gr < -10.0f && std::abs (rmsDb (out[1], n / 2, n) - rmsDb (out[0], n / 2, n)) < 0.01f, "Mono-SC steuert beide Kanaele");
    }
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        auto out = run (dsp, s, Buffers { quiet, quiet }, 2, 2, nullptr);
        check (dsp.getLastMeters().sidechainMissing, "fehlender SC-Bus wird gemeldet");
        mmc::MultiModeCompressorDSP ref;
        ref.prepare (kSr, 512);
        auto sInt = s;
        sInt.scSource = 0;
        auto outRef = run (ref, sInt, Buffers { quiet, quiet }, 2, 2, nullptr);
        float worst = 0.0f;
        for (int i = 0; i < n; ++i) worst = std::max (worst, std::abs (out[0][(size_t) i] - outRef[0][(size_t) i]));
        check (worst < 1e-6f, "fehlender SC -> interner Detektor (" + juce::String (worst) + ")");
    }
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        auto s2 = s;
        s2.channelLink = 0.0f;
        Buffers sc2 { sine (n, 80.0f, 0.9f), std::vector<float> ((size_t) n, 0.0f) };
        auto out = run (dsp, s2, Buffers { quiet, quiet }, 2, 2, &sc2);
        const float gl = rmsDb (out[0], n / 2, n) - rmsDb (quiet, n / 2, n);
        const float gr = rmsDb (out[1], n / 2, n) - rmsDb (quiet, n / 2, n);
        check (gl < -10.0f && std::abs (gr) < 0.1f, "Stereo-SC kanalgetrennt (L " + juce::String (gl, 1) + " dB, R " + juce::String (gr, 1) + " dB)");
    }
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        auto s3 = s;
        s3.scListen = true;
        auto out = run (dsp, s3, Buffers { quiet, quiet }, 2, 2, &loud);
        float worst = 0.0f;
        const int lat = dsp.getLatencySamples();
        for (int i = n / 2; i < n; ++i) worst = std::max (worst, std::abs (out[0][(size_t) i] - loud[0][(size_t) (i - lat)]));
        check (worst < 1e-4f, "SC Listen gibt den (flachen) Detektorweg latenzrichtig aus (" + juce::String (worst) + ")");
    }
}

static void testMidSideTarget()
{
    section ("M/S-Ziel und Side-Threshold");
    // Upward control in UP mode in the signal path: 1:1 = no effect, 4:1 = clear boost
    {
        const auto q = sine ((int) kSr, 440.0f, 0.02f);   // about -37 dBFS RMS, below the threshold
        auto up = neutral();
        up.direction = 1; up.threshold = -20.0f; up.ratio = 4.0f; up.knee = 0.0f; up.upwardFloor = -80.0f;
        auto level = [&] (float upRatio)
        {
            auto p = up; p.upwardRatio = upRatio;
            mmc::MultiModeCompressorDSP dsp;
            dsp.prepare (kSr, 512);
            const auto out = run (dsp, p, Buffers { q, q }, 2, 2);
            return rmsDb (out[0], (int) kSr / 2, (int) kSr) - rmsDb (q, (int) kSr / 2, (int) kSr);
        };
        const float u1 = level (1.0f), u4 = level (4.0f);
        info ("UP: Upward 1:1 -> " + juce::String (u1, 2) + " dB, Upward 4:1 -> " + juce::String (u4, 2) + " dB");
        check (std::abs (u1) < 0.05f && u4 > 8.0f, "Upward-Regler wirkt im UP-Modus");
    }
    const int n = (int) kSr;
    const auto x = sine (n, 440.0f, 0.5f);
    std::vector<float> neg (x.size());
    for (size_t i = 0; i < x.size(); ++i) neg[i] = -x[i];

    auto base = neutral();
    base.ratio = 4.0f; base.threshold = -30.0f; base.knee = 0.0f; base.stereoMode = 1;

    // Level change (dB) in the settled part, left channel
    auto change = [&] (const mmc::ParameterSnapshot& s, const Buffers& in)
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        const auto out = run (dsp, s, in, 2, 2);
        return rmsDb (out[0], n / 2, n) - rmsDb (in[0], n / 2, n);
    };
    const Buffers midOnly { x, x }, sideOnly { x, neg };

    auto s = base;
    const float midBoth = change (s, midOnly);
    s.msTarget = 2;
    const float midWhenSide = change (s, midOnly);
    s = base; s.msTarget = 1;
    const float sideWhenMid = change (s, sideOnly);
    s = base;
    const float sideBoth = change (s, sideOnly);
    s.sideThreshold = 12.0f;
    const float sideOffset12 = change (s, sideOnly);
    s.sideThreshold = 0.0f; s.msTarget = 2;
    const float sideOnlyTarget = change (s, sideOnly);

    info ("Mid-Signal M+S " + juce::String (midBoth, 2) + " dB, Ziel Side " + juce::String (midWhenSide, 2) + " dB");
    info ("Side-Signal M+S " + juce::String (sideBoth, 2) + " dB, Ziel Mid " + juce::String (sideWhenMid, 2) + " dB, Offset +12 "
          + juce::String (sideOffset12, 2) + " dB, Ziel Side " + juce::String (sideOnlyTarget, 2) + " dB");
    check (midBoth < -6.0f, "M+S komprimiert Mid");
    check (std::abs (midWhenSide) < 0.05f, "Ziel SIDE laesst Mid unberuehrt");
    check (std::abs (sideWhenMid) < 0.05f, "Ziel MID laesst Side unberuehrt");
    check (sideBoth < -6.0f && std::abs (sideOnlyTarget - sideBoth) < 0.1f, "Side wird bei M+S und Ziel SIDE gleich komprimiert");
    check (sideOffset12 > sideBoth + 5.0f, "Side-Threshold +12 dB komprimiert die Side weniger");

    // Mixed signal (side 12 dB quieter) with auto gain: the M/S balance must not shift
    {
        const int n2 = (int) kSr * 4;
        const auto m = sine (n2, 220.0f, 0.5f), sd = sine (n2, 330.0f, 0.125f);
        std::vector<float> l ((size_t) n2), r ((size_t) n2);
        for (size_t i = 0; i < (size_t) n2; ++i) { l[i] = m[i] + sd[i]; r[i] = m[i] - sd[i]; }
        auto balance = [&] (int target, float link, float& dMid, float& dSide)
        {
            auto p = base;
            p.threshold = -24.0f; p.msTarget = target; p.channelLink = link; p.autoGainEnabled = true; p.ellipticalFreq = 20.0f;
            mmc::MultiModeCompressorDSP dsp;
            dsp.prepare (kSr, 512);
            const auto out = run (dsp, p, Buffers { l, r }, 2, 2);
            std::vector<float> om ((size_t) n2), os ((size_t) n2);
            for (size_t i = 0; i < (size_t) n2; ++i) { om[i] = 0.5f * (out[0][i] + out[1][i]); os[i] = 0.5f * (out[0][i] - out[1][i]); }
            dMid = rmsDb (om, n2 * 3 / 4, n2) - rmsDb (m, n2 * 3 / 4, n2);
            dSide = rmsDb (os, n2 * 3 / 4, n2) - rmsDb (sd, n2 * 3 / 4, n2);
        };
        float dm, ds;
        balance (1, 1.0f, dm, ds);
        info ("Auto-Gain, Ziel MID: Mid " + juce::String (dm, 2) + " dB, Side " + juce::String (ds, 2) + " dB");
        check (std::abs (ds) < 0.1f && std::abs (dm) < 0.5f, "Ziel MID + Auto-Gain: Side unveraendert, Mid auf Eingangspegel");
        balance (0, 0.0f, dm, ds);
        info ("Auto-Gain, M+S Link 0 %: Mid " + juce::String (dm, 2) + " dB, Side " + juce::String (ds, 2) + " dB");
        check (std::abs (dm - ds) < 0.5f, "M+S ungelinkt + Auto-Gain: M/S-Balance bleibt erhalten");
    }

    // Side with bass below the side HPF + auto gain: auto gain must not "bring back" the filtered bass
    {
        const int n2 = (int) kSr * 4;
        const auto m = sine (n2, 220.0f, 0.5f), sb = sine (n2, 50.0f, 0.3f), sh = sine (n2, 1000.0f, 0.03f);
        std::vector<float> l ((size_t) n2), r ((size_t) n2), sd ((size_t) n2);
        for (size_t i = 0; i < (size_t) n2; ++i) { sd[i] = sb[i] + sh[i]; l[i] = m[i] + sd[i]; r[i] = m[i] - sd[i]; }
        for (int target : { 0, 2 })
        {
            auto p = base;
            p.threshold = -38.0f; p.msTarget = target; p.channelLink = 0.0f; p.autoGainEnabled = true; p.autoGainSpeed = 0;
            p.ellipticalFreq = 80.0f;
            mmc::MultiModeCompressorDSP dsp;
            dsp.prepare (kSr, 512);
            const auto out = run (dsp, p, Buffers { l, r }, 2, 2);
            const float pk = std::max (peakDb (out[0], n2 / 2, n2), peakDb (out[1], n2 / 2, n2));
            const float pkIn = std::max (peakDb (l, n2 / 2, n2), peakDb (r, n2 / 2, n2));
            info ("Side-Bass + HPF + Auto-Gain, Ziel " + juce::String (target == 0 ? "M+S" : "SIDE") + ": Peak Ausgang "
                  + juce::String (pk, 2) + " dBFS (Eingang " + juce::String (pkIn, 2) + ")");
            check (pk < pkIn + 1.0f, "Auto-Gain kompensiert nicht den Side-HPF (kein Pegelsprung)");
        }
    }
}

// Diagnosis: setting from the Bitwig screenshot, what is heard in Normal / Delta / SC Listen (mid and side separately)
static void userDiag()
{
    const int n = (int) kSr * 6;
    std::mt19937 rng (3);
    std::normal_distribution<float> nd (0.0f, 1.0f);
    std::vector<float> l ((size_t) n), r ((size_t) n);
    float lpM = 0.0f, lpS = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const float envM = 0.2f + 0.8f * std::exp (-(float) (i % 12000) / 1500.0f);
        lpM += 0.2f * (nd (rng) - lpM); lpS += 0.5f * (nd (rng) - lpS);
        const float m = 0.5f * envM * lpM, s = 0.15f * lpS;
        l[(size_t) i] = m + s; r[(size_t) i] = m - s;
    }
    for (int target : { 0, 2 })
        for (int mode = 0; mode < 3; ++mode)
        {
            auto p = mmc::ParameterSnapshot {};
            p.type = 0; p.stereoMode = 1; p.msTarget = target; p.threshold = -38.7f; p.ratio = 4.0f; p.channelLink = 0.02f;
            p.autoGainEnabled = true; p.autoGainSpeed = 0; p.oversampling = 1;
            p.diff = mode == 1; p.scListen = mode == 2;
            mmc::MultiModeCompressorDSP dsp;
            dsp.prepare (kSr, 512);
            const auto out = run (dsp, p, Buffers { l, r }, 2, 2);
            std::vector<float> om ((size_t) n), os ((size_t) n), im ((size_t) n), is ((size_t) n);
            for (size_t i = 0; i < (size_t) n; ++i)
            {
                om[i] = 0.5f * (out[0][i] + out[1][i]); os[i] = 0.5f * (out[0][i] - out[1][i]);
                im[i] = 0.5f * (l[i] + r[i]);           is[i] = 0.5f * (l[i] - r[i]);
            }
            std::printf ("Ziel %-4s %-9s | Mid %6.1f dB  Side %6.1f dB   (Eingang Mid %.1f, Side %.1f)\n", target == 0 ? "M+S" : "SIDE",
                         mode == 0 ? "normal" : mode == 1 ? "Delta" : "SC Listen", rmsDb (om, n / 2, n), rmsDb (os, n / 2, n),
                         rmsDb (im, n / 2, n), rmsDb (is, n / 2, n));
        }
}

// Diagnosis 2: noise with an envelope (program-like), all combinations incl. auto gain
static void msDiag2()
{
    const int n = (int) kSr * 6;
    std::mt19937 rng (7);
    std::normal_distribution<float> nd (0.0f, 1.0f);
    std::vector<float> m ((size_t) n), s ((size_t) n), l ((size_t) n), r ((size_t) n);
    float lpM = 0.0f, lpS = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        // Mid: kick-like envelope (4 Hz) on low-passed noise, side 10 dB quieter with its own envelope
        const float envM = 0.15f + 0.85f * std::exp (-(float) (i % 12000) / 1500.0f);
        const float envS = 0.3f + 0.7f * std::exp (-(float) ((i + 5000) % 18000) / 4000.0f);
        lpM += 0.2f * (nd (rng) - lpM); lpS += 0.5f * (nd (rng) - lpS);
        m[(size_t) i] = 0.35f * envM * lpM;
        s[(size_t) i] = 0.11f * envS * lpS;
        l[(size_t) i] = m[(size_t) i] + s[(size_t) i];
        r[(size_t) i] = m[(size_t) i] - s[(size_t) i];
    }
    const float pkIn = std::max (peakDb (l, n / 2, n), peakDb (r, n / 2, n));
    std::printf ("Eingang: Mid %.1f dB RMS, Side %.1f dB RMS, Peak %.1f dBFS\n", rmsDb (m, n / 2, n), rmsDb (s, n / 2, n), pkIn);
    std::printf ("dir  target link AG |  dMid   dSide  Peak\n");
    for (int dir = 0; dir < 3; ++dir)
        for (int target = 0; target < 3; ++target)
            for (float link : { 0.0f, 1.0f })
                for (bool ag : { false, true })
                {
                    auto p = neutral();
                    p.type = 1; p.ratio = 4.0f; p.threshold = -30.0f; p.stereoMode = 1; p.direction = dir; p.msTarget = target;
                    p.channelLink = link; p.upwardRatio = 4.0f; p.autoGainEnabled = ag; p.autoGainSpeed = 0; p.upwardFloor = -60.0f;
                    mmc::MultiModeCompressorDSP dsp;
                    dsp.prepare (kSr, 512);
                    const auto out = run (dsp, p, Buffers { l, r }, 2, 2);
                    std::vector<float> om ((size_t) n), os ((size_t) n);
                    for (size_t i = 0; i < (size_t) n; ++i) { om[i] = 0.5f * (out[0][i] + out[1][i]); os[i] = 0.5f * (out[0][i] - out[1][i]); }
                    const float pk = std::max (peakDb (out[0], n / 2, n), peakDb (out[1], n / 2, n));
                    std::printf ("%-4s %-6s %3.0f%% %-3s | %+6.2f %+6.2f %+6.1f\n", dir == 0 ? "DOWN" : dir == 1 ? "UP" : "DUAL",
                                 target == 0 ? "M+S" : target == 1 ? "MID" : "SIDE", link * 100.0f, ag ? "on" : "off",
                                 rmsDb (om, n / 2, n) - rmsDb (m, n / 2, n), rmsDb (os, n / 2, n) - rmsDb (s, n / 2, n), pk);
                }
}

// Diagnosis: mid/side balance after processing for all combinations
static void msDiag()
{
    const int n = (int) kSr * 2;
    const auto m = sine (n, 220.0f, 0.5f), s = sine (n, 330.0f, 0.125f);  // side 12 dB quieter than mid
    std::vector<float> l ((size_t) n), r ((size_t) n);
    for (size_t i = 0; i < (size_t) n; ++i) { l[i] = m[i] + s[i]; r[i] = m[i] - s[i]; }
    std::printf ("dir target link side-HPF |  Mid dB  Side dB  (Aenderung ggue. Eingang)\n");
    for (int dir = 0; dir < 3; ++dir)
        for (int target = 0; target < 3; ++target)
            for (float link : { 0.0f, 1.0f })
            {
                auto p = neutral();
                p.ratio = 4.0f; p.threshold = -24.0f; p.stereoMode = 1; p.direction = dir; p.msTarget = target;
                p.channelLink = link; p.upwardRatio = 4.0f; p.ellipticalFreq = 20.0f;
                mmc::MultiModeCompressorDSP dsp;
                dsp.prepare (kSr, 512);
                const auto out = run (dsp, p, Buffers { l, r }, 2, 2);
                std::vector<float> om ((size_t) n), os ((size_t) n);
                for (size_t i = 0; i < (size_t) n; ++i) { om[i] = 0.5f * (out[0][i] + out[1][i]); os[i] = 0.5f * (out[0][i] - out[1][i]); }
                std::printf ("%-4s %-6s %4.0f%%    20 Hz  | %+7.2f  %+7.2f\n", dir == 0 ? "DOWN" : dir == 1 ? "UP" : "DUAL",
                             target == 0 ? "M+S" : target == 1 ? "MID" : "SIDE", link * 100.0f,
                             rmsDb (om, n / 2, n) - rmsDb (m, n / 2, n), rmsDb (os, n / 2, n) - rmsDb (s, n / 2, n));
            }
}

static void testTransitions()
{
    section ("Zustandswechsel");
    const int n = (int) kSr * 3;
    auto x = sine (n, 220.0f, 0.5f);

    auto maxSecondDiff = [] (const std::vector<float>& v, int from)
    {
        float m = 0.0f;
        for (size_t i = (size_t) from + 2; i < v.size(); ++i) m = std::max (m, std::abs (v[i] - 2.0f * v[i - 1] + v[i - 2]));
        return m;
    };

    mmc::ParameterSnapshot base;
    base.threshold = -24.0f; base.ratio = 4.0f; base.oversampling = 0; base.type = 0;
    float baseline = 0.0f;
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        auto out = run (dsp, base, Buffers { x, x }, 2, 2);
        baseline = maxSecondDiff (out[0], (int) kSr / 2);
    }

    mmc::MultiModeCompressorDSP dsp;
    dsp.prepare (kSr, 512);
    Buffers io { x, x };
    const int block = 256;
    int step = 0;
    float worstAfterSwitch = 0.0f;
    std::vector<mmc::ParameterSnapshot> seq;
    for (int t = 0; t < 6; ++t) { auto s = base; s.type = t; seq.push_back (s); }
    for (int d = 0; d < 3; ++d) { auto s = seq.back(); s.direction = d; seq.push_back (s); }
    { auto s = seq.back(); s.topology = 1; seq.push_back (s); s.topology = 0; seq.push_back (s); }
    { auto s = seq.back(); s.stereoMode = 1; seq.push_back (s); s.stereoMode = 0; seq.push_back (s); }
    for (int os = 0; os < 4; ++os) { auto s = seq.back(); s.oversampling = os; seq.push_back (s); }
    for (int la : { 3, 1, 0 }) { auto s = seq.back(); s.lookahead = la; seq.push_back (s); }
    { auto s = seq.back(); s.diff = true; seq.push_back (s); s.diff = false; s.scListen = true; seq.push_back (s); s.scListen = false; seq.push_back (s); }

    std::vector<float> outL ((size_t) n);
    for (int pos = 0; pos < n; pos += block)
    {
        const int idx = std::min ((int) seq.size() - 1, pos / (int) (kSr * 0.1));
        const int len = std::min (block, n - pos);
        float* ch[2] = { io[0].data() + pos, io[1].data() + pos };
        dsp.process (seq[(size_t) idx], ch, 2, 2, nullptr, 0, len);
        ++step;
    }
    // Diff/SC Listen sections produce different signals; checked up to the end of the oversampling and look-ahead changes
    const int checkEnd = (int) ((seq.size() - 3) * kSr * 0.1);
    std::vector<float> part (io[0].begin() + (long) (kSr / 2), io[0].begin() + checkEnd);
    worstAfterSwitch = maxSecondDiff (part, 0);
    // Level related: a change may alter the level (e.g. downward -> upward), but in the
    // transition window it must not create more curvature than the steady state before/after.
    const int segLen = (int) (kSr * 0.1);
    auto range = [&] (int from, int to) { return std::vector<float> (io[0].begin() + (long) from, io[0].begin() + (long) to); };
    float worstRatio = 0.0f;
    for (int sgi = 1; sgi < (int) seq.size() - 3; ++sgi)
    {
        const int sw = sgi * segLen;
        const float v = maxSecondDiff (range (sw - 100, sw + 3000), 0);
        const float before = maxSecondDiff (range (sw - 2000, sw - 100), 0);
        const float after = maxSecondDiff (range (sw + 3000, sw + segLen), 0);
        const float ratio = v / std::max (1e-9f, std::max (before, after));
        worstRatio = std::max (worstRatio, ratio);
        if (ratio > 1.2f)
            info ("  Wechsel " + juce::String (sgi) + " (type " + juce::String (seq[(size_t) sgi].type) + " dir " + juce::String (seq[(size_t) sgi].direction)
                  + " topo " + juce::String (seq[(size_t) sgi].topology) + " ms " + juce::String (seq[(size_t) sgi].stereoMode) + " os "
                  + juce::String (seq[(size_t) sgi].oversampling) + "): Faktor " + juce::String (ratio, 2));
    }
    info ("max. 2. Differenz: stationaer " + juce::String (baseline, 5) + ", mit " + juce::String ((int) seq.size()) + " Wechseln "
          + juce::String (worstAfterSwitch, 5) + ", schlechtester Faktor Übergang/stationär " + juce::String (worstRatio, 2));
    check (worstRatio < 1.5f, "Wechsel ohne Knackser (Typ, Direction, Topology, Stereo, Oversampling)");
    bool fin = true;
    for (auto v : io[0]) fin &= std::isfinite (v);
    check (fin, "Wechselsequenz inkl. Diff/SC Listen endlich");
}

// =============================================================================================
// Look-ahead: constant latency, transparent when idle, catches transients, inactive where it
// does not belong (Opto, Tube, internal Feed-Back), unit tests of the gain shaper itself.
static void testLookahead()
{
    section ("Lookahead");
    const int n = (int) kSr;

    // ---- LookaheadGain on its own ----
    {
        mmc::LookaheadGain la;
        la.prepare (16);
        la.setDelay (4);
        // A single -10 dB reduction must ramp in over 4 samples and arrive in full after 4 samples
        std::vector<float> outDb;
        for (int i = 0; i < 12; ++i)
            outDb.push_back (la.process (i == 4 ? -10.0f : 0.0f));
        const float expect[] = { 0, 0, 0, 0, -2, -4, -6, -8, -10, 0, 0, 0 };
        float worst = 0.0f;
        for (int i = 0; i < 12; ++i) worst = std::max (worst, std::abs (outDb[(size_t) i] - expect[i]));
        check (worst < 1e-5f, "LookaheadGain: linear fade-in, full reduction on time (error " + juce::String (worst) + ")");

        // Upward gain is only delayed, never shaped
        la.setDelay (3);
        float upWorst = 0.0f;
        for (int i = 0; i < 10; ++i)
        {
            const float o = la.process (i == 2 ? 6.0f : 0.0f);
            upWorst = std::max (upWorst, std::abs (o - (i == 5 ? 6.0f : 0.0f)));
        }
        check (upWorst < 1e-6f, "LookaheadGain: upward gain only delayed");

        // Early stop must give the same result as the brute-force definition (random input)
        la.setDelay (7);
        std::mt19937 rng (5);
        std::uniform_real_distribution<float> u (-30.0f, 6.0f);
        std::vector<float> in (400);
        for (auto& v : in) v = u (rng);
        float bfWorst = 0.0f;
        for (int t = 0; t < (int) in.size(); ++t)
        {
            const float got = la.process (in[(size_t) t]);
            const int src = t - 7;   // sample leaving the delay line now
            if (src < 0) continue;
            float deepest = 0.0f;
            for (int k = 0; k <= 7 && src + k < (int) in.size() && src + k <= t; ++k)
                deepest = std::min (deepest, std::min (in[(size_t) (src + k)], 0.0f) * (1.0f - (float) k / 8.0f));
            bfWorst = std::max (bfWorst, std::abs (got - (deepest + std::max (in[(size_t) src], 0.0f))));
        }
        check (bfWorst < 1e-4f, "LookaheadGain == brute-force ramp minimum (error " + juce::String (bfWorst) + ")");
    }

    // ---- Latency is the same for every look-ahead, model and oversampling setting ----
    {
        bool allOk = true;
        int L = 0;
        for (int t : { 0, 3 })
            for (int la = 0; la < mmc::kNumLookahead; ++la)
                for (int os = 0; os < 4; ++os)
                {
                    mmc::MultiModeCompressorDSP dsp;
                    dsp.prepare (kSr, 512);
                    L = dsp.getLatencySamples();
                    auto s = neutral();
                    s.type = t; s.lookahead = la; s.oversampling = os;
                    Buffers in { std::vector<float> ((size_t) 8000, 0.0f) };
                    in[0][1000] = 1.0f;
                    auto out = run (dsp, s, in, 1, 1);
                    int arg = 0;
                    for (int i = 0; i < 8000; ++i) if (std::abs (out[0][(size_t) i]) > std::abs (out[0][(size_t) arg])) arg = i;
                    allOk &= arg - 1000 == L;
                }
        info ("constant latency " + juce::String (L) + " samples (" + juce::String (1000.0 * L / kSr, 2) + " ms)");
        check (allOk, "Latency constant for all look-ahead / model / oversampling settings");
        check (L == 62 + (int) std::lround (mmc::kMaxLookaheadMs * 0.001 * kSr), "Latency = oversampling (62) + max look-ahead");
    }

    // ---- Transparent at 0 dB gain change: delta null test with look-ahead on ----
    for (int os : { 0, 3 })
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        auto s = neutral();
        s.lookahead = mmc::kNumLookahead - 1; s.oversampling = os; s.diff = true;
        auto a = sine (n, 1000.0f, 0.4f), b = sine (n, 63.0f, 0.3f, kSr, 1.0f);
        for (int i = 0; i < n; ++i) a[(size_t) i] += b[(size_t) i];
        auto res = run (dsp, s, Buffers { a, a }, 2, 2);
        const float r = rmsDb (res[0], n / 2, n);
        check (r < -90.0f, "Delta null test with 2 ms look-ahead < -90 dBFS (OS " + juce::String (1 << os) + "x: " + juce::String (r, 1) + " dBFS)");
    }

    // ---- Catches the first transient: burst from silence, fastest attack, peak detection ----
    auto burstOvershootDb = [&] (int type, int lookahead)
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        mmc::ParameterSnapshot s;
        s.type = type; s.threshold = -20.0f; s.ratio = 20.0f; s.knee = 0.0f;
        s.attack = 0.01f; s.release = 200.0f; s.peakRms = 0.0f; s.oversampling = 0; s.lookahead = lookahead;
        const int onset = n / 4;
        std::vector<float> x ((size_t) n, 0.0f);
        for (int i = onset; i < n; ++i)   // cosine burst: the very first sample is a full-scale peak
            x[(size_t) i] = std::cos (2.0f * juce::MathConstants<float>::pi * 1000.0f * (float) (i - onset) / (float) kSr);
        auto out = run (dsp, s, Buffers { x }, 1, 1);
        const int L = dsp.getLatencySamples();
        const float firstMs = peakDb (out[0], onset + L, onset + L + (int) (0.001 * kSr));
        const float settled = peakDb (out[0], onset + L + (int) (0.1 * kSr), onset + L + (int) (0.2 * kSr));
        return firstMs - settled;
    };
    {
        const float off = burstOvershootDb (0, 0), on = burstOvershootDb (0, mmc::kNumLookahead - 1);
        info ("Digital, attack 0.01 ms: first-transient overshoot " + juce::String (off, 1) + " dB without, "
              + juce::String (on, 1) + " dB with 2 ms look-ahead");
        // The rest (< 1.5 dB) is the detector settling within its first 2-3 samples, not the look-ahead
        check (off > 6.0f && on < 1.5f && on < off - 12.0f, "Look-ahead catches the first transient");
        const float fetOn = burstOvershootDb (2, mmc::kNumLookahead - 1), fetOff = burstOvershootDb (2, 0);
        check (fetOn < fetOff - 3.0f, "FET: look-ahead lowers the transient overshoot ("
               + juce::String (fetOff, 1) + " -> " + juce::String (fetOn, 1) + " dB)");
    }

    // ---- Inactive for Opto, Tube and internal Feed-Back: bit-identical output ----
    auto render = [&] (int type, int topology, int lookahead)
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        mmc::ParameterSnapshot s;
        s.type = type; s.topology = topology; s.threshold = -30.0f; s.ratio = 6.0f; s.lookahead = lookahead;
        return run (dsp, s, Buffers { noise (n / 2, 0.5f), noise (n / 2, 0.5f, 7) }, 2, 2);
    };
    for (auto [type, topo, name] : { std::tuple { 3, 0, "Opto" }, std::tuple { 4, 0, "Tube" }, std::tuple { 1, 1, "VCA Feed-Back" } })
        check (render (type, topo, 0) == render (type, topo, mmc::kNumLookahead - 1), juce::String (name) + ": look-ahead has no effect");
    check (render (1, 0, 0) != render (1, 0, mmc::kNumLookahead - 1), "VCA Feed-Forward: look-ahead is active");
}

// =============================================================================================
// TPT state variable filters: same responses as the RBJ reference biquads, calmer under
// block-wise coefficient jumps (automation).
namespace
{
struct RefBiquad   // direct form II transposed with the RBJ coefficients (the previous implementation),
{                  // state in double so the reference itself is not limited by float round-off at low f
    mmc::BiquadCoeffs c;
    double z1 = 0.0, z2 = 0.0;
    float process (float x)
    {
        const double y = c.b0 * x + z1;
        z1 = c.b1 * x - c.a1 * y + z2;
        z2 = c.b2 * x - c.a2 * y;
        return (float) y;
    }
};
} // namespace

static void testSvf()
{
    section ("SVF filters");
    const auto x = noise (20000, 0.5f, 11);

    struct Case { const char* name; mmc::BiquadCoeffs b; mmc::SvfCoeffs s; };
    const Case cases[] = {
        { "low shelf 80 Hz +12 dB",   mmc::BiquadCoeffs::lowShelf (kSr, 80.0, 12.0),   mmc::SvfCoeffs::lowShelf (kSr, 80.0, 12.0) },
        { "low shelf 400 Hz -24 dB",  mmc::BiquadCoeffs::lowShelf (kSr, 400.0, -24.0), mmc::SvfCoeffs::lowShelf (kSr, 400.0, -24.0) },
        { "bell 2 kHz Q 1 +12 dB",    mmc::BiquadCoeffs::peak (kSr, 2000.0, 1.0, 12.0), mmc::SvfCoeffs::peak (kSr, 2000.0, 1.0, 12.0) },
        { "bell 7 kHz Q 8 -24 dB",    mmc::BiquadCoeffs::peak (kSr, 7000.0, 8.0, -24.0), mmc::SvfCoeffs::peak (kSr, 7000.0, 8.0, -24.0) },
        { "high shelf 8 kHz +6 dB",   mmc::BiquadCoeffs::highShelf (kSr, 8000.0, 6.0), mmc::SvfCoeffs::highShelf (kSr, 8000.0, 6.0) },
        { "high shelf 1 kHz -24 dB",  mmc::BiquadCoeffs::highShelf (kSr, 1000.0, -24.0), mmc::SvfCoeffs::highShelf (kSr, 1000.0, -24.0) },
        { "high pass 80 Hz",          mmc::BiquadCoeffs::highPass (kSr, 80.0),         mmc::SvfCoeffs::highPass (kSr, 80.0) },
        { "high pass 1st order 60 Hz", mmc::BiquadCoeffs::highPass1 (kSr, 60.0),       mmc::SvfCoeffs::highPass1 (kSr, 60.0) },
    };
    for (const auto& cs : cases)
    {
        RefBiquad ref { cs.b };
        mmc::Svf svf { cs.s };
        float worst = 0.0f, peak = 1e-9f;
        for (float v : x)
        {
            const float r = ref.process (v);
            worst = std::max (worst, std::abs (r - svf.process (v)));
            peak = std::max (peak, std::abs (r));
        }
        const float relDb = mmc::linToDb (worst / peak);
        // -70 dB = at most 0.003 dB magnitude difference; what is left is float rounding of the biquad's
        // coefficients (poles very close to z = 1 at low frequencies), not a different response
        check (relDb < -70.0f, juce::String ("SVF == RBJ biquad: ") + cs.name + " (difference " + juce::String (relDb, 1) + " dB)");
    }
    for (int t = 0; t < mmc::kNumTypes; ++t)
    {
        RefBiquad ref { mmc::emphasisFor ((mmc::CompressorType) t, kSr) };
        mmc::Svf svf { mmc::emphasisSvfFor ((mmc::CompressorType) t, kSr) };
        float worst = 0.0f;
        for (float v : x) worst = std::max (worst, std::abs (ref.process (v) - svf.process (v)));
        check (worst < 1e-4f, "Model emphasis " + juce::String (t) + ": SVF matches the drawn curve (" + juce::String (worst) + ")");
    }

    // Automation stress: the bell jumps between two extreme settings every 32 samples
    {
        const auto sig = sine (48000, 1000.0f, 0.5f);
        const mmc::BiquadCoeffs bA = mmc::BiquadCoeffs::peak (kSr, 300.0, 8.0, 24.0), bB = mmc::BiquadCoeffs::peak (kSr, 9000.0, 0.3, -24.0);
        const mmc::SvfCoeffs sA = mmc::SvfCoeffs::peak (kSr, 300.0, 8.0, 24.0), sB = mmc::SvfCoeffs::peak (kSr, 9000.0, 0.3, -24.0);
        RefBiquad ref; mmc::Svf svf;
        float refPeak = 0.0f, svfPeak = 0.0f;
        for (size_t i = 0; i < sig.size(); ++i)
        {
            const bool a = (i / 32) % 2 == 0;
            ref.c = a ? bA : bB;
            svf.c = a ? sA : sB;
            refPeak = std::max (refPeak, std::abs (ref.process (sig[i])));
            svfPeak = std::max (svfPeak, std::abs (svf.process (sig[i])));
        }
        info ("automation stress, peak output: RBJ biquad " + juce::String (mmc::linToDb (refPeak), 1) + " dBFS, SVF "
              + juce::String (mmc::linToDb (svfPeak), 1) + " dBFS (input -6 dBFS)");
        check (std::isfinite (svfPeak) && svfPeak <= refPeak, "SVF stays calmer than the biquad under coefficient jumps");
    }
}

static void testRobustness()
{
    section ("Robustheit");
    const int n = (int) kSr;
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        mmc::ParameterSnapshot s;
        s.type = 4; s.direction = 2;
        auto out = run (dsp, s, Buffers { std::vector<float> ((size_t) n, 0.0f), std::vector<float> ((size_t) n, 0.0f) }, 2, 2);
        float m = 0.0f;
        for (auto v : out[0]) m = std::max (m, std::abs (v));
        check (m < 1e-6f, "Stille bleibt Stille (" + juce::String (m) + ")");
    }
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        mmc::ParameterSnapshot s;
        s.direction = 1;
        auto x = noise (n, mmc::dbToLin (-120.0f));
        auto out = run (dsp, s, Buffers { x }, 1, 1);
        bool fin = true;
        for (auto v : out[0]) fin &= std::isfinite (v);
        check (fin, "-120 dBFS Upward endlich");
    }
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        mmc::ParameterSnapshot s;
        s.type = 2; s.topology = 1; s.oversampling = 3;
        auto x = sine (n, 440.0f, 0.5f);
        x[1000] = std::numeric_limits<float>::quiet_NaN();
        x[2000] = std::numeric_limits<float>::infinity();
        auto out = run (dsp, s, Buffers { x, x }, 2, 2);
        bool fin = true;
        for (auto v : out[0]) fin &= std::isfinite (v);
        check (fin, "NaN/Inf im Eingang -> Ausgang endlich");
        check (rmsDb (out[0], n / 2, n) > -20.0f, "nach NaN wieder normaler Pegel");
    }
    {
        mmc::ParameterSnapshot s;
        s.type = 3; s.direction = 2; s.oversampling = 2; s.stereoMode = 1;
        auto x = noise (n, 0.5f, 11), y = noise (n, 0.5f, 12);
        mmc::MultiModeCompressorDSP a, b;
        a.prepare (kSr, 512);
        b.prepare (kSr, 512);
        auto oa = run (a, s, Buffers { x, y }, 2, 2, nullptr, 256);
        std::mt19937 rng (5);
        std::uniform_int_distribution<int> bs (1, 3000);
        auto ob = run (b, s, Buffers { x, y }, 2, 2, nullptr, 0, [&] { return bs (rng); });
        float worst = 0.0f;
        for (int i = 0; i < n; ++i) worst = std::max (worst, std::abs (oa[0][(size_t) i] - ob[0][(size_t) i]));
        check (worst < 1e-5f, "variable Blockgroessen (1..3000) = feste Bloecke (" + juce::String (worst) + ")");
    }
    {
        mmc::ParameterSnapshot s;
        s.type = 2; s.topology = 1; s.ratio = 20.0f; s.knee = 0.0f; s.attack = 0.01f; s.release = 1.0f;
        s.threshold = -60.0f; s.inputGain = 24.0f; s.outputTrim = 12.0f; s.autoGainEnabled = true;
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        auto out = run (dsp, s, Buffers { noise (n, 1.0f), noise (n, 1.0f, 9) }, 2, 2);
        bool ok = true;
        for (auto v : out[0]) ok &= std::isfinite (v) && std::abs (v) < 100.0f;
        check (ok, "Extremwerte (FET, Feed-Back, 0,01 ms, 20:1, +24 dB) stabil");
    }
    for (double sr : { 44100.0, 96000.0, 192000.0 })
    {
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (sr, 1024);
        mmc::ParameterSnapshot s;
        s.oversampling = 3;
        auto out = run (dsp, s, Buffers { sine ((int) sr / 2, 1000.0f, 0.5f, sr) }, 1, 1);
        bool fin = true;
        for (auto v : out[0]) fin &= std::isfinite (v);
        check (fin, "Samplerate " + juce::String (sr) + ": Latenz " + juce::String (dsp.getLatencySamples()) + " smp, endlich");
    }
}

static void testRealtime()
{
    section ("Realtime (Allokationen im Audio-Pfad)");
    mmc::MultiModeCompressorDSP dsp;
    dsp.prepare (kSr, 512);
    const int n = 2048;  // largest test block: 300 + 5 * 211 = 1355
    Buffers io { noise (n, 0.5f), noise (n, 0.5f, 2) };
    Buffers sc { noise (n, 0.5f, 3), noise (n, 0.5f, 4) };
    float* ch[2] = { io[0].data(), io[1].data() };
    const float* scp[2] = { sc[0].data(), sc[1].data() };

    long before = gAllocs.load();
    tTrack = true;
    for (int t = 0; t < 6; ++t)
        for (int os = 0; os < 4; ++os)
            for (int ms = 0; ms < 2; ++ms)
                for (int src = 0; src < 2; ++src)
                {
                    mmc::ParameterSnapshot s;
                    s.type = t; s.oversampling = os; s.stereoMode = ms; s.scSource = src; s.direction = (t + os) % 3;
                    s.topology = ms; s.autoGainEnabled = true; s.diff = (t == 2); s.lookahead = (t + os) % mmc::kNumLookahead;
                    for (int k = 0; k < 6; ++k)
                        dsp.process (s, ch, 2, 2, scp, 2, 300 + k * 211);  // incl. blocks > maxBlock (chunking)
                }
    tTrack = false;
    const long dspAllocs = gAllocs.load() - before;
    check (dspAllocs == 0, "DSP: " + juce::String (dspAllocs) + " Allokationen in process()");

    MultiModeCompressorProcessor proc;
    proc.enableAllBuses();
    proc.setPlayConfigDetails (4, 2, kSr, 512);
    proc.prepareToPlay (kSr, 512);
    juce::AudioBuffer<float> buf (4, 512);
    juce::MidiBuffer midi;
    before = gAllocs.load();
    tTrack = true;
    for (int i = 0; i < 200; ++i)
    {
        for (int c = 0; c < 4; ++c)
            for (int j = 0; j < 512; ++j) buf.setSample (c, j, 0.3f * std::sin ((float) (i * 512 + j) * 0.05f * (float) (c + 1)));
        proc.processBlock (buf, midi);
    }
    tTrack = false;
    const long procAllocs = gAllocs.load() - before;
    check (procAllocs == 0, "Prozessor: " + juce::String (procAllocs) + " Allokationen in processBlock()");
}

// Editor level: click a button in the editor -> parameter -> processor -> audio
static juce::TextButton* findButton (juce::Component& root, const juce::String& textPart)
{
    for (auto* c : root.getChildren())
    {
        if (auto* b = dynamic_cast<juce::TextButton*> (c); b != nullptr && b->getButtonText().contains (textPart))
            return b;
        if (auto* found = findButton (*c, textPart))
            return found;
    }
    return nullptr;
}

static void testEditorButtons()
{
    section ("Editor-Knoepfe (Delta, SC Listen) bis ins Audio");
    MultiModeCompressorProcessor proc;
    proc.setPlayConfigDetails (2, 2, kSr, 512);
    proc.prepareToPlay (kSr, 512);
    auto& st = proc.getState();
    auto setP = [&] (const char* pid, float v) { if (auto* p = st.getParameter (pid)) p->setValueNotifyingHost (p->convertTo0to1 (v)); };
    setP (mmc::params::id::type, 0.0f);            // Digital
    setP (mmc::params::id::oversampling, 0.0f);
    setP (mmc::params::id::threshold, -30.0f);
    setP (mmc::params::id::ratio, 8.0f);

    std::unique_ptr<juce::AudioProcessorEditor> ed (proc.createEditor());
    auto* delta = findButton (*ed, "Delta");
    auto* listen = findButton (*ed, "SC Listen");
    check (delta != nullptr && listen != nullptr, "Delta- und SC-Listen-Knopf im Editor gefunden");
    if (delta == nullptr || listen == nullptr) return;

    // Audio: 1 s sine -6 dBFS, output RMS of the second half
    auto render = [&]
    {
        const auto x = sine ((int) kSr, 1000.0f, 0.5f);
        juce::AudioBuffer<float> buf (4, 512);
        juce::MidiBuffer midi;
        std::vector<float> out;
        for (int pos = 0; pos + 512 <= (int) x.size(); pos += 512)
        {
            buf.clear();
            for (int c = 0; c < 2; ++c) buf.copyFrom (c, 0, x.data() + pos, 512);
            proc.processBlock (buf, midi);
            out.insert (out.end(), buf.getReadPointer (0), buf.getReadPointer (0) + 512);
        }
        return rmsDb (out, (int) out.size() / 2, (int) out.size());
    };
    auto click = [] (juce::Button* b)
    {
        b->triggerClick();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
    };

    const float normal = render();
    click (delta);
    const bool deltaParam = st.getRawParameterValue (mmc::params::id::diff)->load() > 0.5f;
    const float withDelta = render();
    click (delta);
    click (listen);
    const bool listenParam = st.getRawParameterValue (mmc::params::id::scListen)->load() > 0.5f;
    const float withListen = render();
    click (listen);
    info ("Ausgang normal " + juce::String (normal, 2) + " dB, Delta " + juce::String (withDelta, 2) + " dB (Param "
          + juce::String (deltaParam ? "an" : "aus") + "), SC Listen " + juce::String (withListen, 2) + " dB (Param "
          + juce::String (listenParam ? "an" : "aus") + ")");
    check (deltaParam, "Klick auf Delta setzt den Parameter");
    check (listenParam, "Klick auf SC Listen setzt den Parameter");
    check (std::abs (withDelta - normal) > 3.0f, "Delta veraendert das Audio hoerbar");
    check (std::abs (withListen - normal) > 3.0f, "SC Listen veraendert das Audio hoerbar");

    // Delta with auto gain: must be as loud as without (delta is taken before auto gain)
    {
        const auto x = sine ((int) kSr * 2, 1000.0f, 0.5f);
        auto deltaLevel = [&] (bool ag)
        {
            auto p = neutral();
            p.ratio = 8.0f; p.threshold = -30.0f; p.diff = true; p.autoGainEnabled = ag;
            mmc::MultiModeCompressorDSP dsp;
            dsp.prepare (kSr, 512);
            const auto out = run (dsp, p, Buffers { x, x }, 2, 2);
            return rmsDb (out[0], (int) kSr, (int) kSr * 2);
        };
        const float dOff = deltaLevel (false), dOn = deltaLevel (true);
        info ("Delta ohne Auto-Gain " + juce::String (dOff, 2) + " dB, mit Auto-Gain " + juce::String (dOn, 2) + " dB");
        check (std::abs (dOn - dOff) < 0.1f && dOff > -20.0f, "Delta ist mit Auto-Gain genauso hoerbar");
    }

    // SC Listen with M/S, target SIDE: only the side is heard, mid stays silent
    {
        const int n = (int) kSr;
        const auto m = sine (n, 220.0f, 0.5f), sd = sine (n, 330.0f, 0.1f);
        std::vector<float> l ((size_t) n), r ((size_t) n);
        for (size_t i = 0; i < (size_t) n; ++i) { l[i] = m[i] + sd[i]; r[i] = m[i] - sd[i]; }
        auto p = neutral();
        p.ratio = 4.0f; p.stereoMode = 1; p.msTarget = 2; p.scListen = true; p.ellipticalFreq = 20.0f;
        mmc::MultiModeCompressorDSP dsp;
        dsp.prepare (kSr, 512);
        const auto out = run (dsp, p, Buffers { l, r }, 2, 2);
        std::vector<float> om ((size_t) n), os ((size_t) n);
        for (size_t i = 0; i < (size_t) n; ++i) { om[i] = 0.5f * (out[0][i] + out[1][i]); os[i] = 0.5f * (out[0][i] - out[1][i]); }
        const float midDb = rmsDb (om, n / 2, n), sideDb = rmsDb (os, n / 2, n);
        info ("SC Listen M/S Ziel SIDE: Mid " + juce::String (midDb, 1) + " dB, Side " + juce::String (sideDb, 1) + " dB");
        check (midDb < -90.0f && sideDb > -25.0f, "SC Listen bei Ziel SIDE spielt nur die Side");
    }
}

// ---------------------------------------------------------------------------------------------
// Processor level with a real sidechain bus (4 input channels: main L/R + SC L/R)
struct ProcRig
{
    MultiModeCompressorProcessor proc;
    juce::MidiBuffer midi;
    int latency = 0;

    explicit ProcRig (bool scBusEnabled = true)
    {
        if (auto* b = proc.getBus (true, 1)) b->enable (scBusEnabled);
        proc.setRateAndBufferSizeDetails (kSr, 512);
        proc.prepareToPlay (kSr, 512);
        latency = proc.getLatencySamples();
    }
    void set (const char* pid, float v)
    {
        if (auto* p = proc.getState().getParameter (pid)) p->setValueNotifyingHost (p->convertTo0to1 (v));
    }
    // main/sc: 2 channels each (sc may be empty). Returns output L/R.
    Buffers render (const Buffers& main, const Buffers& sc, std::vector<float>* agDb = nullptr)
    {
        const int n = (int) main[0].size() / 512 * 512;   // full blocks only (the rest stays silent)
        Buffers out (2, std::vector<float> (main[0].size(), 0.0f));
        juce::AudioBuffer<float> buf (proc.getTotalNumInputChannels(), 512);
        for (int pos = 0; pos + 512 <= n; pos += 512)
        {
            buf.clear();
            for (int c = 0; c < 2; ++c) buf.copyFrom (c, 0, main[(size_t) c].data() + pos, 512);
            if (! sc.empty() && buf.getNumChannels() >= 4)
                for (int c = 0; c < 2; ++c) buf.copyFrom (2 + c, 0, sc[(size_t) c].data() + pos, 512);
            proc.processBlock (buf, midi);
            for (int c = 0; c < 2; ++c) std::copy (buf.getReadPointer (c), buf.getReadPointer (c) + 512, out[(size_t) c].data() + pos);
            if (agDb != nullptr) agDb->push_back (proc.getMeters().autoGainDb.load());
        }
        return out;
    }
};

static void testAutoGainVerify()
{
    section ("Auto-Gain Verifikation (Prozessor)");
    const int n = 512 * 375;   // about 4 s, full 512-sample blocks
    using namespace mmc::params;
    auto base = [] (ProcRig& r)
    {
        r.set (id::type, 0.0f); r.set (id::oversampling, 0.0f); r.set (id::knee, 0.0f); r.set (id::attack, 5.0f); r.set (id::release, 80.0f);
    };

    // 1) Level matching per speed: -6 dBFS sine, thr -20, 4:1 -> about 10 dB GR -> auto gain compensates
    const auto x = sine (n, 1000.0f, 0.5f);
    const float inDb = rmsDb (x, n * 3 / 4, n);
    float lvl[3], early[3];
    for (int sp = 0; sp < 3; ++sp)
    {
        ProcRig r;
        base (r); r.set (id::threshold, -20.0f); r.set (id::ratio, 4.0f); r.set (id::autoGainEnabled, 1.0f); r.set (id::autoGainSpeed, (float) sp);
        const auto out = r.render ({ x, x }, {});
        lvl[sp] = rmsDb (out[0], n * 3 / 4, n) - inDb;
        early[sp] = rmsDb (out[0], (int) (0.25 * kSr), (int) (0.35 * kSr)) - inDb;  // after 250-350 ms
    }
    ProcRig off; base (off); off.set (id::threshold, -20.0f); off.set (id::ratio, 4.0f);
    const auto outOff = off.render ({ x, x }, {});
    const float grOff = rmsDb (outOff[0], n * 3 / 4, n) - inDb;
    info ("ohne Auto-Gain " + juce::String (grOff, 2) + " dB; mit Auto-Gain Fast/Med/Slow (eingeschwungen): " + juce::String (lvl[0], 2) + " / "
          + juce::String (lvl[1], 2) + " / " + juce::String (lvl[2], 2) + " dB; nach 300 ms: " + juce::String (early[0], 1) + " / "
          + juce::String (early[1], 1) + " / " + juce::String (early[2], 1) + " dB");
    check (grOff < -8.0f, "ohne Auto-Gain wird hoerbar komprimiert");
    check (std::abs (lvl[0]) < 0.3f && std::abs (lvl[1]) < 0.3f, "Auto-Gain Fast/Med gleicht auf Eingangspegel an (+-0.3 dB)");
    check (std::abs (lvl[2]) < 1.0f, "Auto-Gain Slow gleicht nach 3 s an (+-1 dB)");
    check (std::abs (early[0]) < std::abs (early[1]) && std::abs (early[1]) < std::abs (early[2]), "Fast reagiert schneller als Med, Med schneller als Slow");

    // 2) Upper limit +18 dB: -6 dBFS, thr -50, 20:1 -> about 42 dB GR
    {
        ProcRig r; base (r); r.set (id::threshold, -50.0f); r.set (id::ratio, 20.0f); r.set (id::autoGainEnabled, 1.0f); r.set (id::autoGainSpeed, 0.0f);
        std::vector<float> ag;
        r.render ({ x, x }, {}, &ag);
        info ("Auto-Gain bei sehr starker Kompression: " + juce::String (ag.back(), 2) + " dB");
        check (std::abs (ag.back() - 18.0f) < 0.1f, "Auto-Gain begrenzt auf +18 dB");
    }
    // 3) Lower limit -12 dB: upward strongly boosts a quiet sine -> auto gain cuts, max -12 dB
    {
        const auto q = sine (n, 1000.0f, 0.01f);
        ProcRig r; base (r);
        r.set (id::direction, 1.0f); r.set (id::threshold, -10.0f); r.set (id::upwardRatio, 20.0f); r.set (id::upwardFloor, -80.0f);
        r.set (id::autoGainEnabled, 1.0f); r.set (id::autoGainSpeed, 0.0f);
        std::vector<float> ag;
        const auto out = r.render ({ q, q }, {}, &ag);
        info ("Auto-Gain bei Upward (+18 dB angehoben): " + juce::String (ag.back(), 2) + " dB, Ausgang "
              + juce::String (rmsDb (out[0], n * 3 / 4, n) - rmsDb (q, n * 3 / 4, n), 2) + " dB ggue. Eingang");
        check (std::abs (ag.back() + 12.0f) < 0.1f, "Auto-Gain senkt bei Upward ab, begrenzt auf -12 dB");
    }
    // 4) Freeze below -50 dBFS: loud first (gain settles), then very quiet -> gain stays put
    {
        auto y = x;
        for (int i = n / 2; i < n; ++i) y[(size_t) i] *= 0.0003f;   // about -76 dBFS
        ProcRig r; base (r); r.set (id::threshold, -20.0f); r.set (id::ratio, 4.0f); r.set (id::autoGainEnabled, 1.0f); r.set (id::autoGainSpeed, 0.0f);
        std::vector<float> ag;
        r.render ({ y, y }, {}, &ag);
        const float atSwitch = ag[(size_t) (ag.size() / 2 - 1)], atEnd = ag.back();
        info ("Freeze: Auto-Gain vor der Stille " + juce::String (atSwitch, 2) + " dB, am Ende " + juce::String (atEnd, 2) + " dB, frozen = "
              + juce::String (r.proc.getMeters().autoGainFrozen.load() ? "ja" : "nein"));
        check (r.proc.getMeters().autoGainFrozen.load() && std::abs (atEnd - atSwitch) < 1.0f, "Auto-Gain friert in der Stille ein (kein Hochregeln)");
    }
    // 5) Dry/wet 50 % + auto gain: output stays close to the input level
    {
        ProcRig r; base (r); r.set (id::threshold, -20.0f); r.set (id::ratio, 4.0f); r.set (id::autoGainEnabled, 1.0f); r.set (id::autoGainSpeed, 0.0f);
        r.set (id::dryWet, 50.0f);
        const auto out = r.render ({ x, x }, {});
        const float d = rmsDb (out[0], n * 3 / 4, n) - inDb;
        info ("Dry/Wet 50 % + Auto-Gain: " + juce::String (d, 2) + " dB");
        check (std::abs (d) < 0.5f, "Dry/Wet 50 % + Auto-Gain: Pegel bleibt (+-0.5 dB)");
    }
}

static void testExternalSidechainVerify()
{
    section ("Externe Sidechain + SC Listen (Prozessor mit SC-Bus)");
    using namespace mmc::params;
    const int n = 512 * 187;   // about 2 s, full 512-sample blocks
    const auto mainSig = sine (n, 1000.0f, 0.0316f);  // about -33 dBFS RMS: below the threshold
    const auto scSig = sine (n, 100.0f, 0.5f);        // loud SC (e.g. kick)
    const std::vector<float> zero ((size_t) n, 0.0f);
    auto base = [] (ProcRig& r)
    {
        r.set (id::type, 0.0f); r.set (id::oversampling, 0.0f); r.set (id::threshold, -24.0f); r.set (id::ratio, 8.0f); r.set (id::knee, 0.0f);
        r.set (id::scSource, 1.0f);
    };
    const float inDb = rmsDb (mainSig, n / 2, n);

    {
        ProcRig r; base (r);
        check (r.proc.getTotalNumInputChannels() == 4, "Sidechain-Bus aktiv (4 Eingangskanaele)");
        const auto out = r.render ({ mainSig, mainSig }, { scSig, scSig });
        const float d = rmsDb (out[0], n / 2, n) - inDb;
        info ("laute externe SC: Main " + juce::String (d, 2) + " dB");
        check (d < -10.0f, "Externe SC regelt das Main-Signal (Ducking)");
        check (! r.proc.getMeters().sidechainMissing.load(), "keine Fehlermeldung bei vorhandener SC");
    }
    {
        ProcRig r; base (r); r.set (id::scSource, 0.0f);
        const auto out = r.render ({ mainSig, mainSig }, { scSig, scSig });
        check (std::abs (rmsDb (out[0], n / 2, n) - inDb) < 0.1f, "Intern: SC-Bus wird ignoriert");
    }
    {
        ProcRig r; base (r); r.set (id::scListen, 1.0f);
        const auto out = r.render ({ mainSig, mainSig }, { scSig, scSig });
        // the output must be the SC signal delayed by the latency
        double err = 0.0, ref = 0.0;
        for (int i = n / 2; i < n; ++i)
        {
            const float e = out[0][(size_t) i] - scSig[(size_t) (i - r.latency)];
            err += (double) e * e; ref += (double) scSig[(size_t) i] * scSig[(size_t) i];
        }
        const float resDb = (float) (10.0 * std::log10 ((err + 1e-30) / ref));
        info ("SC Listen extern: Pegel " + juce::String (rmsDb (out[0], n / 2, n), 2) + " dB (SC " + juce::String (rmsDb (scSig, n / 2, n), 2)
              + "), Abweichung zur latenzverschobenen SC " + juce::String (resDb, 1) + " dB");
        check (resDb < -60.0f, "SC Listen extern spielt die SC, latenzrichtig zum Rest");
    }
    {
        // M/S + external stereo SC, target SIDE: SC Listen plays only the side of the SC
        std::vector<float> scL ((size_t) n), scR ((size_t) n);
        const auto scSide = sine (n, 300.0f, 0.2f);
        for (size_t i = 0; i < (size_t) n; ++i) { scL[i] = scSig[i] + scSide[i]; scR[i] = scSig[i] - scSide[i]; }
        ProcRig r; base (r); r.set (id::stereoMode, 1.0f); r.set (id::msTarget, 2.0f); r.set (id::scListen, 1.0f); r.set (id::ellipticalFreq, 20.0f);
        const auto out = r.render ({ mainSig, mainSig }, { scL, scR });
        std::vector<float> om ((size_t) n), os ((size_t) n);
        for (size_t i = 0; i < (size_t) n; ++i) { om[i] = 0.5f * (out[0][i] + out[1][i]); os[i] = 0.5f * (out[0][i] - out[1][i]); }
        info ("SC Listen extern M/S Ziel SIDE: Mid " + juce::String (rmsDb (om, n / 2, n), 1) + " dB, Side " + juce::String (rmsDb (os, n / 2, n), 1) + " dB");
        check (rmsDb (om, n / 2, n) < -90.0f && rmsDb (os, n / 2, n) > -20.0f, "SC Listen extern bei M/S: nur der Side-Anteil der SC");
    }
    {
        // SC bus present but silent (in Bitwig: nothing routed): no compression, but a notice
        ProcRig r; base (r);
        const auto out = r.render ({ mainSig, mainSig }, { zero, zero });
        info ("stumme externe SC: Main " + juce::String (rmsDb (out[0], n / 2, n) - inDb, 2) + " dB, Hinweis = "
              + juce::String (r.proc.getMeters().sidechainSilent.load() ? "ja" : "nein"));
        check (r.proc.getMeters().sidechainSilent.load(), "stumme externe SC wird angezeigt");
    }
    {
        // SC bus disabled: internal control as fallback + notice
        ProcRig r (false); base (r);
        const auto loud = sine (n, 1000.0f, 0.5f);
        const auto out = r.render ({ loud, loud }, {});
        info ("SC-Bus aus: Main " + juce::String (rmsDb (out[0], n / 2, n) - rmsDb (loud, n / 2, n), 2) + " dB, fehlt = "
              + juce::String (r.proc.getMeters().sidechainMissing.load() ? "ja" : "nein"));
        check (r.proc.getMeters().sidechainMissing.load(), "fehlender SC-Bus wird angezeigt");
        check (rmsDb (out[0], n / 2, n) - rmsDb (loud, n / 2, n) < -8.0f, "fehlender SC-Bus: interne Regelung als Ersatz");
    }
}

static void testProcessorState()
{
    section ("Prozessor, Parameter, State");
    MultiModeCompressorProcessor a;
    auto& st = a.getState();
    check (a.getParameters().size() == 33, "genau 33 Parameter (" + juce::String (a.getParameters().size()) + ")");
    bool allIds = true;
    for (auto* pid : mmc::params::kAllIds) allIds &= st.getParameter (pid) != nullptr;
    check (allIds, "alle 33 IDs vorhanden");

    // Defaults according to section 12
    const auto def = mmc::ParameterSnapshot {};
    mmc::params::ParameterReader rd;
    rd.bind (st);
    const auto s = rd.read();
    auto near = [] (float a, float b) { return std::abs (a - b) <= 1e-4f * std::max (1.0f, std::abs (b)); };
    const std::pair<const char*, bool> defaults[] = {
        { "type", s.type == def.type }, { "direction", s.direction == def.direction }, { "topology", s.topology == def.topology },
        { "stereoMode", s.stereoMode == def.stereoMode }, { "oversampling", s.oversampling == def.oversampling },
        { "scSource", s.scSource == def.scSource }, { "autoGainSpeed", s.autoGainSpeed == def.autoGainSpeed },
        { "bools", ! s.scListen && ! s.diff && ! s.autoGainEnabled },
        { "ellipticalFreq", near (s.ellipticalFreq, 80.0f) }, { "threshold", near (s.threshold, -18.0f) },
        { "ratio", near (s.ratio, 4.0f) }, { "knee", near (s.knee, 6.0f) }, { "attack", near (s.attack, 5.0f) },
        { "release", near (s.release, 80.0f) }, { "peakRms", near (s.peakRms, 0.3f) }, { "channelLink", near (s.channelLink, 1.0f) },
        { "upwardFloor", near (s.upwardFloor, -60.0f) }, { "inputGain", near (s.inputGain, 0.0f) }, { "outputTrim", near (s.outputTrim, 0.0f) },
        { "dryWet", near (s.dryWet, 1.0f) }, { "eqLowFreq", near (s.eqLowFreq, 80.0f) }, { "eqLowGain", near (s.eqLowGain, 0.0f) },
        { "eqMidFreq", near (s.eqMidFreq, 2000.0f) }, { "eqMidQ", near (s.eqMidQ, 1.0f) }, { "eqMidGain", near (s.eqMidGain, 0.0f) },
        { "eqHighFreq", near (s.eqHighFreq, 8000.0f) }, { "eqHighGain", near (s.eqHighGain, 0.0f) },
        { "upwardRatio", near (s.upwardRatio, 2.0f) }, { "msTarget", s.msTarget == 0 }, { "sideThreshold", near (s.sideThreshold, 0.0f) },
        { "lookahead", s.lookahead == 0 }
    };
    for (const auto& [name, ok] : defaults)
        check (ok, juce::String ("Default ") + name + " entspricht der Spezifikation");

    // Roundtrip
    std::mt19937 rng (21);
    std::uniform_real_distribution<float> u (0.0f, 1.0f);
    // Snap random values to the parameter grid (bool/choice only store discrete values)
    for (auto* p : a.getParameters())
        if (auto* rp = dynamic_cast<juce::RangedAudioParameter*> (p))
            rp->setValueNotifyingHost (rp->convertTo0to1 (rp->convertFrom0to1 (u (rng))));
    juce::MemoryBlock mb;
    a.getStateInformation (mb);
    MultiModeCompressorProcessor b;
    b.setStateInformation (mb.getData(), (int) mb.getSize());
    float worst = 0.0f;
    for (int i = 0; i < a.getParameters().size(); ++i)
    {
        const float d = std::abs (a.getParameters()[i]->getValue() - b.getParameters()[i]->getValue());
        if (d > 1e-6f)
            info ("  Roundtrip-Abweichung " + a.getParameters()[i]->getName (64) + ": " + juce::String (a.getParameters()[i]->getValue())
                  + " -> " + juce::String (b.getParameters()[i]->getValue()));
        worst = std::max (worst, d);
    }
    check (worst < 1e-6f, "State Save/Load Roundtrip (" + juce::String (worst) + ")");

    // A project saved before the look-ahead existed has no "lookahead" entry: it must load as Off
    {
        MultiModeCompressorProcessor old;
        old.getState().getParameter (mmc::params::id::lookahead)->setValueNotifyingHost (1.0f);
        old.getState().getParameter (mmc::params::id::ratio)->setValueNotifyingHost (0.9f);
        juce::MemoryBlock saved;
        old.getStateInformation (saved);
        auto xml = juce::AudioProcessor::getXmlFromBinary (saved.getData(), (int) saved.getSize());
        if (auto* e = xml->getChildByAttribute ("id", mmc::params::id::lookahead))
            xml->removeChildElement (e, true);
        juce::MemoryBlock legacy;
        juce::AudioProcessor::copyXmlToBinary (*xml, legacy);

        MultiModeCompressorProcessor fresh;
        fresh.setStateInformation (legacy.getData(), (int) legacy.getSize());
        mmc::params::ParameterReader fr;
        fr.bind (fresh.getState());
        const auto fs = fr.read();
        check (fs.lookahead == 0 && std::abs (fresh.getState().getParameter (mmc::params::id::ratio)->getValue() - 0.9f) < 1e-3f,
               "Legacy state without look-ahead loads with look-ahead Off, other values kept");
    }

    // Presets
    for (const auto& p : mmc::presets::factory())
    {
        mmc::presets::applyFactory (st, p);
        const auto r = rd.read();
        bool ok = true;
        for (const auto& pv : p.values)
        {
            auto* prm = st.getParameter (pv.id);
            const float got = prm->convertFrom0to1 (prm->getValue());
            ok &= std::abs (got - pv.value) < 0.01f * std::max (1.0f, std::abs (pv.value));
        }
        check (ok && std::isfinite (r.threshold), juce::String ("Preset \"") + p.name + "\" wird korrekt gesetzt");
    }

    // Buses
    juce::AudioProcessor::BusesLayout lay;
    lay.inputBuses.add (juce::AudioChannelSet::mono());
    lay.inputBuses.add (juce::AudioChannelSet::disabled());
    lay.outputBuses.add (juce::AudioChannelSet::stereo());
    check (a.checkBusesLayoutSupported (lay), "Mono->Stereo ohne SC erlaubt");
    lay.inputBuses.getReference (0) = juce::AudioChannelSet::create5point1();
    check (! a.checkBusesLayoutSupported (lay), "5.1 abgelehnt");
}

static void bench()
{
    section ("CPU");
    for (int os = 0; os < 4; ++os)
        for (int t : { 0, 2, 4 })
        {
            mmc::MultiModeCompressorDSP dsp;
            dsp.prepare (kSr, 512);
            mmc::ParameterSnapshot s;
            s.type = t; s.oversampling = os; s.stereoMode = 1; s.autoGainEnabled = true;
            const int secs = 10, n = (int) kSr * secs;
            Buffers io { noise (n, 0.5f), noise (n, 0.5f, 2) };
            const auto t0 = juce::Time::getHighResolutionTicks();
            run (dsp, s, io, 2, 2, nullptr, 512);
            const double el = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t0);
            info ("OS " + juce::String (1 << os) + "x, Typ " + juce::String (t) + ": " + juce::String (100.0 * el / secs, 2)
                  + " % eines Kerns (Stereo, 48 kHz)");
        }
}

static bool gSnapshotMsSideUp = false;
static int snapshot (const juce::String& path, int typeIndex)
{
    juce::ScopedJuceInitialiser_GUI gui;
    auto proc = std::make_unique<MultiModeCompressorProcessor>();
    proc->setPlayConfigDetails (2, 2, kSr, 512);
    proc->prepareToPlay (kSr, 512);
    if (typeIndex >= 0)
    {
        const auto& list = mmc::presets::factory();
        mmc::presets::applyFactory (proc->getState(), list[(size_t) std::min (typeIndex, (int) list.size() - 1)]);
        proc->currentPresetName = list[(size_t) std::min (typeIndex, (int) list.size() - 1)].name;
    }
    // Extra argument "--ms-side-up": M/S, target SIDE, direction UP (view as in the Bitwig test)
    if (gSnapshotMsSideUp)
    {
        auto& st = proc->getState();
        for (auto [pid, val] : { std::pair<const char*, float> { mmc::params::id::stereoMode, 1.0f }, { mmc::params::id::msTarget, 2.0f },
                                 { mmc::params::id::direction, 1.0f }, { mmc::params::id::upwardRatio, 3.0f } })
            if (auto* p = st.getParameter (pid)) p->setValueNotifyingHost (p->convertTo0to1 (val));
    }
    std::unique_ptr<juce::AudioProcessorEditor> ed (proc->createEditor());

    // some program material: drum-like impulses + bass
    juce::AudioBuffer<float> buf (4, 512);
    juce::MidiBuffer midi;
    std::mt19937 rng (1);
    std::uniform_real_distribution<float> u (-1.0f, 1.0f);
    float env = 0.0f;
    for (int blk = 0; blk < 2 * 94; ++blk)
    {
        for (int j = 0; j < 512; ++j)
        {
            const int i = blk * 512 + j;
            if (i % 12000 == 0) env = 1.0f;
            env *= 0.9995f;
            const float v = 0.6f * env * u (rng) + 0.25f * std::sin ((float) i * 0.0105f);
            buf.setSample (0, j, v);
            buf.setSample (1, j, v * 0.9f);
        }
        proc->processBlock (buf, midi);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (3);
    }
    juce::MessageManager::getInstance()->runDispatchLoopUntil (200);

    const auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
    juce::File f (path);
    f.deleteFile();
    juce::FileOutputStream os (f);
    juce::PNGImageFormat png;
    const bool ok = os.openedOk() && png.writeImageToStream (img, os);
    std::printf ("Snapshot %s: %s\n", path.toRawUTF8(), ok ? "OK" : "FEHLER");
    ed.reset();
    return ok ? 0 : 1;
}

int main (int argc, char** argv)
{
    std::setvbuf (stdout, nullptr, _IONBF, 0);
    juce::StringArray args;
    for (int i = 1; i < argc; ++i) args.add (argv[i]);

    if (args.contains ("--snapshot"))
    {
        const int i = args.indexOf ("--snapshot");
        const int preset = args.size() > i + 2 ? args[i + 2].getIntValue() : -1;
        gSnapshotMsSideUp = args.contains ("--ms-side-up");
        return snapshot (args[i + 1], preset);
    }

    juce::ScopedJuceInitialiser_GUI gui;
    if (args.contains ("--bench")) { bench(); return 0; }
    if (args.contains ("--msdiag")) { msDiag(); return 0; }
    if (args.contains ("--msdiag2")) { msDiag2(); return 0; }
    if (args.contains ("--userdiag")) { userDiag(); return 0; }
    testGainComputer();
    testSoftKneeC1();
    testDetector();
    testStereoAndSaturation();
    testLatencyNullMix();
    testChannelsAndLevels();
    testSidechain();
    testMidSideTarget();
    testTransitions();
    testLookahead();
    testSvf();
    testRobustness();
    testRealtime();
    testProcessorState();
    testEditorButtons();
    testAutoGainVerify();
    testExternalSidechainVerify();

    std::printf ("\n==== %d bestanden, %d fehlgeschlagen ====\n", gPass, gFail);
    std::printf (gFail == 0 ? "ALL TESTS PASSED\n" : "TESTS FAILED\n");
    return gFail == 0 ? 0 : 1;
}
