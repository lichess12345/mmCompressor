#include "GuiComponents.h"
#include "CompressorModels.h"
#include "CompressorParameters.h"
#include "GainComputer.h"
#include "SidechainEQ.h"
#include <complex>

namespace mmc::gui
{
using namespace colours;

void setParameterValue (juce::RangedAudioParameter& p, float value)
{
    const auto& r = p.getNormalisableRange();
    p.setValueNotifyingHost (p.convertTo0to1 (juce::jlimit (r.start, r.end, value)));
}

float getParameterValue (const juce::RangedAudioParameter& p)
{
    return p.convertFrom0to1 (p.getValue());
}

namespace
{
void tooltipBox (juce::Graphics& g, juce::Point<float> anchor, const juce::String& line, juce::Colour col,
                 juce::Rectangle<float> bounds, bool highlight)
{
    g.setFont (juce::Font (juce::FontOptions (11.5f, juce::Font::bold)));
    const float w = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), line) + 16.0f;
    auto box = juce::Rectangle<float> (anchor.x - w * 0.5f, anchor.y - 11.0f, w, 22.0f).constrainedWithin (bounds);
    g.setColour (bg.withAlpha (0.92f)); g.fillRoundedRectangle (box, 5.0f);
    g.setColour (highlight ? col : panelLine); g.drawRoundedRectangle (box, 5.0f, 1.0f);
    g.setColour (col); g.drawText (line, box, juce::Justification::centred);
}

void dashedLine (juce::Graphics& g, juce::Line<float> l, float thickness)
{
    const float dashes[] = { 4.0f, 4.0f };
    g.drawDashedLine (l, dashes, 2, thickness);
}
} // namespace

// =============================================================================================
ChoiceSegment::ChoiceSegment (juce::RangedAudioParameter& p, const juce::StringArray& labels, const juce::String& style)
    : param (p), attachment (p, [this] (float v) { update (v); }, nullptr)
{
    for (int i = 0; i < labels.size(); ++i)
    {
        auto* b = buttons.add (new juce::TextButton (labels[i]));
        if (style == "tab") b->getProperties().set ("tab", true);
        else b->setComponentID (style);
        b->onClick = [this, i] { attachment.setValueAsCompleteGesture ((float) i); };
        addAndMakeVisible (b);
    }
    attachment.sendInitialUpdate();
}

void ChoiceSegment::setTooltips (const juce::StringArray& tips)
{
    for (int i = 0; i < buttons.size() && i < tips.size(); ++i)
        buttons[i]->setTooltip (tips[i]);
}

void ChoiceSegment::update (float value)
{
    const int idx = juce::roundToInt (value);
    for (int i = 0; i < buttons.size(); ++i)
        buttons[i]->setToggleState (i == idx, juce::dontSendNotification);
}

void ChoiceSegment::resized()
{
    const int n = buttons.size();
    if (n == 0) return;
    const int gap = 4;
    const float w = (float) (getWidth() - gap * (n - 1)) / (float) n;
    for (int i = 0; i < n; ++i)
        buttons[i]->setBounds (juce::roundToInt ((float) i * (w + gap)), 0, juce::roundToInt (w), getHeight());
}

// =============================================================================================
Knob::Knob (juce::AudioProcessorValueTreeState& state, const juce::String& pid, const juce::String& title)
    : attachment (state, pid, slider)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 80, 16);
    slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    slider.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
    if (auto* p = state.getParameter (pid))
        slider.setDoubleClickReturnValue (true, p->convertFrom0to1 (p->getDefaultValue()));
    label.setText (title, juce::dontSendNotification);
    label.setJustificationType (juce::Justification::centred);
    addAndMakeVisible (slider);
    addAndMakeVisible (label);
}

void Knob::resized()
{
    auto r = getLocalBounds();
    label.setBounds (r.removeFromTop (14));
    slider.setBounds (r);
}

