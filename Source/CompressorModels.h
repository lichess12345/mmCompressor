#pragma once
// Die sechs Kompressormodelle: Ballistik, Kennlinienformung und Sättigung (Bauplan v3.4, 5.3, 6, 6.1).
//
// Modellprofil v1 (dokumentierte Entscheidung zu Abschnitt 17 "Knee / Curve Trim"):
//   effektive Knee-Breite = knee * kneeScale + kneeOffsetDb  (geklemmt auf 0..48 dB)
//   Digital, VCA, PWM: Knee = Reglerwert
//   FET:  Knee + 4 dB      -> progressiver Ratio-Einsatz
//   Opto: Knee * 1.5 + 6 dB -> breites Soft-Knee
//   Tube: Knee * 2 + 12 dB  -> kontinuierlich gekrümmte Kennlinie, Ratio steigt mit dem Pegel
// Die quadratische Knee bleibt in jedem Fall C¹-stetig.

#include "DspCommon.h"

namespace mmc::models
{
enum class Ballistics
{
    Exponential,       // Digital, PWM
    LinearRelease,     // VCA: Release mit konstanter dB-Rate
    ProgramDependent,  // FET: Release passt sich der Signaldauer an
    ProgramSoft,       // Tube / Vari-Mu: sanfter, programmabhängig
    OptoTwoStage       // Opto: S-Kurven-Attack, zweistufige Release
};

struct ModelProfile
{
    Ballistics ballistics;
    float attackScale;     // Faktor auf den Attack-Regler
    float releaseScale;    // Faktor auf den Release-Regler
    float kneeScale;
    float kneeOffsetDb;
    float programFastScale; // Programmabhängig: Release-Faktor bei kurzen Transienten
    float programSlowScale; // Programmabhängig: Release-Faktor bei Dauersignal
    bool lookahead;         // look-ahead available (fast, clean detectors); off for Opto and Tube,
                            // whose character comes from letting the first transient through
};

const ModelProfile& profile (CompressorType type) noexcept;

float effectiveKneeDb (CompressorType type, float kneeParamDb) noexcept;

bool hasSaturation (CompressorType type) noexcept;

inline bool supportsLookahead (CompressorType type) noexcept { return profile (type).lookahead; }

// Statische Sättigungskennlinie (ohne DC-Behandlung). Für Digital/PWM: identity(x).
float saturationCurve (CompressorType type, float x) noexcept;

// Opto: Zeiten der zweistufigen Release (dokumentierte Entscheidung zu Abschnitt 17)
//   schneller Anteil 30..50 ms, Tail 300..800 ms, beide logarithmisch aus dem Release-Regler;
//   Gewichtung 60 % schnell / 40 % Tail.
constexpr float kOptoFastWeight = 0.6f;
float optoFastMs (float releaseMs) noexcept;
float optoSlowMs (float releaseMs) noexcept;

// Sättigung inklusive DC-Kontrolle: Der DC-Blocker (5 Hz) wirkt nur auf die Differenz
// sat(x) - x, also nur auf die erzeugten Obertöne. Das unverzerrte Signal bleibt unberührt.
class SaturationStage
{
public:
    void prepare (double sampleRate) noexcept;
    void reset() noexcept { x1 = y1 = 0.0f; }

    inline float process (CompressorType type, float x) noexcept
    {
        if (! hasSaturation (type))
            return x;
        const float d = saturationCurve (type, x) - x;
        const float hp = d - x1 + r * y1;
        x1 = d;
        y1 = flushDenormal (hp);
        return x + hp;
    }

private:
    float r = 0.9995f;
    float x1 = 0.0f, y1 = 0.0f;
};
} // namespace mmc::models
