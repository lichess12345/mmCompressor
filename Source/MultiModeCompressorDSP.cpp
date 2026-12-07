#include "MultiModeCompressorDSP.h"

namespace mmc
{
// =====================================================================================
// IntegerDelay
// =====================================================================================
void IntegerDelay::prepare (int maxDelaySamples)
{
    size = std::max (1, maxDelaySamples + 1);
    for (auto& b : buffers)
        b.assign ((size_t) size, 0.0f);
    delay = 0;
    reset();
}

void IntegerDelay::reset() noexcept
{
    for (int c = 0; c < kMaxChannels; ++c)
    {
        std::fill (buffers[c].begin(), buffers[c].end(), 0.0f);
        writePos[c] = 0;
    }
}

void IntegerDelay::setDelay (int samples) noexcept
{
    delay = std::clamp (samples, 0, size - 1);
}

void IntegerDelay::process (int ch, const float* in, float* out, int n) noexcept
{
    if (delay == 0)
    {
        if (in != out)
            std::copy (in, in + n, out);
        return;
    }

    float* b = buffers[ch].data();
    int w = writePos[ch];
    for (int i = 0; i < n; ++i)
    {
        b[w] = in[i];
        int r = w - delay;
        if (r < 0) r += size;
        out[i] = b[r];
        if (++w == size) w = 0;
    }
    writePos[ch] = w;
}

// =====================================================================================
// ProcessingSlot
// =====================================================================================
void ProcessingSlot::prepare (double sr, int maxBlockSize, int latencyTotal, int maxLookaheadSamples)
{
    sampleRate = sr;
    totalLatency = latencyTotal;

    eq.prepare (sr);
    for (auto& d : detectors) d.prepare (sr);
    stereoProc.prepare (sr);
    oversampling.prepare (sr, maxBlockSize);
    for (auto& la : lookahead) la.prepare (maxLookaheadSamples);
    lookaheadDelay.prepare (maxLookaheadSamples);
    pad.prepare (latencyTotal);
    listenPad.prepare (latencyTotal);
    listenPad.setDelay (latencyTotal);

    work.setSize (OversamplingStage::kNumChannels, maxBlockSize);
    out.setSize (kMaxChannels, maxBlockSize);
    listen.setSize (kMaxChannels, maxBlockSize);
    work.clear();
    out.clear();
    listen.clear();

    setConfig (config);
    reset();
}

void ProcessingSlot::reset() noexcept
{
    eq.reset();
    for (auto& d : detectors) d.reset();
    stereoProc.reset();
    oversampling.reset();
    for (auto& s : saturation) s.reset();
    for (auto& la : lookahead) la.reset();
    lookaheadDelay.reset();
    pad.reset();
    listenPad.reset();
    for (int c = 0; c < kMaxChannels; ++c)
    {
        fbPrev[c] = 0.0f;
        prevGainDb[c] = 0.0f;
        gainPeakDb[c] = 0.0f;
    }
}

void ProcessingSlot::setConfig (const SlotConfig& cfg) noexcept
{
    config = cfg;
    oversampling.setSetting (cfg.oversampling);
    for (auto& la : lookahead) la.setDelay (cfg.lookaheadSamples);
    lookaheadDelay.setDelay (cfg.lookaheadSamples);
    lookaheadDelay.reset();
    // Look-ahead + oversampling + pad always add up to the constant total latency
    pad.setDelay (totalLatency - oversampling.getLatencySamples (oversampling.getSetting()) - cfg.lookaheadSamples);
    pad.reset();
    for (auto& s : saturation)
        s.prepare (oversampling.getProcessingRate());
}

void ProcessingSlot::copyDetectorStateFrom (const ProcessingSlot& o) noexcept
{
    eq = o.eq;
    for (int c = 0; c < kMaxChannels; ++c)
    {
        detectors[c] = o.detectors[c];
        fbPrev[c] = o.fbPrev[c];
        prevGainDb[c] = o.prevGainDb[c];
    }
    stereoProc = o.stereoProc;
}

void ProcessingSlot::updateBlockParams (const ParameterSnapshot& s) noexcept
{
    DetectorEqSettings e;
    e.lowFreq = s.eqLowFreq;   e.lowGain = s.eqLowGain;
    e.midFreq = s.eqMidFreq;   e.midQ = s.eqMidQ;   e.midGain = s.eqMidGain;
    e.highFreq = s.eqHighFreq; e.highGain = s.eqHighGain;
    eq.update (config.type, e);

    for (auto& d : detectors)
        d.configure (config.type, s.attack, s.release);

    stereoProc.setSideHpf (s.ellipticalFreq);
}

void ProcessingSlot::process (const float* const* in, int numCh, const float* const* sc, int numScCh,
                              const PerSampleParams& pp, int n) noexcept
{
    float* w[2]  = { work.getWritePointer (0), work.getWritePointer (1) };
    float* g[2]  = { work.getWritePointer (2), work.getWritePointer (3) };
    float* li[2] = { listen.getWritePointer (0), listen.getWritePointer (1) };

    for (int c = 0; c < numCh; ++c)
        std::copy (in[c], in[c] + n, w[c]);

    const bool ms = config.stereoMode == StereoMode::MS && numCh == 2;
    if (ms)
        stereoProc.encode (w[0], w[1], n);

    const bool wantsExternal = config.scSource == ScSource::External;
    const bool external = wantsExternal && numScCh > 0;
    sidechainMissing = wantsExternal && numScCh == 0;
    const bool feedback = ! external && config.topology == Topology::FeedBack;

    const float maxStepDb = kFeedbackMaxStepDb48k * (float) (48000.0 / sampleRate);
    const bool useLookahead = config.lookaheadSamples > 0;
    gain::CurveParams cp;
    cp.direction = config.direction;

    for (int c = 0; c < kMaxChannels; ++c)
        gainPeakDb[c] = 0.0f;

    for (int i = 0; i < n; ++i)
    {
        // ---- Detektorquelle (1.2) ----
        float d[2] = { 0.0f, 0.0f };
        if (external)
        {
            if (numScCh == 1)
            {
                d[0] = d[1] = sc[0][i];                     // Mono-SC auf beide Detektorkanäle
            }
            else if (numCh == 2)
            {
                d[0] = sc[0][i];                            // Stereo-SC bleibt kanalgetrennt
                d[1] = sc[1][i];
                if (ms)
                    stereo::encodeMS (d[0], d[1], d[0], d[1]);
            }
            else
            {
                d[0] = 0.5f * (sc[0][i] + sc[1][i]);
            }
        }
        else if (feedback)
        {
            d[0] = fbPrev[0];
            d[1] = fbPrev[1];
        }
        else
        {
            d[0] = w[0][i];
            if (numCh == 2) d[1] = w[1][i];
        }

        // ---- Emphasis -> Detector-EQ -> Peak/RMS + Ballistik ----
        float lev[2] = { kMinDb, kMinDb };
        for (int c = 0; c < numCh; ++c)
        {
            const float e = eq.process (c, d[c]);
            li[c][i] = e;
            lev[c] = detectors[c].process (e, pp.blend[i]);
        }

        // ---- Channel Link -> Gain-Computer ----
        const float maxLev = numCh == 2 ? std::max (lev[0], lev[1]) : lev[0];
        cp.thresholdDb   = pp.threshold[i];
        cp.ratio         = pp.ratio[i];
        cp.kneeDb        = models::effectiveKneeDb (config.type, pp.knee[i]);
        cp.upwardFloorDb = pp.floor[i];
        cp.upwardRatio   = pp.upRatio[i];

        // M/S: Ziel (M+S / Mid / Side) als geglättetes Gewicht je Kanal, Side mit eigenem Threshold-Versatz.
        // Wird nur ein Kanal bearbeitet, entfällt der Link (sonst würde z. B. der laute Mid-Pegel die Side regeln).
        const float wMs[2] = { ms ? pp.msWeight[0][i] : 1.0f, ms ? pp.msWeight[1][i] : 1.0f };
        const float linkAmt = pp.link[i] * std::min (wMs[0], wMs[1]);

        for (int c = 0; c < numCh; ++c)
        {
            const float linked = numCh == 2 ? linkLevelDb (lev[c], maxLev, linkAmt) : lev[c];
            cp.thresholdDb = pp.threshold[i] + (ms && c == 1 ? pp.sideOffset[i] : 0.0f);
            float gDb = wMs[c] * gain::computeGainDb (linked, cp);
            if (feedback)  // Stabilitäts-Limit im Rückkopplungskreis
                gDb = std::clamp (gDb, prevGainDb[c] - maxStepDb, prevGainDb[c] + maxStepDb);
            prevGainDb[c] = gDb;

            // Look-ahead is never active with Feed-Back, so fbPrev always sees the undelayed gain
            const float gl = dbToLin (useLookahead ? lookahead[c].process (gDb) : gDb);
            g[c][i] = gl;
            // Feed-Back: Signal nach der Gain-Reduction, wirkt erst im nächsten Sample (1-Sample-Delay)
            fbPrev[c] = flushDenormal (w[c][i] * gl);

            if (std::abs (gDb) > std::abs (gainPeakDb[c]))
                gainPeakDb[c] = gDb;
        }
    }

    // Look-ahead: the audio waits for its (already shaped) gain
    if (useLookahead)
        for (int c = 0; c < numCh; ++c)
            lookaheadDelay.process (c, w[c], w[c], n);

    if (numCh == 1)
    {
        std::copy (w[0], w[0] + n, w[1]);
        std::copy (g[0], g[0] + n, g[1]);
    }

    // ---- Oversampling-Wrapper: Gain Reduction -> typabhängige Sättigung ----
    auto block = juce::dsp::AudioBlock<float> (work).getSubBlock (0, (size_t) n);
    const auto type = config.type;
    oversampling.process (block, [this, type, numCh] (juce::dsp::AudioBlock<float>& b)
    {
        const auto len = b.getNumSamples();
        for (int c = 0; c < numCh; ++c)
        {
            float* a = b.getChannelPointer ((size_t) c);
            const float* gg = b.getChannelPointer ((size_t) c + 2);
            auto& sat = saturation[c];
            for (size_t j = 0; j < len; ++j)
                a[j] = sat.process (type, a[j] * gg[j]);
        }
    });

    // ---- M/S-Rückwandlung ----
    if (ms)
    {
        stereo::StereoProcessor::decode (w[0], w[1], n);
        // SC Listen: nur den Teil hören, der tatsächlich geregelt wird (Ziel MID / SIDE)
        for (int i = 0; i < n; ++i)
        {
            li[0][i] *= pp.msWeight[0][i];
            li[1][i] *= pp.msWeight[1][i];
        }
        stereo::StereoProcessor::decode (li[0], li[1], n);
    }

    // ---- Auffüllen auf die konstante Gesamtlatenz (Audio und SC Listen) ----
    for (int c = 0; c < numCh; ++c)
    {
        pad.process (c, w[c], out.getWritePointer (c), n);
        listenPad.process (c, li[c], li[c], n);
    }
}

// =====================================================================================
// MultiModeCompressorDSP
// =====================================================================================
void MultiModeCompressorDSP::prepare (double sr, int maxBlockSize)
{
    sampleRate = sr > 1.0 ? sr : 48000.0;
    maxBlock = std::max (16, maxBlockSize);

    // Total latency = largest oversampling latency + largest look-ahead (constant for all settings)
    maxLookahead = (int) std::lround (kMaxLookaheadMs * 0.001 * sampleRate);
    {
        OversamplingStage probe;
        probe.prepare (sampleRate, maxBlock);
        latency = probe.getMaxLatencySamples() + maxLookahead;
    }

    for (auto& s : slots)
        s.prepare (sampleRate, maxBlock, latency, maxLookahead);

    dryDelay.prepare (latency);
    dryDelay.setDelay (latency);
    autoGain.prepare (sampleRate);
    autoGainSide.prepare (sampleRate);

    const double smooth = kParamSmoothMs * 0.001;
    const double flag = kFlagFadeMs * 0.001;
    for (auto* v : { &inputGain, &outputTrim, &dryWet, &threshold, &ratio, &knee, &floorDb, &link, &blend, &upRatio, &sideOffset, &midWeight, &sideWeight })
        v->reset (sampleRate, smooth);
    for (auto* v : { &diffWeight, &listenWeight, &autoGainWeight })
        v->reset (sampleRate, flag);

    dry.setSize (kMaxChannels, maxBlock);
    scCopy.setSize (kMaxChannels, maxBlock);
    ramps.setSize (10, maxBlock);
    inPower.assign ((size_t) maxBlock, 0.0f);
    inPowerSide.assign ((size_t) maxBlock, 0.0f);

    prepared = true;
    reset();
}

void MultiModeCompressorDSP::reset() noexcept
{
    for (auto& s : slots) s.reset();
    dryDelay.reset();
    autoGain.reset();
    autoGainSide.reset();
    active = 0;
    fading = false;
    firstBlock = true;
    needsReset = false;
    prerollRemaining = fadePos = 0;
    waveCounter = 0;
    waveIn = waveOut = waveGain = 0.0f;
    scSilentSamples = 0;
}

int MultiModeCompressorDSP::lookaheadSamplesFor (const ParameterSnapshot& s, int numScCh) const noexcept
{
    // Look-ahead needs a detector that sees the input before the gain stage: not with Feed-Back on the
    // internal signal (the detector listens to the output), and not for models that do not offer it.
    const bool externalSc = s.scSource == (int) ScSource::External && numScCh > 0;
    const bool feedback = s.topology == (int) Topology::FeedBack && ! externalSc;
    if (feedback || ! models::supportsLookahead ((CompressorType) s.type))
        return 0;
    const int samples = (int) std::lround (kLookaheadMs[s.lookahead] * 0.001 * sampleRate);
    return std::clamp (samples, 0, maxLookahead);
}

void MultiModeCompressorDSP::handleConfigChange (const SlotConfig& target) noexcept
{
    auto& cur = slots[active];
    if (target == cur.getConfig())
        return;

    if (firstBlock)
    {
        // Erster Block nach prepare/reset: direkt übernehmen, kein Crossfade nötig
        cur.setConfig (target);
        return;
    }

    if (fading)
        return;  // nächster Wechsel nach Ende der laufenden Überblendung

    const bool osChange = target.oversampling != cur.getConfig().oversampling;
    auto& next = slots[1 - active];
    next.copyDetectorStateFrom (cur);
    next.setConfig (target);

    fading = true;
    // Vorlauf: Latenz-Padding plus volle FIR-Länge der Oversampling-Filter (≈ 2 x Latenz),
    // damit der neue Slot vor dem Einblenden komplett eingeschwungen ist.
    prerollRemaining = 2 * latency + 32;
    fadePos = 0;
    fadeLen = std::max (1, (int) std::lround ((osChange ? kOversamplingFadeMs : kTransitionMs) * 0.001 * sampleRate));
}

void MultiModeCompressorDSP::process (const ParameterSnapshot& snapshot, float* const* channels, int numInCh,
                                      int numOutCh, const float* const* sidechain, int numScCh, int numSamples,
                                      MeterSink* sink) noexcept
{
    if (! prepared || channels == nullptr || numSamples <= 0)
        return;

    const auto s = snapshot.sanitized();
    const int numCh = std::clamp (numInCh, 1, kMaxChannels);
    numOutCh = std::clamp (numOutCh, 1, kMaxChannels);
    numScCh = sidechain != nullptr ? std::clamp (numScCh, 0, kMaxChannels) : 0;

    // Externe SC: Bus vorhanden, aber stumm? (Bitwig liefert den SC-Bus immer, auch wenn nichts geroutet ist)
    if (s.scSource == (int) ScSource::External && numScCh > 0)
    {
        float pk = 0.0f;
        for (int c = 0; c < numScCh; ++c)
            for (int i = 0; i < numSamples; ++i)
                pk = std::max (pk, std::abs (sanitize (sidechain[c][i])));
        scSilentSamples = pk < 1.0e-5f ? std::min (scSilentSamples + numSamples, 1 << 30) : 0;   // unter -100 dBFS
    }
    else
    {
        scSilentSamples = 0;
    }

    if (needsReset)
        reset();

    // ---- Zielwerte (einmal pro Block) ----
    inputGain.setTargetValue (dbToLin (s.inputGain));
    outputTrim.setTargetValue (dbToLin (s.outputTrim));
    dryWet.setTargetValue (s.dryWet);
    threshold.setTargetValue (s.threshold);
    ratio.setTargetValue (s.ratio);
    knee.setTargetValue (s.knee);
    floorDb.setTargetValue (s.upwardFloor);
    link.setTargetValue (s.channelLink);
    blend.setTargetValue (s.peakRms);
    upRatio.setTargetValue (s.upwardRatio);
    sideOffset.setTargetValue (s.sideThreshold);
    midWeight.setTargetValue (s.msTarget == 2 ? 0.0f : 1.0f);
    sideWeight.setTargetValue (s.msTarget == 1 ? 0.0f : 1.0f);
    diffWeight.setTargetValue (s.diff ? 1.0f : 0.0f);
    listenWeight.setTargetValue (s.scListen ? 1.0f : 0.0f);
    autoGainWeight.setTargetValue (s.autoGainEnabled ? 1.0f : 0.0f);

    if (firstBlock)
    {
        for (auto* v : { &inputGain, &outputTrim, &dryWet, &threshold, &ratio, &knee, &floorDb, &link, &blend, &upRatio, &sideOffset, &midWeight, &sideWeight,
                         &diffWeight, &listenWeight, &autoGainWeight })
            v->setCurrentAndTargetValue (v->getTargetValue());
    }

    const auto speed = (AutoGainSpeed) s.autoGainSpeed;
    if (speed != lastSpeed)
    {
        autoGain.setSpeed (speed);
        autoGainSide.setSpeed (speed);
        lastSpeed = speed;
    }

    SlotConfig target;
    target.type = (CompressorType) s.type;
    target.direction = (Direction) s.direction;
    target.topology = (Topology) s.topology;
    target.stereoMode = numCh == 2 ? (StereoMode) s.stereoMode : StereoMode::Classic; // Mono-Fallback
    target.scSource = (ScSource) s.scSource;
    target.oversampling = s.oversampling;
    target.lookaheadSamples = lookaheadSamplesFor (s, numScCh);
    handleConfigChange (target);
    firstBlock = false;

    meters = {};
    meters.numChannels = numCh;
    inPeakLin[0] = inPeakLin[1] = outPeakLin[0] = outPeakLin[1] = detectPeakLin = 0.0f;
    meters.midSide = target.stereoMode == StereoMode::MS;

    for (int pos = 0; pos < numSamples;)
    {
        const int n = std::min (maxBlock, numSamples - pos);
        float* ch[kMaxChannels] = { channels[0] + pos, numCh > 1 ? channels[1] + pos : nullptr };
        const float* sc[kMaxChannels] = { numScCh > 0 ? sidechain[0] + pos : nullptr,
                                          numScCh > 1 ? sidechain[1] + pos : nullptr };

        processChunk (s, ch, numCh, sc, numScCh, n, sink);

        // ---- Kanalrouting (9) ----
        if (numOutCh == 2 && numCh == 1)
        {
            float* io[2] = { channels[0] + pos, channels[1] + pos };
            stereo::upmixMonoToStereo (io, n);
        }
        else if (numOutCh == 1 && numCh == 2)
        {
            float* io[2] = { channels[0] + pos, channels[1] + pos };
            stereo::downmixStereoToMono (io, n);
        }
        pos += n;
    }

    for (int c = 0; c < kMaxChannels; ++c)
    {
        meters.inputPeakDb[c] = linToDb (inPeakLin[c]);
        meters.outputPeakDb[c] = linToDb (outPeakLin[c]);
    }
    meters.detectInDb = linToDb (detectPeakLin);
    meters.autoGainDb = autoGain.getGainDb();
    meters.autoGainFrozen = autoGain.isFrozen();
    meters.sidechainMissing = slots[active].isSidechainMissing();
    meters.sidechainSilent = scSilentSamples > (int) (0.3 * sampleRate);
}

void MultiModeCompressorDSP::processChunk (const ParameterSnapshot& s, float* const* ch, int numCh,
                                           const float* const* sc, int numScCh, int n, MeterSink* sink) noexcept
{
    const float invCh = 1.0f / (float) numCh;
    // M/S: Auto-Gain getrennt für Mid und Side, damit die Kompression die M/S-Balance nicht verschiebt
    const bool msAg = s.stereoMode == (int) StereoMode::MS && numCh == 2;

    // ---- Input Gain + Eingangsmeter ----
    for (int i = 0; i < n; ++i)
    {
        const float gIn = inputGain.getNextValue();
        float p = 0.0f;
        for (int c = 0; c < numCh; ++c)
        {
            const float x = sanitize (ch[c][i]) * gIn;
            ch[c][i] = x;
            p += x * x;
            const float a = std::abs (x);
            inPeakLin[c] = std::max (inPeakLin[c], a);
        }
        inPower[(size_t) i] = p * invCh;
        float shown = numCh == 2 ? std::max (std::abs (ch[0][i]), std::abs (ch[1][i])) : std::abs (ch[0][i]);
        if (msAg)
        {
            const float mid = 0.5f * (ch[0][i] + ch[1][i]), side = 0.5f * (ch[0][i] - ch[1][i]);
            inPower[(size_t) i] = mid * mid;
            inPowerSide[(size_t) i] = side * side;
            // Anzeige: das Signal, das tatsächlich komprimiert wird
            shown = s.msTarget == 1 ? std::abs (mid) : s.msTarget == 2 ? std::abs (side) : std::max (std::abs (mid), std::abs (side));
        }
        waveIn = std::max (waveIn, shown);
        detectPeakLin = std::max (detectPeakLin, shown);
    }

    // ---- Dry-Referenz (nach Input Gain, vor M/S/Oversampling), um die Wet-Latenz verzögert ----
    for (int c = 0; c < numCh; ++c)
        dryDelay.process (c, ch[c], dry.getWritePointer (c), n);

    // ---- Sidechain kopieren (Ausgangskanäle dürfen sich mit SC-Kanälen überlappen) ----
    const float* scp[kMaxChannels] = { nullptr, nullptr };
    for (int c = 0; c < numScCh; ++c)
    {
        std::copy (sc[c], sc[c] + n, scCopy.getWritePointer (c));
        scp[c] = scCopy.getReadPointer (c);
    }

    // ---- Kontinuierliche Parameter pro Sample ----
    float* r[10];
    for (int k = 0; k < 10; ++k) r[k] = ramps.getWritePointer (k);
    for (int i = 0; i < n; ++i)
    {
        r[0][i] = threshold.getNextValue();
        r[1][i] = ratio.getNextValue();
        r[2][i] = knee.getNextValue();
        r[3][i] = floorDb.getNextValue();
        r[4][i] = link.getNextValue();
        r[5][i] = blend.getNextValue();
        r[6][i] = upRatio.getNextValue();
        r[7][i] = sideOffset.getNextValue();
        r[8][i] = midWeight.getNextValue();
        r[9][i] = sideWeight.getNextValue();
    }
    const PerSampleParams pp { r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], { r[8], r[9] } };