Bar::Bar (juce::AudioProcessorValueTreeState& state, const juce::String& pid, const juce::String& title)
    : attachment (state, pid, slider)
{
    slider.setSliderStyle (juce::Slider::LinearHorizontal);
    slider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 58, 16);
    slider.setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    if (auto* p = state.getParameter (pid))
        slider.setDoubleClickReturnValue (true, p->convertFrom0to1 (p->getDefaultValue()));
    label.setText (title, juce::dontSendNotification);
    addAndMakeVisible (slider);
    addAndMakeVisible (label);
}

void Bar::resized()
{
    auto r = getLocalBounds();
    label.setBounds (r.removeFromTop (14));
    slider.setBounds (r.removeFromTop (24).expanded (2, 0));
}

// =============================================================================================
CompressorDisplay::CompressorDisplay (juce::AudioProcessorValueTreeState& s) : state (s)
{
    using namespace params::id;
    threshold = s.getParameter (params::id::threshold);
    ratio = s.getParameter (params::id::ratio);
    knee = s.getParameter (params::id::knee);
    floor = s.getParameter (upwardFloor);
    type = s.getParameter (params::id::type);
    direction = s.getParameter (params::id::direction);
    upRatio = s.getParameter (params::id::upwardRatio);
    stereo = s.getParameter (params::id::stereoMode);
    msTarget = s.getParameter (params::id::msTarget);
    setMouseCursor (juce::MouseCursor::CrosshairCursor);
}

void CompressorDisplay::resized()
{
    plot = getLocalBounds().toFloat().reduced (36.0f, 18.0f).withTrimmedBottom (6.0f).withTrimmedTop (14.0f);
    history.assign ((size_t) std::max (16, (int) plot.getWidth()), Point { 0.0f, 0.0f, 0.0f });
    writeIndex = 0;
}

void CompressorDisplay::pushPoint (float in, float out, float gainDb)
{
    if (history.empty()) return;
    history[(size_t) writeIndex] = { in, out, gainDb };
    writeIndex = (writeIndex + 1) % (int) history.size();
}

void CompressorDisplay::decay()
{
    shownMaxGr *= 0.97f;
}

float CompressorDisplay::dbToX (float db) const noexcept
{
    return plot.getX() + (std::clamp (db, kLoDb, kHiDb) - kLoDb) / (kHiDb - kLoDb) * plot.getWidth();
}
float CompressorDisplay::dbToY (float db) const noexcept
{
    return plot.getBottom() - (std::clamp (db, kLoDb, kHiDb) - kLoDb) / (kHiDb - kLoDb) * plot.getHeight();
}
float CompressorDisplay::xToDb (float x) const noexcept
{
    return kLoDb + (x - plot.getX()) / plot.getWidth() * (kHiDb - kLoDb);
}
float CompressorDisplay::yToDb (float y) const noexcept
{
    return kLoDb + (plot.getBottom() - y) / plot.getHeight() * (kHiDb - kLoDb);
}

juce::RangedAudioParameter* CompressorDisplay::activeRatio() const
{
    // Griff sitzt bei UP auf dem Upward-Ast, sonst auf dem Downward-Ast
    return juce::roundToInt (getParameterValue (*direction)) == (int) Direction::Up ? upRatio : ratio;
}

bool CompressorDisplay::upwardActive() const
{
    return juce::roundToInt (getParameterValue (*direction)) != (int) Direction::Down;
}

float CompressorDisplay::curveOutDb (float inDb) const
{
    gain::CurveParams cp;
    cp.thresholdDb = getParameterValue (*threshold);
    cp.ratio = getParameterValue (*ratio);
    cp.kneeDb = models::effectiveKneeDb ((CompressorType) juce::roundToInt (getParameterValue (*type)), getParameterValue (*knee));
    cp.upwardFloorDb = getParameterValue (*floor);
    cp.direction = (Direction) juce::roundToInt (getParameterValue (*direction));
    cp.upwardRatio = getParameterValue (*upRatio);
    return gain::outputDb (inDb, cp);
}

juce::Point<float> CompressorDisplay::ratioHandle() const
{
    const float thr = getParameterValue (*threshold);
    const auto dir = (Direction) juce::roundToInt (getParameterValue (*direction));
    const float inDb = dir == Direction::Up ? std::max (thr - 18.0f, getParameterValue (*floor) + 3.0f)
                                            : std::min (thr + 15.0f, kHiDb - 1.0f);
    return { dbToX (inDb), dbToY (curveOutDb (inDb)) };
}

