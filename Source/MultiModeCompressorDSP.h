#pragma once
// Orchestration of the DSP core and the signal flow (design spec v3.4, 1.1, 1.2, 10, 13).
// Knows neither GUI nor APVTS: the input per block is a ParameterSnapshot.
//
// Main signal flow:
// Input gain -> dry reference -> [slot: channel mode (L/R or M/S + side HPF) -> look-ahead ->
// oversampling wrapper (gain reduction -> saturation) -> M/S decode -> latency padding]
// -> I/O auto gain -> output trim -> dry/wet mix or diff -> output
// Auto gain and trim are scalar factors and commute with the linear M/S decode;
// the decode therefore already happens inside the slot (equivalent to the order in 1.1).
//
// State changes (13.1): two complete processing slots. When the type, direction, topology,
// stereo mode, sidechain source, oversampling or look-ahead changes, the free slot takes over
// the detector state, starts with the new configuration (pre-roll = latency) and is then
// faded in over 10 ms (oversampling: 12 ms).
//
// Latency (decision on section 17 "Dynamic latency"): constant for all settings.
// Every slot is padded to the largest oversampling latency plus the largest look-ahead; the host
// latency therefore never changes, dry/wet and diff stay phase coherent.

#include <juce_dsp/juce_dsp.h>
#include <vector>

#include "AutoGain.h"
#include "CompressorModels.h"
#include "Detector.h"
#include "GainComputer.h"
#include "Lookahead.h"
#include "OversamplingStage.h"
#include "ParameterSnapshot.h"
#include "SidechainEQ.h"
#include "StereoProcessor.h"

namespace mmc
{
// Receiver for waveform data (e.g. a lock-free ring buffer in the processor)
struct MeterSink
{
    virtual ~MeterSink() = default;
    virtual void pushWaveform (float inputPeak, float outputPeak, float gainDb) noexcept = 0;
};

struct BlockMeters
{
    float inputPeakDb[2]  { kMinDb, kMinDb };
    float detectInDb      = kMinDb;            // level of the processed signal (M/S: mid, side or both) for the display
    float outputPeakDb[2] { kMinDb, kMinDb };
    float gainDb[2]       { 0.0f, 0.0f };   // signed, largest magnitude in the block
    float autoGainDb = 0.0f;
    bool autoGainFrozen = false;
    bool sidechainMissing = false;
    bool sidechainSilent = false;   // external SC selected, bus present, but > 300 ms of silence (nothing routed in the DAW)
    bool midSide = false;
    int numChannels = 2;
};

struct SlotConfig
{
    CompressorType type = CompressorType::VCA;
    Direction direction = Direction::Down;
    Topology topology = Topology::FeedForward;
    StereoMode stereoMode = StereoMode::Classic;
    ScSource scSource = ScSource::Internal;
    int oversampling = 1;
    int lookaheadSamples = 0;   // effective look-ahead (0 when the model or topology does not use it)

    bool operator== (const SlotConfig& o) const noexcept
    {
        return type == o.type && direction == o.direction && topology == o.topology
            && stereoMode == o.stereoMode && scSource == o.scSource && oversampling == o.oversampling
            && lookaheadSamples == o.lookaheadSamples;
    }
    bool operator!= (const SlotConfig& o) const noexcept { return ! (*this == o); }
};

// Integer delay, buffers allocated in prepare()
class IntegerDelay
{
public:
    void prepare (int maxDelaySamples);
    void reset() noexcept;
    void setDelay (int samples) noexcept;
    int getDelay() const noexcept { return delay; }
    void process (int ch, const float* in, float* out, int n) noexcept;  // in == out allowed

private:
    std::vector<float> buffers[kMaxChannels];
    int writePos[kMaxChannels] {};
    int size = 1, delay = 0;
};

// Continuous parameters smoothed per sample
struct PerSampleParams
{
    const float* threshold;
    const float* ratio;
    const float* knee;
    const float* floor;
    const float* link;
    const float* blend;
    const float* upRatio;
    const float* sideOffset;   // dB, M/S only
    const float* msWeight[2];  // 0..1 per M/S channel (target M+S / Mid / Side, smoothed)
};

// One complete processing path (detector + oversampling wrapper + stereo)
class ProcessingSlot
{
public:
    void prepare (double sampleRate, int maxBlockSize, int totalLatency, int maxLookaheadSamples);
    void reset() noexcept;

