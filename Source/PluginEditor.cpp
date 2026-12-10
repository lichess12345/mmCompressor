#include "PluginEditor.h"
#include "CompressorModels.h"
#include "Presets.h"

using namespace mmc::gui::colours;
namespace pid = mmc::params::id;

namespace
{
juce::RangedAudioParameter& param (juce::AudioProcessorValueTreeState& s, const char* id)
{
    auto* p = s.getParameter (id);
    jassert (p != nullptr);
    return *p;
}
} // namespace

CompressorMainView::CompressorMainView (MultiModeCompressorProcessor& p)
    : proc (p), apvts (p.getState()),
      typeTabs (param (apvts, pid::type), { "DIGITAL", "VCA", "FET", "OPTO", "TUBE", "PWM" }, "tab"),
      display (apvts),
      directionSeg (param (apvts, pid::direction), { "DOWN", "UP", "DUAL" }, "block"),
      topologySeg (param (apvts, pid::topology), { "FEED-FWD", "FEED-BACK" }, "block"),
      stereoSeg (param (apvts, pid::stereoMode), { "L / R", "M / S" }, "block"),
      msTargetSeg (param (apvts, pid::msTarget), { "M+S", "MID", "SIDE" }, "block"),
      lookaheadSeg (param (apvts, pid::lookahead), { "OFF", "0.5", "1", "2 ms" }, "block"),
      threshold (apvts, pid::threshold, "Threshold"),
      ratio (apvts, pid::ratio, "Ratio"),
      knee (apvts, pid::knee, "Knee / Curve"),
      attack (apvts, pid::attack, "Attack"),
      release (apvts, pid::release, "Release"),
      upRatio (apvts, pid::upwardRatio, "Upward"),
      floorBar (apvts, pid::upwardFloor, "Upward Floor"),
      linkBar (apvts, pid::channelLink, "Channel Link"),
      blendBar (apvts, pid::peakRms, "Peak / RMS"),
      hpfBar (apvts, pid::ellipticalFreq, "Side-HPF (M/S)"),
      mixBar (apvts, pid::dryWet, "Dry / Wet"),
      inputBar (apvts, pid::inputGain, "Volume In"),
      outputBar (apvts, pid::outputTrim, "Volume Out"),
      sideBar (apvts, pid::sideThreshold, "Side Threshold (+/-)"),
      agSpeedSeg (param (apvts, pid::autoGainSpeed), { "FAST", "MED", "SLOW" }, "block"),
      scSourceSeg (param (apvts, pid::scSource), { "INTERNAL", "EXTERNAL" }, "block"),
      midQBar (apvts, pid::eqMidQ, "Mid Q"),
      eqView (apvts)
{
    setLookAndFeel (&lnf);
    waveScratch.resize (512);

    // ---- Header ----
    for (auto* b : { &prevBtn, &nextBtn, &presetBtn, &saveBtn }) addAndMakeVisible (*b);
    prevBtn.onClick = [this] { stepPreset (-1); };
    nextBtn.onClick = [this] { stepPreset (1); };
    presetBtn.onClick = [this] { showPresetMenu(); };
    saveBtn.onClick = [this] { askSavePreset(); };
    saveBtn.setTooltip ("Aktuelle Einstellung als eigenes Preset speichern (Dokumente/mmCompressor Presets)");

    addAndMakeVisible (typeTabs);
    typeTabs.setTooltips ({ "Digital: transparent, keine Saettigung", "VCA: knackig, lineare Release, subtile 3rd-Order-Waerme",
                            "FET: ultraschnell, programmabhaengige Release, asymmetrische Saettigung",
                            "Opto: breites Knee, S-Kurven-Attack, zweistufige Release",
                            "Tube / Vari-Mu: gekruemmte Kennlinie, Ratio steigt mit dem Pegel, 2nd/3rd Order",
                            "PWM: sehr schnelle Peak-Reaktion, linear, keine Saettigung" });

    osBox.addItemList (mmc::params::oversamplingChoices(), 1);
    osBox.setTooltip ("Oversampling fuer Gain Reduction und Saettigung. Die Latenz bleibt in jeder Stufe gleich.");
    addAndMakeVisible (osBox);
    osAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (apvts, pid::oversampling, osBox);
    for (auto* l : { &osLabel, &abLabel, &topologyLabel, &stereoLabel, &lookaheadLabel })
    {
        l->setFont (juce::Font (juce::FontOptions (10.0f)));
        l->setJustificationType (juce::Justification::centredLeft);
        addAndMakeVisible (*l);
    }
    osLabel.setText ("OVERSAMPLING", juce::dontSendNotification);
    abLabel.setText ("A / B", juce::dontSendNotification);
    topologyLabel.setText ("TOPOLOGY", juce::dontSendNotification);
    stereoLabel.setText ("STEREO", juce::dontSendNotification);
    lookaheadLabel.setText ("LOOKAHEAD", juce::dontSendNotification);

    for (auto* b : { &aBtn, &bBtn, &copyBtn })
    {
        b->getProperties().set ("tab", true);
        addAndMakeVisible (*b);
    }
    aBtn.onClick = [this] { proc.selectAB (0); refreshAB(); };
    bBtn.onClick = [this] { proc.selectAB (1); refreshAB(); };
    copyBtn.onClick = [this] { proc.copyCurrentToOther(); };
    copyBtn.setTooltip ("Aktuelle Einstellung in den anderen A/B-Speicher kopieren");
    refreshAB();

    // ---- Centre ----
    addAndMakeVisible (display);
    addAndMakeVisible (meters);
    display.setTooltip ("Threshold-Linie ziehen, Ratio-Punkt auf der Kurve ziehen (oder Mausrad), Floor-Linie ziehen. Doppelklick = Default.");

    // ---- Right panel ----
    diffBtn.setComponentID ("warn");
    listenBtn.setComponentID ("warn");
    for (auto* b : { &diffBtn, &listenBtn }) { b->setClickingTogglesState (true); addAndMakeVisible (*b); }
    diffAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (apvts, pid::diff, diffBtn);
    listenAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (apvts, pid::scListen, listenBtn);
    diffBtn.setTooltip ("Delta: nur das hoeren, was der Kompressor entfernt bzw. hinzufuegt (vor Auto Gain und Volume Out)");
    listenBtn.setTooltip ("SC Listen: das hoeren, worauf der Kompressor reagiert (Typ-Emphasis + Detector-EQ; bei M/S nur der bearbeitete Teil). Bei Digital und flachem EQ klingt das wie der Eingang.");

    for (auto* c : std::initializer_list<juce::Component*> { &directionSeg, &topologySeg, &stereoSeg, &threshold, &ratio, &knee,
                                                             &attack, &release, &upRatio, &floorBar, &linkBar, &blendBar, &hpfBar, &mixBar,
                                                             &inputBar, &outputBar, &agSpeedSeg, &msTargetSeg, &lookaheadSeg, &sideBar, &scSourceSeg, &midQBar, &eqView })
        addAndMakeVisible (*c);
    directionSeg.setTooltips ({ "Downward: oberhalb des Thresholds absenken", "Upward: unterhalb des Thresholds anheben (bis Floor, max. +18 dB)",
                                "Dual: beides am selben Threshold (Ratio = Absenken, Upward = Anheben)" });
    upRatio.slider.setTooltip ("Upward-Ratio (UP und DUAL): wie stark leise Anteile unter dem Threshold angehoben werden (bis Floor, max. +18 dB).");
    ratio.slider.setTooltip ("Ratio fuer das Absenken ueber dem Threshold (DOWN und DUAL). Bei UP regelt der Upward-Knopf.");
    msTargetSeg.setTooltips ({ "M/S: Mid und Side komprimieren", "M/S: nur Mid komprimieren, Side bleibt unberuehrt",
                               "M/S: nur Side komprimieren, Mid bleibt unberuehrt" });
    linkBar.slider.setTooltip ("Channel Link. 100 % = beide Kanaele gleich stark regeln. Bei M/S unter 100 %: Mid wird staerker komprimiert als Side, das Stereobild wird breiter.");
    sideBar.slider.setTooltip ("M/S: Threshold der Side relativ zum Threshold (Mid). +6 dB = Side wird spaeter komprimiert.");
    knee.slider.setTooltip ("Knee-Breite. Bei FET, Opto und Tube formt der Regler zusaetzlich die Modellkruemmung.");
    lookaheadSeg.setTooltips ({ "Lookahead aus", "Gain Reduction 0.5 ms vor der Spitze einblenden",
                                "Gain Reduction 1 ms vor der Spitze einblenden",
                                "Gain Reduction 2 ms vor der Spitze einblenden (faengt auch die schnellsten Transienten)" });

    autoGainBtn.setClickingTogglesState (true);
    autoGainBtn.setComponentID ("block");
    autoGainBtn.setTooltip ("I/O Auto-Gain: Ausgangspegel folgt dem Eingangspegel (+18 / -12 dB, Freeze unter -50 dBFS)");
    addAndMakeVisible (autoGainBtn);
    autoGainAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (apvts, pid::autoGainEnabled, autoGainBtn);

    eqView.setTooltip ("Detector-EQ (nur Detektorweg): Punkte ziehen, Mausrad auf MID = Q, Doppelklick = 0 dB");

    presetIndex = 0;
    presetBtn.setButtonText (proc.currentPresetName);

    setSize (baseW, baseH);
    startTimerHz (30);
}