CompressorDisplay::Target CompressorDisplay::targetAt (juce::Point<float> p) const
{
    if (ratioHandle().getDistanceFrom (p) < 11.0f) return Target::Ratio;
    if (upwardActive() && std::abs (p.x - dbToX (getParameterValue (*floor))) < 6.0f && plot.contains (p)) return Target::Floor;
    if (std::abs (p.y - dbToY (getParameterValue (*threshold))) < 7.0f && plot.expanded (0, 4).contains (p)) return Target::Threshold;
    return Target::None;
}

juce::RangedAudioParameter* CompressorDisplay::paramFor (Target t) const
{
    switch (t)
    {
        case Target::Threshold: return threshold;
        case Target::Ratio:     return activeRatio();
        case Target::Floor:     return floor;
        case Target::None:
        default:                return nullptr;
    }
}

void CompressorDisplay::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().toFloat();
    drawPanel (g, area);
    g.setColour (bg.withAlpha (0.35f)); g.fillRect (plot);

    // ---- Raster ----
    g.setFont (juce::Font (juce::FontOptions (10.5f)));
    for (float db = -84.0f; db <= 0.0f; db += 12.0f)
    {
        if (db < kLoDb) continue;
        const float x = dbToX (db), y = dbToY (db);
        g.setColour (db == 0.0f ? panelLine.brighter (0.4f) : grid);
        g.drawVerticalLine ((int) x, plot.getY(), plot.getBottom());
        g.drawHorizontalLine ((int) y, plot.getX(), plot.getRight());
        g.setColour (textDim);
        g.drawText (juce::String ((int) db), juce::Rectangle<float> (x - 20.0f, plot.getBottom() + 2.0f, 40.0f, 14.0f), juce::Justification::centred);
        g.drawText (juce::String ((int) db), juce::Rectangle<float> (plot.getX() - 34.0f, y - 7.0f, 30.0f, 14.0f), juce::Justification::right);
    }

    // ---- Wellenform (Zeit läuft von links nach rechts, Pegelachse = Ausgangsachse) ----
    const int n = (int) history.size();
    if (n > 1)
    {
        juce::Path inFill, outLine, grLine;
        const float dx = plot.getWidth() / (float) (n - 1);
        const float grTop = plot.getY(), grScale = plot.getHeight() * 0.35f / 24.0f;
        for (int i = 0; i < n; ++i)
        {
            const auto& p = history[(size_t) ((writeIndex + i) % n)];
            const float x = plot.getX() + (float) i * dx;
            const float yIn = dbToY (juce::Decibels::gainToDecibels (p.in, -160.0f));
            const float yOut = dbToY (juce::Decibels::gainToDecibels (p.out, -160.0f));
            const float yGr = grTop + std::min (std::abs (p.gain), 24.0f) * grScale;
            if (i == 0)
            {
                inFill.startNewSubPath (x, plot.getBottom());
                inFill.lineTo (x, yIn);
                outLine.startNewSubPath (x, yOut);
                grLine.startNewSubPath (x, yGr);
            }
            else
            {
                inFill.lineTo (x, yIn);
                outLine.lineTo (x, yOut);
                grLine.lineTo (x, yGr);
            }
        }
        inFill.lineTo (plot.getRight(), plot.getBottom());
        inFill.closeSubPath();
        g.setColour (text.withAlpha (0.07f)); g.fillPath (inFill);
        g.setColour (accent.withAlpha (0.30f)); g.strokePath (outLine, juce::PathStrokeType (1.0f));
        g.setColour (accent2.withAlpha (0.85f)); g.strokePath (grLine, juce::PathStrokeType (1.5f));
    }

    // ---- Diagonale (1:1) ----
    g.setColour (text.withAlpha (0.12f));
    dashedLine (g, { dbToX (kLoDb), dbToY (kLoDb), dbToX (kHiDb), dbToY (kHiDb) }, 1.0f);

    // ---- Threshold ----
    const float thr = getParameterValue (*threshold);
    const float yThr = dbToY (thr);
    g.setColour (accent.withAlpha (hoverTarget == Target::Threshold || dragTarget == Target::Threshold ? 0.9f : 0.45f));
    dashedLine (g, { plot.getX(), yThr, plot.getRight(), yThr }, 1.2f);

    // ---- Upward Floor ----
    if (upwardActive())
    {
        const float xf = dbToX (getParameterValue (*floor));
        g.setColour (lilac.withAlpha (hoverTarget == Target::Floor || dragTarget == Target::Floor ? 0.9f : 0.45f));
        dashedLine (g, { xf, plot.getY(), xf, plot.getBottom() }, 1.2f);
    }

    // ---- Transferkurve ----
    {
        juce::Path curve, fill;
        bool first = true;
        for (float x = plot.getX(); x <= plot.getRight(); x += 1.0f)
        {
            const float out = curveOutDb (xToDb (x));
            const float y = dbToY (out);
            if (first) { curve.startNewSubPath (x, y); fill.startNewSubPath (x, plot.getBottom()); fill.lineTo (x, y); first = false; }
            else { curve.lineTo (x, y); fill.lineTo (x, y); }
        }
        fill.lineTo (plot.getRight(), plot.getBottom());
        fill.closeSubPath();
        g.setGradientFill (juce::ColourGradient (accent.withAlpha (0.16f), 0, plot.getY(), accent.withAlpha (0.01f), 0, plot.getBottom(), false));
        g.fillPath (fill);
        g.setColour (accent);
        g.strokePath (curve, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // ---- Aktueller Pegel ----
    if (currentInputDb > kLoDb)
    {
        const float x = dbToX (currentInputDb), y = dbToY (curveOutDb (currentInputDb));
        g.setColour (blue.withAlpha (0.3f)); g.fillEllipse (x - 8.0f, y - 8.0f, 16.0f, 16.0f);
        g.setColour (blue); g.fillEllipse (x - 4.5f, y - 4.5f, 9.0f, 9.0f);
    }

    // ---- Ratio-Griff ----
    {
        const auto h = ratioHandle();
        const bool on = hoverTarget == Target::Ratio || dragTarget == Target::Ratio;
        const float rad = on ? 7.0f : 6.0f;
        g.setColour (accent.withAlpha (0.25f)); g.fillEllipse (h.x - rad - 4, h.y - rad - 4, (rad + 4) * 2, (rad + 4) * 2);
        g.setColour (accent); g.fillEllipse (h.x - rad, h.y - rad, rad * 2, rad * 2);
        g.setColour (bg); g.drawEllipse (h.x - rad, h.y - rad, rad * 2, rad * 2, 1.5f);
        tooltipBox (g, { h.x + 44.0f, h.y }, activeRatio()->getCurrentValueAsText(), accent, plot, on);
    }

    // ---- Beschriftungen ----
    tooltipBox (g, { plot.getRight() - 46.0f, yThr }, "THR " + threshold->getCurrentValueAsText(), accent, plot,
                hoverTarget == Target::Threshold || dragTarget == Target::Threshold);
    if (upwardActive())
        tooltipBox (g, { dbToX (getParameterValue (*floor)), plot.getBottom() - 14.0f }, "FLOOR " + floor->getCurrentValueAsText(),
                    lilac, plot, hoverTarget == Target::Floor || dragTarget == Target::Floor);

    g.setFont (juce::Font (juce::FontOptions (11.0f)));
    g.setColour (textDim);
    g.drawText ("OUT dB", juce::Rectangle<float> (plot.getX() - 34.0f, area.getY() + 6.0f, 60.0f, 14.0f), juce::Justification::left);
    g.drawText ("IN dB", juce::Rectangle<float> (plot.getRight() - 40.0f, plot.getBottom() + 2.0f, 40.0f, 14.0f), juce::Justification::right);
    juce::String msInfo;
    if (juce::roundToInt (getParameterValue (*stereo)) == 1)
    {
        const int t = juce::roundToInt (getParameterValue (*msTarget));
        msInfo = juce::String ("  /  M/S: ") + (t == 1 ? "MID" : t == 2 ? "SIDE" : "MID+SIDE");
    }
    g.drawText (type->getCurrentValueAsText().toUpperCase() + "  /  " + direction->getCurrentValueAsText().toUpperCase() + msInfo
                    + "  /  KNEE " + juce::String (models::effectiveKneeDb ((CompressorType) juce::roundToInt (getParameterValue (*type)),
                                                                         getParameterValue (*knee)), 1) + " dB",
                juce::Rectangle<float> (plot.getX() + 30.0f, area.getY() + 6.0f, 420.0f, 14.0f), juce::Justification::left);

    shownMaxGr = std::abs (currentGainDb) > std::abs (shownMaxGr) ? currentGainDb : shownMaxGr;
    g.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)));
    g.setColour (accent2);
    g.drawText ((shownMaxGr > 0.05f ? "UPWARD  MAX +" : "REDUCTION  MAX ") + juce::String (shownMaxGr, 1) + " dB",
                juce::Rectangle<float> (plot.getRight() - 260.0f, area.getY() + 4.0f, 260.0f, 16.0f), juce::Justification::right);
}

