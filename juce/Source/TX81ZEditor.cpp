// TX81Z editor: a native JUCE take on the Cmajor patch's web view
// (reference/cmajor/gui/index.js, controls.js, lcd.js, algorithms.js, params.js).
// Everything is laid out on the view's fixed 1430 x 768 design canvas, then
// scaled as a whole, so the window keeps its proportions at any size.
#include "TX81ZEditor.h"
#include "LcdFont.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <functional>
#include <limits>
#include <tuple>
#include <map>
#include <string>

namespace tx81z
{
// index.js: the panel's layout, from top to bottom.
constexpr int designWidth = 1430, sideMargin = 24;
constexpr int controlsTop = 84, controlsHeight = 406, controlsBottom = controlsTop + controlsHeight;
constexpr int upperBlockHeight = 152;
constexpr int keybedTop = controlsBottom + 16, keybedHeight = 244;
constexpr int designHeight = keybedTop + keybedHeight + 18;
constexpr int lcdColumns = 16, voiceNameLength = 10;
constexpr double lcdHoldTime = 1800.0;            // ms before the LCD goes back to the voice
constexpr double programChangeQuietTime = 500.0;  // ms during which a new voice's values stay off the LCD
constexpr int numComputerKeys = 18;
const char* const computerKeyboardNotes = "awsedftgyhujkolp;'";

double now() { return juce::Time::getMillisecondCounterHiRes(); }

//==============================================================================
// Colours from the CSS custom properties of index.js.
namespace colour
{
const juce::Colour background { 0xff141210 };
const juce::Colour panel { 0xff2d2925 };
const juce::Colour panelDark { 0xff1f1c1a };
const juce::Colour print { 0xffe6dcc3 };
const juce::Colour printDim { 0xffa99f88 };
const juce::Colour maroon { 0xff8a2a35 };
const juce::Colour maroonLight { 0xffb2414c };
const juce::Colour teal { 0xff2f7d74 };
const juce::Colour mustard { 0xffd0a440 };
const juce::Colour edge { 0xff4a433d };
const juce::Colour screen { 0xff121614 };
const juce::Colour trace { 0xffa9cf3c };
const juce::Colour lcdLight { 0xffc4d84a };
const juce::Colour lcdDark { 0xff97b02a };
const juce::Colour lcdInk { 0xff1c2a0c };
} // namespace colour

//==============================================================================
// Fonts. CSS sizes are em sizes, hence point heights; letter-spacing becomes a
// kerning factor relative to the size. The panel labels use a condensed bold
// face when the system has one (index.js: --label-font).
juce::Font labelFont (float size, float letterSpacing = 0.0f)
{
    static const juce::String condensedStyle = [] {
        const auto styles = juce::Font::findAllTypefaceStyles ("Helvetica Neue");
        return styles.contains ("Condensed Bold") ? juce::String ("Condensed Bold") : juce::String();
    }();
    auto options = condensedStyle.isNotEmpty() ? juce::FontOptions ("Helvetica Neue", condensedStyle, size)
                                               : juce::FontOptions (size, juce::Font::bold);
    return juce::Font (options.withPointHeight (size).withKerningFactor (letterSpacing / size));
}

juce::Font logoFont (float size, float letterSpacing)
{
    return juce::Font (juce::FontOptions ("Helvetica Neue", size, juce::Font::bold | juce::Font::italic)
                           .withPointHeight (size)
                           .withKerningFactor (letterSpacing / size));
}

juce::Font monoFont (float size)
{
    return juce::Font (juce::FontOptions ("Menlo", size, juce::Font::bold).withPointHeight (size));
}

float textWidth (const juce::Font& font, const juce::String& text)
{
    return juce::GlyphArrangement::getStringWidth (font, text);
}

// A teal title bar (index.js .section-title).
void drawSectionTitle (juce::Graphics& g, juce::Rectangle<float> area, const juce::String& title)
{
    g.setColour (colour::teal);
    g.fillRoundedRectangle (area, 2.0f);
    g.setColour (colour::print);
    g.setFont (labelFont (11.0f, 2.0f));
    g.drawText (title, area.withTrimmedLeft (8.0f), juce::Justification::centredLeft);
}

// A recess in the panel: dark fill, inner shadow and a light lower edge.
void drawRecess (juce::Graphics& g, juce::Rectangle<float> area, float radius, juce::Colour fill)
{
    g.setColour (colour::edge);
    g.fillRoundedRectangle (area.translated (0.0f, 1.0f), radius);
    g.setColour (fill);
    g.fillRoundedRectangle (area, radius);
    g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (0.6f), 0.0f, area.getY(),
                                             juce::Colours::transparentBlack, 0.0f, area.getY() + 4.0f, false));
    g.fillRoundedRectangle (area, radius);
}

//==============================================================================
// What the LCD shows for a control (params.js): its title, range and format.
struct Display
{
    juce::String lcdTitle;
    float minimum = 0.0f, maximum = 1.0f;
    bool bipolar = false, isWave = false;
    std::function<juce::String (float)> format;
    // params.js skew: if not 0, the control covers the range unevenly, giving
    // more of its travel to the low values (value ~ position ^ skew).
    float skew = 0.0f;

    // A value's position, from 0 to 1, along the control's travel.
    float toNormalised (float value) const
    {
        if (maximum <= minimum)
            return 0.0f;
        const float proportion = juce::jlimit (0.0f, 1.0f, (value - minimum) / (maximum - minimum));
        return skew > 0.0f ? std::pow (proportion, 1.0f / skew) : proportion;
    }

    // The value at a position along the control's travel (not yet constrained).
    float fromNormalised (float position) const
    {
        const float proportion = skew > 0.0f ? std::pow (position, skew) : position;
        return minimum + proportion * (maximum - minimum);
    }
};

juce::String signedText (int value) { return (value > 0 ? "+" : "") + juce::String (value); }

juce::String formatFixedFrequency (float value)
{
    // The patch adds this to the ratio-based frequency, so zero means "not fixed".
    if (value < 0.05f)
        return "OFF";
    if (value < 100.0f)
        return juce::String (value, 1) + "Hz";
    if (value < 10000.0f)
        return juce::String (juce::roundToInt (value)) + "Hz";
    return juce::String (value / 1000.0f, 1) + "k";
}

// One host parameter of the patch, presented as params.js does.
struct Param
{
    juce::RangedAudioParameter* parameter = nullptr;
    juce::String label; // printed on the panel
    Display display;
    float step = 1.0f;  // the Cmajor step: 0 for the continuous controls
    float init = 0.0f;
    float shown = 0.0f; // the value last seen by the editor
    int op = 0;         // operator 1-4, 0 for the global controls
    bool inGesture = false;

    float get() const { return parameter->convertFrom0to1 (parameter->getValue()); }
    bool isStepped() const { return step > 0.0f; }

    float constrain (float value) const
    {
        value = juce::jlimit (display.minimum, display.maximum, value);
        if (isStepped())
            value = display.minimum + std::round ((value - display.minimum) / step) * step;
        return value;
    }

    float fromNormalised (float position) const { return constrain (display.fromNormalised (position)); }

    void set (float value)
    {
        if (! inGesture)
            parameter->beginChangeGesture();
        parameter->setValueNotifyingHost (parameter->convertTo0to1 (constrain (value)));
        if (! inGesture)
            parameter->endChangeGesture();
    }

    void beginGesture()
    {
        if (! std::exchange (inGesture, true))
            parameter->beginChangeGesture();
    }

    void endGesture()
    {
        if (std::exchange (inGesture, false))
            parameter->endChangeGesture();
    }
};

class Model
{
public:
    explicit Model (juce::AudioProcessor& processor)
    {
        std::map<juce::String, juce::RangedAudioParameter*> byName;
        for (auto* p : processor.getParameters())
            if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
                byName[ranged->getName (1024)] = ranged;

        auto add = [&] (const juce::String& faustLabel, const char* lcd, const char* panelLabel, float step,
                        int op, std::function<juce::String (float)> format, bool bipolar = false, bool isWave = false) {
            auto found = byName.find (faustLabel);
            if (found == byName.end())
            {
                missing.add (faustLabel);
                return;
            }
            auto param = std::make_unique<Param>();
            param->parameter = found->second;
            param->label = panelLabel;
            param->step = step;
            param->op = op;
            const auto range = found->second->getNormalisableRange();
            param->display = { op > 0 ? "OP" + juce::String (op) + " " + lcd : juce::String (lcd),
                               range.start, range.end, bipolar, isWave, {} };
            param->display.format = format ? format : [step] (float v) {
                return step > 0.0f ? juce::String (juce::roundToInt (v)) : juce::String (v, 2);
            };
            param->init = found->second->convertFrom0to1 (found->second->getDefaultValue());
            param->shown = param->get();
            params[faustLabel] = std::move (param);
        };

        // params.js globalParameters; the Faust labels are the Cmajor endpoint names.
        add ("Volume", "Master Volume", "VOLUME", 1.0f, 0, [] (float v) { return juce::String (juce::roundToInt (v)) + "dB"; });
        add ("Pitch Offset", "Transpose", "TRANSPOSE", 1.0f, 0, [] (float v) { return signedText (juce::roundToInt (v)); }, true);
        add ("Algorithm", "Algorithm", "ALGORITHM", 1.0f, 0, [] (float v) { return "ALG " + juce::String (juce::roundToInt (v)); });

        // params.js operatorParameterTemplates.
        for (int op = 1; op <= 4; ++op)
        {
            const auto prefix = "Osc " + juce::String (op) + " ";
            add (prefix + "Waveshape", "Waveform", "WAVE", 1.0f, op, [] (float v) { return "W" + juce::String (juce::roundToInt (v)); }, false, true);
            add (prefix + "Freq Multiplier", "Freq Ratio", "RATIO", 0.0f, op, [] (float v) { return juce::String (v, 2); });
            add (prefix + "Fixed Freq", "Fixed Freq", "FIXED", 0.0f, op, formatFixedFrequency);
            if (auto* fixed = find (prefix + "Fixed Freq"))
                fixed->display.skew = 5.0f;
            add (prefix + "Feedback", "Feedback", "FEEDBACK", 1.0f, op, {});
            add (prefix + "KVS", "Key Vel Sens", "KVS", 1.0f, op, {});
            add (prefix + "Rate Scaling", "Rate Scaling", "RATE SCL", 1.0f, op, {});
            add (prefix + "Level", "Out Level", "LEVEL", 1.0f, op, {});
            add (prefix + "Attack Rate", "Attack Rate", "AR", 1.0f, op, {});
            add (prefix + "Decay Rate 1", "Decay1 Rate", "D1R", 1.0f, op, {});
            add (prefix + "Decay Level", "Decay1 Level", "D1L", 1.0f, op, {});
            add (prefix + "Decay Rate 2", "Decay2 Rate", "D2R", 1.0f, op, {});
            add (prefix + "Release Rate", "Release Rate", "RR", 1.0f, op, {});
        }
        if (! missing.isEmpty())
            DBG ("TX81Z editor: no host parameter for " << missing.joinIntoString (", "));
    }

    Param* find (const juce::String& faustLabel) const
    {
        auto found = params.find (faustLabel);
        return found != params.end() ? found->second.get() : nullptr;
    }

    Param* op (int op, const char* suffix) const { return find ("Osc " + juce::String (op) + " " + suffix); }

    template <typename Function>
    void forEach (Function&& function) const
    {
        for (auto& [name, param] : params)
            function (*param);
    }

    juce::StringArray missing;

private:
    std::map<juce::String, std::unique_ptr<Param>> params;
};

// The wheels are not parameters, but show their positions on the LCD like one
// (index.js pitchBendDisplay / modulationDisplay). The bend range is the Faust
// slider's, +/- 2 semitones.
const Display pitchBendDisplay { "Pitch Bend", -1.0f, 1.0f, true, false,
                                 [] (float v) { return (v >= 0.0f ? "+" : "") + juce::String (v * 2.0f, 2); } };
const Display modulationDisplay { "Modulation", 0.0f, 127.0f, false, false,
                                  [] (float v) { return juce::String (juce::roundToInt (v)); } };

