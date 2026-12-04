#pragma once
// Gain-Computer: Downward, Upward, Dual mit C¹-stetigem Soft-Knee (Bauplan v3.4, 3–4).
// Alle Funktionen sind zustandslose, reine Funktionen (pure functions).

#include "DspCommon.h"

namespace mmc::gain
{
struct CurveParams
{
    float thresholdDb   = -18.0f;
    float ratio         = 4.0f;
    float kneeDb        = 6.0f;   // effektive Knee-Breite (nach Modell-Mapping)
    float upwardFloorDb = -60.0f;
    Direction direction = Direction::Down;
    float upwardRatio   = 0.0f;   // Up und Dual: Ratio des Upward-Zweigs; <= 0 = wie ratio
};

// x = Pegel relativ zum Threshold (dB). Liefert Gain-Änderung in dB.
// Downward: <= 0, Upward: >= 0 (vor der +18-dB-Klemme).
float softKneeGain (float x, float ratio, float kneeDb, bool upward) noexcept;

float downwardGainDb (float inputDb, float thresholdDb, float ratio, float kneeDb) noexcept;
float upwardGainDb (float inputDb, float thresholdDb, float ratio, float kneeDb, float floorDb) noexcept;

// Gesamte Gain-Änderung je nach Richtung (Down / Up / Dual)
float computeGainDb (float inputDb, const CurveParams& p) noexcept;

inline float outputDb (float inputDb, const CurveParams& p) noexcept { return inputDb + computeGainDb (inputDb, p); }
} // namespace mmc::gain