void CompressorDisplay::mouseMove (const juce::MouseEvent& e)
{
    const auto t = targetAt (e.position);
    if (t != hoverTarget) { hoverTarget = t; repaint(); }
    setMouseCursor (t == Target::Threshold ? juce::MouseCursor::UpDownResizeCursor
                  : t == Target::Floor     ? juce::MouseCursor::LeftRightResizeCursor
                  : t == Target::Ratio     ? juce::MouseCursor::DraggingHandCursor
                                           : juce::MouseCursor::CrosshairCursor);
}

void CompressorDisplay::mouseExit (const juce::MouseEvent&)
{
    hoverTarget = Target::None;
    repaint();
}

void CompressorDisplay::mouseDown (const juce::MouseEvent& e)
{
    dragTarget = targetAt (e.position);
    if (auto* p = paramFor (dragTarget))
    {
        p->beginChangeGesture();
        dragStartNorm = p->getValue();
        dragStartY = e.position.y;
    }
}

void CompressorDisplay::mouseDrag (const juce::MouseEvent& e)
{
    switch (dragTarget)
    {
        case Target::Threshold: setParameterValue (*threshold, yToDb (e.position.y)); break;
        case Target::Floor:     setParameterValue (*floor, xToDb (e.position.x)); break;
        case Target::Ratio:
            activeRatio()->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, dragStartNorm + (dragStartY - e.position.y) / 220.0f));
            break;
        case Target::None:
        default: break;
    }
    repaint();
}

