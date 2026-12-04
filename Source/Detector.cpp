#include "Detector.h"

namespace mmc
{
void LevelDetector::prepare (double sr) noexcept
{
    sampleRate = (float) (sr > 1.0 ? sr : 48000.0);
    rmsCoeff = makeCoeff (kRmsTimeMs, sampleRate);
    sustainCoeff = makeCoeff (400.0f, sampleRate);
    configure (CompressorType::Digital, 5.0f, 80.0f);
    reset();
}

void LevelDetector::reset() noexcept
{
    rmsPower = 0.0f;
    env = kMinDb;
    sustain = 0.0f;
    optoStage = optoFast = optoSlow = kMinDb;
}

void LevelDetector::configure (CompressorType type, float attackMs, float releaseMs) noexcept
{
    const auto& p = models::profile (type);
    if (p.ballistics != ballistics)
    {
        // Modellwechsel: Hilfszustände an die laufende Hüllkurve angleichen (kein Sprung)
        optoStage = optoFast = optoSlow = env;
        ballistics = p.ballistics;
    }

    attackMs  = std::clamp (sanitize (attackMs, 5.0f), kMinTimeMs, 100.0f);
    releaseMs = std::clamp (sanitize (releaseMs, 80.0f), 1.0f, 2000.0f);

    const float att = attackMs * p.attackScale;
    const float rel = releaseMs * p.releaseScale;

    attCoeff = makeCoeff (att, sampleRate);
    relCoeff = makeCoeff (rel, sampleRate);
    relFastCoeff = makeCoeff (rel * p.programFastScale, sampleRate);
    relSlowCoeff = makeCoeff (rel * p.programSlowScale, sampleRate);

    // VCA: lineare Release, 20 dB pro eingestellter Release-Zeit
    linearReleaseDbPerSample = 20.0f / (std::max (rel, 1.0f) * 0.001f * sampleRate);

    // Opto: S-Kurven-Attack über zwei kaskadierte Stufen mit je halber Zeit
    optoAttCoeff  = makeCoeff (std::max (att * 0.5f, kMinTimeMs), sampleRate);
    optoFastCoeff = makeCoeff (models::optoFastMs (releaseMs), sampleRate);
    optoSlowCoeff = makeCoeff (models::optoSlowMs (releaseMs), sampleRate);
}

float LevelDetector::process (float x, float blend) noexcept
{
    x = sanitize (x, 0.0f);
    blend = std::clamp (sanitize (blend, 0.0f), 0.0f, 1.0f);

    // 5.1 Peak/RMS Blend, RMS auf Signalleistung mit 10-ms-Zeitkonstante
    const float power = x * x;
    rmsPower = flushDenormal (rmsCoeff * rmsPower + (1.0f - rmsCoeff) * power);
    if (! std::isfinite (rmsPower)) rmsPower = 0.0f;
    const float rmsLevel = std::sqrt (std::max (rmsPower, 0.0f));
    const float level = lerp (std::abs (x), rmsLevel, blend);
    const float inDb = linToDb (level);

    using models::Ballistics;
    switch (ballistics)
    {
        case Ballistics::Exponential:
        {
            const float c = inDb > env ? attCoeff : relCoeff;
            env = c * env + (1.0f - c) * inDb;
            break;
        }
        case Ballistics::LinearRelease:
        {
            if (inDb > env)
                env = attCoeff * env + (1.0f - attCoeff) * inDb;
            else
                env = std::max (inDb, env - linearReleaseDbPerSample);
            break;
        }
        case Ballistics::ProgramDependent:
        case Ballistics::ProgramSoft:
        {
            // Anteil der Zeit, in der das Signal nahe an der Hüllkurve liegt:
            // kurze Transienten -> schnelle Release, Dauersignal -> langsame Release.
            const float near = inDb >= env - 3.0f ? 1.0f : 0.0f;
            sustain = sustainCoeff * sustain + (1.0f - sustainCoeff) * near;
            if (inDb > env)
            {
                env = attCoeff * env + (1.0f - attCoeff) * inDb;
            }
            else
            {
                const float c = lerp (relFastCoeff, relSlowCoeff, sustain);
                env = c * env + (1.0f - c) * inDb;
            }
            break;
        }
        case Ballistics::OptoTwoStage:
        {
            if (inDb > env)
            {
                optoStage = optoAttCoeff * optoStage + (1.0f - optoAttCoeff) * inDb;
                if (optoStage > env)
                    env = optoAttCoeff * env + (1.0f - optoAttCoeff) * optoStage;
                optoFast = optoSlow = env;
            }
            else
            {
                optoFast = optoFastCoeff * optoFast + (1.0f - optoFastCoeff) * inDb;
                optoSlow = optoSlowCoeff * optoSlow + (1.0f - optoSlowCoeff) * inDb;
                env = models::kOptoFastWeight * optoFast + (1.0f - models::kOptoFastWeight) * optoSlow;
                optoStage = env;
            }
            break;
        }
    }

    if (! std::isfinite (env)) reset();
    env = std::clamp (env, kMinDb, kMaxDb);
    return env;
}
} // namespace mmc
