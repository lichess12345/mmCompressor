#pragma once
// Editor im Suite-Layout von Clarity-XL: Kopfzeile mit Presets und Typ-Reitern, Zentraldisplay,
// Meterleiste, rechtes Panel (MONITOR / DYNAMICS / ADVANCED / VOLUME), Sidechain-Leiste unten.
// Skaliert mit festem Seitenverhältnis (Basis 1060 x 740).

#include "GuiComponents.h"
#include "PluginProcessor.h"

class CompressorMainView : public juce::Component, private juce::Timer
{
public:
    static constexpr int baseW = 1060, baseH = 740;

    explicit CompressorMainView (MultiModeCompressorProcessor&);
    ~CompressorMainView() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void showPresetMenu();
    void stepPreset (int delta);
    void askSavePreset();
    void refreshAB();

    MultiModeCompressorProcessor& proc;
    juce::AudioProcessorValueTreeState& apvts;
    mmc::gui::StudioLookAndFeel lnf;
    juce::TooltipWindow tooltips { this, 600 };

    // Kopfzeile
    juce::TextButton prevBtn { "<" }, nextBtn { ">" }, presetBtn { "Init" }, saveBtn { "SAVE" };
    mmc::gui::ChoiceSegment typeTabs;
    juce::ComboBox osBox;
    juce::Label osLabel, abLabel;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> osAtt;
    juce::TextButton aBtn { "A" }, bBtn { "B" }, copyBtn { "A>B" };

    // Mitte
    mmc::gui::CompressorDisplay display;
    mmc::gui::MeterStrip meters;

    // Rechtes Panel
    juce::TextButton diffBtn { juce::String (juce::CharPointer_UTF8 ("\xce\x94 Delta")) }, listenBtn { "SC Listen" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> diffAtt, listenAtt;
    mmc::gui::ChoiceSegment directionSeg, topologySeg, stereoSeg, msTargetSeg, lookaheadSeg;
    juce::Label topologyLabel, stereoLabel, lookaheadLabel;
    mmc::gui::Knob threshold, ratio, knee, attack, release, upRatio;
    mmc::gui::Bar floorBar, linkBar, blendBar, hpfBar, mixBar, inputBar, outputBar, sideBar;
    juce::TextButton autoGainBtn { "AUTO GAIN" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> autoGainAtt;
    mmc::gui::ChoiceSegment agSpeedSeg;

    // Sidechain-Leiste
    mmc::gui::ChoiceSegment scSourceSeg;
    mmc::gui::Bar midQBar;
    mmc::gui::DetectorEqView eqView;

    juce::Rectangle<int> scArea, rightArea;
    juce::String statusText;
    std::vector<MultiModeCompressorProcessor::WavePoint> waveScratch;
    int presetIndex = 0;
    float lastEqKey = -1.0e30f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (CompressorMainView)
};

class MultiModeCompressorEditor : public juce::AudioProcessorEditor
{
public:
    explicit MultiModeCompressorEditor (MultiModeCompressorProcessor&);
    void paint (juce::Graphics& g) override { g.fillAll (mmc::gui::colours::bg); }
    void resized() override;

    CompressorMainView& getMainView() noexcept { return view; }

private:
    CompressorMainView view;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MultiModeCompressorEditor)
};