CompressorMainView::~CompressorMainView()
{
    setLookAndFeel (nullptr);
}

void CompressorMainView::refreshAB()
{
    aBtn.setToggleState (proc.getABSlot() == 0, juce::dontSendNotification);
    bBtn.setToggleState (proc.getABSlot() == 1, juce::dontSendNotification);
    copyBtn.setButtonText (proc.getABSlot() == 0 ? "A>B" : "B>A");
}

void CompressorMainView::stepPreset (int delta)
{
    const auto& list = mmc::presets::factory();
    const int n = (int) list.size();
    presetIndex = ((presetIndex + delta) % n + n) % n;
    mmc::presets::applyFactory (apvts, list[(size_t) presetIndex]);
    proc.currentPresetName = list[(size_t) presetIndex].name;
    presetBtn.setButtonText (proc.currentPresetName);
}

void CompressorMainView::showPresetMenu()
{
    juce::PopupMenu m;
    const auto& list = mmc::presets::factory();
    m.addSectionHeader ("Factory");
    for (int i = 0; i < (int) list.size(); ++i)
        m.addItem (i + 1, list[(size_t) i].name, true, proc.currentPresetName == list[(size_t) i].name);

    const auto files = mmc::presets::userPresetFiles();
    m.addSeparator();
    m.addSectionHeader ("Meine Presets");
    if (files.isEmpty()) m.addItem (-1, "(noch keine - SAVE benutzen)", false);
    for (int i = 0; i < files.size(); ++i)
        m.addItem (1000 + i, files[i].getFileNameWithoutExtension(), true, files[i].getFileNameWithoutExtension() == proc.currentPresetName);
    m.addSeparator();
    m.addItem (900, "Aktuelle Einstellung speichern ...");
    m.addItem (901, "Preset-Ordner oeffnen");

    juce::Component::SafePointer<CompressorMainView> safe (this);
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (presetBtn), [safe, files] (int r)
    {
        if (safe == nullptr || r == 0) return;
        auto& self = *safe;
        const auto& fl = mmc::presets::factory();
        if (r >= 1 && r <= (int) fl.size())
        {
            self.presetIndex = r - 1;
            mmc::presets::applyFactory (self.apvts, fl[(size_t) (r - 1)]);
            self.proc.currentPresetName = fl[(size_t) (r - 1)].name;
        }
        else if (r >= 1000 && r < 1000 + files.size())
        {
            if (mmc::presets::loadUserPreset (self.apvts, files[r - 1000]))
                self.proc.currentPresetName = files[r - 1000].getFileNameWithoutExtension();
        }
        else if (r == 900) self.askSavePreset();
        else if (r == 901)
        {
            auto dir = mmc::presets::userPresetFolder();
            dir.createDirectory();
            dir.startAsProcess();
        }
        self.presetBtn.setButtonText (self.proc.currentPresetName);
    });
}

