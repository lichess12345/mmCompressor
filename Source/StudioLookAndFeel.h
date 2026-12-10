#pragma once
// Suite look (identical to EasyAudio, formerly Clarity-XL): colours, knobs, bars, buttons.

#include <juce_gui_basics/juce_gui_basics.h>

namespace mmc::gui
{
namespace colours
{
inline const juce::Colour bg        { 0xff0c1015 };
inline const juce::Colour panel     { 0xff131922 };
inline const juce::Colour panelLine { 0xff222b38 };
inline const juce::Colour grid      { 0xff1c2430 };
inline const juce::Colour text      { 0xffd7dee8 };
inline const juce::Colour textDim   { 0xff7b8797 };
inline const juce::Colour accent    { 0xff36d6c8 };   // teal
inline const juce::Colour accent2   { 0xff8f7bff };   // violet
inline const juce::Colour warn      { 0xffff6b81 };
inline const juce::Colour blue      { 0xff5aa7ff };
inline const juce::Colour lilac     { 0xffc77dff };
} // namespace colours

// Component IDs for button variants (as in EasyAudio, formerly Clarity-XL): "block" = small block button, "warn" = red when on
class StudioLookAndFeel : public juce::LookAndFeel_V4
{
public:
    StudioLookAndFeel();

    juce::Font getLabelFont (juce::Label&) override;
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos,
                           float startAngle, float endAngle, juce::Slider&) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float minPos, float maxPos,
                           juce::Slider::SliderStyle, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool over, bool down) override;
};

// Panel background and section heading in the suite style
void drawPanel (juce::Graphics&, juce::Rectangle<float> area);
void drawSection (juce::Graphics&, const juce::String& title, float x, float y, float right);
} // namespace mmc::gui