//==============================================================================
// TX81Z::getWaveshape, as copied in params.js to draw the waveforms.
float getWaveshape (int waveshape, float phase)
{
    constexpr float twoPi = juce::MathConstants<float>::twoPi;
    auto sinOfPhase = [] (float p) { return std::sin (p * twoPi); };
    auto sinOf2Phase = [] (float p) { return std::sin (p * 2.0f * twoPi); };
    phase -= std::floor (phase);

    switch (waveshape)
    {
        case 1: return sinOfPhase (phase);
        case 2:
            if (phase < 0.25f) return sinOfPhase (phase - 0.25f) + 1.0f;
            if (phase < 0.5f) return sinOfPhase (phase + 0.25f) + 1.0f;
            if (phase < 0.75f) return sinOfPhase (phase - 0.25f) - 1.0f;
            return sinOfPhase (phase + 0.25f) - 1.0f;
        case 3: return phase < 0.5f ? sinOfPhase (phase) : 0.0f;
        case 4:
            if (phase < 0.25f) return sinOfPhase (phase - 0.25f) + 1.0f;
            if (phase < 0.5f) return sinOfPhase (phase + 0.25f) + 1.0f;
            return 0.0f;
        case 5: return phase < 0.5f ? sinOfPhase (2.0f * phase) : 0.0f;
        case 6:
            if (phase < 0.125f) return sinOf2Phase (phase - 0.125f) + 1.0f;
            if (phase < 0.25f) return sinOf2Phase (phase + 0.125f) + 1.0f;
            if (phase < 0.375f) return sinOf2Phase (phase - 0.125f) - 1.0f;
            if (phase < 0.5f) return sinOf2Phase (phase + 0.125f) - 1.0f;
            return 0.0f;
        case 7:
            if (phase < 0.25f) return sinOf2Phase (phase);
            if (phase < 0.5f) return -sinOf2Phase (phase);
            return 0.0f;
        case 8:
            if (phase < 0.125f) return 1.0f + sinOf2Phase (phase - 0.125f);
            if (phase < 0.25f) return 1.0f + sinOf2Phase (phase + 0.125f);
            if (phase < 0.375f) return 1.0f - sinOf2Phase (phase - 0.125f);
            if (phase < 0.5f) return 1.0f - sinOf2Phase (phase + 0.125f);
            return 0.0f;
        default: return 0.0f;
    }
}

//==============================================================================
class PanelLookAndFeel : public juce::LookAndFeel_V4
{
public:
    PanelLookAndFeel()
    {
        setColour (juce::TooltipWindow::backgroundColourId, colour::panelDark);
        setColour (juce::TooltipWindow::textColourId, colour::print);
        setColour (juce::TooltipWindow::outlineColourId, colour::edge);
    }
};

//==============================================================================
// controls.js: a parameter control tells its owner about values, gestures and hovering.
struct ControlListener
{
    virtual ~ControlListener() = default;
    virtual void valueChanged (Param&, float) = 0;
    virtual void gestureStarted (Param&) = 0;
    virtual void gestureEnded (Param&) = 0;
    virtual void hoverChanged (Param&, bool isOver) = 0;
};

// ParameterControl + addMouseHandling: drag to move (shift for fine control),
// double-click to reset, scroll-wheel to nudge.
class ParamControl : public juce::Component
{
public:
    ParamControl (Param& p, ControlListener& l) : param (p), listener (l)
    {
        setWantsKeyboardFocus (false);
        setTitle (p.display.lcdTitle);
    }

    Param& getParam() { return param; }

    void mouseEnter (const juce::MouseEvent&) override { listener.hoverChanged (param, true); }
    void mouseExit (const juce::MouseEvent&) override { listener.hoverChanged (param, false); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! e.mods.isLeftButtonDown())
            return;
        dragging = true;
        moved = false;
        listener.gestureStarted (param);
        dragStarted (e);
        dragPosition = param.display.toNormalised (param.get());
        lastY = e.position.y;
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! dragging)
            return;
        const float dy = e.position.y - lastY;
        lastY = e.position.y;
        moved = moved || e.getDistanceFromDragStart() > 2;
        const float scale = dragScale() * (e.mods.isShiftDown() ? 0.15f : 1.0f);
        dragPosition = juce::jlimit (0.0f, 1.0f, dragPosition - dy * scale);
        changeValue (param.fromNormalised (dragPosition));
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! std::exchange (dragging, false))
            return;
        if (! moved)
            clicked (e);
        listener.gestureEnded (param);
    }

    void mouseDoubleClick (const juce::MouseEvent&) override
    {
        listener.gestureStarted (param);
        changeValue (param.init);
        listener.gestureEnded (param);
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (juce::approximatelyEqual (wheel.deltaY, 0.0f))
            return;
        const float amount = (wheel.deltaY > 0.0f ? 1.0f : -1.0f) * (e.mods.isShiftDown() ? 0.1f : 1.0f);
        // A stepped control moves by its step, and the others by 1/200 of their travel.
        if (param.isStepped())
            changeValue (param.get() + amount * param.step);
        else
            changeValue (param.fromNormalised (juce::jlimit (0.0f, 1.0f, param.display.toNormalised (param.get()) + amount / 200.0f)));
    }

protected:
    virtual float dragScale() const = 0;
    virtual void dragStarted (const juce::MouseEvent&) {}
    virtual void clicked (const juce::MouseEvent&) {}

    void changeValue (float value)
    {
        value = param.constrain (value);
        if (! juce::approximatelyEqual (value, param.get()))
            listener.valueChanged (param, value);
    }

    float normalised() const { return param.display.toNormalised (param.get()); }

    void drawLabel (juce::Graphics& g, juce::Rectangle<float> area)
    {
        g.setColour (colour::print);
        g.setFont (labelFont (10.0f, 1.0f));
        g.drawFittedText (param.label, area.toNearestInt(), juce::Justification::centredTop, 1, 0.8f);
    }

    Param& param;
    ControlListener& listener;

private:
    float dragPosition = 0.0f, lastY = 0.0f;
    bool dragging = false, moved = false;
};

// controls.js Knob: a knurled rotary knob with a printed scale; a full turn takes
// 200 pixels of dragging.
class Knob : public ParamControl
{
public:
    using ParamControl::ParamControl;
    static constexpr int width = 50, height = 64;

    void paint (juce::Graphics& g) override
    {
        const auto centre = juce::Point<float> (25.0f, 25.0f);
        const float unit = 50.0f / 60.0f; // the scale's viewBox is 60 units wide

        // Stepped knobs with only a few positions get a tick for each one.
        const int numSteps = param.isStepped() ? juce::roundToInt ((param.display.maximum - param.display.minimum) / param.step) : 0;
        const int numTicks = (numSteps > 0 && numSteps <= 10) ? numSteps + 1 : 11;
        g.setColour (colour::printDim);
        for (int i = 0; i < numTicks; ++i)
        {
            const float angle = juce::degreesToRadians (-135.0f + 270.0f * float (i) / float (numTicks - 1));
            const bool isEnd = i == 0 || i == numTicks - 1;
            const float r1 = 21.5f * unit, r2 = (isEnd ? 27.0f : 25.0f) * unit;
            g.drawLine (centre.x + r1 * std::sin (angle), centre.y - r1 * std::cos (angle),
                        centre.x + r2 * std::sin (angle), centre.y - r2 * std::cos (angle), 1.3f * unit);
        }

        const auto body = juce::Rectangle<float> (32.0f, 32.0f).withCentre (centre);
        juce::Path circle;
        circle.addEllipse (body);
        juce::DropShadow (juce::Colours::black.withAlpha (0.7f), 4, { 0, 3 }).drawForPath (g, circle);
        g.setColour (juce::Colour (0xff0c0b0a));
        g.fillEllipse (body.expanded (1.0f));

        // The knurled skirt turns with the knob...
        const float rotation = juce::degreesToRadians (-135.0f + 270.0f * normalised());
        for (int i = 0; i < 60; ++i)
        {
            juce::Path wedge;
            const float from = rotation + juce::degreesToRadians (6.0f * float (i));
            wedge.addPieSegment (body, from, from + juce::degreesToRadians (6.0f), 0.0f);
            g.setColour (i % 2 == 0 ? juce::Colour (0xff2a2725) : juce::Colour (0xff171513));
            g.fillPath (wedge);
        }
        // ...and the light falling on it from above doesn't.
        juce::ColourGradient lighting (juce::Colours::white.withAlpha (0.10f), 0.0f, body.getY(),
                                       juce::Colours::black.withAlpha (0.30f), 0.0f, body.getBottom(), false);
        lighting.addColour (0.45, juce::Colours::transparentWhite);
        g.setGradientFill (lighting);
        g.fillEllipse (body);

        const auto cap = body.reduced (3.0f);
        juce::ColourGradient capFill (juce::Colour (0xff4b4642), cap.getX() + cap.getWidth() * 0.4f, cap.getY() + cap.getHeight() * 0.3f,
                                      juce::Colour (0xff161412), cap.getX() + cap.getWidth() * 0.4f, cap.getBottom() + 4.0f, true);
        capFill.addColour (0.55, juce::Colour (0xff24211f));
        g.setGradientFill (capFill);
        g.fillEllipse (cap);
        g.setColour (juce::Colours::white.withAlpha (0.12f));
        g.drawEllipse (cap.reduced (0.5f), 0.6f);

        juce::Path pointer;
        pointer.addRoundedRectangle (centre.x - 1.0f, cap.getY() + 2.0f, 2.0f, 9.0f, 1.0f);
        g.setColour (colour::print);
        g.fillPath (pointer, juce::AffineTransform::rotation (rotation, centre.x, centre.y));

        drawLabel (g, { 0.0f, 52.0f, 50.0f, 12.0f });
    }

protected:
    float dragScale() const override { return 1.0f / 200.0f; }
};

// controls.js Slider: a DX-style fader with a printed 0-10 scale beside it.
// Dragging moves the cap with the mouse; clicking the slot jumps the cap there.
class Fader : public ParamControl
{
public:
    Fader (Param& p, ControlListener& l, int travelHeight) : ParamControl (p, l), height (float (travelHeight)) {}
    static constexpr int width = 34;
    static constexpr float capHeight = 22.0f;

    void paint (juce::Graphics& g) override
    {
        g.setColour (colour::printDim);
        for (int i = 0; i <= 10; ++i)
        {
            const float y = capHeight / 2.0f + (height - capHeight) * (1.0f - float (i) / 10.0f);
            const float length = i % 5 == 0 ? 7.0f : 4.0f;
            g.drawLine (6.0f - length, y, 6.0f, y, 1.0f);
            g.drawLine (28.0f, y, 28.0f + length, y, 1.0f);
        }

        drawRecess (g, { 14.0f, 4.0f, 6.0f, height - 8.0f }, 3.0f, juce::Colour (0xff0a0908));

        const auto cap = capBounds();
        juce::DropShadow (juce::Colours::black.withAlpha (0.7f), 4, { 0, 3 }).drawForRectangle (g, cap.toNearestInt());
        juce::ColourGradient fill (juce::Colour (0xff45403c), 0.0f, cap.getY(), juce::Colour (0xff2c2926), 0.0f, cap.getBottom(), false);
        fill.addColour (0.45, juce::Colour (0xff1e1c1a));
        fill.addColour (0.55, juce::Colour (0xff121110));
        g.setGradientFill (fill);
        g.fillRoundedRectangle (cap, 2.0f);
        g.setColour (juce::Colours::white.withAlpha (0.18f));
        g.drawHorizontalLine (juce::roundToInt (cap.getY()) + 1, cap.getX() + 1.0f, cap.getRight() - 1.0f);
        g.setColour (colour::print);
        g.fillRect (cap.getX() + 2.0f, cap.getCentreY() - 1.0f, cap.getWidth() - 4.0f, 2.0f);

        drawLabel (g, { 0.0f, height + 2.0f, float (width), 12.0f });
    }

protected:
    float dragScale() const override { return 1.0f / juce::jmax (1.0f, height - capHeight); }

