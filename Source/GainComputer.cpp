#include "GainComputer.h"

namespace mmc::gain
{
namespace
{
inline float clampRatio (float r) noexcept { return std::clamp (sanitize (r, kMinRatio), kMinRatio, kMaxRatio); }
inline float clampKnee (float k) noexcept  { return std::clamp (sanitize (k, 0.0f), 0.0f, kMaxKneeDb); }
inline float clampInput (float db) noexcept { return std::clamp (sanitize (db, kMinDb), kMinDb, kMaxDb); }
} // namespace

float softKneeGain (float x, float ratio, float kneeDb, bool upward) noexcept
{
    ratio  = clampRatio (ratio);
    kneeDb = clampKnee (kneeDb);
    x      = std::clamp (sanitize (x, 0.0f), -2.0f * kMaxDb, 2.0f * kMaxDb);

    const float H = kneeDb * 0.5f;
    const float m = upward ? (1.0f - 1.0f / ratio)   // >= 0
                           : (1.0f / ratio - 1.0f);  // <= 0

    // Spiegelung um den Threshold. Hinweis: Im Bauplan-Listing steht der Hard-Knee-Zweig
    // vor der Spiegelung; für upward liefert m*x dort ein negatives Vorzeichen. Hier wird
    // zuerst gespiegelt, damit Hard-Knee exakt dem Grenzfall K->0 der Soft-Knee entspricht
    // (Pflichtprüfung 4.1: "K = 0 entspricht exakt Hard-Knee", "korrekte Vorzeichen").
    if (upward)
        x = -x;

    if (kneeDb <= kEpsilonKnee)
        return x > 0.0f ? m * x : 0.0f;

    if (x <= -H) return 0.0f;
    if (x >= H)  return m * x;

    const float d = x + H;
    return m * d * d / (2.0f * kneeDb);
}

float downwardGainDb (float inputDb, float thresholdDb, float ratio, float kneeDb) noexcept
{
    const float x = clampInput (inputDb) - sanitize (thresholdDb, -18.0f);
    return std::min (softKneeGain (x, ratio, kneeDb, false), 0.0f);
}

float upwardGainDb (float inputDb, float thresholdDb, float ratio, float kneeDb, float floorDb) noexcept
{
    // Floor wird vor der Kennlinienberechnung angewendet (3.3, 4.1)
    const float effectiveInputDb = std::max (clampInput (inputDb), sanitize (floorDb, -60.0f));
    const float x = effectiveInputDb - sanitize (thresholdDb, -18.0f);
    return std::clamp (softKneeGain (x, ratio, kneeDb, true), 0.0f, kMaxUpwardGain);
}

float computeGainDb (float inputDb, const CurveParams& p) noexcept
{
    switch (p.direction)
    {
        case Direction::Down:
            return downwardGainDb (inputDb, p.thresholdDb, p.ratio, p.kneeDb);
        case Direction::Up:
            return upwardGainDb (inputDb, p.thresholdDb, p.upwardRatio > 0.0f ? p.upwardRatio : p.ratio, p.kneeDb, p.upwardFloorDb);
        case Direction::Dual:
        default:
            // Beide Zweige sind am Threshold exakt 0 und einzeln C¹-stetig, die Summe also auch.
            // Downward nutzt ratio, Upward die eigene upwardRatio (Regler "Upward" im Dual-Modus).
            return downwardGainDb (inputDb, p.thresholdDb, p.ratio, p.kneeDb)
                 + upwardGainDb (inputDb, p.thresholdDb, p.upwardRatio > 0.0f ? p.upwardRatio : p.ratio, p.kneeDb, p.upwardFloorDb);
    }
}
} // namespace mmc::gain
