#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    using namespace juce;
    const auto db = AudioParameterFloatAttributes().withLabel ("dB")
                        .withStringFromValueFunction ([] (float v, int) { return String (v, 1); });
    AudioProcessorValueTreeState::ParameterLayout layout;
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "target", 1 }, "Target Crest",
                                                       NormalisableRange<float> (4.0f, 16.0f, 0.1f), 9.0f, db));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { "ceiling", 1 }, "Ceiling",
                                                       NormalisableRange<float> (-6.0f, 0.0f, 0.1f), -1.0f, db));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "mode", 1 }, "Mode", StringArray { "Clean", "Punch" }, 0));
    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { "oversampling", 1 }, "Oversampling",
                                                        StringArray { "Off", "2x", "4x" }, 1));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { "auto", 1 }, "Auto", true));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { "lock", 1 }, "Lock", false));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { "match", 1 }, "Match Loudness", false));
    layout.add (std::make_unique<AudioParameterBool> (ParameterID { "bypass", 1 }, "Bypass", false));
    return layout;
}
} // namespace

DecrestProcessor::DecrestProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo())
                                       .withOutput ("Output", juce::AudioChannelSet::stereo())),
      state (*this, nullptr, "Decrest", createLayout())
{
    target    = state.getRawParameterValue ("target");
    ceiling   = state.getRawParameterValue ("ceiling");
    mode      = state.getRawParameterValue ("mode");
    oversampling = state.getRawParameterValue ("oversampling");
    automatic = state.getRawParameterValue ("auto");
    lock      = state.getRawParameterValue ("lock");
    match     = state.getRawParameterValue ("match");
    bypass    = state.getParameter ("bypass");
}

bool DecrestProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return out == layouts.getMainInputChannelSet()
        && (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
}

decrest::Settings DecrestProcessor::currentSettings() const
{
    decrest::Settings s;
    s.targetCrestDb = target->load();
    s.ceilingDb     = ceiling->load();
    s.punch         = mode->load() > 0.5f;
    s.oversampling  = juce::roundToInt (oversampling->load());
    s.automatic     = automatic->load() > 0.5f;
    s.lock          = lock->load() > 0.5f;
    s.matchLoudness = match->load() > 0.5f;
    s.bypass        = isBypassed();
    return s;
}

void DecrestProcessor::prepareToPlay (double sampleRate, int blockSize)
{
    engine.setSettings (currentSettings());
    engine.prepare (sampleRate);
    load.reset (sampleRate, blockSize);
    setLatencySamples (engine.getLatency());
}

void DecrestProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    const juce::ScopedNoDenormals noDenormals;
    if (buffer.getNumChannels() == 0) return;
    const juce::AudioProcessLoadMeasurer::ScopedTimer timer (load, buffer.getNumSamples());

    engine.setSettings (currentSettings());
    {
        const juce::SpinLock::ScopedTryLockType guard (learnedLock);
        if (guard.isLocked() && std::exchange (learnedPending, false)) engine.setLearned (learned);
    }

    engine.process (buffer.getWritePointer (0),
                    buffer.getNumChannels() > 1 ? buffer.getWritePointer (1) : nullptr,
                    buffer.getNumSamples());
    {
        const juce::SpinLock::ScopedTryLockType guard (learnedLock);
        if (guard.isLocked() && ! learnedPending) learned = engine.getLearned();
    }

    const auto m = engine.getMeters();
    crestIn = m.crestInDb; crestOut = m.crestOutDb;
    reduction = m.reductionDb; over = m.overDb; active = m.active;
}

decrest::Meters DecrestProcessor::getMeters() const
{
    return { crestIn.load(), crestOut.load(), reduction.load(), over.load(), active.load() };
}

void DecrestProcessor::queueLearned (const decrest::Learned& l)
{
    const juce::SpinLock::ScopedLockType guard (learnedLock);
    learned = l;
    learnedPending = true;
}

void DecrestProcessor::getStateInformation (juce::MemoryBlock& data)
{
    decrest::Learned l;
    {
        const juce::SpinLock::ScopedLockType guard (learnedLock);
        l = learned;
    }
    auto tree = state.copyState();
    tree.setProperty ("learnedRms", l.rmsDb, nullptr);
    tree.setProperty ("learnedPeak", l.peakDb, nullptr);
    tree.setProperty ("learnedTrim", l.trimDb, nullptr);
    tree.setProperty ("learnedLoss", l.lossDb, nullptr);
    if (const auto xml = tree.createXml()) copyXmlToBinary (*xml, data);
}

void DecrestProcessor::setStateInformation (const void* data, int size)
{
    const auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName (state.state.getType())) return;
    const auto tree = juce::ValueTree::fromXml (*xml);
    state.replaceState (tree);

    const auto read = [&tree] (const char* name, float fallback, float low, float high)
    {
        const auto v = (float) tree.getProperty (name, fallback);
        return std::isfinite (v) ? juce::jlimit (low, high, v) : fallback;
    };
    queueLearned ({ read ("learnedRms", -120.0f, -120.0f, 24.0f),
                    read ("learnedPeak", -120.0f, -120.0f, 48.0f),
                    read ("learnedTrim", 0.0f, 0.0f, 10.0f),
                    read ("learnedLoss", 0.0f, -12.0f, 0.0f) });
}

juce::AudioProcessorEditor* DecrestProcessor::createEditor() { return new DecrestEditor (*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new DecrestProcessor(); }