    void dragStarted (const juce::MouseEvent& e) override
    {
        if (! capBounds().contains (e.position))
            changeValue (param.fromNormalised (1.0f - (e.position.y - capHeight / 2.0f) / (height - capHeight)));
    }

private:
    juce::Rectangle<float> capBounds() const
    {
        return { 5.0f, (1.0f - normalised()) * (height - capHeight), 24.0f, capHeight };
    }

    float height;
};

// The WAVE control: in place of the knob of index.js, a small screen drawing
// one cycle of the selected waveshape (getWaveshape). Drag or scroll to change
// it, click to step to the next one.
class WaveSelector : public ParamControl
{
public:
    using ParamControl::ParamControl;
    static constexpr int width = 50, height = 64;

    void paint (juce::Graphics& g) override
    {
        const auto screen = juce::Rectangle<float> (4.0f, 6.0f, 42.0f, 38.0f);
        drawRecess (g, screen, 3.0f, colour::screen);
        if (isMouseOverOrDragging())
        {
            g.setColour (colour::trace.withAlpha (0.35f));
            g.drawRoundedRectangle (screen.expanded (1.5f), 4.0f, 1.0f);
        }

        const auto area = screen.reduced (4.0f, 7.0f);
        g.setColour (colour::trace.withAlpha (0.18f));
        g.drawHorizontalLine (juce::roundToInt (area.getCentreY()), area.getX(), area.getRight());

        const int shape = juce::roundToInt (param.get());
        juce::Path wave;
        for (int i = 0; i <= 64; ++i)
        {
            const float x = area.getX() + area.getWidth() * float (i) / 64.0f;
            const float y = area.getCentreY() - getWaveshape (shape, float (i) / 64.0f) * area.getHeight() * 0.5f;
            if (i == 0)
                wave.startNewSubPath (x, y);
            else
                wave.lineTo (x, y);
        }
        g.setColour (colour::trace);
        g.strokePath (wave, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        g.setColour (colour::trace.withAlpha (0.7f));
        g.setFont (monoFont (7.5f));
        g.drawText (juce::String (shape), screen.reduced (3.0f, 1.0f), juce::Justification::topRight);

        drawLabel (g, { 0.0f, 52.0f, 50.0f, 12.0f });
    }

protected:
    float dragScale() const override { return 1.0f / 120.0f; }

    void clicked (const juce::MouseEvent&) override
    {
        const int shape = juce::roundToInt (param.get());
        changeValue (float (shape % 8 + 1));
    }
};

//==============================================================================
// controls.js Wheel: a pitch wheel runs from -1 to 1 and springs back to the
// centre when let go; a modulation wheel runs from 0 to 1 and stays put.
class Wheel : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    static constexpr int width = 38, height = 166, wheelWidth = 30, wheelHeight = 140;

    Wheel (const juce::String& label, bool pitchBend, std::function<void (float)> change)
        : name (label), isPitchBend (pitchBend), onChange (std::move (change))
    {
        setName (label);
        setWantsKeyboardFocus (false);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        stopTimer();
        lastY = e.position.y;
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const float range = isPitchBend ? 2.0f : 1.0f;
        setValue (value - (e.position.y - lastY) * range / (float (wheelHeight + 10) * 0.8f), true);
        lastY = e.position.y;
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        if (isPitchBend)
            startTimerHz (60);
    }

    void setValue (float newValue, bool notify)
    {
        newValue = juce::jlimit (isPitchBend ? -1.0f : 0.0f, 1.0f, newValue);
        if (juce::approximatelyEqual (newValue, value))
            return;
        value = newValue;
        repaint();
        if (notify && onChange)
            onChange (value);
    }

    void paint (juce::Graphics& g) override
    {
        const auto housing = juce::Rectangle<float> (0.0f, 0.0f, float (width), float (wheelHeight + 10));
        drawRecess (g, housing, 4.0f, juce::Colour (0xff0b0a09));

        const auto wheel = juce::Rectangle<float> (4.0f, 5.0f, float (wheelWidth), float (wheelHeight));
        juce::ColourGradient body (juce::Colour (0xff080707), 0.0f, wheel.getY(), juce::Colour (0xff080707), 0.0f, wheel.getBottom(), false);
        body.addColour (0.3, juce::Colour (0xff2e2b28));
        body.addColour (0.5, juce::Colour (0xff3b3734));
        body.addColour (0.7, juce::Colour (0xff2e2b28));
        g.setGradientFill (body);
        g.fillRoundedRectangle (wheel, 3.0f);

        // The ridges on the rim, seen from the front: each is a line at a fixed
        // angle around the wheel, projected onto the visible half.
        const float radius = float (wheelHeight) / 2.0f - 1.0f, centreY = wheel.getY() + float (wheelHeight) / 2.0f;
        const float rotation = (isPitchBend ? value : (value - 0.5f) * 2.0f) * 0.9f;
        for (int i = -20; i <= 20; ++i)
        {
            const float angle = float (i) * 0.13f - rotation;
            if (std::abs (angle) >= juce::MathConstants<float>::halfPi - 0.05f)
                continue;
            const float y = centreY + radius * std::sin (angle), facing = std::cos (angle);
            const bool isMarker = i == 0;
            g.setColour ((isMarker ? colour::print : juce::Colour (0xff0b0a09)).withAlpha (0.25f + 0.75f * facing));
            g.drawLine (wheel.getX() + 2.0f, y, wheel.getRight() - 2.0f, y, (isMarker ? 3.2f : 1.4f) * facing);
        }

        g.setColour (colour::print);
        g.setFont (labelFont (10.0f, 1.0f));
        g.drawText (name, juce::Rectangle<float> (-6.0f, housing.getBottom() + 4.0f, float (width) + 12.0f, 12.0f),
                    juce::Justification::centred);
    }

private:
    void timerCallback() override
    {
        const float next = std::abs (value) < 0.02f ? 0.0f : value * 0.6f;
        setValue (next, true);
        if (juce::approximatelyEqual (next, 0.0f))
            stopTimer();
    }

    juce::String name;
    bool isPitchBend;
    std::function<void (float)> onChange;
    float value = 0.0f, lastY = 0.0f;
};

//==============================================================================
// The PROGRAM buttons: flat keys in a black recess that act when pressed down,
// like the hardware's (index.js .program-button, controls.js PushButton).
class ProgramButton : public juce::Button
{
public:
    ProgramButton (const juce::String& name, bool pointsLeft) : juce::Button (name), left (pointsLeft)
    {
        setTriggeredOnMouseDown (true);
        setWantsKeyboardFocus (false);
        setMouseClickGrabsKeyboardFocus (false);
    }

    void paintButton (juce::Graphics& g, bool, bool down) override
    {
        auto key = getLocalBounds().toFloat().translated (0.0f, down ? 1.0f : 0.0f);
        juce::ColourGradient fill (down ? juce::Colour (0xff3b3733) : juce::Colour (0xff4b4641), 0.0f, key.getY(),
                                   down ? juce::Colour (0xff252220) : juce::Colour (0xff2a2724), 0.0f, key.getBottom(), false);
        fill.addColour (0.6, down ? juce::Colour (0xff2d2a26) : juce::Colour (0xff34302c));
        g.setGradientFill (fill);
        g.fillRoundedRectangle (key, 1.5f);
        if (! down)
        {
            g.setColour (juce::Colours::white.withAlpha (0.14f));
            g.drawHorizontalLine (juce::roundToInt (key.getY()), key.getX() + 1.0f, key.getRight() - 1.0f);
            g.setColour (juce::Colours::black.withAlpha (0.35f));
            g.fillRect (key.withTop (key.getBottom() - 2.0f));
        }

        // The hardware's arrows are outlines with a stepped back edge (viewBox 20 x 20).
        const float points[] = { 17.0f, 5.6f, 15.5f, 5.6f, 15.5f, 3.2f, 3.0f, 10.0f, 15.5f, 16.8f, 15.5f, 14.4f, 17.0f, 14.4f };
        juce::Path arrow;
        for (int i = 0; i < 7; ++i)
        {
            const float x = left ? points[2 * i] : 20.0f - points[2 * i];
            if (i == 0)
                arrow.startNewSubPath (x, points[2 * i + 1]);
            else
                arrow.lineTo (x, points[2 * i + 1]);
        }
        arrow.closeSubPath();
        const float scale = 26.0f / 20.0f;
        g.setColour (colour::print);
        g.strokePath (arrow, juce::PathStrokeType (1.1f / scale, juce::PathStrokeType::mitered),
                      juce::AffineTransform::scale (scale).translated (key.getCentreX() - 13.0f, key.getCentreY() - 13.0f));
    }

private:
    bool left;
};

//==============================================================================
// lcd.js DotMatrixLCD: a 16 x 2 character HD44780-style display. Each cell is
// 5 x 8 dots; characters 0-7 are the user-definable glyphs used for bar graphs
// and waveform pictures. It is a button: clicking it opens the voice list.
class DotMatrixLCD : public juce::Button
{
public:
    static constexpr float dotPitch = 3.1f, dotSize = dotPitch * 0.86f, charGap = dotPitch, lineGap = dotPitch * 2.0f,
                           margin = dotPitch * 3.0f;
    static constexpr float width = 2.0f * margin + lcdColumns * 5.0f * dotPitch + (lcdColumns - 1) * charGap;
    static constexpr float height = 2.0f * margin + 2.0f * 8.0f * dotPitch + lineGap;

    DotMatrixLCD() : juce::Button ("LCD")
    {
        setWantsKeyboardFocus (false);
        setMouseClickGrabsKeyboardFocus (false);
        for (auto& line : lines)
            line.assign (size_t (lcdColumns), ' ');
    }

    void setText (std::string top, std::string bottom)
    {
        std::array<std::string, 2> next { std::move (top), std::move (bottom) };
        for (auto& line : next)
        {
            line.resize (size_t (lcdColumns), ' ');
        }
        if (next != lines || glyphsChanged)
        {
            lines = next;
            glyphsChanged = false;
            repaint();
        }
    }

    void setCustomGlyph (int index, std::array<juce::uint8, 8> rows)
    {
        if (custom[size_t (index)] != rows)
        {
            custom[size_t (index)] = rows;
            glyphsChanged = true;
        }
    }

    void paintButton (juce::Graphics& g, bool, bool) override
    {
        const auto bounds = getLocalBounds().toFloat();
        // The backlight: brightest in the middle, falling off towards the edges.
        g.setGradientFill (juce::ColourGradient (colour::lcdLight, bounds.getCentre(), colour::lcdDark,
                                                 bounds.getCentre().translated (bounds.getWidth() * 0.6f, 0.0f), true));
        g.fillRect (bounds);

        // The liquid crystal sits a little above the backlight, so lit dots cast a
        // faint shadow down and to the right, and the unlit dots just show.
        forEachDot ([&] (float x, float y, bool on) {
            g.setColour (on ? juce::Colour::fromRGBA (40, 60, 0, 56) : juce::Colour::fromRGBA (70, 95, 10, 33));
            g.fillRect (x + (on ? 0.7f : 0.0f), y + (on ? 0.8f : 0.0f), dotSize, dotSize);
        });
        g.setColour (colour::lcdInk);
        forEachDot ([&] (float x, float y, bool on) {
            if (on)
                g.fillRect (x, y, dotSize, dotSize);
        });
    }

private:
    template <typename Callback>
    void forEachDot (Callback&& callback) const
    {
        for (int row = 0; row < 2; ++row)
            for (int column = 0; column < lcdColumns; ++column)
            {
                const auto code = static_cast<unsigned char> (lines[size_t (row)][size_t (column)]);
                const float x0 = margin + float (column) * (5.0f * dotPitch + charGap);
                const float y0 = margin + float (row) * (8.0f * dotPitch + lineGap);
                for (int y = 0; y < 8; ++y)
                {
                    const int bits = glyphRow (code, y);
                    for (int x = 0; x < 5; ++x)
                        callback (x0 + float (x) * dotPitch, y0 + float (y) * dotPitch, ((bits >> (4 - x)) & 1) != 0);
                }
            }
    }

    int glyphRow (unsigned char code, int row) const
    {
        if (code < 8)
            return custom[code][size_t (row)];
        if (row == 7)
            return 0;
        if (code < 0x20 || code > 0x7e)
            code = '?';
        return lcdFont[size_t (code - 0x20)][size_t (row)];
    }