void CompressorDisplay::mouseUp (const juce::MouseEvent&)
{
    if (auto* p = paramFor (dragTarget))
        p->endChangeGesture();
    dragTarget = Target::None;
}

void CompressorDisplay::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (auto* p = paramFor (targetAt (e.position)))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->getDefaultValue());
        p->endChangeGesture();
    }
}

void CompressorDisplay::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    auto* p = targetAt (e.position) == Target::Threshold ? threshold : activeRatio();
    p->beginChangeGesture();
    p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, p->getValue() + w.deltaY * 0.05f));
    p->endChangeGesture();
}

// =============================================================================================
void MeterStrip::follow (Ch& c, float target, bool gainMode)
{
    target = std::max (target, -120.0f);
    if (gainMode)
        c.level = std::abs (target) > std::abs (c.level) ? target : c.level * 0.8f + target * 0.2f;
    else
        c.level = target > c.level ? target : std::max (target, c.level - 1.5f);

    const bool newHold = gainMode ? std::abs (c.level) >= std::abs (c.hold) : c.level >= c.hold;
    if (newHold || ++c.holdAge > 45) { c.hold = c.level; c.holdAge = 0; }
}

void MeterStrip::setValues (const Values& v)
{
    for (int c = 0; c < 2; ++c)
    {
        follow (in[c], v.in[c], false);
        follow (out[c], v.out[c], false);
        follow (gr[c], v.gain[c], true);
    }
    midSide = v.midSide;
    numChannels = v.numChannels;
    repaint();
}

