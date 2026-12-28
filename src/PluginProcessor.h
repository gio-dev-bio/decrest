#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "DecrestEngine.h"

class DecrestProcessor final : public juce::AudioProcessor
{
public:
    DecrestProcessor();

    void prepareToPlay (double sampleRate, int) override;
    void releaseResources() override {}
    void reset() override { engine.reset(); }
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    using juce::AudioProcessor::processBlock;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    juce::AudioProcessorParameter* getBypassParameter() const override { return bypass; }

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    /** Forget the learned programme levels and start again. */
    void relearn() { queueLearned ({}); }
    decrest::Meters getMeters() const;
    const decrest::Scope& getScope() const { return engine.getScope(); }
    /** Time spent in processBlock as a share of real time. */
    float getCpuPercent() const { return (float) load.getLoadAsPercentage(); }
    bool isBypassed() const { return bypass->getValue() > 0.5f; }

    juce::AudioProcessorValueTreeState state;

private:
    decrest::Settings currentSettings() const;
    void queueLearned (const decrest::Learned&);

    decrest::Engine engine;
    juce::RangedAudioParameter* bypass = nullptr;
    std::atomic<float> *target, *ceiling, *mode, *oversampling, *automatic, *lock, *match;
    juce::AudioProcessLoadMeasurer load;

    // Learned levels travel between the audio thread and the host's state calls.
    juce::SpinLock learnedLock;
    decrest::Learned learned;
    bool learnedPending = false;

    std::atomic<float> crestIn { 0 }, crestOut { 0 }, reduction { 0 }, over { 0 };
    std::atomic<bool> active { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (DecrestProcessor)
};