    void setConfig (const SlotConfig& cfg) noexcept;          // selects the oversampling stage and look-ahead, resets the audio state
    const SlotConfig& getConfig() const noexcept { return config; }
    void copyDetectorStateFrom (const ProcessingSlot& other) noexcept;

    void updateBlockParams (const ParameterSnapshot& s) noexcept;

    void process (const float* const* in, int numCh, const float* const* sc, int numScCh,
                  const PerSampleParams& pp, int n) noexcept;

    const float* getOutput (int ch) const noexcept { return out.getReadPointer (ch); }
    const float* getListen (int ch) const noexcept { return listen.getReadPointer (ch); }
    float getGainPeakDb (int ch) const noexcept { return gainPeakDb[ch]; }
    bool isSidechainMissing() const noexcept { return sidechainMissing; }

private:
    SlotConfig config;
    double sampleRate = 48000.0;
    int totalLatency = 0;

    SidechainEQ eq;
    LevelDetector detectors[kMaxChannels];
    stereo::StereoProcessor stereoProc;
    OversamplingStage oversampling;
    models::SaturationStage saturation[kMaxChannels];
    LookaheadGain lookahead[kMaxChannels];   // shapes the gain, runs before the oversampling wrapper
    IntegerDelay lookaheadDelay;             // delays the audio by the same look-ahead time
    IntegerDelay pad;
    IntegerDelay listenPad;   // SC Listen is taken before the oversampling: always delay it by the full total latency

    juce::AudioBuffer<float> work;    // 4 channels: audio L/R, gain L/R
    juce::AudioBuffer<float> out;     // 2 channels
    juce::AudioBuffer<float> listen;  // 2 channels: filtered detector path

    float fbPrev[kMaxChannels] {};      // Feed-Back: output after GR, delayed by 1 sample
    float prevGainDb[kMaxChannels] {};
    float gainPeakDb[kMaxChannels] {};
    bool sidechainMissing = false;
    bool sidechainSilent = false;   // external SC selected, bus present, but > 300 ms of silence (nothing routed in the DAW)
};

class MultiModeCompressorDSP
{
public:
    void prepare (double sampleRate, int maxBlockSize);   // allocates; not on the audio thread
    void reset() noexcept;

    int getLatencySamples() const noexcept { return latency; }
    double getSampleRate() const noexcept { return sampleRate; }

    // channels: numInCh input channels, in place; output on numOutCh channels (mono/stereo routing).
    // The array must hold max(numInCh, numOutCh) valid channel pointers.
    void process (const ParameterSnapshot& snapshot, float* const* channels, int numInCh, int numOutCh,
                  const float* const* sidechain, int numScCh, int numSamples, MeterSink* sink = nullptr) noexcept;

    const BlockMeters& getLastMeters() const noexcept { return meters; }

private:
    void processChunk (const ParameterSnapshot& s, float* const* ch, int numCh,
                       const float* const* sc, int numScCh, int n, MeterSink* sink) noexcept;
    void handleConfigChange (const SlotConfig& target) noexcept;

    bool prepared = false;
    double sampleRate = 48000.0;
    int maxBlock = 512;
    int latency = 0;
    int maxLookahead = 0;   // samples of the largest look-ahead choice (part of the constant latency)

    int lookaheadSamplesFor (const ParameterSnapshot& s, int numScCh) const noexcept;

    ProcessingSlot slots[2];
    int active = 0;
    bool fading = false, firstBlock = true, needsReset = false;
    int prerollRemaining = 0, fadePos = 0, fadeLen = 1;

    IntegerDelay dryDelay;
    AutoGain autoGain, autoGainSide;  // in M/S mode: autoGain = mid, autoGainSide = side (keeps the balance)
    AutoGainSpeed lastSpeed = AutoGainSpeed::Med;

    juce::SmoothedValue<float> inputGain, outputTrim, dryWet;
    juce::SmoothedValue<float> threshold, ratio, knee, floorDb, link, blend, upRatio, sideOffset, midWeight, sideWeight;
    juce::SmoothedValue<float> diffWeight, listenWeight, autoGainWeight;

    juce::AudioBuffer<float> dry, scCopy, ramps;
    std::vector<float> inPower, inPowerSide;  // M/S: inPower = mid power, inPowerSide = side power

    BlockMeters meters;
    float inPeakLin[kMaxChannels] {}, outPeakLin[kMaxChannels] {}, detectPeakLin = 0.0f;
    int waveCounter = 0;
    float waveIn = 0.0f, waveOut = 0.0f, waveGain = 0.0f;
    int scSilentSamples = 0;
};
} // namespace mmc