    std::array<std::string, 2> lines;
    std::array<std::array<juce::uint8, 8>, 8> custom {};
    bool glyphsChanged = false;
};

//==============================================================================
// algorithms.js: the chart of the eight algorithms. Each cell is a button that
// selects its algorithm; carriers are filled maroon, and an operator with
// feedback gets a dashed loop.
struct Algorithm
{
    std::array<juce::Point<float>, 4> positions; // column, row counting up from the bottom
    std::vector<std::pair<int, int>> modulations;
    std::vector<int> carriers;
};

const std::array<Algorithm, 8> algorithms { {
    { { { { 0, 0 }, { 0, 1 }, { 0, 2 }, { 0, 3 } } }, { { 4, 3 }, { 3, 2 }, { 2, 1 } }, { 1 } },
    { { { { 0.5f, 0 }, { 0.5f, 1 }, { 0, 2 }, { 1, 2 } } }, { { 4, 2 }, { 3, 2 }, { 2, 1 } }, { 1 } },
    { { { { 0.5f, 0 }, { 0, 1 }, { 0, 2 }, { 1, 1 } } }, { { 4, 1 }, { 3, 2 }, { 2, 1 } }, { 1 } },
    { { { { 0.5f, 0 }, { 0, 1 }, { 1, 1 }, { 1, 2 } } }, { { 4, 3 }, { 3, 1 }, { 2, 1 } }, { 1 } },
    { { { { 0, 0 }, { 0, 1 }, { 1, 0 }, { 1, 1 } } }, { { 4, 3 }, { 2, 1 } }, { 1, 3 } },
    { { { { 0, 0 }, { 1, 0 }, { 2, 0 }, { 1, 1 } } }, { { 4, 1 }, { 4, 2 }, { 4, 3 } }, { 1, 2, 3 } },
    { { { { 0, 0 }, { 1, 0 }, { 2, 0 }, { 2, 1 } } }, { { 4, 3 } }, { 1, 2, 3 } },
    { { { { 0, 0 }, { 1, 0 }, { 2, 0 }, { 3, 0 } } }, {}, { 1, 2, 3, 4 } },
} };

bool isCarrier (int algorithm, int op)
{
    if (! juce::isPositiveAndBelow (algorithm - 1, 8))
        return false;
    const auto& carriers = algorithms[size_t (algorithm - 1)].carriers;
    return std::find (carriers.begin(), carriers.end(), op) != carriers.end();
}

class AlgorithmCell : public juce::Button
{
public:
    static constexpr int cellWidth = 84, cellHeight = 112;

    AlgorithmCell (int n, const Model& m) : juce::Button ("Algorithm " + juce::String (n)), number (n), model (m)
    {
        setWantsKeyboardFocus (false);
        setMouseClickGrabsKeyboardFocus (false);
    }

    void paintButton (juce::Graphics& g, bool highlighted, bool) override
    {
        const auto& algorithm = algorithms[size_t (number - 1)];
        const auto* algorithmParam = model.find ("Algorithm");
        const bool selected = algorithmParam != nullptr && juce::roundToInt (algorithmParam->get()) == number;
        constexpr float box = 15.0f, spacingX = 20.0f, spacingY = 21.0f, feedbackLoopWidth = 8.0f;

        const auto background = juce::Rectangle<float> (3.0f, 3.0f, float (cellWidth) - 6.0f, float (cellHeight) - 6.0f);
        if (selected || highlighted)
        {
            g.setColour (selected ? colour::mustard.withAlpha (0.16f) : colour::print.withAlpha (0.05f));
            g.fillRoundedRectangle (background, 3.0f);
        }
        g.setColour (selected ? colour::mustard : colour::edge);
        g.drawRoundedRectangle (background.reduced (0.5f), 3.0f, 1.0f);

        g.setColour (selected ? colour::mustard : colour::printDim);
        g.setFont (labelFont (13.0f));
        g.drawText (juce::String (number), juce::Rectangle<float> (10.0f, 6.0f, 30.0f, 16.0f), juce::Justification::centredLeft);

        // Centre the diagram (with room for a feedback loop on its right) under
        // the number, with the output bus at the bottom.
        float maxColumn = 0.0f;
        for (auto p : algorithm.positions)
            maxColumn = juce::jmax (maxColumn, p.x);
        const float left = (float (cellWidth) - maxColumn * spacingX - feedbackLoopWidth) / 2.0f;
        const float busY = float (cellHeight) - 16.0f, bottomRowY = busY - 18.0f;
        auto centreOf = [&] (int op) {
            const auto p = algorithm.positions[size_t (op - 1)];
            return juce::Point<float> (left + p.x * spacingX, bottomRowY - p.y * spacingY);
        };

        const auto wire = selected ? colour::print : colour::printDim;
        auto line = [&] (std::initializer_list<juce::Point<float>> points, bool dashed = false) {
            juce::Path path;
            bool first = true;
            for (auto p : points)
            {
                if (first)
                    path.startNewSubPath (p);
                else
                    path.lineTo (p);
                first = false;
            }
            juce::PathStrokeType stroke (1.4f, juce::PathStrokeType::mitered);
            if (dashed)
            {
                const float dashes[] = { 2.0f, 1.5f };
                juce::Path dashedPath;
                stroke.createDashedStroke (dashedPath, path, dashes, 2);
                g.setColour (wire);
                g.fillPath (dashedPath);
                return;
            }
            g.setColour (wire);
            g.strokePath (path, stroke);
        };

        // Modulation goes from the bottom of the modulator to the top of its target.
        for (auto [from, to] : algorithm.modulations)
        {
            const auto a = centreOf (from), b = centreOf (to);
            const float startY = a.y + box / 2.0f, endY = b.y - box / 2.0f, midY = (startY + endY) / 2.0f;
            line ({ { a.x, startY }, { a.x, midY }, { b.x, midY }, { b.x, endY } });
        }

        // The carriers all feed the output bus.
        float busLeft = 1.0e6f, busRight = -1.0e6f;
        for (int op : algorithm.carriers)
        {
            const auto c = centreOf (op);
            line ({ { c.x, c.y + box / 2.0f }, { c.x, busY } });
            busLeft = juce::jmin (busLeft, c.x);
            busRight = juce::jmax (busRight, c.x);
        }
        const float outputX = (busLeft + busRight) / 2.0f;
        line ({ { busLeft, busY }, { busRight, busY } });
        line ({ { outputX, busY }, { outputX, busY + 7.0f } });
        line ({ { outputX - 3.0f, busY + 4.0f }, { outputX, busY + 7.0f }, { outputX + 3.0f, busY + 4.0f } });

        // An operator with feedback gets a loop from its output back to its top.
        for (int op = 1; op <= 4; ++op)
            if (const auto* feedback = model.op (op, "Feedback"); feedback != nullptr && feedback->get() > 0.0f)
            {
                const auto c = centreOf (op);
                const float x = c.x + box / 2.0f, top = c.y - box / 2.0f - 3.0f, bottom = c.y + box / 2.0f + 3.0f;
                line ({ { c.x, c.y + box / 2.0f }, { c.x, bottom }, { x + 4.0f, bottom }, { x + 4.0f, top }, { c.x, top }, { c.x, c.y - box / 2.0f } },
                      true);
            }

        for (int op = 1; op <= 4; ++op)
        {
            const auto c = centreOf (op);
            const auto rect = juce::Rectangle<float> (box, box).withCentre (c);
            g.setColour (isCarrier (number, op) ? colour::maroon : colour::panelDark);
            g.fillRect (rect);
            g.setColour (selected ? colour::print : colour::printDim);
            g.drawRect (rect, 1.4f);
            g.setColour (colour::print);
            g.setFont (labelFont (10.0f));
            g.drawText (juce::String (op), rect.translated (0.0f, 0.5f), juce::Justification::centred);
        }
    }

private:
    int number;
    const Model& model;
};

//==============================================================================
// index.js updateEnvelopeDisplay: a sketch of an operator's envelope with the
// timings of TX81Z.cmajor, time on a compressed scale.
class EnvelopeDisplay : public juce::Component
{
public:
    static constexpr int width = 96, height = 46;

    EnvelopeDisplay (const Model& m, int o) : model (m), op (o) { setInterceptsMouseClicks (false, false); }

