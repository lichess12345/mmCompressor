#include "PluginProcessor.h"
#include "PluginEditor.h"

MultiModeCompressorProcessor::MultiModeCompressorProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                          .withInput ("Sidechain", juce::AudioChannelSet::stereo(), true)),
      state (*this, nullptr, "MMC_STATE", mmc::params::createLayout())
{
    reader.bind (state);
}

bool MultiModeCompressorProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto mono = juce::AudioChannelSet::mono();
    const auto stereo = juce::AudioChannelSet::stereo();

    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    if ((in != mono && in != stereo) || (out != mono && out != stereo))
        return false;

    if (layouts.inputBuses.size() > 1)
    {
        const auto sc = layouts.getChannelSet (true, 1);
        if (! sc.isDisabled() && sc != mono && sc != stereo)
            return false;
    }
    return true;
}

void MultiModeCompressorProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentRate = sampleRate;
    dsp.prepare (sampleRate, std::max (samplesPerBlock, 32));
    setLatencySamples (dsp.getLatencySamples());
}

void MultiModeCompressorProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();

    for (int i = getTotalNumInputChannels(); i < getTotalNumOutputChannels(); ++i)
        buffer.clear (i, 0, n);

    const int numIn = getMainBusNumInputChannels();
    const int numOut = getMainBusNumOutputChannels();
    if (numIn <= 0 || numOut <= 0 || n <= 0)
        return;

    const float* sc[2] = { nullptr, nullptr };
    int numSc = 0;
    if (getBusCount (true) > 1)
        if (auto* bus = getBus (true, 1); bus != nullptr && bus->isEnabled())
        {
            auto scBuf = getBusBuffer (buffer, true, 1);
            numSc = std::min (2, scBuf.getNumChannels());
            for (int c = 0; c < numSc; ++c)
                sc[c] = scBuf.getReadPointer (c);
        }

    const auto snapshot = reader.read();
    dsp.process (snapshot, buffer.getArrayOfWritePointers(), numIn, numOut, sc, numSc, n, &waveSink);

    const auto& m = dsp.getLastMeters();
    for (int c = 0; c < 2; ++c)
    {
        meterValues.inputDb[c].store (m.inputPeakDb[c], std::memory_order_relaxed);
        meterValues.outputDb[c].store (m.outputPeakDb[c], std::memory_order_relaxed);
        meterValues.gainDb[c].store (m.gainDb[c], std::memory_order_relaxed);
    }
    meterValues.autoGainDb.store (m.autoGainDb, std::memory_order_relaxed);
    meterValues.detectInDb.store (m.detectInDb, std::memory_order_relaxed);
    meterValues.autoGainFrozen.store (m.autoGainFrozen, std::memory_order_relaxed);
    meterValues.sidechainMissing.store (m.sidechainMissing, std::memory_order_relaxed);
    meterValues.sidechainSilent.store (m.sidechainSilent, std::memory_order_relaxed);
    meterValues.midSide.store (m.midSide, std::memory_order_relaxed);
    meterValues.numChannels.store (m.numChannels, std::memory_order_relaxed);
}

void MultiModeCompressorProcessor::WaveSink::pushWaveform (float in, float out, float gainDb) noexcept
{
    const auto scope = owner.waveFifo.write (1);
    if (scope.blockSize1 > 0)
        owner.waveData[(size_t) scope.startIndex1] = { in, out, gainDb };
    else if (scope.blockSize2 > 0)
        owner.waveData[(size_t) scope.startIndex2] = { in, out, gainDb };
}

int MultiModeCompressorProcessor::readWaveform (WavePoint* dest, int maxPoints) noexcept
{
    const auto scope = waveFifo.read (std::min (maxPoints, waveFifo.getNumReady()));
    int k = 0;
    for (int i = 0; i < scope.blockSize1; ++i) dest[k++] = waveData[(size_t) (scope.startIndex1 + i)];
    for (int i = 0; i < scope.blockSize2; ++i) dest[k++] = waveData[(size_t) (scope.startIndex2 + i)];
    return k;
}

void MultiModeCompressorProcessor::selectAB (int slot)
{
    slot = juce::jlimit (0, 1, slot);
    if (slot == abSlot)
        return;
    abStates[abSlot] = state.copyState();
    if (abStates[slot].isValid())
        state.replaceState (abStates[slot].createCopy());
    abSlot = slot;
}

void MultiModeCompressorProcessor::copyCurrentToOther()
{
    abStates[1 - abSlot] = state.copyState();
}

void MultiModeCompressorProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto copy = state.copyState();
    copy.setProperty ("presetName", currentPresetName, nullptr);
    if (auto xml = copy.createXml())
        copyXmlToBinary (*xml, destData);
}

void MultiModeCompressorProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        if (xml->hasTagName (state.state.getType()))
        {
            auto tree = juce::ValueTree::fromXml (*xml);
            currentPresetName = tree.getProperty ("presetName", "Init").toString();
            state.replaceState (tree);
        }
}

juce::AudioProcessorEditor* MultiModeCompressorProcessor::createEditor()
{
    return new MultiModeCompressorEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new MultiModeCompressorProcessor();
}
