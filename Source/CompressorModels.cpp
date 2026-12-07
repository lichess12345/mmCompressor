#include "CompressorModels.h"

namespace mmc::models
{
namespace
{
//                                     ballistics                    att    rel   kneeS kneeO  progF progS  look-ahead
constexpr ModelProfile kDigital { Ballistics::Exponential,      1.0f,  1.0f, 1.0f,  0.0f, 1.0f, 1.0f, true  };
constexpr ModelProfile kVca     { Ballistics::LinearRelease,    1.0f,  1.0f, 1.0f,  0.0f, 1.0f, 1.0f, true  };
constexpr ModelProfile kFet     { Ballistics::ProgramDependent, 0.5f,  1.0f, 1.0f,  4.0f, 0.5f, 2.0f, true  };
constexpr ModelProfile kOpto    { Ballistics::OptoTwoStage,     1.5f,  1.0f, 1.5f,  6.0f, 1.0f, 1.0f, false };
constexpr ModelProfile kTube    { Ballistics::ProgramSoft,      1.5f,  1.2f, 2.0f, 12.0f, 0.8f, 1.6f, false };
constexpr ModelProfile kPwm     { Ballistics::Exponential,      0.25f, 1.0f, 1.0f,  0.0f, 1.0f, 1.0f, true  };

// C¹-stetige, beschränkte Bausteine: innerhalb |x| <= 1 exakt x³ bzw. x²,
// außerhalb lineare Fortsetzung mit passender Steigung (kein Überschwingen, monoton).
inline float cubeC1 (float x) noexcept
{
    const float a = std::abs (x);
    if (a <= 1.0f) return x * x * x;
    return std::copysign (1.0f + 3.0f * (a - 1.0f), x);
}

inline float squareC1 (float x) noexcept
{
    const float a = std::abs (x);
    if (a <= 1.0f) return x * x;
    return 2.0f * a - 1.0f;
}
} // namespace

const ModelProfile& profile (CompressorType type) noexcept
{
    switch (type)
    {
        case CompressorType::VCA:  return kVca;
        case CompressorType::FET:  return kFet;
        case CompressorType::Opto: return kOpto;
        case CompressorType::Tube: return kTube;
        case CompressorType::PWM:  return kPwm;
        case CompressorType::Digital:
        default:                   return kDigital;
    }
}

float effectiveKneeDb (CompressorType type, float kneeParamDb) noexcept
{
    const auto& p = profile (type);
    const float k = std::clamp (sanitize (kneeParamDb, 0.0f), 0.0f, 24.0f);
    return std::clamp (k * p.kneeScale + p.kneeOffsetDb, 0.0f, kMaxKneeDb);
}

bool hasSaturation (CompressorType type) noexcept
{
    return type != CompressorType::Digital && type != CompressorType::PWM;
}

// Koeffizienten (Kalibrierstand v1). Alle Kurven sind streng monoton:
// minimale Steigung VCA 0.964, FET 0.865, Opto 0.964, Tube 0.905.
float saturationCurve (CompressorType type, float x) noexcept
{
    switch (type)
    {
        case CompressorType::VCA:   // x + k·x³, subtile 3rd-Order-Wärme
            return x - 0.012f * cubeC1 (x);
        case CompressorType::FET:   // asymmetrisch, negative Halbwelle stärker bearbeitet
            return x - (x >= 0.0f ? 0.020f : 0.045f) * cubeC1 (x);
        case CompressorType::Opto:  // sehr sanfte 2nd/3rd Order
            return x + 0.006f * squareC1 (x) - 0.008f * cubeC1 (x);
        case CompressorType::Tube:  // Even-Order-Anteil plus Krümmung
            return x + 0.025f * squareC1 (x) - 0.015f * cubeC1 (x);
        case CompressorType::Digital:
        case CompressorType::PWM:
        default:
            return x;
    }
}

float optoFastMs (float releaseMs) noexcept
{
    return 30.0f + 20.0f * logNorm (releaseMs, 1.0f, 2000.0f);
}

float optoSlowMs (float releaseMs) noexcept
{
    return 300.0f + 500.0f * logNorm (releaseMs, 1.0f, 2000.0f);
}

void SaturationStage::prepare (double sampleRate) noexcept
{
    const double sr = sampleRate > 1.0 ? sampleRate : 48000.0;
    r = (float) std::exp (-2.0 * 3.14159265358979323846 * 5.0 / sr);
    reset();
}
} // namespace mmc::models
