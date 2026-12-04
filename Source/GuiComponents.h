#pragma once
// Eigenständige GUI-Komponenten im Suite-Stil. Sie lesen Parameter nur über APVTS und
// schreiben nur über Parameter-Gesten (Host-Automation). DSP-Objekte werden nie berührt.

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>
#include "StudioLookAndFeel.h"

namespace mmc::gui
{
// Parameter mit Geste auf einen Wert in Anzeigeeinheiten setzen
void setParameterValue (juce::RangedAudioParameter& p, float value);
float getParameterValue (const juce::RangedAudioParameter& p);

// ---------------------------------------------------------------------------------------------
// Segmentierte Auswahl für einen Choice-Parameter. style: "tab" (Kopfzeile) oder "block"
class ChoiceSegment : public juce::Component
{
public:
    ChoiceSegment (juce::RangedAudioParameter& param, const juce::StringArray& labels, const juce::String& style);
    void resized() override;
    void setTooltips (const juce::StringArray& tips);

private:
    juce::RangedAudioParameter& param;
    juce::OwnedArray<juce::TextButton> buttons;
    juce::ParameterAttachment attachment;
    void update (float value);
};

// Drehregler: Beschriftung oben, Wert unten (wie Clarity-XL)
class Knob : public juce::Component
{
public:
    Knob (juce::AudioProcessorValueTreeState& state, const juce::String& paramId, const juce::String& title);
    void resized() override;
    juce::Slider slider;
    juce::Label label;

private:
    juce::AudioProcessorValueTreeState::SliderAttachment attachment;
};

// Leiste: Beschriftung oben, Schieber mit Wert rechts (wie Clarity-XL)
class Bar : public juce::Component
{
public:
    Bar (juce::AudioProcessorValueTreeState& state, const juce::String& paramId, const juce::String& title);
    void resized() override;
    juce::Slider slider;
    juce::Label label;

private:
    juce::AudioProcessorValueTreeState::SliderAttachment attachment;
};

// ---------------------------------------------------------------------------------------------
// Zentraldisplay: Live-Wellenform, Gain-Reduction-Spur und interaktive Transferkurve.
// Threshold (waagerecht ziehen), Ratio (Griff auf der Kurve, senkrecht ziehen / Mausrad),
// Upward Floor (senkrechte Linie, waagerecht ziehen). Doppelklick setzt auf Default.
class CompressorDisplay : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit CompressorDisplay (juce::AudioProcessorValueTreeState& state);

    void pushPoint (float inPeak, float outPeak, float gainDb);
    void setLevels (float inputDb, float gainDb) { currentInputDb = inputDb; currentGainDb = gainDb; }
    void decay();

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    enum class Target { None, Threshold, Ratio, Floor };

    juce::AudioProcessorValueTreeState& state;
    juce::RangedAudioParameter *threshold, *ratio, *knee, *floor, *type, *direction, *upRatio, *stereo, *msTarget;

    static constexpr float kLoDb = -66.0f, kHiDb = 6.0f;
    juce::Rectangle<float> plot;

    struct Point { float in, out, gain; };
    std::vector<Point> history;
    int writeIndex = 0;
    float currentInputDb = -160.0f, currentGainDb = 0.0f, shownMaxGr = 0.0f;

    Target dragTarget = Target::None, hoverTarget = Target::None;
    float dragStartNorm = 0.0f, dragStartY = 0.0f;

    float dbToX (float db) const noexcept;
    float dbToY (float db) const noexcept;
    float xToDb (float x) const noexcept;
    float yToDb (float y) const noexcept;
    float curveOutDb (float inDb) const;
    juce::Point<float> ratioHandle() const;
    juce::RangedAudioParameter* activeRatio() const;
    bool upwardActive() const;
    Target targetAt (juce::Point<float> p) const;
    juce::RangedAudioParameter* paramFor (Target t) const;
};

// ---------------------------------------------------------------------------------------------
// Meterleiste: IN (L/R), GR (L/R bzw. M/S), OUT (L/R)
class MeterStrip : public juce::Component
{
public:
    struct Values
    {
        float in[2] { -160.0f, -160.0f }, out[2] { -160.0f, -160.0f }, gain[2] { 0.0f, 0.0f };
        int numChannels = 2;
        bool midSide = false;
    };
    void setValues (const Values& v);
    void paint (juce::Graphics&) override;

private:
    struct Ch { float level = -120.0f, hold = -120.0f; int holdAge = 0; };
    Ch in[2], out[2], gr[2] { { 0.0f, 0.0f, 0 }, { 0.0f, 0.0f, 0 } };  // GR startet bei 0 dB, nicht -inf
    bool midSide = false;
    int numChannels = 2;
    static void follow (Ch& c, float target, bool gainMode);
};

// ---------------------------------------------------------------------------------------------
// Detector-EQ: Frequenzgang aus Typ-Emphasis und 3 Bändern, Knoten per Maus verschiebbar.
// Mausrad auf dem Mid-Knoten ändert Q, Doppelklick setzt den Gain auf 0 dB.
class DetectorEqView : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit DetectorEqView (juce::AudioProcessorValueTreeState& state);
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    juce::AudioProcessorValueTreeState& state;
    struct Band { juce::RangedAudioParameter *freq, *gain; juce::Colour colour; const char* name; };
    Band bands[3];
    juce::RangedAudioParameter *midQ, *type;
    int dragBand = -1, hoverBand = -1;

    juce::Rectangle<float> plotArea() const;
    float freqToX (float f) const;
    float xToFreq (float x) const;
    float gainToY (float g) const;
    float yToGain (float y) const;
    juce::Point<float> nodePos (int band) const;
    int bandAt (juce::Point<float>) const;
};
} // namespace mmc::gui
