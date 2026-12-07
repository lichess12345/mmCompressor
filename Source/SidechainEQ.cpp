#include "SidechainEQ.h"

namespace mmc
{
namespace
{
constexpr double kPi = 3.14159265358979323846;

double safeFreq (double sr, double f) noexcept
{
    sr = sr > 1.0 ? sr : 48000.0;
    return std::clamp (std::isfinite (f) ? f : 1000.0, 1.0, 0.49 * sr);
}

BiquadCoeffs normalise (double b0, double b1, double b2, double a0, double a1, double a2) noexcept
{
    BiquadCoeffs c;
    const double inv = 1.0 / a0;
    c.b0 = (float) (b0 * inv);
    c.b1 = (float) (b1 * inv);
    c.b2 = (float) (b2 * inv);
    c.a1 = (float) (a1 * inv);
    c.a2 = (float) (a2 * inv);
    return c;
}
} // namespace

BiquadCoeffs BiquadCoeffs::lowShelf (double sr, double freq, double gainDb, double q) noexcept
{
    const double A = std::pow (10.0, gainDb / 40.0);
    const double w0 = 2.0 * kPi * safeFreq (sr, freq) / sr;
    const double cw = std::cos (w0), sw = std::sin (w0);
    const double alpha = sw / (2.0 * q);
    const double sA = 2.0 * std::sqrt (A) * alpha;
    return normalise (A * ((A + 1) - (A - 1) * cw + sA),
                      2 * A * ((A - 1) - (A + 1) * cw),
                      A * ((A + 1) - (A - 1) * cw - sA),
                      (A + 1) + (A - 1) * cw + sA,
                      -2 * ((A - 1) + (A + 1) * cw),
                      (A + 1) + (A - 1) * cw - sA);
}

BiquadCoeffs BiquadCoeffs::highShelf (double sr, double freq, double gainDb, double q) noexcept
{
    const double A = std::pow (10.0, gainDb / 40.0);
    const double w0 = 2.0 * kPi * safeFreq (sr, freq) / sr;
    const double cw = std::cos (w0), sw = std::sin (w0);
    const double alpha = sw / (2.0 * q);
    const double sA = 2.0 * std::sqrt (A) * alpha;
    return normalise (A * ((A + 1) + (A - 1) * cw + sA),
                      -2 * A * ((A - 1) + (A + 1) * cw),
                      A * ((A + 1) + (A - 1) * cw - sA),
                      (A + 1) - (A - 1) * cw + sA,
                      2 * ((A - 1) - (A + 1) * cw),
                      (A + 1) - (A - 1) * cw - sA);
}

BiquadCoeffs BiquadCoeffs::peak (double sr, double freq, double q, double gainDb) noexcept
{
    const double A = std::pow (10.0, gainDb / 40.0);
    const double w0 = 2.0 * kPi * safeFreq (sr, freq) / sr;
    const double cw = std::cos (w0), sw = std::sin (w0);
    const double alpha = sw / (2.0 * std::max (q, 0.05));
    return normalise (1 + alpha * A, -2 * cw, 1 - alpha * A,
                      1 + alpha / A, -2 * cw, 1 - alpha / A);
}

BiquadCoeffs BiquadCoeffs::highPass (double sr, double freq, double q) noexcept
{
    const double w0 = 2.0 * kPi * safeFreq (sr, freq) / sr;
    const double cw = std::cos (w0), sw = std::sin (w0);
    const double alpha = sw / (2.0 * q);
    return normalise ((1 + cw) * 0.5, -(1 + cw), (1 + cw) * 0.5,
                      1 + alpha, -2 * cw, 1 - alpha);
}

BiquadCoeffs BiquadCoeffs::highPass1 (double sr, double freq) noexcept
{
    const double K = std::tan (kPi * safeFreq (sr, freq) / sr);
    const double n = 1.0 / (1.0 + K);
    BiquadCoeffs c;
    c.b0 = (float) n;
    c.b1 = (float) -n;
    c.b2 = 0.0f;
    c.a1 = (float) ((K - 1.0) * n);
    c.a2 = 0.0f;
    return c;
}

BiquadCoeffs emphasisFor (CompressorType type, double sr) noexcept
{
    switch (type)
    {
        case CompressorType::VCA:  return BiquadCoeffs::highPass1 (sr, 60.0);            // low cut about 60 Hz, 6 dB/oct
        case CompressorType::FET:  return BiquadCoeffs::highShelf (sr, 2500.0, 3.0);     // high shelf +3 dB from 2.5 kHz
        case CompressorType::Opto: return BiquadCoeffs::peak (sr, 2000.0, 0.7, 2.0);     // mid presence +2 dB at 2 kHz
        case CompressorType::Tube: return BiquadCoeffs::peak (sr, 300.0, 0.5, 2.0);      // gentle low-mid emphasis
        case CompressorType::PWM:  return BiquadCoeffs::highPass1 (sr, 20.0);            // minimal sub filter
        case CompressorType::Digital:
        default:                   return BiquadCoeffs::identity();                      // linear / flat
    }
}

// ---- TPT state variable filter coefficients (Simper / Zavalishin) ----
namespace
{
SvfCoeffs makeSvf (double sr, double freq, double k, double m0, double m1, double m2, double gScale = 1.0) noexcept
{
    SvfCoeffs c;
    const double g = std::tan (kPi * safeFreq (sr, freq) / sr) * gScale;
    const double a1 = 1.0 / (1.0 + g * (g + k));
    c.a1 = (float) a1;
    c.a2 = (float) (g * a1);
    c.a3 = (float) (g * g * a1);
    c.m0 = (float) m0;
    c.m1 = (float) m1;
    c.m2 = (float) m2;
    c.bypass = false;
    return c;
}
} // namespace

SvfCoeffs SvfCoeffs::lowShelf (double sr, double freq, double gainDb, double q) noexcept
{
    const double A = std::pow (10.0, gainDb / 40.0), k = 1.0 / q;
    return makeSvf (sr, freq, k, 1.0, k * (A - 1.0), A * A - 1.0, 1.0 / std::sqrt (A));
}

SvfCoeffs SvfCoeffs::highShelf (double sr, double freq, double gainDb, double q) noexcept
{
    const double A = std::pow (10.0, gainDb / 40.0), k = 1.0 / q;
    return makeSvf (sr, freq, k, A * A, k * (1.0 - A) * A, 1.0 - A * A, std::sqrt (A));
}

SvfCoeffs SvfCoeffs::peak (double sr, double freq, double q, double gainDb) noexcept
{
    const double A = std::pow (10.0, gainDb / 40.0), k = 1.0 / (std::max (q, 0.05) * A);
    return makeSvf (sr, freq, k, 1.0, k * (A * A - 1.0), 0.0);
}

SvfCoeffs SvfCoeffs::highPass (double sr, double freq, double q) noexcept
{
    const double k = 1.0 / q;
    return makeSvf (sr, freq, k, 1.0, -k, -1.0);
}

SvfCoeffs SvfCoeffs::highPass1 (double sr, double freq) noexcept
{
    SvfCoeffs c;
    const double g = std::tan (kPi * safeFreq (sr, freq) / sr);
    c.g1 = (float) (g / (1.0 + g));
    c.onePole = true;
    c.bypass = false;
    return c;
}

SvfCoeffs emphasisSvfFor (CompressorType type, double sr) noexcept
{
    // Must mirror emphasisFor() (drawn by the GUI)
    switch (type)
    {
        case CompressorType::VCA:  return SvfCoeffs::highPass1 (sr, 60.0);
        case CompressorType::FET:  return SvfCoeffs::highShelf (sr, 2500.0, 3.0);
        case CompressorType::Opto: return SvfCoeffs::peak (sr, 2000.0, 0.7, 2.0);
        case CompressorType::Tube: return SvfCoeffs::peak (sr, 300.0, 0.5, 2.0);
        case CompressorType::PWM:  return SvfCoeffs::highPass1 (sr, 20.0);
        case CompressorType::Digital:
        default:                   return SvfCoeffs::identity();
    }
}

void SidechainEQ::prepare (double sr) noexcept
{
    sampleRate = sr > 1.0 ? sr : 48000.0;
    initialised = false;
    reset();
}

void SidechainEQ::reset() noexcept
{
    for (auto& f : filters)
    {
        f.emphasis.reset();
        f.low.reset();
        f.mid.reset();
        f.high.reset();
    }
}

void SidechainEQ::update (CompressorType type, const DetectorEqSettings& eq) noexcept
{
    const bool eqChanged = ! initialised
        || eq.lowFreq != lastEq.lowFreq || eq.lowGain != lastEq.lowGain
        || eq.midFreq != lastEq.midFreq || eq.midQ != lastEq.midQ || eq.midGain != lastEq.midGain
        || eq.highFreq != lastEq.highFreq || eq.highGain != lastEq.highGain;

    if (! initialised || type != lastType)
    {
        const auto e = emphasisSvfFor (type, sampleRate);
        for (auto& f : filters) f.emphasis.c = e;
        lastType = type;
    }

    if (eqChanged)
    {
        const auto lo = SvfCoeffs::lowShelf (sampleRate, eq.lowFreq, eq.lowGain);
        const auto mi = SvfCoeffs::peak (sampleRate, eq.midFreq, eq.midQ, eq.midGain);
        const auto hi = SvfCoeffs::highShelf (sampleRate, eq.highFreq, eq.highGain);
        for (auto& f : filters)
        {
            f.low.c = lo;
            f.mid.c = mi;
            f.high.c = hi;
        }
        lastEq = eq;
    }

    initialised = true;
}
} // namespace mmc
