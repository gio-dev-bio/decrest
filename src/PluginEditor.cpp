#include "PluginEditor.h"
#include <BinaryData.h>

static int experiment() { static const int x = std::atoi (std::getenv ("DECREST_X") ? std::getenv ("DECREST_X") : "0"); return x; }

namespace panel
{
namespace
{
constexpr int frameRate = 30;
const juce::Colour red { 0xffb3261e }, ledRed { 0xffff5a3c };

// Scope screen, and where its waveform sits.
constexpr float screenX = 88, screenY = 398, screenW = 1104, screenH = 218;
constexpr float scopeMid = screenH * 0.56f, scopeAmp = screenH * 0.37f;

juce::Image load (const char* data, int size) { return juce::ImageFileFormat::loadFrom (data, (size_t) size); }

/** Draws a sprite (two pixels per unit) around a centre, turned and scaled. */
void drawSprite (juce::Graphics& g, const juce::Image& image, juce::Point<float> centre, float scale = 1.0f, float angle = 0.0f)
{
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    g.drawImageTransformed (image, juce::AffineTransform::translation (-0.5f * (float) image.getWidth(), -0.5f * (float) image.getHeight())
                                       .scaled (0.5f * scale)
                                       .rotated (angle)
                                       .translated (centre));
}

float needleAngle (float db) { return juce::degreesToRadians (-47.0f + 94.0f * juce::jlimit (-0.02f, 1.03f, db / 24.0f)); }

float knobAngle (juce::Slider& s)
{
    return juce::degreesToRadians (-140.0f + 280.0f * (float) s.valueToProportionOfLength (s.getValue()));
}

void setUpRotary (juce::Slider& s)
{
    s.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    s.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
}

juce::String withMinus (float v) { return juce::String (v, 1).replace ("-", juce::String::charToString (0x2212)); }
} // namespace

//==============================================================================
Art::Art()
    : background (load (BinaryData::panel_jpg, BinaryData::panel_jpgSize)),
      knobBody (load (BinaryData::knob_body_png, BinaryData::knob_body_pngSize)),
      knobTop (load (BinaryData::knob_top_png, BinaryData::knob_top_pngSize)),
      knobMark (load (BinaryData::knob_mark_png, BinaryData::knob_mark_pngSize)),
      selector (load (BinaryData::selector_png, BinaryData::selector_pngSize)),
      toggle (load (BinaryData::toggle_png, BinaryData::toggle_pngSize)),
      lamp (load (BinaryData::lamp_png, BinaryData::lamp_pngSize)),
      modeClean (load (BinaryData::mode_clean_png, BinaryData::mode_clean_pngSize)),
      modePunch (load (BinaryData::mode_punch_png, BinaryData::mode_punch_pngSize)),
      button (load (BinaryData::button_png, BinaryData::button_pngSize)),
      powerIn (load (BinaryData::power_in_png, BinaryData::power_in_pngSize)),
      powerBypass (load (BinaryData::power_bypass_png, BinaryData::power_bypass_pngSize)),
      typeface (juce::Typeface::createSystemTypefaceFor (BinaryData::JostMedium_ttf, (size_t) BinaryData::JostMedium_ttfSize))
{
}

juce::Font Art::font (float height) const { return juce::Font (juce::FontOptions (typeface).withPointHeight (height)); }

//==============================================================================
Backdrop::Backdrop (const Art& a) : art (a)
{
    setBounds (0, 0, width, height);
    setOpaque (true);
    setInterceptsMouseClicks (false, false);
    setBufferedToImage ((experiment() & 1) == 0); // resampled once per window size, then only copied
}

void Backdrop::paint (juce::Graphics& g)
{
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    g.drawImage (art.background, getLocalBounds().toFloat());
}

//==============================================================================
Led::Led (juce::Point<float> origin, float scale)
{
    const auto area = juce::Rectangle<float> (-8, -6, 144, 60) * scale + origin;
    setBounds (area.getSmallestIntegerContainer());
    toLocal = juce::AffineTransform::shear (std::tan (juce::degreesToRadians (-5.0f)), 0.0f)
                  .translated (3.0f, 0.0f)
                  .scaled (scale)
                  .translated (origin - getPosition().toFloat());
    setInterceptsMouseClicks (false, false);
}

void Led::setValue (float v)
{
    auto digits = juce::String (juce::jlimit (-99.9f, 999.9f, v), 1);
    if (digits == "-0.0") digits = "0.0";
    setText (digits.removeCharacters (".").paddedLeft (' ', 4));
}

void Led::setText (const juce::String& t)
{
    if (std::exchange (text, t) != t) repaint();
}

void Led::paint (juce::Graphics& g)
{
    static const std::array<juce::Path, 7> segments = []
    {
        std::array<juce::Path, 7> s;
        const char* shapes[] = { "M5 2h18l-4 5H9z", "M25 4v17l-3 3-2-3V9z", "M25 44V27l-3-3-2 3v12z", "M5 46h18l-4-5H9z",
                                 "M3 44V27l3-3 2 3v12z", "M3 4v17l3 3 2-3V9z", "M7 24l3-3h8l3 3-3 3h-8z" };
        for (size_t i = 0; i < s.size(); ++i) s[i] = juce::Drawable::parseSVGPath (shapes[i]);
        return s;
    }();
    // Bit i lights segment i, in the order a to g.
    constexpr int digits[] = { 0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f };
    constexpr float cells[] = { 0, 30, 60, 96 };

    g.addTransform (toLocal);
    g.setColour (ledRed);
    for (int i = 0; i < 4; ++i)
    {
        const auto c = text[i];
        const int lit = c >= '0' && c <= '9' ? digits[c - '0'] : c == '-' ? 0x40 : 0;
        for (size_t s = 0; s < segments.size(); ++s)
            if ((lit >> s & 1) != 0) g.fillPath (segments[s], juce::AffineTransform::translation (cells[i], 0.0f));
    }
    if (text[2] != '-') g.fillEllipse (88.8f, 40.8f, 6.4f, 6.4f); // decimal point
}

//==============================================================================
NeedleMeter::NeedleMeter (int x)
{
    setBounds (x, 96, 350, 250);
    setInterceptsMouseClicks (false, false);
    window.startNewSubPath (0, 0);
    window.lineTo (350, 0);
    window.lineTo (350, 204);
    window.quadraticTo (175, 170, 0, 204);
    window.closeSubPath();
}

void NeedleMeter::setValue (float db)
{
    if (std::abs (db - value) < 0.02f) return; // a quarter of a pixel at the tip
    value = db;
    repaint (0, 0, 350, 205);
}

void NeedleMeter::setTarget (float db)
{
    if (std::exchange (target, db) != db) repaint (0, 0, 350, 205);
}

void NeedleMeter::paint (juce::Graphics& g)
{
    constexpr float cx = 175, cy = 262, r = 186;
    g.reduceClipRegion (window);
    if (target >= 0)
    {
        juce::Path mark;
        mark.addTriangle (cx, cy - r + 22, cx - 7, cy - r + 37, cx + 7, cy - r + 37);
        g.setColour (red);
        g.fillPath (mark, juce::AffineTransform::rotation (needleAngle (target), cx, cy));
    }
    const auto turn = juce::AffineTransform::rotation (needleAngle (value), cx, cy);
    juce::Path shadow, needle;
    shadow.addRectangle (cx + 3.4f, cy - r - 8, 3.2f, r + 12);
    g.setColour (juce::Colours::black.withAlpha (0.22f));
    g.fillPath (shadow, turn);
    needle.addQuadrilateral (cx - 2.2f, cy, cx - 0.7f, cy - r - 12, cx + 0.7f, cy - r - 12, cx + 2.2f, cy);
    g.setColour (juce::Colour (0xff17120d));
    g.fillPath (needle, turn);
}

//==============================================================================
EdgeMeter::EdgeMeter()
{
    setBounds (262, 708, 160, 62);
    setInterceptsMouseClicks (false, false);
}

void EdgeMeter::setValue (float db)
{
    db = juce::jlimit (0.0f, 18.0f, db);
    if (std::abs (db - value) < 0.02f) return;
    value = db;
    repaint();
}

void EdgeMeter::paint (juce::Graphics& g)
{
    const float x = 16.0f + 128.0f * value / 18.0f;
    g.setColour (juce::Colours::black.withAlpha (0.22f));
    g.fillRect (x + 1.0f, 3.0f, 3.0f, 56.0f);
    g.setColour (red);
    g.fillRect (x - 1.3f, 2.0f, 2.6f, 58.0f);
}

//==============================================================================
ScopeView::ScopeView (const Art& a, const decrest::Scope& s) : art (a), scope (s)
{
    setBounds (juce::Rectangle<float> (screenX, screenY, screenW, screenH).toNearestInt());
    setInterceptsMouseClicks (false, false);
}

void ScopeView::update (float overDb, bool bypassed)
{
    const auto count = scope.getCount();
    if (count == shown && bypassed == bypass && std::abs (overDb - over) < 0.05f) return; // nothing new to draw
    shown = count;
    over = overDb;
    bypass = bypassed;
    repaint();
}

void ScopeView::paint (juce::Graphics& g)
{
    constexpr int columns = decrest::Scope::columns;
    std::array<decrest::Scope::Column, columns> data;
    for (int i = 0; i < columns; ++i) data[(size_t) i] = scope.get (shown, i);

    // The learned input peak fills the screen; the threshold sits `over` dB below it.
    const float threshold = decrest::dbToGain (-over);
    const bool cutting = over >= 0.05f && ! bypass;
    const auto x = [] (int i) { return screenW * (float) i / (float) (columns - 1); };
    const auto y = [threshold] (float v) { return juce::jlimit (0.0f, screenH, scopeMid - v * threshold * scopeAmp); };
    using Value = float decrest::Scope::Column::*;
    const auto addShape = [&] (juce::Path& p, Value high, Value low, int first, int last)
    {
        p.startNewSubPath (x (first), y (data[(size_t) first].*high));
        for (int i = first + 1; i <= last; ++i) p.lineTo (x (i), y (data[(size_t) i].*high));
        for (int i = last; i >= first; --i) p.lineTo (x (i), y (data[(size_t) i].*low));
        p.closeSubPath();
    };

    juce::Path screen;
    screen.addRoundedRectangle (getLocalBounds().toFloat(), 10.0f);
    if ((experiment() & 256) == 0) g.reduceClipRegion (screen);
    if ((experiment() & 32) != 0) return;
    if (cutting)
    {
        // The output covers the input wherever they are equal, so only the parts that were cut are drawn.
        const auto isCut = [&] (int i)
        {
            const auto& c = data[(size_t) i];
            return y (c.postHigh) - y (c.preHigh) > 0.15f || y (c.preLow) - y (c.postLow) > 0.15f;
        };
        pre.clear();
        for (int i = 0; i < columns; ++i)
        {
            if (! isCut (i)) continue;
            const int first = juce::jmax (0, i - 1);
            while (i < columns && isCut (i)) ++i;
            addShape (pre, &decrest::Scope::Column::preHigh, &decrest::Scope::Column::preLow, first, juce::jmin (i, columns - 1));
        }
        g.setColour (juce::Colour (0xffff4a34).withAlpha (0.72f));
        g.fillPath (pre);
        g.setColour (juce::Colour (0xfffff1cc));
        if ((experiment() & 16) == 0) g.strokePath (pre, juce::PathStrokeType (0.8f));
    }
    post.clear();
    addShape (post, &decrest::Scope::Column::postHigh, &decrest::Scope::Column::postLow, 0, columns - 1);
    g.setColour (juce::Colour (0xff1f6b41));
    g.fillPath (post);
    g.setColour (juce::Colour (0xff8dffb0));
    if ((experiment() & 16) == 0) g.strokePath (post, juce::PathStrokeType (1.0f));

    if ((experiment() & 64) != 0) return;
    g.setFont (art.font (14.0f));
    g.setColour (juce::Colour (0xffa9d9b8));
    for (int i = 1; i <= 3; ++i)
        g.drawText (withMinus (-2.0f + 0.5f * (float) i) + " s", juce::Rectangle<float> (screenW * 0.25f * (float) i - 40, screenH - 22, 80, 18),
                    juce::Justification::centred);

    if (cutting)
    {
        const juce::Colour colour { 0xffffb09c };
        const float top = scopeMid - threshold * scopeAmp, bottom = scopeMid + threshold * scopeAmp;
        juce::RectangleList<float> dashes;
        dashes.ensureStorageAllocated ((int) (2.0f * screenW / 13.0f) + 4);
        for (float left = 0; left < screenW; left += 13.0f)
            for (float line : { top, bottom }) dashes.addWithoutMerging ({ left, line - 0.65f, 7.0f, 1.3f });
        g.setColour (colour);
        g.fillRectList (dashes);

        // Dark outline, so the figure reads over the waveform.
        const auto area = juce::Rectangle<float> (screenW - 214, top - 24, 200, 20);
        const auto label = "Threshold " + withMinus (-over) + " dB";
        g.setFont (art.font (15.0f));
        g.setColour (juce::Colour (0xff0b1a12));
        const juce::Point<float> outline[] = { { -1.5f, 0.0f }, { 1.5f, 0.0f }, { 0.0f, -1.5f }, { 0.0f, 1.5f } };
        for (const auto& offset : outline)
            g.drawText (label, area + offset, juce::Justification::centredRight);
        g.setColour (colour);
        g.drawText (label, area, juce::Justification::centredRight);
    }

    const auto legend = [&] (const char* text, float left, juce::uint32 colour)
    {
        g.setColour (juce::Colour (colour));
        g.drawText (text, juce::Rectangle<float> (left, 11, 90, 20), juce::Justification::centredLeft);
    };
    g.setFont (art.font (16.0f));
    legend ("Pre", screenW - 196, 0xfffff1cc);
    legend ("Post", screenW - 152, 0xff8dffb0);
    legend ("Peaks cut", screenW - 102, 0xffff8a70);
}

//==============================================================================
Knob::Knob (const Art& a, juce::Point<int> centre, float r) : art (a), radius (r)
{
    const int size = juce::roundToInt (184.0f * r / 88.0f);
    setBounds (juce::Rectangle<int> (size, size).withCentre (centre));
    setUpRotary (*this);
    setMouseDragSensitivity (220);
}

bool Knob::hitTest (int x, int y)
{
    return juce::Point<int> (x, y).toFloat().getDistanceFrom (getLocalBounds().toFloat().getCentre()) <= radius + 4;
}

void Knob::paint (juce::Graphics& g)
{
    const auto centre = getLocalBounds().toFloat().getCentre();
    const float scale = radius / 88.0f, angle = knobAngle (*this);
    drawSprite (g, art.knobBody, centre, scale, angle);
    drawSprite (g, art.knobTop, centre, scale); // the light on the metal stays where it is
    drawSprite (g, art.knobMark, centre, scale, angle);
}

//==============================================================================
Selector::Selector (const Art& a) : art (a)
{
    setBounds (927, 706, 80, 80);
    setUpRotary (*this);
    setMouseDragSensitivity (90);
}

void Selector::mouseUp (const juce::MouseEvent& e)
{
    // Before the base class ends the gesture, so the host records one clean change.
    if (e.mouseWasClicked() && ! e.mods.isPopupMenu())
        setValue (getValue() >= getMaximum() ? getMinimum() : getValue() + 1.0, juce::sendNotificationSync);
    juce::Slider::mouseUp (e);
}

void Selector::paint (juce::Graphics& g)
{
    drawSprite (g, art.selector, { 40, 40 }, 1.0f, juce::degreesToRadians (50.0f * ((float) getValue() - 1.0f)));
}

//==============================================================================
BatSwitch::BatSwitch (const Art& a, const juce::String& name, int centreX) : art (a)
{
    setTitle (name);
    setBounds (centreX - 32, 662, 64, 146);
}

void BatSwitch::paintButton (juce::Graphics& g, bool, bool)
{
    const bool on = getToggleState();
    if (on) drawSprite (g, art.lamp, { 32, 24 });
    const juce::Graphics::ScopedSaveState saved (g);
    if (! on) g.addTransform (juce::AffineTransform::verticalFlip (188.0f)); // about the pivot, y = 94
    drawSprite (g, art.toggle, { 32, 94 });
}

//==============================================================================
ModeSwitch::ModeSwitch (const Art& a) : art (a)
{
    setTitle ("Punch mode");
    setBounds (92, 24, 176, 40);
}

void ModeSwitch::paintButton (juce::Graphics& g, bool, bool)
{
    drawSprite (g, getToggleState() ? art.modePunch : art.modeClean, { 88, 20 });
}

void ModeSwitch::mouseDown (const juce::MouseEvent& e)
{
    if (isPunchKey (e.x) != getToggleState()) juce::ToggleButton::mouseDown (e); // the lit key is already on
}

juce::String ModeSwitch::getTooltip()
{
    return isPunchKey (getMouseXYRelative().x)
        ? "Punch, for drums, buses and mixes\nKeeps more of the hit, with a little more colour. Not for solo instruments."
        : "Clean, for the master\nThe most transparent. Peaks are cut only where the music hides it. Best for solo instruments too.";
}

//==============================================================================
PowerSwitch::PowerSwitch (const Art& a) : art (a)
{
    setTitle ("Bypass");
    setBounds (1052, 700, 120, 76);
}

void PowerSwitch::paintButton (juce::Graphics& g, bool, bool)
{
    drawSprite (g, getToggleState() ? art.powerBypass : art.powerIn, { 60, 38 });
}

//==============================================================================
PushButton::PushButton (const Art& a) : juce::Button ("Relearn"), art (a) { setBounds (811, 731, 50, 50); }

void PushButton::paintButton (juce::Graphics& g, bool, bool down)
{
    drawSprite (g, art.button, { 25, 25 }, down ? 0.93f : 1.0f);
}
} // namespace panel