    void paint (juce::Graphics& g) override
    {
        drawRecess (g, getLocalBounds().toFloat(), 3.0f, colour::screen);

        auto get = [&] (const char* suffix) {
            const auto* param = model.op (op, suffix);
            return param != nullptr ? param->get() : 0.0f;
        };
        constexpr float floorDB = -60.0f, w = float (width), top = 5.0f, bottom = float (height) - 4.0f;
        constexpr float infinity = std::numeric_limits<float>::infinity();
        auto timeToX = [] (float seconds) { return juce::jmin (30.0f, 9.0f * std::log2 (1.0f + seconds * 3.0f)); };
        auto dBToY = [=] (float dB) { return top + (bottom - top) * juce::jlimit (0.0f, 1.0f, dB / floorDB); };

        // An attack rate of 0 never gets anywhere; a decay rate gives 24 dB of
        // attenuation in 2 ^ (5.5 - rate / 2) seconds, or none at rate 0.
        const float attackRate = std::round (get ("Attack Rate"));
        const float attackTime = attackRate > 0.0f ? std::pow (2.0f, 3.5f - attackRate * 0.5f) : infinity;
        auto decaySlope = [] (float rate) { return rate > 0.0f ? 24.0f / std::pow (2.0f, 5.5f - rate * 0.5f) : 0.0f; };
        const float decayLevel = std::round (get ("Decay Level"));
        const float decayLevelDB = decayLevel > 0.0f ? -3.0f * (15.0f - decayLevel) : floorDB;
        const float decay1Slope = decaySlope (std::round (get ("Decay Rate 1")));
        const float decay1Time = decay1Slope > 0.0f ? -decayLevelDB / decay1Slope : infinity;
        const float decay2Slope = decaySlope (std::round (get ("Decay Rate 2")));
        const float releaseSlope = decaySlope (1.0f + std::round (get ("Release Rate")) * 2.0f);

        float x = 2.0f;
        juce::Path path;
        path.startNewSubPath (x, bottom);
        if (std::isinf (attackTime))
        {
            path.lineTo (w - 2.0f, bottom);
        }
        else
        {
            x += timeToX (attackTime);
            path.lineTo (x, top);
            // Decay 1 to its level (or hold at full level if it never decays).
            const float sustainLevel = std::isinf (decay1Time) ? 0.0f : decayLevelDB;
            x = juce::jmin (x + (std::isinf (decay1Time) ? infinity : timeToX (decay1Time)), w - 32.0f);
            path.lineTo (x, dBToY (sustainLevel));
            // Decay 2, for as long as the key is held, then the release.
            const float releaseStartDB = juce::jmax (floorDB, sustainLevel - decay2Slope * 0.6f);
            x = w - 30.0f;
            path.lineTo (x, dBToY (releaseStartDB));
            path.lineTo (x + timeToX ((releaseStartDB - floorDB) / releaseSlope), bottom);
        }
        g.setColour (colour::trace);
        g.strokePath (path, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

private:
    const Model& model;
    int op;
};

//==============================================================================
// index.js operator strip: header with the carrier tag, two knob rows (the
// second with the envelope sketch), and the OUTPUT and ENVELOPE GENERATOR faders.
class OperatorStrip : public juce::Component
{
public:
    static constexpr int width = 218, height = controlsHeight, sliderHeight = 174;

    OperatorStrip (const Model& m, int o, ControlListener& listener, std::vector<ParamControl*>& controls)
        : model (m), op (o), envelope (m, o)
    {
        auto own = [&] (std::unique_ptr<ParamControl> control, juce::Rectangle<int> bounds) {
            control->setBounds (bounds);
            addAndMakeVisible (*control);
            controls.push_back (control.get());
            owned.push_back (std::move (control));
        };
        auto param = [&] (const char* suffix) { return model.op (op, suffix); };

        // Row 1: WAVE, RATIO, FIXED, FEEDBACK, spread across the strip.
        const char* row1[] = { "Waveshape", "Freq Multiplier", "Fixed Freq", "Feedback" };
        for (int i = 0; i < 4; ++i)
            if (auto* p = param (row1[i]))
            {
                const auto bounds = juce::Rectangle<int> (4 + juce::roundToInt (float (i) * (210.0f - 50.0f) / 3.0f), 28, Knob::width, Knob::height);
                if (i == 0)
                    own (std::make_unique<WaveSelector> (*p, listener), bounds);
                else
                    own (std::make_unique<Knob> (*p, listener), bounds);
            }

        // Row 2: KVS, RATE SCL, then the envelope sketch.
        const char* row2[] = { "KVS", "Rate Scaling" };
        for (int i = 0; i < 2; ++i)
            if (auto* p = param (row2[i]))
                own (std::make_unique<Knob> (*p, listener), { 4 + i * 57, 98, Knob::width, Knob::height });
        envelope.setBounds (4 + 210 - EnvelopeDisplay::width, 98 + (Knob::height - 14 - EnvelopeDisplay::height) / 2 + 2,
                            EnvelopeDisplay::width, EnvelopeDisplay::height);
        addAndMakeVisible (envelope);

        // Faders, sitting on the bottom of the strip.
        const int faderY = height - 6 - (sliderHeight + 14);
        if (auto* p = param ("Level"))
            own (std::make_unique<Fader> (*p, listener, sliderHeight), { 6, faderY, Fader::width, sliderHeight + 14 });
        const char* envelopeSliders[] = { "Attack Rate", "Decay Rate 1", "Decay Level", "Decay Rate 2", "Release Rate" };
        for (int i = 0; i < 5; ++i)
            if (auto* p = param (envelopeSliders[i]))
                own (std::make_unique<Fader> (*p, listener, sliderHeight), { 44 + i * Fader::width, faderY, Fader::width, sliderHeight + 14 });
    }

    void refreshEnvelope() { envelope.repaint(); }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        g.setColour (juce::Colours::black.withAlpha (0.12f));
        g.fillRoundedRectangle (bounds, 4.0f);
        g.setColour (juce::Colour (0xff3d3733));
        g.drawRoundedRectangle (bounds.reduced (0.5f), 4.0f, 1.0f);

        juce::Path header;
        header.addRoundedRectangle (bounds.getX(), bounds.getY(), bounds.getWidth(), 20.0f, 4.0f, 4.0f, true, true, false, false);
        g.setColour (colour::maroon);
        g.fillPath (header);
        g.setColour (colour::print);
        g.setFont (labelFont (12.0f, 2.0f));
        g.drawText ("OPERATOR " + juce::String (op), juce::Rectangle<float> (8.0f, 0.0f, 140.0f, 20.0f), juce::Justification::centredLeft);

        const auto* algorithm = model.find ("Algorithm");
        const bool carrier = algorithm != nullptr && isCarrier (juce::roundToInt (algorithm->get()), op);
        g.setColour (carrier ? colour::print : juce::Colour (0xffe8b9ba));
        g.setFont (labelFont (9.0f, 1.5f));
        g.drawText (carrier ? "CARRIER" : "MODULATOR", juce::Rectangle<float> (bounds.getWidth() - 108.0f, 0.0f, 100.0f, 20.0f),
                    juce::Justification::centredRight);

        // Group titles over the faders, underlined maroon (output) and teal (envelope).
        const float titleY = float (height - 6 - (sliderHeight + 14)) - 20.0f;
        auto groupTitle = [&] (const juce::String& title, float x, float w, juce::Colour underline) {
            g.setColour (colour::print);
            g.setFont (labelFont (9.0f, 1.5f));
            g.drawText (title, juce::Rectangle<float> (x - 6.0f, titleY, w + 12.0f, 11.0f), juce::Justification::centred);
            g.setColour (underline);
            g.fillRect (x, titleY + 14.0f, w, 2.0f);
        };
        groupTitle ("OUTPUT", 4.0f, 38.0f, colour::maroonLight);
        groupTitle ("ENVELOPE GENERATOR", 44.0f, 170.0f, colour::teal);
    }

private:
    const Model& model;
    int op;
    EnvelopeDisplay envelope;
    std::vector<std::unique_ptr<ParamControl>> owned;
};

//==============================================================================
// controls.js Keyboard: 61 keys from C2, the velocity of a note depending on how
// far down the key is clicked; each mouse or finger plays its own note.
class Keyboard : public juce::Component, public juce::SettableTooltipClient
{
public:
    static constexpr int lowestNote = 36, numKeys = 61;

    explicit Keyboard (juce::MidiKeyboardState& s) : state (s)
    {
        setWantsKeyboardFocus (false);
        setTooltip ("Click lower down a key to play louder. The computer keys A W S E D F T G Y H U J K play notes, "
                    "and Z / X change octave.");
    }

    void resized() override
    {
        int numWhite = 0;
        for (int note = lowestNote; note < lowestNote + numKeys; ++note)
            numWhite += isBlack (note) ? 0 : 1;
        whiteWidth = float (getWidth()) / float (numWhite);
        blackWidth = whiteWidth * 0.58f;
        blackHeight = float (getHeight()) * 0.62f;

        whiteNotes.clear();
        blackLeft.fill (-1.0f);
        int whiteIndex = 0;
        for (int note = lowestNote; note < lowestNote + numKeys; ++note)
        {
            if (isBlack (note))
                blackLeft[size_t (note)] = (float (whiteIndex) + blackOffset (note)) * whiteWidth - blackWidth / 2.0f;
            else
            {
                whiteNotes.push_back (note);
                ++whiteIndex;
            }
        }
    }

    // Called from the editor's timer: repaint when the keys held change.
    void refresh()
    {
        std::bitset<128> held;
        for (int note = lowestNote; note < lowestNote + numKeys; ++note)
            held[size_t (note)] = state.isNoteOnForChannels (0xffff, note);
        if (held != down)
        {
            down = held;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        const float h = float (getHeight());
        for (size_t i = 0; i < whiteNotes.size(); ++i)
        {
            const bool isDown = down[size_t (whiteNotes[i])];
            const auto key = juce::Rectangle<float> (float (i) * whiteWidth, 0.0f, whiteWidth, h);
            juce::Path shape;
            shape.addRoundedRectangle (key.getX(), key.getY(), key.getWidth(), key.getHeight(), 4.0f, 4.0f, false, false, true, true);
            juce::ColourGradient fill (isDown ? juce::Colour (0xffc9c3b5) : juce::Colour (0xffd8d3c6), 0.0f, 0.0f,
                                       isDown ? juce::Colour (0xffebe7dd) : juce::Colour (0xffdcd7cb), 0.0f, h, false);
            fill.addColour (isDown ? 0.15 : 0.12, isDown ? juce::Colour (0xffe5e0d4) : juce::Colour (0xfff2eee4));
            if (! isDown)
                fill.addColour (0.88, juce::Colour (0xfff7f4ec));
            g.setGradientFill (fill);
            g.fillPath (shape);
            {
                juce::Graphics::ScopedSaveState save (g);
                g.reduceClipRegion (shape);
                g.setColour (isDown ? juce::Colour (0xffc2bcad) : juce::Colour (0xffcfc9ba));
                g.fillRect (key.withTop (h - (isDown ? 2.0f : 5.0f)));
                if (isDown)
                {
                    g.setColour (juce::Colours::black.withAlpha (0.08f));
                    g.fillRect (key.withWidth (3.0f));
                }
            }
            g.setColour (juce::Colour (0xff8d887d));
            g.drawVerticalLine (juce::roundToInt (key.getX()), 0.0f, h - 4.0f);
            g.drawVerticalLine (juce::roundToInt (key.getRight()) - 1, 0.0f, h - 4.0f);
            g.drawHorizontalLine (juce::roundToInt (h) - 1, key.getX() + 3.0f, key.getRight() - 3.0f);
        }

        for (int note = lowestNote; note < lowestNote + numKeys; ++note)
        {
            if (! isBlack (note))
                continue;
            const bool isDown = down[size_t (note)];
            const auto key = juce::Rectangle<float> (blackLeft[size_t (note)], 0.0f, blackWidth, blackHeight);
            juce::DropShadow (juce::Colours::black.withAlpha (0.55f), isDown ? 1 : 3, { 0, isDown ? 1 : 3 }).drawForRectangle (g, key.toNearestInt());
            juce::Path shape;
            shape.addRoundedRectangle (key.getX(), key.getY(), key.getWidth(), key.getHeight(), 3.0f, 3.0f, false, false, true, true);
            juce::ColourGradient fill (juce::Colour (0xff0a0909), key.getX(), 0.0f, juce::Colour (0xff050505), key.getRight(), 0.0f, false);
            fill.addColour (0.18, isDown ? juce::Colour (0xff1c1a18) : juce::Colour (0xff262321));
            fill.addColour (0.80, isDown ? juce::Colour (0xff151312) : juce::Colour (0xff1b1917));
            g.setGradientFill (fill);
            g.fillPath (shape);
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (shape);
            const float band = isDown ? 3.0f : 8.0f;
            g.setColour (juce::Colour (0xff0c0b0a));
            g.fillRect (key.withTop (key.getBottom() - band - 1.0f));
            g.setColour (juce::Colour (0xff2f2b28));
            g.fillRect (key.withTop (key.getBottom() - band).reduced (1.0f, 0.0f));
        }
    }

    void mouseDown (const juce::MouseEvent& e) override { playNoteAt (e); }
    void mouseDrag (const juce::MouseEvent& e) override { playNoteAt (e); }

    void mouseUp (const juce::MouseEvent& e) override
    {
        const int source = e.source.getIndex();
        if (auto found = pointerNotes.find (source); found != pointerNotes.end())
        {
            state.noteOff (1, found->second, 0.0f);
            pointerNotes.erase (found);
        }
    }

private:
    static bool isBlack (int note)
    {
        const int n = note % 12;
        return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
    }

    static float blackOffset (int note)
    {
        switch (note % 12)
        {
            case 1: return -0.1f;
            case 3: return 0.1f;
            case 6: return -0.12f;
            case 10: return 0.12f;
            default: return 0.0f;
        }
    }

    struct Hit
    {
        int note = -1;
        int velocity = 0;
    };

    Hit noteAt (juce::Point<float> p) const
    {
        if (p.y < 0.0f || p.y > float (getHeight()) || p.x < 0.0f || p.x > float (getWidth()))
            return {};
        auto toVelocity = [] (float proportion) { return juce::roundToInt (30.0f + 97.0f * juce::jlimit (0.0f, 1.0f, proportion)); };
        if (p.y < blackHeight)
            for (int note = lowestNote; note < lowestNote + numKeys; ++note)
                if (isBlack (note) && p.x >= blackLeft[size_t (note)] && p.x < blackLeft[size_t (note)] + blackWidth)
                    return { note, toVelocity (p.y / blackHeight) };
        const auto index = juce::jmin (int (whiteNotes.size()) - 1, int (p.x / whiteWidth));
        return { whiteNotes[size_t (index)], toVelocity (p.y / float (getHeight())) };
    }

    void playNoteAt (const juce::MouseEvent& e)
    {
        const int source = e.source.getIndex();
        const auto hit = noteAt (e.position);
        auto found = pointerNotes.find (source);
        const int previous = found != pointerNotes.end() ? found->second : -1;
        if (previous == hit.note)
            return;
        if (previous >= 0)
        {
            state.noteOff (1, previous, 0.0f);
            pointerNotes.erase (source);
        }
        if (hit.note >= 0)
        {
            pointerNotes[source] = hit.note;
            state.noteOn (1, hit.note, float (hit.velocity) / 127.0f);
        }
    }

    juce::MidiKeyboardState& state;
    float whiteWidth = 1.0f, blackWidth = 1.0f, blackHeight = 1.0f;
    std::vector<int> whiteNotes;
    std::array<float, 128> blackLeft {};
    std::bitset<128> down;
    std::map<int, int> pointerNotes;
};

//==============================================================================
// index.js voice list: drops down from the LCD over the algorithm chart; a
// bigger LCD in the same black bezel. It shows one bank at a time, with a tab
// for each bank A-D along the top, and the same 32 buttons show the voices of
// whichever bank is chosen, the current voice inverted. It opens on the
// current voice's bank. Clicking anywhere else closes it.
class VoiceList : public juce::Component
{
public:
    std::function<void (int)> onSelect;