void MeterStrip::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().toFloat();
    drawPanel (g, area);
    auto r = area.reduced (5.0f, 6.0f);

    const float groupW = r.getWidth() / 3.0f;
    const char* names[3] = { "IN", "GR", "OUT" };
    const float top = r.getY() + 34.0f, bottom = r.getBottom() - 14.0f;

    auto yLevel = [&] (float db) { return juce::jmap (std::clamp (db, -60.0f, 6.0f), -60.0f, 6.0f, bottom, top); };
    auto yGain = [&] (float db) { return juce::jmap (std::clamp (std::abs (db), 0.0f, 24.0f), 0.0f, 24.0f, top, bottom); };

    for (int grp = 0; grp < 3; ++grp)
    {
        const float gx = r.getX() + groupW * (float) grp;
        Ch* chans = grp == 0 ? in : grp == 1 ? gr : out;

        g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
        g.setColour (textDim);
        g.drawText (names[grp], juce::Rectangle<float> (gx, r.getY(), groupW, 12.0f), juce::Justification::centred);
        const float worst = grp == 1 ? (std::abs (chans[0].hold) > std::abs (chans[1].hold) ? chans[0].hold : chans[1].hold)
                                     : std::max (chans[0].hold, chans[1].hold);
        g.setFont (juce::Font (juce::FontOptions (9.5f)));
        g.setColour (grp == 1 ? accent2 : text);
        g.drawText (worst <= -119.0f ? juce::String ("-inf") : juce::String (worst, 1),
                    juce::Rectangle<float> (gx - 2.0f, r.getY() + 13.0f, groupW + 4.0f, 12.0f), juce::Justification::centred);

        const float bw = std::min (7.0f, (groupW - 6.0f) * 0.5f);
        for (int c = 0; c < 2; ++c)
        {
            const float bx = gx + groupW * 0.5f + (c == 0 ? -bw - 1.0f : 1.0f);
            auto track = juce::Rectangle<float> (bx, top, bw, bottom - top);
            g.setColour (bg.withAlpha (0.7f)); g.fillRect (track);
            const bool used = c < numChannels;
            if (! used) continue;

            if (grp == 1)
            {
                const float y = yGain (chans[c].level);
                g.setColour (chans[c].level > 0.05f ? lilac : accent2);
                g.fillRect (juce::Rectangle<float> (bx, top, bw, y - top));
                g.setColour (text.withAlpha (0.6f));
                g.drawHorizontalLine ((int) yGain (chans[c].hold), bx, bx + bw);
            }
            else
            {
                const float y = yLevel (chans[c].level);
                g.setColour (chans[c].level > 0.0f ? warn : accent);
                g.fillRect (juce::Rectangle<float> (bx, y, bw, bottom - y));
                g.setColour (text.withAlpha (0.6f));
                g.drawHorizontalLine ((int) yLevel (chans[c].hold), bx, bx + bw);
            }
        }

        g.setFont (juce::Font (juce::FontOptions (9.0f)));
        g.setColour (textDim);
        const bool ms = grp == 1 && midSide;
        g.drawText (numChannels == 1 ? juce::String ("M") : (ms ? juce::String ("M S") : juce::String ("L R")),
                    juce::Rectangle<float> (gx, bottom + 2.0f, groupW, 11.0f), juce::Justification::centred);
    }

    // Skala für Pegel
    g.setColour (panelLine);
    for (float db : { 0.0f, -12.0f, -24.0f, -36.0f, -48.0f })
        g.drawHorizontalLine ((int) yLevel (db), r.getX(), r.getX() + 3.0f);
}

// =============================================================================================
DetectorEqView::DetectorEqView (juce::AudioProcessorValueTreeState& s) : state (s)
{
    using namespace params::id;
    bands[0] = { s.getParameter (eqLowFreq), s.getParameter (eqLowGain), warn, "LOW" };
    bands[1] = { s.getParameter (eqMidFreq), s.getParameter (eqMidGain), accent, "MID" };
    bands[2] = { s.getParameter (eqHighFreq), s.getParameter (eqHighGain), blue, "HIGH" };
    midQ = s.getParameter (eqMidQ);
    type = s.getParameter (params::id::type);
    setMouseCursor (juce::MouseCursor::CrosshairCursor);
}