//==============================================================================
DecrestEditor::DecrestEditor (DecrestProcessor& p)
    : AudioProcessorEditor (p), processor (p), scope (art, p.getScope()),
      targetLink (p.state, "target", target), ceilingLink (p.state, "ceiling", ceiling),
      oversamplingLink (p.state, "oversampling", oversampling),
      autoLink (p.state, "auto", automatic), matchLink (p.state, "match", match), lockLink (p.state, "lock", lock),
      modeLink (p.state, "mode", mode), bypassLink (p.state, "bypass", bypass)
{
    look.setDefaultSansSerifTypeface (art.typeface);
    const juce::Colour dark { 0xff1a1714 }, cream { 0xffefe3c6 };
    look.setColour (juce::TooltipWindow::backgroundColourId, dark);
    look.setColour (juce::TooltipWindow::textColourId, cream);
    look.setColour (juce::TooltipWindow::outlineColourId, dark.brighter (0.4f));
    look.setColour (juce::BubbleComponent::backgroundColourId, dark);
    look.setColour (juce::BubbleComponent::outlineColourId, dark.brighter (0.4f));
    setLookAndFeel (&look);

    addAndMakeVisible (content);
    content.setBounds (0, 0, panel::width, panel::height);
    for (juce::Component* c : std::initializer_list<juce::Component*> {
             &backdrop, &meterIn, &meterOut, &crestIn, &crestOut, &reduction, &edgeMeter, &gainReduction, &cpu, &scope,
             &target, &ceiling, &oversampling, &automatic, &match, &lock, &relearn, &mode, &bypass })
        content.addAndMakeVisible (c);
    if ((experiment() & 1) != 0)
    {
        still.setBounds (0, 0, panel::width, panel::height);
        still.setOpaque (true);
        still.setInterceptsMouseClicks (false, true);
        still.setBufferedToImage (true);
        content.addAndMakeVisible (still, 0);
        for (juce::Component* c : std::initializer_list<juce::Component*> { &backdrop, &target, &ceiling, &oversampling, &automatic, &match, &lock, &relearn, &mode, &bypass })
            still.addAndMakeVisible (c);
    }
    if ((experiment() & 4) != 0) scope.setVisible (false);

    for (auto* k : { &target, &ceiling })
    {
        k->setTextValueSuffix (" dB");
        k->setPopupDisplayEnabled (true, false, this);
    }
    target.setDoubleClickReturnValue (true, 9.0);
    ceiling.setDoubleClickReturnValue (true, -1.0);
    target.setTitle ("Target crest");
    ceiling.setTitle ("Ceiling");
    oversampling.setTitle ("Oversampling");

    target.setTooltip ("Crest factor to aim for. Lower is denser and louder.");
    ceiling.setTooltip ("Highest true peak at the output.");
    oversampling.setTooltip ("Precision of the clipping. Higher uses more CPU. The delay does not change.");
    automatic.setTooltip ("Limits the reduction to 6 dB so the sound stays natural.");
    lock.setTooltip ("Play the loudest section, then lock. Every render will be identical.");
    match.setTooltip ("Plays back at the original loudness, to compare with bypass.");
    relearn.setTooltip ("Forget the learned levels, for example for a new song.");
    relearn.onClick = [this] { processor.relearn(); };

    setResizable (true, true);
    getConstrainer()->setFixedAspectRatio ((double) panel::width / panel::height);
    getConstrainer()->setSizeLimits (768, 526, 1920, 1314);
    const int w = juce::jlimit (768, 1920, (int) p.state.state.getProperty ("editorWidth", 960));
    setSize (w, juce::roundToInt ((double) w * panel::height / panel::width));
    startTimerHz ((experiment() & 2) != 0 ? 2 * panel::frameRate : (experiment() & 128) != 0 ? 20 : panel::frameRate);
}