void CompressorMainView::askSavePreset()
{
    auto* w = new juce::AlertWindow ("Preset speichern", "Name fuer das Preset:", juce::MessageBoxIconType::NoIcon, this);
    w->addTextEditor ("name", proc.currentPresetName + " (eigen)");
    w->addButton ("Speichern", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Abbrechen", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    juce::Component::SafePointer<CompressorMainView> safe (this);
    w->enterModalState (true, juce::ModalCallbackFunction::create ([safe, w] (int r)
    {
        if (safe == nullptr || r != 1) return;
        const auto name = juce::File::createLegalFileName (w->getTextEditorContents ("name").trim());
        if (name.isEmpty()) return;
        const auto file = mmc::presets::userPresetFolder().getChildFile (name + mmc::presets::kExtension);
        if (mmc::presets::saveUserPreset (safe->apvts, file))
        {
            safe->proc.currentPresetName = name;
            safe->presetBtn.setButtonText (name);
        }
        else
        {
            juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Preset speichern",
                                                    "Das Preset konnte nicht gespeichert werden.");
        }
    }), true);
}

void CompressorMainView::timerCallback()
{
    // Waveform (lock-free ring buffer, 30 Hz)
    const int got = proc.readWaveform (waveScratch.data(), (int) waveScratch.size());
    for (int i = 0; i < got; ++i)
        display.pushPoint (waveScratch[(size_t) i].in, waveScratch[(size_t) i].out, waveScratch[(size_t) i].gainDb);

    const auto& m = proc.getMeters();
    mmc::gui::MeterStrip::Values v;
    for (int c = 0; c < 2; ++c)
    {
        v.in[c] = m.inputDb[c].load();
        v.out[c] = m.outputDb[c].load();
        v.gain[c] = m.gainDb[c].load();
    }
    v.numChannels = m.numChannels.load();
    v.midSide = m.midSide.load();
    meters.setValues (v);

    const float g = std::abs (v.gain[0]) > std::abs (v.gain[1]) ? v.gain[0] : v.gain[1];
    display.setLevels (m.detectInDb.load(), g);  // M/S: level of mid / side / both depending on the target
    display.decay();
    display.repaint();

    // Status line
    const double sr = proc.getCurrentSampleRate();
    const int lat = proc.getLatency();
    const bool agOn = apvts.getRawParameterValue (pid::autoGainEnabled)->load() > 0.5f;
    juce::String s;
    s << "LATENZ " << lat << " smp (" << juce::String (1000.0 * lat / std::max (1.0, sr), 2) << " ms)   "
      << juce::String (sr / 1000.0, 1) << " kHz";
    if (agOn)
        s << "   AUTO GAIN " << (m.autoGainDb.load() >= 0.0f ? "+" : "") << juce::String (m.autoGainDb.load(), 1) << " dB"
          << (m.autoGainFrozen.load() ? " (frozen)" : "");
    if (m.sidechainMissing.load())
        s << "   SC EXTERN FEHLT (regelt intern)";
    else if (m.sidechainSilent.load())
        s << "   SC EXTERN: KEIN SIGNAL";
    if (s != statusText)
    {
        statusText = s;
        repaint (scArea);
    }

    // Upward floor only matters for Up / Dual, side HPF only for M/S
    const bool up = juce::roundToInt (apvts.getRawParameterValue (pid::direction)->load()) != 0;
    const bool ms = juce::roundToInt (apvts.getRawParameterValue (pid::stereoMode)->load()) == 1;
    floorBar.setAlpha (up ? 1.0f : 0.35f);
    const int dirNow = juce::roundToInt (apvts.getRawParameterValue (pid::direction)->load());
    upRatio.setAlpha (dirNow != 0 ? 1.0f : 0.35f);   // Upward: UP and DUAL
    ratio.setAlpha (dirNow != 1 ? 1.0f : 0.35f);     // Ratio: DOWN and DUAL
    const juce::String ratioTitle = dirNow == 2 ? "Ratio Down" : "Ratio";
    if (ratio.label.getText() != ratioTitle)
        ratio.label.setText (ratioTitle, juce::dontSendNotification);
    hpfBar.setAlpha (ms ? 1.0f : 0.35f);
    const int msTarget = juce::roundToInt (apvts.getRawParameterValue (pid::msTarget)->load());
    msTargetSeg.setAlpha (ms ? 1.0f : 0.35f);
    sideBar.setAlpha (ms && msTarget != 1 ? 1.0f : 0.35f);
    agSpeedSeg.setAlpha (agOn ? 1.0f : 0.45f);

    // Look-ahead only where the DSP uses it: fast models, and a detector that sees the input
    // (not Feed-Back on the internal signal). Same rule as MultiModeCompressorDSP::lookaheadSamplesFor.
    {
        const auto type = (mmc::CompressorType) juce::roundToInt (apvts.getRawParameterValue (pid::type)->load());
        const bool feedBack = juce::roundToInt (apvts.getRawParameterValue (pid::topology)->load()) == 1;
        const bool externalSc = juce::roundToInt (apvts.getRawParameterValue (pid::scSource)->load()) == 1
                                && ! m.sidechainMissing.load();
        const bool active = mmc::models::supportsLookahead (type) && ! (feedBack && ! externalSc);
        if (lookaheadSeg.isEnabled() != active)
        {
            lookaheadSeg.setEnabled (active);
            lookaheadSeg.setAlpha (active ? 1.0f : 0.35f);
            lookaheadLabel.setAlpha (active ? 1.0f : 0.35f);
            lookaheadLabel.setTooltip (active ? juce::String()
                                              : "Lookahead gibt es nur bei Digital, VCA, FET und PWM im Feed-Forward-Betrieb "
                                                "(Opto und Tube leben vom ersten Transienten; bei Feed-Back hoert der Detektor den Ausgang).");
        }
    }

    // Detector EQ curve contains the model emphasis: redraw on model or EQ changes (automation too)
    {
        float key = 0.0f;
        for (auto* id : { pid::type, pid::eqLowFreq, pid::eqLowGain, pid::eqMidFreq, pid::eqMidQ, pid::eqMidGain, pid::eqHighFreq, pid::eqHighGain })
            key = key * 1.000173f + apvts.getRawParameterValue (id)->load();
        if (key != lastEqKey)
        {
            lastEqKey = key;
            eqView.repaint();
        }
    }

    if (presetBtn.getButtonText() != proc.currentPresetName)
        presetBtn.setButtonText (proc.currentPresetName);
}

