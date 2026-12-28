#pragma once
#include "PluginProcessor.h"
#if DECREST_OPENGL
 #include <juce_opengl/juce_opengl.h>
#endif

/** The panel is drawn in fixed units, 1280 x 876, and scaled as a whole to the window. */
namespace panel
{
constexpr int width = 1280, height = 876;

/** Sprites are rendered at two pixels per unit, see design/export.js. */
struct Art
{
    Art();
    juce::Image background, knobBody, knobTop, knobMark, selector, toggle, lamp, modeClean, modePunch, button, powerIn, powerBypass;
    juce::Typeface::Ptr typeface;
    juce::Font font (float height) const;
};

class Backdrop final : public juce::Component
{
public:
    explicit Backdrop (const Art&);
    void paint (juce::Graphics&) override;
private:
    const Art& art;
};

/** Three digits, one decimal and a sign, on red seven-segment cells. */
class Led final : public juce::Component
{
public:
    Led (juce::Point<float> origin, float scale);
    void setValue (float);
    void clear() { setText ("  --"); }
    void paint (juce::Graphics&) override;
private:
    void setText (const juce::String&);
    juce::AffineTransform toLocal;
    juce::String text { "  --" };
};

class NeedleMeter final : public juce::Component
{
public:
    explicit NeedleMeter (int x);
    void setValue (float db);
    void setTarget (float db); // shows the red target mark
    void paint (juce::Graphics&) override;
private:
    float value = 0, target = -1;
    juce::Path window; // the part of the dial the needle can be seen in
};

/** The narrow gain reduction meter, 0 to 18 dB. */
class EdgeMeter final : public juce::Component
{
public:
    EdgeMeter();
    void setValue (float db);
    void paint (juce::Graphics&) override;
private:
    float value = 0;
};

/** The last two seconds: input in red behind the output, so what was cut stays red. */
class ScopeView final : public juce::Component
{
public:
    ScopeView (const Art&, const decrest::Scope&);
    void update (float overDb, bool bypassed);
    void paint (juce::Graphics&) override;
private:
    const Art& art;
    const decrest::Scope& scope;
    std::uint32_t shown = 0;
    float over = 0;
    bool bypass = false;
    juce::Path pre, post;
};

class Knob final : public juce::Slider
{
public:
    Knob (const Art&, juce::Point<int> centre, float radius);
    void paint (juce::Graphics&) override;
    bool hitTest (int x, int y) override;
private:
    const Art& art;
    float radius;
};

/** Off, 2x, 4x. A click moves one step round, dragging and the wheel work too. */
class Selector final : public juce::Slider
{
public:
    explicit Selector (const Art&);
    void paint (juce::Graphics&) override;
    void mouseUp (const juce::MouseEvent&) override;
private:
    const Art& art;
};

class BatSwitch final : public juce::ToggleButton
{
public:
    BatSwitch (const Art&, const juce::String& name, int centreX);
    void paintButton (juce::Graphics&, bool, bool) override;
private:
    const Art& art;
};

/** Two backlit keys, Clean and Punch. On means Punch. Each key explains itself on hover. */
class ModeSwitch final : public juce::ToggleButton
{
public:
    explicit ModeSwitch (const Art&);
    void paintButton (juce::Graphics&, bool, bool) override;
    void mouseDown (const juce::MouseEvent&) override;
    juce::String getTooltip() override;
private:
    bool isPunchKey (int x) const { return x >= getWidth() / 2; }
    const Art& art;
};

class PowerSwitch final : public juce::ToggleButton
{
public:
    explicit PowerSwitch (const Art&);
    void paintButton (juce::Graphics&, bool, bool) override;
private:
    const Art& art;
};

class PushButton final : public juce::Button
{
public:
    explicit PushButton (const Art&);
    void paintButton (juce::Graphics&, bool, bool down) override;
private:
    const Art& art;
};
} // namespace panel

class DecrestEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit DecrestEditor (DecrestProcessor&);
    ~DecrestEditor() override;

    void paint (juce::Graphics& g) override { g.fillAll (juce::Colours::black); }
    void resized() override;

private:
    using State = juce::AudioProcessorValueTreeState;
    void timerCallback() override;

    DecrestProcessor& processor;
    panel::Art art;
    juce::LookAndFeel_V4 look;
    juce::Component content; // holds everything below, in panel units

    panel::Backdrop backdrop { art };
    panel::NeedleMeter meterIn { 88 }, meterOut { 842 };
    panel::EdgeMeter edgeMeter;
    panel::Led crestIn { { 201, 307 }, 0.62f }, crestOut { { 859, 307 }, 0.62f }, reduction { { 1007, 307 }, 0.62f },
               gainReduction { { 450.5f, 722 }, 0.65f }, cpu { { 1086, 28 }, 0.55f };
    panel::ScopeView scope;
    panel::Knob target { art, { 640, 212 }, 88.0f }, ceiling { art, { 160, 730 }, 42.0f };
    panel::Selector oversampling { art };
    panel::BatSwitch automatic { art, "Auto", 588 }, match { art, "Match", 668 }, lock { art, "Lock", 748 };
    panel::PushButton relearn { art };
    panel::ModeSwitch mode { art };
    panel::PowerSwitch bypass { art };

    State::SliderAttachment targetLink, ceilingLink, oversamplingLink;
    State::ButtonAttachment autoLink, matchLink, lockLink, modeLink, bypassLink;
    juce::TooltipWindow tooltips { this, 400 };

    float needleIn = 0, needleOut = 0, heldReduction = 0, cpuShown = 0;
    int ticks = 0, heldTicks = 0;

   #if DECREST_OPENGL
    juce::OpenGLContext openGL;
   #endif

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DecrestEditor)
};
