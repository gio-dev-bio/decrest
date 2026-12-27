#include "PluginEditor.h"

namespace
{
const juce::Colour background { 0xff14161b }, panel { 0xff1d2027 }, line { 0xff323743 },
                   text { 0xffeceef2 }, dim { 0xff969dab }, accent { 0xffff8a4c };

juce::Font font (float height, bool bold = false)
{
    return juce::Font (juce::FontOptions (height, bold ? juce::Font::bold : juce::Font::plain));
}
} // namespace

DecrestLook::DecrestLook()
{
    setColour (juce::Slider::textBoxTextColourId, text);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::TextButton::textColourOffId, dim);
    setColour (juce::TooltipWindow::backgroundColourId, panel);
    setColour (juce::TooltipWindow::textColourId, text);
    setColour (juce::TooltipWindow::outlineColourId, line);
}

void DecrestLook::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                                    float start, float end, juce::Slider&)
{
    const auto area = juce::Rectangle<int> (x, y, w, h).toFloat().reduced (6.0f);
    const auto c = area.getCentre();
    const float radius = juce::jmin (area.getWidth(), area.getHeight()) * 0.5f;
    const float thick = juce::jmax (3.0f, radius * 0.09f), angle = start + pos * (end - start);
    const juce::PathStrokeType stroke (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

    juce::Path track, value;
    track.addCentredArc (c.x, c.y, radius - thick, radius - thick, 0, start, end, true);
    value.addCentredArc (c.x, c.y, radius - thick, radius - thick, 0, start, angle, true);
    g.setColour (line);
    g.strokePath (track, stroke);
    g.setColour (accent);
    g.strokePath (value, stroke);

    const float body = radius * 0.74f;
    g.setGradientFill ({ juce::Colour (0xff343a46), c.x, c.y - body, juce::Colour (0xff22262e), c.x, c.y + body, false });
    g.fillEllipse (juce::Rectangle<float> (body * 2, body * 2).withCentre (c));
    g.setColour (text);
    const auto tip = c.getPointOnCircumference (body * 0.86f, angle);
    g.drawLine ({ c.getPointOnCircumference (body * 0.5f, angle), tip }, thick * 0.7f);
}

void DecrestLook::drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool over, bool)
{
    const auto area = b.getLocalBounds().toFloat().reduced (1.0f);
    const bool on = b.getToggleState();
    g.setColour (on ? accent : over ? line : panel);
    g.fillRoundedRectangle (area, 5.0f);
    g.setColour (on ? accent : line);
    g.drawRoundedRectangle (area, 5.0f, 1.0f);
    g.setColour (on ? background : dim);
    g.setFont (font (12.5f, true));
    g.drawText (b.getButtonText(), area, juce::Justification::centred);
}

void DecrestLook::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down)
{
    const auto area = b.getLocalBounds().toFloat().reduced (1.0f);
    g.setColour (over || down ? line : panel);
    g.fillRoundedRectangle (area, 5.0f);
    g.setColour (line);
    g.drawRoundedRectangle (area, 5.0f, 1.0f);
}

juce::Font DecrestLook::getTextButtonFont (juce::TextButton&, int) { return font (12.5f, true); }

DecrestEditor::DecrestEditor (DecrestProcessor& p)
    : AudioProcessorEditor (p), processor (p),
      targetLink ((target.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag), p.state), "target", target),
      ceilingLink ((ceiling.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag), p.state), "ceiling", ceiling),
      autoLink (p.state, "auto", automatic), lockLink (p.state, "lock", lock),
      matchLink (p.state, "match", match), bypassLink (p.state, "bypass", bypass)
{
    setLookAndFeel (&look);
    for (auto* s : { &target, &ceiling })
    {
        addAndMakeVisible (s); // first, so the text box picks up our colours
        s->setTextBoxStyle (juce::Slider::TextBoxBelow, false, 90, 22);
        s->setTextValueSuffix (" dB");
    }
    target.setDoubleClickReturnValue (true, 9.0);
    ceiling.setDoubleClickReturnValue (true, -1.0);
    for (juce::Component* c : { (juce::Component*) &automatic, (juce::Component*) &lock, (juce::Component*) &match,
                                (juce::Component*) &bypass, (juce::Component*) &relearn })
        addAndMakeVisible (c);

    target.setTooltip ("Crest factor to aim for. Lower is denser and louder.");
    ceiling.setTooltip ("True peak ceiling of the output.");
    automatic.setTooltip ("Limits the reduction to 8 dB so the master stays natural.");
    lock.setTooltip ("Play the loudest section, then lock. Every render will be identical.");
    match.setTooltip ("Plays back at the original loudness, to compare with bypass.");
    relearn.setTooltip ("Forget the learned levels, for example for a new song.");
    relearn.onClick = [this] { processor.relearn(); };

    setSize (620, 420);
    startTimerHz (30);
}

