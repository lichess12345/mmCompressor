#pragma once
// Self-contained GUI components in the suite style. They read parameters only through the APVTS and
// write only through parameter gestures (host automation). DSP objects are never touched.

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include <vector>
#include "StudioLookAndFeel.h"

namespace mmc::gui
{
// Set a parameter to a value in display units, with a gesture
void setParameterValue (juce::RangedAudioParameter& p, float value);
float getParameterValue (const juce::RangedAudioParameter& p);

// ---------------------------------------------------------------------------------------------
// Segmented selector for a choice parameter. style: "tab" (header) or "block"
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

// Rotary knob: label on top, value below (as in EasyAudio, formerly Clarity-XL)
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

// Bar: label on top, slider with value on the right (as in EasyAudio, formerly Clarity-XL)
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
// Central display: live waveform, gain reduction trace and interactive transfer curve.
// Threshold (drag horizontally), ratio (handle on the curve, drag vertically / mouse wheel),
// upward floor (vertical line, drag horizontally). Double-click resets to the default.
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
// Meter strip: IN (L/R), GR (L/R or M/S), OUT (L/R)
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
    Ch in[2], out[2], gr[2] { { 0.0f, 0.0f, 0 }, { 0.0f, 0.0f, 0 } };  // GR starts at 0 dB, not -inf
    bool midSide = false;
    int numChannels = 2;
    static void follow (Ch& c, float target, bool gainMode);
};

// ---------------------------------------------------------------------------------------------
// Detector EQ: frequency response of the model emphasis and 3 bands, nodes draggable with the mouse.
// Mouse wheel on the mid node changes Q, double-click sets the gain to 0 dB.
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
