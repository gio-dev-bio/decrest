// What the open window costs: the whole process, all threads, with the panel shown and with it hidden.
#include "../src/PluginEditor.h"
#include <sys/resource.h>
#include <cmath>
#include <cstdio>

#if JUCE_MAC
namespace juce { extern void initialiseNSApplication(); } // JUCE only calls it for real applications
#endif

static double cpuSeconds()
{
    rusage u {};
    getrusage (RUSAGE_SELF, &u);
    return (double) (u.ru_utime.tv_sec + u.ru_stime.tv_sec) + 1.0e-6 * (double) (u.ru_utime.tv_usec + u.ru_stime.tv_usec);
}

/** Plays kick-like hits in real time, first with the window closed and then with it open. */
class Benchmark final : private juce::Timer
{
public:
    Benchmark()
    {
        processor.setPlayConfigDetails (2, 2, 48000, block);
        processor.prepareToPlay (rate, block);
        start = juce::Time::getMillisecondCounterHiRes();
        startTimer (5);
    }

private:
    static constexpr int block = 512;
    static constexpr double rate = 48000;

    void timerCallback() override
    {
        const double now = (juce::Time::getMillisecondCounterHiRes() - start) / 1000.0;
        for (; (double) position < now * rate; position += block) playBlock();

        // Seconds 4 to 14: closed. 16 to 26: open. In between the level is learned and the window settles.
        if (step == 0 && now >= 4) begin (now);
        else if (step == 1 && now >= 14)
        {
            closed = end (now);
            editor.reset (processor.createEditor());
            editor->addToDesktop (juce::ComponentPeer::windowHasTitleBar);
            editor->setVisible (true);
            juce::Process::makeForegroundProcess();
            editor->toFront (true);
        }
        else if (step == 2 && now >= 16) begin (now);
        else if (step == 3 && now >= 26)
        {
            const double open = end (now);
            std::printf ("window closed %.1f %%, window open %.1f %%, the panel costs %.1f %% of a core\n", closed, open, open - closed);
            stopTimer();
            editor.reset();
            juce::MessageManager::getInstance()->stopDispatchLoop();
        }
    }

    void begin (double now) { from = now; cpu = cpuSeconds(); ++step; }
    double end (double now) { ++step; return 100.0 * (cpuSeconds() - cpu) / (now - from); }

    void playBlock()
    {
        for (int i = 0; i < block; ++i)
        {
            const double t = (double) (position + i) / rate, hit = std::fmod (t, 0.5);
            const auto v = (float) (0.6 * std::exp (-hit * 14) * std::sin (330 * hit) + 0.08 * std::sin (1382 * t));
            buffer.setSample (0, i, v);
            buffer.setSample (1, i, v);
        }
        processor.processBlock (buffer, midi);
    }

    DecrestProcessor processor;
    std::unique_ptr<juce::AudioProcessorEditor> editor;
    juce::AudioBuffer<float> buffer { 2, block };
    juce::MidiBuffer midi;
    juce::int64 position = 0;
    int step = 0;
    double start = 0, from = 0, cpu = 0, closed = 0;
};

int main()
{
   #if JUCE_MAC
    juce::initialiseNSApplication();
    juce::Process::setDockIconVisible (true); // lets the window come to the front
   #endif
    juce::ScopedJuceInitialiser_GUI gui;
    Benchmark benchmark;
    juce::MessageManager::getInstance()->runDispatchLoop();
    return 0;
}
