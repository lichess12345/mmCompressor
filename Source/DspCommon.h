#pragma once
// Gemeinsame DSP-Konventionen (Bauplan v3.4, Abschnitt 3.1).
// Pegel, Threshold und Gain-Änderungen werden intern in dB geführt:
// negativer Gain = Absenkung, positiver Gain = Anhebung.

#include <algorithm>
#include <cmath>

namespace mmc
{
// ---- Verbindliche numerische Konstanten (v3.4) ----
constexpr float kMinDb         = -160.0f;  // Untergrenze für log10
constexpr float kMinLinear     = 1.0e-8f;  // ≈ -160 dB
constexpr float kMinTimeMs     = 0.01f;    // kürzeste Attack
constexpr float kEpsilonKnee   = 1.0e-6f;
constexpr float kMaxUpwardGain = 18.0f;
constexpr float kMinRatio      = 1.0f;
constexpr float kMaxRatio      = 20.0f;

// ---- Weitere Konstanten dieser Implementierung ----
constexpr float kMaxDb                  = 120.0f; // obere Klemme (Inf-Schutz)
constexpr float kMaxKneeDb              = 48.0f;  // effektive Knee-Breite nach Modell-Mapping
constexpr float kRmsTimeMs              = 10.0f;  // RMS-Zeitkonstante (5.1)
constexpr float kFeedbackMaxStepDb48k   = 1.0f;   // Feed-Back-Stabilitätslimit: dB pro Sample bei 48 kHz
constexpr float kAutoGainMaxBoostDb     = 18.0f;
constexpr float kAutoGainMaxCutDb       = -12.0f;
constexpr float kAutoGainFreezeDb       = -50.0f;
constexpr float kTransitionMs           = 10.0f;  // Crossfade diskreter Wechsel (5–20 ms)
constexpr float kOversamplingFadeMs     = 12.0f;  // Crossfade Oversampling-Wechsel (8–16 ms)
constexpr float kFlagFadeMs             = 10.0f;  // Diff / SC Listen / Auto-Gain an/aus
constexpr float kParamSmoothMs          = 20.0f;  // kontinuierliche Parameter
constexpr int   kMaxChannels            = 2;

// Look-ahead choices (ms), index = parameter value. The largest one is always part of the
// constant latency, so switching never changes what the host has to compensate.
constexpr float kLookaheadMs[]          = { 0.0f, 0.5f, 1.0f, 2.0f };
constexpr int   kNumLookahead           = 4;
constexpr float kMaxLookaheadMs         = kLookaheadMs[kNumLookahead - 1];

enum class CompressorType : int { Digital = 0, VCA, FET, Opto, Tube, PWM };
enum class Direction      : int { Down = 0, Up, Dual };
enum class Topology       : int { FeedForward = 0, FeedBack };
enum class StereoMode     : int { Classic = 0, MS };
enum class ScSource       : int { Internal = 0, External };
enum class AutoGainSpeed  : int { Fast = 0, Med, Slow };

constexpr int kNumTypes = 6;

inline float sanitize (float v, float fallback = 0.0f) noexcept
{
    return std::isfinite (v) ? v : fallback;
}

// Linear -> dB, abgesichert gegen 0, NaN und Inf.
inline float linToDb (float linear) noexcept
{
    const float a = std::abs (linear);
    if (std::isnan (a) || a <= kMinLinear) return kMinDb;
    if (std::isinf (a))                    return kMaxDb;
    return std::clamp (20.0f * std::log10 (a), kMinDb, kMaxDb);
}

// dB -> Linear. NaN wird neutral (0 dB) behandelt, Inf geklemmt.
inline float dbToLin (float db) noexcept
{
    if (std::isnan (db)) return 1.0f;
    db = std::clamp (db, kMinDb, kMaxDb);
    return std::pow (10.0f, db / 20.0f);
}

// Zeitkoeffizient einer One-Pole-Glättung (5.2): y = c*y + (1-c)*x
inline float makeCoeff (float timeMs, float sampleRate) noexcept
{
    const float t  = std::max (sanitize (timeMs, kMinTimeMs), kMinTimeMs) * 0.001f;
    const float sr = std::max (sanitize (sampleRate, 48000.0f), 1.0f);
    return std::exp (-1.0f / (t * sr));
}

inline float lerp (float a, float b, float t) noexcept { return a + t * (b - a); }

inline float flushDenormal (float x) noexcept { return std::abs (x) < 1.0e-20f ? 0.0f : x; }

// Gemischte Größe in [0,1] aus einem logarithmischen Bereich (für Modellprofile)
inline float logNorm (float v, float lo, float hi) noexcept
{
    v = std::clamp (sanitize (v, lo), lo, hi);
    return std::log (v / lo) / std::log (hi / lo);
}
} // namespace mmc