DecrestEditor::~DecrestEditor()
{
    setLookAndFeel (nullptr);
}

void DecrestEditor::resized()
{
    content.setTransform (juce::AffineTransform::scale ((float) getWidth() / (float) panel::width,
                                                        (float) getHeight() / (float) panel::height));
    processor.state.state.setProperty ("editorWidth", getWidth(), nullptr);
}

void DecrestEditor::timerCallback()
{
    if (! isShowing()) return; // window closed or minimised: draw nothing
    const auto m = processor.getMeters();
    const bool bypassed = processor.isBypassed();
    const float in = m.active ? m.crestInDb : 0.0f, out = bypassed ? in : m.active ? m.crestOutDb : 0.0f;

    static int phase = 0;
    if ((experiment() & 2) != 0 && (++phase & 1) != 0) { scope.update (m.overDb, bypassed); return; }
    if ((experiment() & 8) != 0) { scope.update (m.overDb, bypassed); return; }

    constexpr float ease = 0.212f; // 140 ms at 30 frames a second
    needleIn += (in - needleIn) * ease;
    needleOut += (out - needleOut) * ease;
    meterIn.setValue (needleIn);
    meterOut.setValue (needleOut);
    meterOut.setTarget ((float) target.getValue());
    edgeMeter.setValue (m.reductionDb);
    if ((experiment() & 2) == 0) scope.update (m.overDb, bypassed);

    // Readouts change more slowly, so they can be read. The reduction holds its peak for a second.
    if (m.reductionDb >= heldReduction || ++heldTicks >= panel::frameRate) { heldReduction = m.reductionDb; heldTicks = 0; }
    if (++ticks % 5 != 0) return;
    if (m.active)
    {
        crestIn.setValue (in);
        crestOut.setValue (out);
        reduction.setValue (juce::jmin (0.0f, out - in));
    }
    else
        for (auto* led : { &crestIn, &crestOut, &reduction }) led->clear();
    gainReduction.setValue (-heldReduction);
    cpuShown += (processor.getCpuPercent() - cpuShown) * 0.4f;
    cpu.setValue (cpuShown);
}