    // ---- Slots ----
    const float* in[kMaxChannels] = { ch[0], numCh > 1 ? ch[1] : nullptr };
    auto& A = slots[active];
    auto& B = slots[1 - active];
    A.updateBlockParams (s);
    A.process (in, numCh, scp, numScCh, pp, n);
    if (fading)
    {
        B.updateBlockParams (s);
        B.process (in, numCh, scp, numScCh, pp, n);
    }

    const auto& G = fading ? B : A;
    for (int c = 0; c < numCh; ++c)
    {
        const float gp = G.getGainPeakDb (c);
        if (std::abs (gp) > std::abs (meters.gainDb[c]))
            meters.gainDb[c] = gp;
        if (std::abs (gp) > std::abs (waveGain))
            waveGain = gp;
    }

    // ---- Überblendung, Auto-Gain, Trim, Mix/Diff, SC Listen ----
    const bool wasFading = fading;
    for (int i = 0; i < n; ++i)
    {
        float a = 0.0f;
        if (wasFading)
        {
            if (prerollRemaining > 0) { --prerollRemaining; a = 0.0f; }
            else
            {
                // Raised-Cosine statt linearer Rampe: kein Steigungssprung an Anfang/Ende der Blende
                const float t = std::min (1.0f, (float) fadePos / (float) fadeLen);
                a = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::pi * t);
                ++fadePos;
            }
        }