    static constexpr int voicesPerBank = TX81ZBridge::voicesPerBank, rows = voicesPerBank / 2;
    static constexpr int tabHeight = 20, rowPitch = 19, inset = 9 + 8;
    // Bezel and padding, the tabs, the line under them, two columns of 16 voices.
    static constexpr int panelHeight = inset + tabHeight + 13 + rows * rowPitch - 1 + inset;

    VoiceList() { setWantsKeyboardFocus (false); }

    void setItems (const juce::StringArray& programNames, juce::Rectangle<int> panelArea)
    {
        panel = panelArea;
        names = programNames;
        inner = panel.reduced (inset);
        tabs.clear();
        items.clear();
        const int banks = (names.size() + voicesPerBank - 1) / voicesPerBank;
        const int tabWidth = (inner.getWidth() - 4 * (banks - 1)) / juce::jmax (1, banks);
        for (int b = 0; b < banks; ++b)
        {
            auto* tab = tabs.add (new Tab ("BANK " + juce::String::charToString (juce::juce_wchar ('A' + b))));
            tab->onClick = [this, b] { showBank (b); };
            tab->setBounds (inner.getX() + b * (tabWidth + 4), inner.getY(), tabWidth, tabHeight);
            addAndMakeVisible (tab);
        }
        const int top = inner.getY() + tabHeight + 13, columnWidth = (inner.getWidth() - 6) / 2;
        for (int i = 0; i < voicesPerBank; ++i)
        {
            auto* item = items.add (new Item());
            item->onClick = [this, i] {
                if (onSelect)
                    onSelect (bank * voicesPerBank + i + 1);
            };
            item->setBounds (inner.getX() + (i / rows) * (columnWidth + 6), top + (i % rows) * rowPitch, columnWidth, rowPitch - 1);
            addAndMakeVisible (item);
        }
        showBank (0);
    }

    // The current voice, shown inverted; the list moves to its bank.
    void setCurrent (int program)
    {
        current = program;
        showBank (program >= 1 ? (program - 1) / voicesPerBank : bank);
    }

    void showBank (int bankIndex)
    {
        bank = juce::jlimit (0, juce::jmax (0, tabs.size() - 1), bankIndex);
        for (int b = 0; b < tabs.size(); ++b)
            tabs[b]->setToggleState (b == bank, juce::dontSendNotification);
        for (int i = 0; i < items.size(); ++i)
        {
            const int program = bank * voicesPerBank + i + 1;
            const bool exists = program <= names.size();
            items[i]->setName (exists ? TX81ZBridge::programLabel (program) + " " + names[program - 1] : juce::String());
            items[i]->setVisible (exists);
            items[i]->setToggleState (program == current, juce::dontSendNotification);
        }
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto outer = panel.toFloat();
        juce::Path shape;
        shape.addRoundedRectangle (outer, 4.0f);
        juce::DropShadow (juce::Colours::black.withAlpha (0.7f), 16, { 0, 6 }).drawForPath (g, shape);
        g.setColour (juce::Colour (0xff12100f));
        g.fillPath (shape);
        const auto screen = outer.reduced (9.0f);
        g.setGradientFill (juce::ColourGradient (colour::lcdLight, 0.0f, screen.getY(), colour::lcdDark, 0.0f, screen.getBottom(), false));
        g.fillRect (screen);
        // The line under the bank tabs.
        g.setColour (colour::lcdInk.withAlpha (0.5f));
        g.fillRect (float (inner.getX()), float (inner.getY() + tabHeight + 6), float (inner.getWidth()), 1.0f);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! panel.contains (e.getPosition()))
            setVisible (false);
    }

private:
    // A bank tab: outlined, inverted when chosen (index.js .voice-list-tab).
    class Tab : public juce::Button
    {
    public:
        explicit Tab (const juce::String& text) : juce::Button (text)
        {
            setWantsKeyboardFocus (false);
            setMouseClickGrabsKeyboardFocus (false);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool) override
        {
            const auto bounds = getLocalBounds().toFloat();
            if (getToggleState())
                g.setColour (colour::lcdInk);
            else
                g.setColour (colour::lcdInk.withAlpha (highlighted ? 0.15f : 0.0f));
            g.fillRoundedRectangle (bounds, 1.0f);
            g.setColour (colour::lcdInk);
            g.drawRoundedRectangle (bounds.reduced (0.5f), 1.0f, 1.0f);
            g.setColour (getToggleState() ? colour::lcdLight : colour::lcdInk);
            g.setFont (monoFont (12.0f).boldened());
            g.drawText (getName(), bounds, juce::Justification::centred);
        }
    };

    class Item : public juce::Button
    {
    public:
        Item() : juce::Button ({})
        {
            setWantsKeyboardFocus (false);
            setMouseClickGrabsKeyboardFocus (false);
        }

        void paintButton (juce::Graphics& g, bool highlighted, bool) override
        {
            const auto bounds = getLocalBounds().toFloat();
            if (getToggleState())
            {
                g.setColour (colour::lcdInk);
                g.fillRoundedRectangle (bounds, 1.0f);
            }
            else if (highlighted)
            {
                g.setColour (colour::lcdInk.withAlpha (0.15f));
                g.fillRoundedRectangle (bounds, 1.0f);
            }
            g.setColour (getToggleState() ? colour::lcdLight : colour::lcdInk);
            g.setFont (monoFont (13.0f));
            g.drawText (getName(), bounds.withTrimmedLeft (6.0f), juce::Justification::centredLeft);
        }
    };

    juce::Rectangle<int> panel, inner;
    juce::StringArray names;
    juce::OwnedArray<Tab> tabs;
    juce::OwnedArray<Item> items;
    int bank = 0, current = -1;
};

//==============================================================================
// The output in the header: a small oscilloscope behind glass.
class Scope : public juce::Component
{
public:
    explicit Scope (TX81ZBridge& b) : bridge (b) { setInterceptsMouseClicks (false, false); }

    void paint (juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        drawRecess (g, bounds, 3.0f, colour::screen);
        const auto area = bounds.reduced (5.0f, 4.0f);
        g.setColour (colour::trace.withAlpha (0.12f));
        g.drawHorizontalLine (juce::roundToInt (area.getCentreY()), area.getX(), area.getRight());

        // The 512 samples after a rising zero crossing, so periodic sounds stand still.
        constexpr int shown = 512, size = TX81ZBridge::scopeSize;
        const int end = bridge.writePosition.load (std::memory_order_acquire);
        auto sample = [&] (int i) { return bridge.scope[size_t (((i % size) + size) % size)].load (std::memory_order_relaxed); };
        int start = end - shown;
        for (int i = end - 2 * shown; i < end - shown; ++i)
            if (sample (i - 1) <= 0.0f && sample (i) > 0.0f)
            {
                start = i;
                break;
            }
        juce::Path trace;
        for (int i = 0; i < shown; ++i)
        {
            const float x = area.getX() + float (i) / float (shown - 1) * area.getWidth();
            const float y = area.getCentreY() - juce::jlimit (-1.0f, 1.0f, sample (start + i) * 2.0f) * area.getHeight() * 0.5f;
            if (i == 0)
                trace.startNewSubPath (x, y);
            else
                trace.lineTo (x, y);
        }
        g.setColour (colour::trace);
        g.strokePath (trace, juce::PathStrokeType (1.2f));
    }

private:
    TX81ZBridge& bridge;
};

//==============================================================================
class ContentView : public juce::Component, private ControlListener, private juce::Timer
{
public:
    ContentView (juce::AudioProcessor& p, TX81ZBridge& b)
        : processor (p), bridge (b), model (p),
          pitchWheel ("PITCH", true, [this] (float v) { pitchWheelMoved (v); }),
          modulationWheel ("MOD", false, [this] (float v) { modulationWheelMoved (v); }),
          previousButton ("Program Previous", true), nextButton ("Program Next", false),
          keyboard (b.keyboard), scope (b)
    {
        setWantsKeyboardFocus (true);
        ControlListener& listener = *this;

        // Master section (index.js .master): volume fader, transpose knob, MIDI light.
        if (auto* volume = model.find ("Volume"))
            own (std::make_unique<Fader> (*volume, listener, 99), { sideMargin, 113, Fader::width, 99 + 14 });
        if (auto* transpose = model.find ("Pitch Offset"))
            own (std::make_unique<Knob> (*transpose, listener), { sideMargin + 50, 121, Knob::width, Knob::height });

        previousButton.onClick = [this] { stepProgram (-1); };
        nextButton.onClick = [this] { stepProgram (1); };
        previousButton.setBounds (programBezel.getX() + 3, programBezel.getY() + 3, 40, 34);
        nextButton.setBounds (programBezel.getX() + 46, programBezel.getY() + 3, 40, 34);
        addAndMakeVisible (previousButton);
        addAndMakeVisible (nextButton);

        pitchWheel.setBounds (sideMargin + 9, wheelsTop + 12, Wheel::width, Wheel::height);
        modulationWheel.setBounds (sideMargin + 53, wheelsTop + 12, Wheel::width, Wheel::height);
        modulationWheel.setTooltip ("Modulation wheel: shown on the LCD only. The TX81Z patch has no LFO, so it changes nothing in the sound.");
        pitchWheel.setTooltip ("Pitch bend, +/- 2 semitones. Springs back when released.");
        addAndMakeVisible (pitchWheel);
        addAndMakeVisible (modulationWheel);

        // Centre section: the LCD and the algorithm chart.
        lcd.setBounds (lcdWindow.reduced (9).withSize (juce::roundToInt (DotMatrixLCD::width), juce::roundToInt (DotMatrixLCD::height)));
        lcd.onClick = [this] { toggleVoiceList(); };
        lcd.setTooltip ("Click: voice list");
        addAndMakeVisible (lcd);

        for (int i = 0; i < 8; ++i)
        {
            auto* cell = algorithmCells.add (new AlgorithmCell (i + 1, model));
            cell->setBounds (chartArea.getX() + (i % 4) * AlgorithmCell::cellWidth, chartArea.getY() + (i / 4) * AlgorithmCell::cellHeight,
                             AlgorithmCell::cellWidth, AlgorithmCell::cellHeight);
            cell->onClick = [this, i] { selectAlgorithm (i + 1); };
            addAndMakeVisible (cell);
        }

        for (int op = 1; op <= 4; ++op)
        {
            auto* strip = strips.add (new OperatorStrip (model, op, listener, controls));
            strip->setBounds (operatorsX + (op - 1) * (OperatorStrip::width + 10), controlsTop, OperatorStrip::width, OperatorStrip::height);
            addAndMakeVisible (strip);
        }

        keyboard.setBounds (sideMargin, keybedTop + 6, designWidth - 2 * sideMargin, keybedHeight - 12);
        addAndMakeVisible (keyboard);
        scope.setBounds (scopeArea);
        addAndMakeVisible (scope);

        juce::StringArray names;
        for (int program = 1; program <= bridge.getNumVoicePrograms(); ++program)
            names.add (processor.getProgramName (program));
        voiceList.setItems (names, { centreX, lcdWindow.getBottom() + 4, centreWidth, VoiceList::panelHeight });
        voiceList.onSelect = [this] (int program) {
            voiceList.setVisible (false);
            selectProgram (program);
        };
        voiceList.setBounds (0, 0, designWidth, designHeight);
        addChildComponent (voiceList);

        setSize (designWidth, designHeight);
        shownProgram = processor.getCurrentProgram();
        shownLoads = bridge.programLoads;
        shownActivity = bridge.midiActivity;
        showIdleDisplay();
        startTimerHz (30);
    }

    ~ContentView() override
    {
        releaseComputerKeys();
        for (auto* control : controls)
            control->getParam().endGesture();
    }