DecrestEditor::~DecrestEditor() { setLookAndFeel (nullptr); }

void DecrestEditor::timerCallback()
{
    meters = processor.getMeters();
    history[historyPos] = meters.reductionDb;
    historyPos = (historyPos + 1) % history.size();
    repaint (graph);
    repaint (inBox);
    repaint (outBox);
}

void DecrestEditor::resized()
{
    auto area = getLocalBounds().reduced (20);
    auto header = area.removeFromTop (32);
    bypass.setBounds (header.removeFromRight (84).reduced (0, 2));
    area.removeFromTop (12);

    auto buttons = area.removeFromBottom (32);
    const int gap = 10, width = (buttons.getWidth() - 3 * gap) / 4;
    for (juce::Component* c : { (juce::Component*) &automatic, (juce::Component*) &match,
                                (juce::Component*) &lock, (juce::Component*) &relearn })
    {
        c->setBounds (buttons.removeFromLeft (width));
        buttons.removeFromLeft (gap);
    }
    area.removeFromBottom (14);
    graph = area.removeFromBottom (96);
    area.removeFromBottom (14);

    inBox = area.removeFromLeft (130);
    outBox = area.removeFromLeft (130);
    auto right = area.removeFromRight (120);
    ceilingLabel = right.removeFromTop (18);
    ceiling.setBounds (right.reduced (8, 14));
    targetLabel = area.removeFromTop (18);
    target.setBounds (area);
}

void DecrestEditor::paint (juce::Graphics& g)
{
    g.fillAll (background);
    auto header = getLocalBounds().reduced (20).removeFromTop (32);
    g.setColour (text);
    g.setFont (font (26.0f, true));
    g.drawText ("DECREST", header, juce::Justification::centredLeft);

    const auto number = [&] (juce::Rectangle<int> box, const char* name, float value, juce::Colour colour)
    {
        g.setColour (dim);
        g.setFont (font (12.5f, true));
        g.drawText (name, box.removeFromTop (18), juce::Justification::centredLeft);
        box.removeFromTop (22);
        g.setColour (colour);
        g.setFont (font (46.0f, true));
        g.drawText (meters.active ? juce::String (value, 1) : "--", box.removeFromTop (48), juce::Justification::centredLeft);
        g.setColour (dim);
        g.setFont (font (13.0f));
        g.drawText ("dB", box.removeFromTop (18), juce::Justification::centredLeft);
    };
    number (inBox, "CREST IN", meters.crestInDb, text);
    number (outBox, "CREST OUT", meters.crestOutDb, accent);

    g.setColour (dim);
    g.setFont (font (12.5f, true));
    g.drawText ("TARGET CREST", targetLabel, juce::Justification::centred);
    g.drawText ("CEILING", ceilingLabel, juce::Justification::centred);

    const auto area = graph.toFloat();
    g.setColour (panel);
    g.fillRoundedRectangle (area, 6.0f);
    {
        const juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (graph);
        const float range = 18.0f, step = area.getWidth() / (float) (history.size() - 1);
        juce::Path shape;
        shape.startNewSubPath (area.getTopLeft());
        for (size_t i = 0; i < history.size(); ++i)
            shape.lineTo (area.getX() + (float) i * step,
                          area.getY() + area.getHeight() * juce::jlimit (0.0f, 1.0f, history[(historyPos + i) % history.size()] / range));
        shape.lineTo (area.getTopRight());
        shape.closeSubPath();
        g.setColour (accent.withAlpha (0.55f));
        g.fillPath (shape);
        g.setFont (font (11.0f));
        for (int db : { 6, 12 })
        {
            const float y = area.getY() + area.getHeight() * (float) db / range;
            g.setColour (line);
            g.drawHorizontalLine ((int) y, area.getX(), area.getRight());
            g.setColour (dim);
            g.drawText ("-" + juce::String (db), juce::Rectangle<float> (area.getX() + 8, y - 14, 30, 13), juce::Justification::centredLeft);
        }
    }
    g.setColour (text);
    g.setFont (font (12.5f, true));
    auto caption = graph.reduced (10, 6);
    caption = caption.removeFromBottom (16);
    g.drawText ("GAIN REDUCTION  " + juce::String (meters.reductionDb, 1) + " dB", caption, juce::Justification::centredRight);
    g.drawText ("DRIVE  " + juce::String (meters.driveDb, 1) + " dB", caption, juce::Justification::centredLeft);
}
