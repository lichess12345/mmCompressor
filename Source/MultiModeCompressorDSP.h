#pragma once
// Orchestrierung des DSP-Kerns und des Signalflusses (Bauplan v3.4, 1.1, 1.2, 10, 13).
// Kennt weder GUI noch APVTS: Eingabe ist pro Block ein ParameterSnapshot.
//
// Hauptsignalfluss:
//   Input Gain -> Dry-Referenz -> [Slot: Kanalmodus (L/R oder M/S + Side-HPF) ->
//   Oversampling-Wrapper (Gain Reduction -> Sättigung) -> M/S-Rückwandlung -> Latenz-Padding]
//   -> I/O Auto-Gain -> Output Trim -> Dry/Wet-Mix bzw. Diff -> Output
// Auto-Gain und Trim sind skalare Faktoren und kommutieren mit der linearen M/S-Rückwandlung;
// die Rückwandlung findet deshalb schon im Slot statt (äquivalent zur Reihenfolge in 1.1).
//
// Zustandswechsel (13.1): Zwei vollständige Verarbeitungs-Slots. Bei einem Wechsel von Typ,
// Direction, Topology, Stereo Mode, Sidechain-Quelle oder Oversampling übernimmt der freie
// Slot den Detektorzustand, läuft mit der neuen Konfiguration an (Vorlauf = Latenz) und wird
// dann über 10 ms (Oversampling: 12 ms) linear eingeblendet.
//
// Latenz (Entscheidung zu Abschnitt 17 "Dynamic latency"): konstant für alle Einstellungen.
// Jeder Slot wird auf die größte Oversampling-Latenz aufgefüllt; die Host-Latenz ändert sich
// beim Oversampling-Wechsel daher nie, Dry/Wet und Diff bleiben phasenkohärent.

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
// Empfänger für Wellenformdaten (z. B. lockfreier Ringbuffer im Prozessor)
struct MeterSink
{
    virtual ~MeterSink() = default;
    virtual void pushWaveform (float inputPeak, float outputPeak, float gainDb) noexcept = 0;
};

struct BlockMeters
{
    float inputPeakDb[2]  { kMinDb, kMinDb };
    float detectInDb      = kMinDb;            // Pegel des bearbeiteten Signals (M/S: Mid, Side oder beide) für die Anzeige
    float outputPeakDb[2] { kMinDb, kMinDb };
    float gainDb[2]       { 0.0f, 0.0f };   // vorzeichenbehaftet, größter Betrag im Block
    float autoGainDb = 0.0f;
    bool autoGainFrozen = false;
    bool sidechainMissing = false;
    bool sidechainSilent = false;   // externe SC gewählt, Bus vorhanden, aber > 300 ms Stille (in der DAW nichts geroutet)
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

// Ganzzahlige Verzögerung, Puffer in prepare() angelegt
class IntegerDelay
{
public:
    void prepare (int maxDelaySamples);
    void reset() noexcept;
    void setDelay (int samples) noexcept;
    int getDelay() const noexcept { return delay; }
    void process (int ch, const float* in, float* out, int n) noexcept;  // in == out erlaubt

private:
    std::vector<float> buffers[kMaxChannels];
    int writePos[kMaxChannels] {};
    int size = 1, delay = 0;
};

// Pro Sample geglättete kontinuierliche Parameter
struct PerSampleParams
{
    const float* threshold;
    const float* ratio;
    const float* knee;
    const float* floor;
    const float* link;
    const float* blend;
    const float* upRatio;
    const float* sideOffset;   // dB, nur M/S
    const float* msWeight[2];  // 0..1 je M/S-Kanal (Ziel M+S / Mid / Side, geglättet)
};

// Ein vollständiger Verarbeitungspfad (Detektor + Oversampling-Wrapper + Stereo)
class ProcessingSlot
{
public:
    void prepare (double sampleRate, int maxBlockSize, int totalLatency, int maxLookaheadSamples);
    void reset() noexcept;

    void setConfig (const SlotConfig& cfg) noexcept;          // wählt OS-Stufe, setzt Audio-Zustand zurück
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
    IntegerDelay listenPad;   // SC Listen entsteht vor dem Oversampling: immer um die volle Gesamtlatenz verzögern

    juce::AudioBuffer<float> work;    // 4 Kanäle: Audio L/R, Gain L/R
    juce::AudioBuffer<float> out;     // 2 Kanäle
    juce::AudioBuffer<float> listen;  // 2 Kanäle: gefilterter Detektorweg

    float fbPrev[kMaxChannels] {};      // Feed-Back: Ausgang nach GR, 1 Sample verzögert
    float prevGainDb[kMaxChannels] {};
    float gainPeakDb[kMaxChannels] {};
    bool sidechainMissing = false;
    bool sidechainSilent = false;   // externe SC gewählt, Bus vorhanden, aber > 300 ms Stille (in der DAW nichts geroutet)
};

class MultiModeCompressorDSP
{
public:
    void prepare (double sampleRate, int maxBlockSize);   // allokiert; nicht im Audio-Thread
    void reset() noexcept;

    int getLatencySamples() const noexcept { return latency; }
    double getSampleRate() const noexcept { return sampleRate; }

    // channels: numInCh Eingangskanäle, in-place; Ausgabe auf numOutCh Kanäle (Mono/Stereo-Routing).
    // Das Array muss max(numInCh, numOutCh) gültige Kanalzeiger enthalten.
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
    AutoGain autoGain, autoGainSide;  // im M/S-Modus: autoGain = Mid, autoGainSide = Side (Balance bleibt erhalten)
    AutoGainSpeed lastSpeed = AutoGainSpeed::Med;

    juce::SmoothedValue<float> inputGain, outputTrim, dryWet;
    juce::SmoothedValue<float> threshold, ratio, knee, floorDb, link, blend, upRatio, sideOffset, midWeight, sideWeight;
    juce::SmoothedValue<float> diffWeight, listenWeight, autoGainWeight;

    juce::AudioBuffer<float> dry, scCopy, ramps;
    std::vector<float> inPower, inPowerSide;  // M/S: inPower = Mid-Leistung, inPowerSide = Side-Leistung

    BlockMeters meters;
    float inPeakLin[kMaxChannels] {}, outPeakLin[kMaxChannels] {}, detectPeakLin = 0.0f;
    int waveCounter = 0;
    float waveIn = 0.0f, waveOut = 0.0f, waveGain = 0.0f;
    int scSilentSamples = 0;
};
} // namespace mmc