    //==============================================================================
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colour::background);
        const auto panel = getLocalBounds().toFloat();
        juce::ColourGradient fill (juce::Colour (0xff383330), 0.0f, 0.0f, juce::Colour (0xff27231f), 0.0f, panel.getBottom(), false);
        fill.addColour (0.06, colour::panel);
        g.setGradientFill (fill);
        g.fillRoundedRectangle (panel, 10.0f);
        g.setColour (juce::Colour (0xff4d4642));
        g.drawHorizontalLine (1, 10.0f, panel.getRight() - 10.0f);
        g.setColour (juce::Colour (0xff120f0d));
        g.fillRect (10.0f, panel.getBottom() - 2.0f, panel.getWidth() - 20.0f, 2.0f);

        paintHeader (g);
        paintMaster (g);
        paintCentre (g);
        paintKeybed (g);
    }

    //==============================================================================
    void selectProgram (int program)
    {
        bridge.selectProgram (program);
        flashMIDILight();
        programChanged();
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey && voiceList.isVisible())
        {
            voiceList.setVisible (false);
            return true;
        }
        const auto c = juce::CharacterFunctions::toLowerCase (key.getTextCharacter());
        return c != 0 && (c == 'z' || c == 'x' || juce::String (computerKeyboardNotes).containsChar (c));
    }

    // index.js handleKeyDown/handleKeyUp: A W S E D... plays from C4 (Z / X move
    // the octave between C1 and C7), at velocity 100.
    bool keyStateChanged (bool) override
    {
        bool used = false;
        const auto mods = juce::ModifierKeys::getCurrentModifiersRealtime();
        const bool blocked = mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown();
        for (int i = 0; i < numComputerKeys; ++i)
        {
            const bool isDown = juce::KeyPress::isKeyCurrentlyDown (computerKeyboardNotes[i]);
            if (isDown && heldKeys[size_t (i)] < 0 && ! blocked)
            {
                heldKeys[size_t (i)] = 60 + 12 * keyboardOctave + i;
                bridge.keyboard.noteOn (1, heldKeys[size_t (i)], 100.0f / 127.0f);
                used = true;
            }
            else if (! isDown && heldKeys[size_t (i)] >= 0)
            {
                bridge.keyboard.noteOff (1, heldKeys[size_t (i)], 0.0f);
                heldKeys[size_t (i)] = -1;
                used = true;
            }
        }
        for (auto [key, delta, held] : { std::tuple { 'z', -1, &zDown }, std::tuple { 'x', 1, &xDown } })
        {
            const bool isDown = juce::KeyPress::isKeyCurrentlyDown (key);
            if (isDown && ! *held && ! blocked)
            {
                keyboardOctave = juce::jlimit (-3, 3, keyboardOctave + delta);
                setLCDText ("Keyboard Octave", "C" + std::to_string (4 + keyboardOctave));
                showingParameter = true;
                scheduleIdleDisplay();
                used = true;
            }
            *held = isDown;
        }
        return used;
    }

    void focusLost (FocusChangeType) override { releaseComputerKeys(); }

