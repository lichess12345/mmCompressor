#pragma once
// Peak/RMS-Detektor mit modellabhängiger Ballistik (Bauplan v3.4, 5) und Channel Link (7).
//
// Ballistik arbeitet auf dem Detektorpegel in dB ("log-domain detector"): Attack, wenn der
// aktuelle Pegel über der Hüllkurve liegt, sonst Release (Richtung pro Sample bestimmt).
// Der Gain-Computer wertet danach die geglättete Hüllkurve statisch aus. Für stationäre
// Signale liefert die Kennlinie damit exakt die Formelwerte aus Abschnitt 3.

#include "DspCommon.h"
#include "CompressorModels.h"

namespace mmc
{
class LevelDetector
{
public:
    void prepare (double sampleRate) noexcept;
    void reset() noexcept;

    // Blockweise: Modell und Zeiten setzen (berechnet die Koeffizienten)
    void configure (CompressorType type, float attackMs, float releaseMs) noexcept;

    // Ein Detektor-Sample (bereits durch Emphasis/EQ gefiltert) -> Hüllkurve in dB
    float process (float detectorSample, float peakRmsBlend) noexcept;

    float getEnvelopeDb() const noexcept { return env; }

private:
    float sampleRate = 48000.0f;
    models::Ballistics ballistics = models::Ballistics::Exponential;

    // Koeffizienten
    float rmsCoeff = 0.0f;
    float attCoeff = 0.0f, relCoeff = 0.0f;
    float relFastCoeff = 0.0f, relSlowCoeff = 0.0f; // programmabhängig
    float sustainCoeff = 0.0f;
    float linearReleaseDbPerSample = 0.0f;          // VCA
    float optoAttCoeff = 0.0f, optoFastCoeff = 0.0f, optoSlowCoeff = 0.0f;

    // Zustand
    float rmsPower = 0.0f;
    float env = kMinDb;
    float sustain = 0.0f;
    float optoStage = kMinDb, optoFast = kMinDb, optoSlow = kMinDb;
};

// Channel Link 0..1 (0 = unabhängig, 1 = voll gekoppelt); Mischung linear in dB (7)
inline float linkLevelDb (float independentDb, float maxLevelDb, float linkAmount) noexcept
{
    return independentDb + linkAmount * (maxLevelDb - independentDb);
}
} // namespace mmc
