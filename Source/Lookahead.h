#pragma once
// Look-ahead gain shaping.
//
// The gain computer runs on the undelayed signal; the audio is delayed by the look-ahead time.
// Every gain reduction is faded in linearly (in dB) over the look-ahead window, so it is fully
// applied exactly when the peak that caused it reaches the gain stage. Upward gain (Up / Dual) is
// only delayed, never shaped, so the curve stays unchanged.
//
// Algorithm after D. Rudrich, "SimpleCompressor" (LookAheadGainReduction), re-implemented as a
// per-sample ring buffer: a new reduction is written at the head and its ramp is drawn backwards
// into the buffered past until it meets a value that is already deeper. That early stop is exact:
// the deeper value came from a ramp that started closer to the head, so it covers ours further back.
// Amortised cost is O(1) per sample; no allocation after prepare().

#include <algorithm>
#include <vector>

namespace mmc
{
class LookaheadGain
{
public:
    // Allocates; call from prepare(), never from the audio thread.
    void prepare (int maxDelaySamples)
    {
        size = std::max (1, maxDelaySamples + 1);
        down.assign ((size_t) size, 0.0f);
        up.assign ((size_t) size, 0.0f);
        setDelay (0);
    }

    void reset() noexcept
    {
        std::fill (down.begin(), down.end(), 0.0f);
        std::fill (up.begin(), up.end(), 0.0f);
        head = 0;
    }

    // Changing the delay clears the history; the slot crossfade hides the restart.
    void setDelay (int samples) noexcept
    {
        delay = std::clamp (samples, 0, size - 1);
        rampStep = 1.0f / (float) (delay + 1);
        reset();
    }

    int getDelay() const noexcept { return delay; }

    // Takes the gain in dB for the newest sample, returns the shaped gain for the sample
    // that leaves the delay line now (delay samples older).
    float process (float gainDb) noexcept
    {
        if (delay == 0)
            return gainDb;

        head = wrap (head + 1);
        const float reduction = std::min (gainDb, 0.0f);
        down[(size_t) head] = reduction;
        up[(size_t) head] = std::max (gainDb, 0.0f);

        // Draw the fade-in ramp backwards: k samples before the peak the ramp is at (1 - k/(d+1)).
        if (reduction < 0.0f)
        {
            int idx = head;
            for (int k = 1; k <= delay; ++k)
            {
                idx = wrap (idx - 1);
                const float ramp = reduction * (1.0f - (float) k * rampStep);
                if (down[(size_t) idx] <= ramp)
                    break;  // already at least as deep: everything older is covered too
                down[(size_t) idx] = ramp;
            }
        }

        const int tail = wrap (head - delay);
        return down[(size_t) tail] + up[(size_t) tail];
    }

private:
    int wrap (int i) const noexcept { return i < 0 ? i + size : (i >= size ? i - size : i); }

    std::vector<float> down, up;  // reduction (<= 0 dB, shaped) and upward gain (>= 0 dB, delayed only)
    int size = 1, head = 0, delay = 0;
    float rampStep = 1.0f;
};
} // namespace mmc