        float wet[2], lis[2];
        float outPow = 0.0f;
        for (int c = 0; c < numCh; ++c)
        {
            const float wa = A.getOutput (c)[i];
            const float la = A.getListen (c)[i];
            wet[c] = wasFading ? (1.0f - a) * wa + a * B.getOutput (c)[i] : wa;
            lis[c] = wasFading ? (1.0f - a) * la + a * B.getListen (c)[i] : la;
            outPow += wet[c] * wet[c];
        }
        // Delta = was der Kompressor entfernt/hinzufügt, VOR Auto-Gain und Trim
        // (nach Auto-Gain wäre die Differenz fast null, weil Auto-Gain den Pegel wieder angleicht)
        const float wetRaw[2] = { wet[0], numCh > 1 ? wet[1] : 0.0f };

        const float agW = autoGainWeight.getNextValue();
        float gAuto = 1.0f;
        if (msAg)
        {
            // Mid und Side einzeln an ihren Eingangspegel angleichen, dann zurück nach L/R
            float wm, ws;
            stereo::encodeMS (wet[0], wet[1], wm, ws);
            const float agM = autoGain.process (inPower[(size_t) i], wm * wm);
            const float agS = autoGainSide.process (inPowerSide[(size_t) i], ws * ws);
            const float gm = agW == 0.0f ? 1.0f : 1.0f + agW * (agM - 1.0f);
            const float gs = agW == 0.0f ? 1.0f : 1.0f + agW * (agS - 1.0f);
            stereo::decodeMS (wm * gm, ws * gs, wet[0], wet[1]);
        }
        else
        {
            const float ag = autoGain.process (inPower[(size_t) i], outPow * invCh);
            gAuto = agW == 0.0f ? 1.0f : 1.0f + agW * (ag - 1.0f);
        }
        const float trim = outputTrim.getNextValue();
        const float mix = dryWet.getNextValue();
        const float dW = diffWeight.getNextValue();
        const float lW = listenWeight.getNextValue();