juce::Rectangle<float> DetectorEqView::plotArea() const
{
    return getLocalBounds().toFloat().reduced (2.0f, 2.0f).withTrimmedLeft (24.0f).withTrimmedBottom (12.0f);
}

float DetectorEqView::freqToX (float f) const
{
    const auto p = plotArea();
    return p.getX() + std::log (std::clamp (f, 20.0f, 20000.0f) / 20.0f) / std::log (1000.0f) * p.getWidth();
}
float DetectorEqView::xToFreq (float x) const
{
    const auto p = plotArea();
    return 20.0f * std::pow (1000.0f, std::clamp ((x - p.getX()) / p.getWidth(), 0.0f, 1.0f));
}
float DetectorEqView::gainToY (float g) const
{
    const auto p = plotArea();
    return p.getCentreY() - std::clamp (g, -24.0f, 24.0f) / 24.0f * (p.getHeight() * 0.5f - 6.0f);
}
float DetectorEqView::yToGain (float y) const
{
    const auto p = plotArea();
    return (p.getCentreY() - y) / (p.getHeight() * 0.5f - 6.0f) * 24.0f;
}

juce::Point<float> DetectorEqView::nodePos (int b) const
{
    return { freqToX (getParameterValue (*bands[b].freq)), gainToY (getParameterValue (*bands[b].gain)) };
}

int DetectorEqView::bandAt (juce::Point<float> p) const
{
    for (int b = 0; b < 3; ++b)
        if (nodePos (b).getDistanceFrom (p) < 10.0f) return b;
    return -1;
}