void CompressorMainView::paint (juce::Graphics& g)
{
    using namespace mmc::gui;
    g.fillAll (bg);

    // Title (suite style as in EasyAudio, formerly Clarity-XL)
    const auto titleFont = juce::Font (juce::FontOptions (20.0f, juce::Font::bold));
    g.setFont (titleFont);
    // "mmCOMPRESSOR": prefix in the accent colour, name in capitals as in EasyAudio, formerly Clarity-XL
    const int prefixW = (int) std::ceil (juce::GlyphArrangement::getStringWidth (titleFont, "mm"));
    g.setColour (accent); g.drawText ("mm", 18, 10, prefixW + 2, 28, juce::Justification::left);
    g.setColour (text); g.drawText ("COMPRESSOR", 18 + prefixW + 1, 10, 160, 28, juce::Justification::left);
    g.setFont (juce::Font (juce::FontOptions (11.0f)));
    g.setColour (textDim); g.drawText ("v1.2.0", 18, 34, 60, 12, juce::Justification::left);

    // Sidechain strip
    {
        auto sa = scArea.toFloat();
        drawPanel (g, sa);
        g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        g.setColour (textDim);
        g.drawText ("SIDECHAIN", (int) sa.getX() + 14, (int) sa.getY() + 8, 200, 14, juce::Justification::left);
        g.drawText ("DETECTOR EQ  (nur Detektorweg)", (int) sa.getX() + 214, (int) sa.getY() + 8, 300, 14, juce::Justification::left);
        g.setColour (panelLine);
        g.drawVerticalLine ((int) sa.getX() + 204, sa.getY() + 10, sa.getBottom() - 10);
        g.setFont (juce::Font (juce::FontOptions (10.5f)));
        g.setColour (statusText.contains ("FEHLT") || statusText.contains ("KEIN SIGNAL") ? warn : textDim);
        g.drawText (statusText, (int) sa.getRight() - 470, (int) sa.getY() + 8, 456, 14, juce::Justification::right);
    }

    // Right panel
    auto rp = rightArea.toFloat();
    drawPanel (g, rp);
    const float x = rp.getX() + 14.0f, right = rp.getRight() - 14.0f;
    drawSection (g, "MONITOR", x, 60.0f, right);
    drawSection (g, "DYNAMICS", x, 150.0f, right);
    drawSection (g, "ADVANCED", x, 350.0f, right);
    drawSection (g, "VOLUME", x, 656.0f, std::min (right, (float) autoGainBtn.getX() - 8.0f));
}