        for (int c = 0; c < numCh; ++c)
        {
            const float dr = dry.getReadPointer (c)[i];
            const float normal = wet[c] * gAuto * trim;

            float o;
            if (mix >= 1.0f)      o = normal;                 // 100 % Wet: kein Dry-Anteil
            else if (mix <= 0.0f) o = dr;                     // 0 % Wet: kein Wet-Anteil
            else                  o = normal * mix + dr * (1.0f - mix);

            if (dW > 0.0f) o = (1.0f - dW) * o + dW * (wetRaw[c] - dr);   // Delta (vor Auto-Gain/Trim)
            if (lW > 0.0f) o = (1.0f - lW) * o + lW * lis[c];          // SC Listen: umgeht Kompression, AG, Trim

            if (! std::isfinite (o))
            {
                o = 0.0f;
                needsReset = true;  // Zustände im nächsten Block zurücksetzen
            }
            ch[c][i] = o;
            const float ao = std::abs (o);
            outPeakLin[c] = std::max (outPeakLin[c], ao);
            waveOut = std::max (waveOut, ao);
        }

        if (sink != nullptr && ++waveCounter >= 256)
        {
            sink->pushWaveform (waveIn, waveOut, waveGain);
            waveCounter = 0;
            waveIn = waveOut = waveGain = 0.0f;
        }
    }

    if (wasFading && prerollRemaining == 0 && fadePos >= fadeLen)
    {
        active = 1 - active;
        fading = false;
    }
}
} // namespace mmc