void DetectorEqView::paint (juce::Graphics& g)
{
    const auto p = plotArea();
    g.setColour (bg.withAlpha (0.35f)); g.fillRoundedRectangle (p, 6.0f);

    g.setFont (juce::Font (juce::FontOptions (9.5f)));
    for (float f : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
    {
        const float x = freqToX (f);
        g.setColour (grid); g.drawVerticalLine ((int) x, p.getY(), p.getBottom());
        g.setColour (textDim);
        g.drawText (f >= 1000.0f ? juce::String ((int) (f / 1000.0f)) + "k" : juce::String ((int) f),
                    juce::Rectangle<float> (x - 15.0f, p.getBottom() + 1.0f, 30.0f, 11.0f), juce::Justification::centred);
    }
    for (float db : { -12.0f, 0.0f, 12.0f })
    {
        const float y = gainToY (db);
        g.setColour (db == 0.0f ? panelLine.brighter (0.4f) : grid);
        g.drawHorizontalLine ((int) y, p.getX(), p.getRight());
        g.setColour (textDim);
        g.drawText (juce::String ((int) db), juce::Rectangle<float> (p.getX() - 24.0f, y - 6.0f, 20.0f, 12.0f), juce::Justification::right);
    }

    // Frequenzgang (bei 48 kHz ausgewertet)
    const double fs = 48000.0;
    const auto t = (CompressorType) juce::roundToInt (getParameterValue (*type));
    const BiquadCoeffs emph = emphasisFor (t, fs);
    const BiquadCoeffs eq[3] = {
        BiquadCoeffs::lowShelf (fs, getParameterValue (*bands[0].freq), getParameterValue (*bands[0].gain)),
        BiquadCoeffs::peak (fs, getParameterValue (*bands[1].freq), getParameterValue (*midQ), getParameterValue (*bands[1].gain)),
        BiquadCoeffs::highShelf (fs, getParameterValue (*bands[2].freq), getParameterValue (*bands[2].gain))
    };
    auto magDb = [fs] (const BiquadCoeffs& c, double f)
    {
        const std::complex<double> z1 = std::polar (1.0, -2.0 * juce::MathConstants<double>::pi * f / fs);
        const auto z2 = z1 * z1;
        const auto num = (double) c.b0 + (double) c.b1 * z1 + (double) c.b2 * z2;
        const auto den = 1.0 + (double) c.a1 * z1 + (double) c.a2 * z2;
        return (float) (20.0 * std::log10 (std::max (1.0e-9, std::abs (num) / std::abs (den))));
    };

    juce::Path total, emphPath, fill;
    for (float x = p.getX(); x <= p.getRight(); x += 1.0f)
    {
        const double f = xToFreq (x);
        const float e = magDb (emph, f);
        const float sum = e + magDb (eq[0], f) + magDb (eq[1], f) + magDb (eq[2], f);
        const float y = gainToY (sum), ye = gainToY (e);
        if (x == p.getX()) { total.startNewSubPath (x, y); emphPath.startNewSubPath (x, ye); fill.startNewSubPath (x, gainToY (0)); fill.lineTo (x, y); }
        else { total.lineTo (x, y); emphPath.lineTo (x, ye); fill.lineTo (x, y); }
    }
    fill.lineTo (p.getRight(), gainToY (0));
    fill.closeSubPath();
    g.setColour (accent.withAlpha (0.10f)); g.fillPath (fill);
    g.setColour (textDim.withAlpha (0.6f));
    {
        const float dashes[] = { 3.0f, 3.0f };
        juce::Path dashed;
        juce::PathStrokeType (1.0f).createDashedStroke (dashed, emphPath, dashes, 2);
        g.fillPath (dashed);
    }
    g.setColour (accent); g.strokePath (total, juce::PathStrokeType (1.6f));

    for (int b = 0; b < 3; ++b)
    {
        const auto pt = nodePos (b);
        const bool on = b == hoverBand || b == dragBand;
        const float rad = on ? 6.5f : 5.5f;
        g.setColour (bands[b].colour.withAlpha (0.25f)); g.fillEllipse (pt.x - rad - 4, pt.y - rad - 4, (rad + 4) * 2, (rad + 4) * 2);
        g.setColour (bands[b].colour); g.fillEllipse (pt.x - rad, pt.y - rad, rad * 2, rad * 2);
        g.setColour (bg); g.drawEllipse (pt.x - rad, pt.y - rad, rad * 2, rad * 2, 1.5f);
    }

    const int shown = dragBand >= 0 ? dragBand : hoverBand;
    if (shown >= 0)
    {
        juce::String line = juce::String (bands[shown].name) + "  " + bands[shown].freq->getCurrentValueAsText()
                          + "  " + bands[shown].gain->getCurrentValueAsText();
        if (shown == 1) line << "  Q " << midQ->getCurrentValueAsText();
        tooltipBox (g, { p.getCentreX(), p.getY() + 13.0f }, line, bands[shown].colour, p, true);
    }
}

void DetectorEqView::mouseMove (const juce::MouseEvent& e)
{
    const int b = bandAt (e.position);
    if (b != hoverBand) { hoverBand = b; repaint(); }
    setMouseCursor (b >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::CrosshairCursor);
}

void DetectorEqView::mouseExit (const juce::MouseEvent&) { hoverBand = -1; repaint(); }

void DetectorEqView::mouseDown (const juce::MouseEvent& e)
{
    dragBand = bandAt (e.position);
    if (dragBand >= 0)
    {
        bands[dragBand].freq->beginChangeGesture();
        bands[dragBand].gain->beginChangeGesture();
    }
}

void DetectorEqView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragBand < 0) return;
    setParameterValue (*bands[dragBand].freq, xToFreq (e.position.x));
    setParameterValue (*bands[dragBand].gain, yToGain (e.position.y));
    repaint();
}

void DetectorEqView::mouseUp (const juce::MouseEvent&)
{
    if (dragBand >= 0)
    {
        bands[dragBand].freq->endChangeGesture();
        bands[dragBand].gain->endChangeGesture();
    }
    dragBand = -1;
}

void DetectorEqView::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int b = bandAt (e.position);
    if (b < 0) return;
    bands[b].gain->beginChangeGesture();
    setParameterValue (*bands[b].gain, 0.0f);
    bands[b].gain->endChangeGesture();
}

void DetectorEqView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const int b = bandAt (e.position);
    auto* p = b == 1 ? midQ : (b >= 0 ? bands[b].gain : nullptr);
    if (p == nullptr) return;
    p->beginChangeGesture();
    p->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, p->getValue() + w.deltaY * 0.05f));
    p->endChangeGesture();
    repaint();
}
} // namespace mmc::gui