private:
    // Fixed design layout, from the CSS of index.js.
    static constexpr int centreX = sideMargin + 100 + 18, centreWidth = 344;
    static constexpr int operatorsX = centreX + centreWidth + 18;
    static constexpr int wheelsTop = controlsBottom - 12 - 166;
    const juce::Rectangle<int> programBezel { sideMargin + 5, 264, 89, 40 };
    const juce::Rectangle<int> lcdWindow { centreX + (centreWidth - 332) / 2, controlsTop + 29, 332, 93 };
    const juce::Rectangle<int> chartArea { centreX + 4, controlsTop + upperBlockHeight + 29, 336, 224 };
    const juce::Rectangle<int> scopeArea { 690, 14, 150, 36 };
    const juce::Point<float> midiLightCentre { float (sideMargin + 75), 205.0f };

    //==============================================================================
    void paintHeader (juce::Graphics& g)
    {
        // The name plate: lettering cut by thin horizontal lines.
        const auto font = logoFont (40.0f, 3.0f);
        juce::GlyphArrangement glyphs;
        glyphs.addLineOfText (font, "TX81Z", float (sideMargin), 46.0f);
        juce::Path logo;
        glyphs.createPath (logo);
        const auto logoBounds = logo.getBounds();
        g.setColour (colour::print);
        for (float y = logoBounds.getY() - 1.0f; y < logoBounds.getBottom(); y += 6.0f)
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (juce::Rectangle<float> (logoBounds.getX() - 2.0f, y, logoBounds.getWidth() + 4.0f, 4.0f).toNearestInt());
            g.fillPath (logo);
        }

        const float taglineX = logoBounds.getRight() + 22.0f;
        g.setColour (colour::print);
        g.setFont (labelFont (12.0f, 2.5f));
        g.drawText ("FM DIGITAL TONE GENERATOR", juce::Rectangle<float> (taglineX, 17.0f, 400.0f, 14.0f), juce::Justification::centredLeft);
        g.setColour (colour::printDim);
        g.setFont (labelFont (11.0f, 2.5f));
        g.drawText (juce::CharPointer_UTF8 ("4 OPERATOR \xc2\xb7 8 ALGORITHMS \xc2\xb7 8 WAVEFORMS"),
                    juce::Rectangle<float> (taglineX, 34.0f, 400.0f, 13.0f), juce::Justification::centredLeft);

        // Live status: voice LEDs and DSP load next to the scope.
        const int voices = juce::jmax (1, bridge.numVoices.load());
        const float ledsX = float (scopeArea.getRight()) + 18.0f;
        g.setFont (labelFont (9.0f, 1.5f));
        g.setColour (colour::printDim);
        g.drawText ("VOICES", juce::Rectangle<float> (ledsX, 15.0f, 120.0f, 11.0f), juce::Justification::centredLeft);
        for (int i = 0; i < voices; ++i)
        {
            const auto led = juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ ledsX + 4.0f + float (i) * 12.0f, 33.5f });
            const bool lit = i < shownVoices;
            drawLED (g, led, lit);
        }
        g.setColour (colour::printDim);
        g.drawText ("DSP " + juce::String (juce::roundToInt (shownLoad)) + "%", juce::Rectangle<float> (ledsX, 40.0f, 120.0f, 11.0f),
                    juce::Justification::centredLeft);

        // Badges. A plain text label stands where the Cmajor view has its wordmark.
        g.setFont (labelFont (22.0f, 3.0f));
        const juce::String maker ("FAUST");
        const float makerWidth = textWidth (labelFont (22.0f, 3.0f), maker);
        const float makerX = float (designWidth - sideMargin) - makerWidth;
        g.setColour (colour::print);
        g.drawText (maker, juce::Rectangle<float> (makerX, 15.0f, makerWidth + 4.0f, 34.0f), juce::Justification::centredLeft);

        const juce::String badge = juce::String (bridge.numVoices.load() > 0 ? bridge.numVoices.load() : 8) + " VOICE POLY";
        g.setFont (labelFont (11.0f, 2.0f));
        const float badgeWidth = textWidth (labelFont (11.0f, 2.0f), badge) + 16.0f;
        const auto badgeArea = juce::Rectangle<float> (makerX - 14.0f - badgeWidth, 23.0f, badgeWidth, 19.0f);
        g.setColour (colour::printDim);
        g.drawRoundedRectangle (badgeArea.reduced (0.5f), 2.0f, 1.0f);
        g.drawText (badge, badgeArea.withTrimmedLeft (1.0f), juce::Justification::centred);

        // The stripes under the name plate.
        g.setColour (colour::maroon);
        g.fillRect (0.0f, 64.0f, float (designWidth), 3.0f);
        g.setColour (colour::teal);
        g.fillRect (0.0f, 68.0f, float (designWidth), 3.0f);
    }

    static void drawLED (juce::Graphics& g, juce::Rectangle<float> led, bool lit)
    {
        if (lit)
        {
            g.setColour (juce::Colour (0xffff4628).withAlpha (0.45f));
            g.fillEllipse (led.expanded (2.5f));
            g.setColour (juce::Colour (0xffff3b24));
        }
        else
        {
            g.setColour (juce::Colour (0xff4a1410));
        }
        g.fillEllipse (led);
        g.setColour (juce::Colours::black.withAlpha (lit ? 0.2f : 0.5f));
        g.drawEllipse (led, 0.6f);
    }

    void paintMaster (juce::Graphics& g)
    {
        drawSectionTitle (g, { float (sideMargin), float (controlsTop), 100.0f, 19.0f }, "MASTER");

        drawLED (g, juce::Rectangle<float> (9.0f, 9.0f).withCentre (midiLightCentre), now() < lightUntil);
        g.setColour (colour::print);
        g.setFont (labelFont (10.0f, 1.0f));
        g.drawText ("MIDI", juce::Rectangle<float> (midiLightCentre.x - 25.0f, midiLightCentre.y + 9.0f, 50.0f, 12.0f), juce::Justification::centred);

        const float programY = float (controlsTop + upperBlockHeight);
        drawSectionTitle (g, { float (sideMargin), programY, 100.0f, 19.0f }, "PROGRAM");
        g.setColour (juce::Colours::white.withAlpha (0.07f));
        g.fillRoundedRectangle (programBezel.toFloat().translated (0.0f, 1.0f), 2.0f);
        g.setColour (juce::Colour (0xff0b0b0b));
        g.fillRoundedRectangle (programBezel.toFloat(), 2.0f);

        g.setColour (colour::edge);
        g.drawHorizontalLine (wheelsTop, float (sideMargin), float (sideMargin + 100));
    }

    void paintCentre (juce::Graphics& g)
    {
        drawSectionTitle (g, { float (centreX), float (controlsTop), float (centreWidth), 19.0f }, "VOICE");

        // The LCD behind a smoked window in a black bezel.
        const auto window = lcdWindow.toFloat();
        g.setColour (colour::edge);
        g.fillRoundedRectangle (window.translated (0.0f, 1.0f), 4.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff0c0b0a), 0.0f, window.getY(), juce::Colour (0xff1d1a18), 0.0f, window.getBottom(), false));
        g.fillRoundedRectangle (window, 4.0f);

        g.setColour (colour::printDim);
        g.setFont (labelFont (9.0f, 2.0f));
        g.drawText ("CLICK DISPLAY: VOICE LIST", juce::Rectangle<float> (float (centreX), window.getBottom() + 6.0f, float (centreWidth), 11.0f),
                    juce::Justification::centred);

        drawSectionTitle (g, { float (centreX), float (controlsTop + upperBlockHeight), float (centreWidth), 19.0f }, "ALGORITHM");
    }

    void paintKeybed (juce::Graphics& g)
    {
        const auto keybed = juce::Rectangle<float> (float (sideMargin), float (keybedTop), float (designWidth - 2 * sideMargin), float (keybedHeight));
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff0b0a09), 0.0f, keybed.getY(), juce::Colour (0xff1a1715), 0.0f, keybed.getBottom(), false));
        g.fillRoundedRectangle (keybed, 3.0f);
    }

    //==============================================================================
    template <typename Type>
    void own (std::unique_ptr<Type> control, juce::Rectangle<int> bounds)
    {
        control->setBounds (bounds);
        addAndMakeVisible (*control);
        controls.push_back (control.get());
        owned.push_back (std::move (control));
    }

    // ControlListener: index.js controlListener.
    void valueChanged (Param& param, float value) override
    {
        param.set (value);
        param.shown = param.get();
        repaintControlsOf (param);
        updateDependentDisplays (param);
        showParameter (param.display, param.shown);
    }

    void gestureStarted (Param& param) override
    {
        ++activeGestures;
        param.beginGesture();
        showParameter (param.display, param.get());
    }

    void gestureEnded (Param& param) override
    {
        activeGestures = juce::jmax (0, activeGestures - 1);
        param.endGesture();
        scheduleIdleDisplay();
    }

    void hoverChanged (Param& param, bool isOver) override
    {
        hovered = isOver ? &param : nullptr;
        if (isOver)
            showParameter (param.display, param.get());
        else
            scheduleIdleDisplay();
    }

    void repaintControlsOf (Param& param)
    {
        for (auto* control : controls)
            if (&control->getParam() == &param)
                control->repaint();
    }

    // index.js updateDependentDisplays: the parts of the panel that show a
    // parameter without being its control.
    void updateDependentDisplays (Param& param)
    {
        const bool isAlgorithm = param.display.lcdTitle == "Algorithm";
        if (isAlgorithm)
        {
            for (auto* cell : algorithmCells)
                cell->repaint();
            for (auto* strip : strips)
                strip->repaint (0, 0, OperatorStrip::width, 20);
        }
        if ((isAlgorithm || param.display.lcdTitle == "Master Volume") && ! showingParameter)
            showIdleDisplay();
        if (param.op > 0)
        {
            if (param.label == "FEEDBACK")
                for (auto* cell : algorithmCells)
                    cell->repaint();
            strips[param.op - 1]->refreshEnvelope();
        }
    }

    void selectAlgorithm (int algorithm)
    {
        if (auto* param = model.find ("Algorithm"))
        {
            gestureStarted (*param);
            valueChanged (*param, float (algorithm));
            gestureEnded (*param);
        }
    }

    // The algorithm chart shows the Algorithm parameter on the LCD while hovered.
    void mouseEnterChart (bool isOver)
    {
        if (auto* param = model.find ("Algorithm"))
            hoverChanged (*param, isOver);
    }

    //==============================================================================
    // The LCD (index.js showIdleDisplay / showParameter / createBarGraph).
    void setLCDText (const std::string& top, const std::string& bottom) { lcd.setText (top, bottom); }

    void showIdleDisplay()
    {
        showingParameter = false;
        const int program = processor.getCurrentProgram();
        const auto name = processor.getProgramName (program).substring (0, voiceNameLength);
        const auto* algorithm = model.find ("Algorithm");
        const auto* volume = model.find ("Volume");
        const auto left = ("ALG " + juce::String (algorithm != nullptr ? juce::roundToInt (algorithm->get()) : 0)).paddedRight (' ', 8);
        const auto right = ("VOL" + juce::String (volume != nullptr ? juce::roundToInt (volume->get()) : 0) + "dB").paddedLeft (' ', 8);
        setLCDText ((TX81ZBridge::programLabel (program) + "  " + name).toStdString(), (left + right).toStdString());
    }

    void scheduleIdleDisplay() { idleAt = now() + lcdHoldTime; }

    void showParameter (const Display& display, float value, bool revertAfterwards = true)
    {
        showingParameter = true;
        const auto valueText = display.format (value);
        std::string bottom;
        if (display.isWave)
        {
            defineWaveGlyphs (juce::roundToInt (value));
            bottom = valueText.paddedRight (' ', lcdColumns - 8).toStdString();
            for (char c = 0; c < 8; ++c)
                bottom.push_back (c);
        }
        else
        {
            constexpr int valueWidth = 6, barCells = lcdColumns - valueWidth - 1;
            bottom = createBarGraph (display, value, barCells) + " " + valueText.paddedLeft (' ', valueWidth).toStdString();
        }
        setLCDText (display.lcdTitle.toStdString(), bottom);
        if (revertAfterwards)
            scheduleIdleDisplay();
    }

    std::string createBarGraph (const Display& display, float value, int numCells)
    {
        const int numColumns = numCells * 5;
        const float proportion = display.toNormalised (value);
        std::vector<bool> lit (size_t (numColumns), false);
        if (display.bipolar)
        {
            const int centre = numColumns / 2, end = juce::roundToInt (proportion * float (numColumns - 1));
            for (int i = juce::jmin (centre, end); i <= juce::jmax (centre, end); ++i)
                lit[size_t (i)] = true;
        }
        else
        {
            const int end = juce::roundToInt (proportion * float (numColumns));
            for (int i = 0; i < end; ++i)
                lit[size_t (i)] = true;
        }

        // Each different 5-column pattern needs its own custom glyph.
        std::map<int, int> glyphForPattern;
        std::string text;
        for (int cell = 0; cell < numCells; ++cell)
        {
            int bits = 0;
            for (int i = 0; i < 5; ++i)
                bits = (bits << 1) | (lit[size_t (cell * 5 + i)] ? 1 : 0);
            if (bits == 0)
            {
                text += '_';
                continue;
            }
            if (glyphForPattern.count (bits) == 0)
            {
                const int index = int (glyphForPattern.size());
                glyphForPattern[bits] = index;
                const auto b = juce::uint8 (bits);
                lcd.setCustomGlyph (index, { 0, b, b, b, b, b, 0x1f, 0 });
            }
            text += char (glyphForPattern[bits]);
        }
        return text;
    }

    // One cycle of a waveform across the eight custom glyphs (40 x 7 dots).
    void defineWaveGlyphs (int waveshape)
    {
        constexpr int width = 40, height = 7;
        std::array<std::array<bool, width>, height> rows {};
        int previousRow = -1;
        for (int x = 0; x < width; ++x)
        {
            const float level = getWaveshape (waveshape, float (x) / float (width));
            const int row = juce::roundToInt ((1.0f - level) / 2.0f * float (height - 1));
            const int from = previousRow >= 0 ? previousRow : row;
            for (int y = juce::jmin (from, row); y <= juce::jmax (from, row); ++y)
                rows[size_t (y)][size_t (x)] = true;
            previousRow = row;
        }
        for (int cell = 0; cell < 8; ++cell)
        {
            std::array<juce::uint8, 8> glyph {};
            for (int y = 0; y < height; ++y)
            {
                int bits = 0;
                for (int i = 0; i < 5; ++i)
                    bits = (bits << 1) | (rows[size_t (y)][size_t (cell * 5 + i)] ? 1 : 0);
                glyph[size_t (y)] = juce::uint8 (bits);
            }
            lcd.setCustomGlyph (cell, glyph);
        }
    }

    //==============================================================================
    // Programs (index.js selectProgram / stepProgram, presetBank.js
    // getProgramNumberAfterStep): the buttons wrap round at either end.
    void stepProgram (int delta)
    {
        const int count = bridge.getNumVoicePrograms();
        if (count <= 0)
            return;
        const int current = processor.getCurrentProgram();
        const int index = juce::isPositiveAndBelow (current - 1, count) ? current - 1 : 0;
        selectProgram (((index + delta) % count + count) % count + 1);
    }

    void programChanged()
    {
        shownProgram = processor.getCurrentProgram();
        shownLoads = bridge.programLoads;
        lastProgramChange = now();
        voiceList.setCurrent (shownProgram);
        showIdleDisplay();
    }

    void toggleVoiceList()
    {
        if (voiceList.isVisible())
        {
            voiceList.setVisible (false);
            return;
        }
        voiceList.setCurrent (processor.getCurrentProgram());
        voiceList.setVisible (true);
        voiceList.toFront (false);
    }

    void flashMIDILight()
    {
        lightUntil = now() + 120.0;
        repaint (juce::Rectangle<float> (16.0f, 16.0f).withCentre (midiLightCentre).toNearestInt());
    }

    //==============================================================================
    void pitchWheelMoved (float position)
    {
        bridge.sendPitchWheel (position);
        flashMIDILight();
        showParameter (pitchBendDisplay, position);
    }

    void modulationWheelMoved (float position)
    {
        showParameter (modulationDisplay, float (juce::roundToInt (position * 127.0f)));
    }

    void releaseComputerKeys()
    {
        for (auto& note : heldKeys)
            if (note >= 0)
                bridge.keyboard.noteOff (1, std::exchange (note, -1), 0.0f);
    }

    void timerCallback() override
    {
        if (! focusRequested && isShowing())
        {
            grabKeyboardFocus();
            focusRequested = true;
        }

        // Programs: the host, a MIDI program change or the buttons.
        if (processor.getCurrentProgram() != shownProgram || bridge.programLoads != shownLoads)
            programChanged();
        const bool loadingProgram = now() - lastProgramChange < programChangeQuietTime;

        // Parameter changes that come from elsewhere (automation, a new voice)
        // update the panel, and show on the LCD unless a voice is loading.
        model.forEach ([&] (Param& param) {
            const float value = param.get();
            if (juce::approximatelyEqual (value, param.shown))
                return;
            param.shown = value;
            repaintControlsOf (param);
            updateDependentDisplays (param);
            if (! loadingProgram && ! param.inGesture)
                showParameter (param.display, value);
        });

        // The algorithm chart shows its parameter while the mouse is over it.
        const bool overChart = chartArea.contains (getMouseXYRelative()) && isMouseOver (true);
        if (overChart != chartHovered)
        {
            chartHovered = overChart;
            mouseEnterChart (overChart);
        }

        if (idleAt > 0.0 && now() >= idleAt)
        {
            idleAt = 0.0;
            if (activeGestures == 0)
            {
                if (hovered != nullptr)
                    showParameter (hovered->display, hovered->get(), false);
                else
                    showIdleDisplay();
            }
        }

        if (const int activity = bridge.midiActivity; activity != shownActivity)
        {
            shownActivity = activity;
            flashMIDILight();
        }
        const bool lit = now() < lightUntil;
        if (lit != lightShown)
        {
            lightShown = lit;
            repaint (juce::Rectangle<float> (16.0f, 16.0f).withCentre (midiLightCentre).toNearestInt());
        }

        keyboard.refresh();

        const int voices = bridge.activeVoices;
        const float load = float (bridge.load.getLoadAsPercentage());
        if (voices != shownVoices || std::abs (load - shownLoad) > 0.5f)
        {
            shownVoices = voices;
            shownLoad = load;
            repaint (scopeArea.getRight(), 10, 160, 44);
        }
        scope.repaint();
    }

    juce::AudioProcessor& processor;
    TX81ZBridge& bridge;
    Model model;

    std::vector<std::unique_ptr<ParamControl>> owned;
    std::vector<ParamControl*> controls;
    juce::OwnedArray<AlgorithmCell> algorithmCells;
    juce::OwnedArray<OperatorStrip> strips;
    Wheel pitchWheel, modulationWheel;
    ProgramButton previousButton, nextButton;
    DotMatrixLCD lcd;
    Keyboard keyboard;
    Scope scope;
    VoiceList voiceList;
    juce::TooltipWindow tooltips { this, 700 };

    Param* hovered = nullptr;
    int activeGestures = 0;
    bool showingParameter = false, focusRequested = false, chartHovered = false, lightShown = false, zDown = false, xDown = false;
    double idleAt = 0.0, lastProgramChange = -1.0e9, lightUntil = 0.0;
    int shownProgram = -1, shownLoads = -1, shownActivity = -1, shownVoices = -1;
    float shownLoad = -1.0f;
    int keyboardOctave = 0;
    std::array<int, numComputerKeys> heldKeys = [] {
        std::array<int, numComputerKeys> keys {};
        keys.fill (-1);
        return keys;
    }();
};
} // namespace tx81z

//==============================================================================
TX81ZEditor::TX81ZEditor (juce::AudioProcessor& processor, TX81ZBridge& b)
    : juce::AudioProcessorEditor (processor), bridge (b),
      lookAndFeel (std::make_unique<tx81z::PanelLookAndFeel>())
{
    setLookAndFeel (lookAndFeel.get());
    content = std::make_unique<tx81z::ContentView> (processor, bridge);
    addAndMakeVisible (*content);

    // The design canvas scales as a whole. It opens at the size of the Cmajor
    // manifest (1144 x 614, 0.8), smaller on short screens.
    double scale = 0.8;
    if (auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
        scale = juce::jlimit (0.5, 0.8, (display->userArea.getHeight() - 80) / double (tx81z::designHeight));
    setResizable (true, true);
    setResizeLimits (int (tx81z::designWidth * 0.5), int (tx81z::designHeight * 0.5),
                     int (tx81z::designWidth * 1.5), int (tx81z::designHeight * 1.5));
    getConstrainer()->setFixedAspectRatio (double (tx81z::designWidth) / tx81z::designHeight);
    setSize (juce::roundToInt (tx81z::designWidth * scale), juce::roundToInt (tx81z::designHeight * scale));
}

TX81ZEditor::~TX81ZEditor()
{
    content = nullptr;
    setLookAndFeel (nullptr);
}

void TX81ZEditor::paint (juce::Graphics& g)
{
    g.fillAll (tx81z::colour::background);
}

void TX81ZEditor::resized()
{
    content->setTransform (juce::AffineTransform::scale (float (getWidth()) / float (tx81z::designWidth)));
}