void CompressorMainView::resized()
{
    auto all = getLocalBounds();
    all.removeFromTop (46);
    rightArea = all.removeFromRight (300).reduced (10, 0).withTrimmedBottom (12);
    auto left = all.reduced (12, 4).withTrimmedBottom (8);
    meters.setBounds (left.removeFromRight (76));
    left.removeFromRight (8);
    scArea = left.removeFromBottom (128);
    left.removeFromBottom (10);
    display.setBounds (left);

    // ---- Header ----
    {
        auto pb = juce::Rectangle<int> (196, 13, 316, 28);
        prevBtn.setBounds (pb.removeFromLeft (26));
        saveBtn.setBounds (pb.removeFromRight (46));
        pb.removeFromRight (4);
        nextBtn.setBounds (pb.removeFromRight (26));
        presetBtn.setBounds (pb.reduced (4, 0));

        typeTabs.setBounds (518, 11, 346, 28);

        const int hx = 880;
        osLabel.setBounds (hx, 2, 80, 12);  osBox.setBounds (hx, 15, 74, 24);
        abLabel.setBounds (hx + 82, 2, 80, 12);
        aBtn.setBounds (hx + 82, 15, 26, 24);
        bBtn.setBounds (hx + 110, 15, 26, 24);
        copyBtn.setBounds (hx + 138, 15, 34, 24);
    }

    // ---- Right panel ----
    const int x0 = rightArea.getX() + 14, w = rightArea.getWidth() - 28;
    diffBtn.setBounds (x0, 80, w / 2 - 4, 30);
    listenBtn.setBounds (x0 + w / 2 + 4, 80, w / 2 - 4, 30);
    directionSeg.setBounds (x0, 116, w, 24);

    threshold.setBounds (x0, 170, 130, 166);
    {
        const int sx = x0 + 136, sw = (w - 136) / 2;
        mmc::gui::Knob* small[] = { &ratio, &knee, &attack, &release };
        for (int i = 0; i < 4; ++i)
            small[i]->setBounds (sx + (i % 2) * sw, 168 + (i / 2) * 88, sw, 86);
    }

    {
        const int colW = (w - 12) / 2;
        mmc::gui::Bar* bars[] = { &floorBar, &linkBar, &blendBar, &hpfBar, &mixBar };
        for (int i = 0; i < 5; ++i)
            bars[i]->setBounds (x0 + (i % 2) * (colW + 12), 372 + (i / 2) * 50, colW, 40);

        // Topology and stereo next to / below dry/wet
        topologyLabel.setBounds (x0 + colW + 12, 472, colW, 14);
        topologySeg.setBounds (x0 + colW + 12, 488, colW, 22);
        stereoLabel.setBounds (x0, 520, colW, 14);
        stereoSeg.setBounds (x0, 536, colW, 22);
        msTargetSeg.setBounds (x0, 564, colW, 22);
        sideBar.setBounds (x0, 594, colW, 40);
        // Upward ratio (Dual) to the right of STEREO, look-ahead below it
        upRatio.setBounds (x0 + colW + 12 + (colW - 72) / 2, 514, 72, 84);
        lookaheadLabel.setBounds (x0 + colW + 12, 602, colW, 14);
        lookaheadSeg.setBounds (x0 + colW + 12, 618, colW, 22);

        autoGainBtn.setBounds (x0 + w - 186, 648, 84, 22);
        agSpeedSeg.setBounds (x0 + w - 98, 648, 98, 22);
        inputBar.setBounds (x0, 676, colW, 40);
        outputBar.setBounds (x0 + colW + 12, 676, colW, 40);
    }

    // ---- Sidechain strip ----
    {
        auto sa = scArea.reduced (10, 0).withTrimmedTop (28).withTrimmedBottom (8);
        auto leftCol = sa.removeFromLeft (184);
        scSourceSeg.setBounds (leftCol.removeFromTop (24).withTrimmedLeft (4));
        leftCol.removeFromTop (10);
        midQBar.setBounds (leftCol.removeFromTop (40).withTrimmedLeft (4));
        sa.removeFromLeft (20);
        eqView.setBounds (sa.withTrimmedRight (4));
    }
}

// =============================================================================================
MultiModeCompressorEditor::MultiModeCompressorEditor (MultiModeCompressorProcessor& p)
    : AudioProcessorEditor (p), view (p)
{
    addAndMakeVisible (view);
    setResizable (true, true);
    setResizeLimits (CompressorMainView::baseW * 6 / 10, CompressorMainView::baseH * 6 / 10,
                     CompressorMainView::baseW * 2, CompressorMainView::baseH * 2);
    if (auto* c = getConstrainer())
        c->setFixedAspectRatio ((double) CompressorMainView::baseW / (double) CompressorMainView::baseH);
    setSize (CompressorMainView::baseW, CompressorMainView::baseH);
}

void MultiModeCompressorEditor::resized()
{
    const float scale = (float) getWidth() / (float) CompressorMainView::baseW;
    view.setTransform (juce::AffineTransform::scale (scale));
    view.setBounds (0, 0, CompressorMainView::baseW, CompressorMainView::baseH);
}
