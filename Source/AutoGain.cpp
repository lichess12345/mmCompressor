#include "AutoGain.h"

namespace mmc
{
void AutoGain::prepare (double sr) noexcept
{
    sampleRate = sr > 1.0 ? sr : 48000.0;
    smoothCoeff = makeCoeff (50.0f, (float) sampleRate);
    setSpeed (AutoGainSpeed::Med);
    reset();
}

void AutoGain::reset() noexcept
{
    inAvg = outAvg = 0.0f;
    target = current = 1.0f;
    frozen = true;
}

void AutoGain::setSpeed (AutoGainSpeed speed) noexcept
{
    const float windowMs = speed == AutoGainSpeed::Fast ? 150.0f
                         : speed == AutoGainSpeed::Slow ? 1500.0f
                                                        : 500.0f;
    windowCoeff = makeCoeff (windowMs, (float) sampleRate);
}
} // namespace mmc
