#pragma once
#include "PluginProcessor.h"

class DecrestLook final : public juce::LookAndFeel_V4
{
public:
    DecrestLook();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos,
                           float start, float end, juce::Slider&) override;
    void drawToggleButton (juce::Graphics&, juce::ToggleButton&, bool over, bool down) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    juce::Font getTextButtonFont (juce::TextButton&, int) override;
};

class DecrestEditor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit DecrestEditor (DecrestProcessor&);
    ~DecrestEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    using State = juce::AudioProcessorValueTreeState;
    void timerCallback() override;

    DecrestProcessor& processor;
    DecrestLook look;
    juce::Slider target, ceiling;
    juce::ToggleButton automatic { "AUTO" }, lock { "LOCK" }, match { "MATCH" }, bypass { "BYPASS" };
    juce::TextButton relearn { "RELEARN" };
    State::SliderAttachment targetLink, ceilingLink;
    State::ButtonAttachment autoLink, lockLink, matchLink, bypassLink;

    decrest::Meters meters;
    std::array<float, 240> history {};
    size_t historyPos = 0;
    juce::Rectangle<int> graph, inBox, outBox, targetLabel, ceilingLabel;
    juce::TooltipWindow tooltips { this };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DecrestEditor)
};
