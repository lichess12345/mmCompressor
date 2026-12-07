#pragma once
// JUCE AudioProcessor: buses, APVTS, state save/load, host latency, meter atomics (design spec v3.4, 2, 16 step 2).

#include <juce_audio_processors/juce_audio_processors.h>
#include <atomic>
#include "CompressorParameters.h"
#include "MultiModeCompressorDSP.h"

class MultiModeCompressorProcessor : public juce::AudioProcessor
{
public:
    MultiModeCompressorProcessor();
    ~MultiModeCompressorProcessor() override = default;

    // ---- AudioProcessor ----
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "MultiMode-Kompressor"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // ---- For the editor ----
    juce::AudioProcessorValueTreeState& getState() noexcept { return state; }

    struct MeterValues
    {
        std::atomic<float> inputDb[2], outputDb[2], gainDb[2];
        std::atomic<float> autoGainDb { 0.0f }, detectInDb { -160.0f };
        std::atomic<bool> autoGainFrozen { true }, sidechainMissing { false }, sidechainSilent { false }, midSide { false };
        std::atomic<int> numChannels { 2 };
        MeterValues()
        {
            for (int c = 0; c < 2; ++c) { inputDb[c] = -160.0f; outputDb[c] = -160.0f; gainDb[c] = 0.0f; }
        }
    };
    const MeterValues& getMeters() const noexcept { return meterValues; }

    struct WavePoint { float in, out, gainDb; };
    // GUI thread: reads all new waveform points (lock-free SPSC ring buffer)
    int readWaveform (WavePoint* dest, int maxPoints) noexcept;

    int getLatency() const noexcept { return getLatencySamples(); }
    double getCurrentSampleRate() const noexcept { return currentRate.load(); }

    // A/B comparison (message thread)
    void selectAB (int slot);
    int getABSlot() const noexcept { return abSlot; }
    void copyCurrentToOther();

    // Presets (message thread)
    juce::String currentPresetName { "Init" };

private:
    struct WaveSink : mmc::MeterSink
    {
        explicit WaveSink (MultiModeCompressorProcessor& p) : owner (p) {}
        void pushWaveform (float in, float out, float gainDb) noexcept override;
        MultiModeCompressorProcessor& owner;
    };

    juce::AudioProcessorValueTreeState state;
    mmc::params::ParameterReader reader;
    mmc::MultiModeCompressorDSP dsp;

    MeterValues meterValues;
    std::atomic<double> currentRate { 48000.0 };

    static constexpr int kWaveCapacity = 2048;
    juce::AbstractFifo waveFifo { kWaveCapacity };
    std::array<WavePoint, kWaveCapacity> waveData {};
    WaveSink waveSink { *this };

    juce::ValueTree abStates[2];
    int abSlot = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MultiModeCompressorProcessor)
};
