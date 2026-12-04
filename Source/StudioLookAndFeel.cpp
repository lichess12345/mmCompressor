#include "StudioLookAndFeel.h"

namespace mmc::gui
{
using namespace colours;

StudioLookAndFeel::StudioLookAndFeel()
{
    setColour (juce::Slider::textBoxTextColourId, text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
    setColour (juce::Slider::textBoxHighlightColourId, accent.withAlpha (0.3f));
    setColour (juce::Label::textColourId, textDim);
    setColour (juce::TextButton::textColourOffId, text);
    setColour (juce::TextButton::textColourOnId, bg);
    setColour (juce::PopupMenu::backgroundColourId, panel);
    setColour (juce::PopupMenu::textColourId, text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, accent.withAlpha (0.25f));
    setColour (juce::PopupMenu::highlightedTextColourId, text);
    setColour (juce::ComboBox::backgroundColourId, panel.brighter (0.05f));
    setColour (juce::ComboBox::outlineColourId, panelLine);
    setColour (juce::ComboBox::textColourId, text);
    setColour (juce::ComboBox::arrowColourId, text);
    setColour (juce::AlertWindow::backgroundColourId, panel);
    setColour (juce::AlertWindow::textColourId, text);
    setColour (juce::TextEditor::backgroundColourId, bg);
    setColour (juce::TextEditor::textColourId, text);
    setColour (juce::TextEditor::outlineColourId, panelLine);
}

juce::Font StudioLookAndFeel::getLabelFont (juce::Label&) { return juce::Font (juce::FontOptions (12.5f)); }

void StudioLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                                          float start, float end, juce::Slider& s)
{
    auto b = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (4.0f);
    const float size = std::min (b.getWidth(), b.getHeight());
    b = b.withSizeKeepingCentre (size, size);
    const float r = size * 0.5f, cx = b.getCentreX(), cy = b.getCentreY();
    const float thick = std::max (3.0f, size * 0.06f);
    const float angle = start + pos * (end - start);
    const bool bipolar = s.getMinimum() < 0.0 && s.getMaximum() > 0.0;
    const float from = bipolar ? start + (float) s.valueToProportionOfLength (0.0) * (end - start) : start;

    juce::Path track; track.addCentredArc (cx, cy, r - thick, r - thick, 0.0f, start, end, true);
    g.setColour (panelLine); g.strokePath (track, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    juce::Path val; val.addCentredArc (cx, cy, r - thick, r - thick, 0.0f, std::min (from, angle), std::max (from, angle), true);
    g.setGradientFill (juce::ColourGradient (accent2, cx - r, cy + r, accent, cx + r, cy - r, false));
    g.strokePath (val, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    const float inner = r - thick * 2.4f;
    g.setColour (bg.brighter (0.06f)); g.fillEllipse (cx - inner, cy - inner, inner * 2, inner * 2);
    g.setColour (panelLine.brighter (0.2f)); g.drawEllipse (cx - inner, cy - inner, inner * 2, inner * 2, 1.0f);
    juce::Path tick; tick.addRoundedRectangle (-1.5f, -inner + 4.0f, 3.0f, inner * 0.45f, 1.5f);
    g.setColour (text); g.fillPath (tick, juce::AffineTransform::rotation (angle).translated (cx, cy));
}

void StudioLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float,
                                          juce::Slider::SliderStyle, juce::Slider& s)
{
    const float cy = (float) y + (float) h * 0.5f;
    auto track = juce::Rectangle<float> ((float) x, cy - 2.0f, (float) w, 4.0f);
    g.setColour (panelLine); g.fillRoundedRectangle (track, 2.0f);
    // bipolare Leisten füllen ab der Mitte
    const bool bipolar = s.getMinimum() < 0.0 && s.getMaximum() > 0.0;
    const float zeroX = bipolar ? (float) x + (float) w * (float) s.valueToProportionOfLength (0.0) : (float) x;
    g.setColour (accent.withAlpha (0.85f));
    g.fillRoundedRectangle (juce::Rectangle<float> (std::min (zeroX, pos), cy - 2.0f, std::abs (pos - zeroX), 4.0f), 2.0f);
    g.setColour (text); g.fillEllipse (pos - 6.0f, cy - 6.0f, 12.0f, 12.0f);
    g.setColour (bg); g.fillEllipse (pos - 2.5f, cy - 2.5f, 5.0f, 5.0f);
}

void StudioLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool)
{
    auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    const bool on = b.getToggleState();
    juce::Colour fill = on ? (b.getComponentID() == "warn" ? warn : b.getComponentID() == "block" ? accent.withAlpha (0.85f) : accent)
                           : panel.brighter (over ? 0.08f : 0.03f);
    g.setColour (fill); g.fillRoundedRectangle (r, 5.0f);
    g.setColour (on ? fill.brighter (0.2f) : panelLine); g.drawRoundedRectangle (r, 5.0f, 1.0f);
}

void StudioLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    const bool small = b.getComponentID() == "block" || b.getProperties().contains ("tab");
    g.setFont (juce::Font (juce::FontOptions (small ? 11.0f : 13.0f, juce::Font::bold)));
    g.setColour (b.getToggleState() ? bg : (b.getComponentID() == "block" ? textDim : text));
    g.drawFittedText (b.getButtonText(), b.getLocalBounds(), juce::Justification::centred, 1);
}

void drawPanel (juce::Graphics& g, juce::Rectangle<float> area)
{
    g.setColour (panel); g.fillRoundedRectangle (area, 8.0f);
    g.setColour (panelLine); g.drawRoundedRectangle (area.reduced (0.5f), 8.0f, 1.0f);
}

void drawSection (juce::Graphics& g, const juce::String& t, float x, float y, float right)
{
    g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    g.setColour (textDim);
    g.drawText (t, juce::Rectangle<float> (x, y, 260.0f, 14.0f), juce::Justification::left);
    g.setColour (panelLine);
    const float tw = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), t);
    g.drawHorizontalLine ((int) y + 7, x + tw + 8.0f, right);
}
} // namespace mmc::gui
