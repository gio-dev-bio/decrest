#pragma once
// Peak clipper that hides its own distortion under the music.
//
// Each windowed frame is clipped, the clipping error is measured in 24 critical
// bands, and only as much of it is kept as the frame itself masks. Taking the
// audible part away lets some peaks grow back, so clip and correction repeat a
// few times. What is still over the limit is left to the limiter.

#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <vector>

namespace decrest
{

class PsychoClipper
{
public:
    void prepare (double sampleRate)
    {
        // About 21 ms per frame at every sample rate.
        order = sampleRate <= 50000.0 ? 10 : sampleRate <= 100000.0 ? 11 : 12;
        size = 1 << order;
        hop = size / 4;
        for (int i = 0; i < 3; ++i)
        {
            fft[(size_t) i] = std::make_unique<juce::dsp::FFT> (order + i);
            const int n = size << i;
            auto& w = window[(size_t) i];
            w.resize ((size_t) n);
            for (int k = 0; k < n; ++k)
                w[(size_t) k] = (float) std::sqrt (0.5 - 0.5 * std::cos (juce::MathConstants<double>::twoPi * k / n));
        }
        const size_t bins = (size_t) size / 2 + 1;
        work.assign ((size_t) size * 8, 0.0f); // the FFT needs twice its size, at up to 4x
        spectrum.assign (bins * 2, 0.0f);
        error.assign (bins * 2, 0.0f);
        bandOfBin.assign (bins, 0);
        for (auto& c : channel) { c.input.assign ((size_t) size, 0.0f); c.added.assign ((size_t) size, 0.0f); }
        buildBands (sampleRate);
        reset();
    }

    void reset()
    {
        for (auto& c : channel)
        {
            std::fill (c.input.begin(), c.input.end(), 0.0f);
            std::fill (c.added.begin(), c.added.end(), 0.0f);
        }
        position = 0;
    }

    int getLatency() const { return size; }

    /** Used by the next frame. oversampling: 0, 1, 2 for 1x, 2x, 4x.
        bassAllowance scales the distortion power allowed below 200 Hz, where it is easy to hear. */
    void setFrame (float limitToUse, int oversampling, float bassAllowance)
    {
        limit = limitToUse;
        factorIndex = juce::jlimit (0, 2, oversampling);
        bassMargin = bassAllowance;
    }

    /** Moves on without working. Only for when everything inside is silent: it keeps the
        frames where they would have been, so a render does not depend on the pause. */
    void skip (int samples) { position = (int) (((long long) position + samples) % size); }

    /** Swaps each new sample for the finished one from getLatency() samples ago. */
    void process (float* samples, int channels)
    {
        const auto p = (size_t) position;
        for (int c = 0; c < channels; ++c)
        {
            auto& ch = channel[(size_t) c];
            const float finished = ch.input[p] + ch.added[p];
            ch.added[p] = 0.0f;
            ch.input[p] = samples[c];
            samples[c] = finished;
        }
        position = (position + 1) & (size - 1); // the size is a power of two
        if ((position & (hop - 1)) == 0)
            for (int c = 0; c < channels; ++c)
                processFrame (channel[(size_t) c]);
    }

private:
    static constexpr int maxBands = 24, iterations = 4;
    static constexpr float marginDb = 17.0f;

    struct Channel { std::vector<float> input, added; };

    void buildBands (double sampleRate)
    {
        std::array<int, maxBands> bark {}, index {};
        index.fill (-1);
        bands = 0;
        for (int k = 0; k <= size / 2; ++k)
        {
            const double f = k * sampleRate / size;
            const double z = 13.0 * std::atan (0.00076 * f) + 3.5 * std::atan ((f / 7500.0) * (f / 7500.0));
            const int b = std::min ((int) z, maxBands - 1);
            if (index[(size_t) b] < 0) { index[(size_t) b] = bands; bark[(size_t) bands] = b; ++bands; }
            bandOfBin[(size_t) k] = index[(size_t) b];
        }
        for (int to = 0; to < bands; ++to)
        {
            isBass[(size_t) to] = bark[(size_t) to] < 2;
            for (int from = 0; from < bands; ++from)
            {
                // Masking falls 10 dB per Bark upwards and 25 dB per Bark downwards.
                const float d = (float) (bark[(size_t) to] - bark[(size_t) from]);
                const float fall = d > 0 ? 10.0f * d : -25.0f * d;
                spread[(size_t) to][(size_t) from] = std::pow (10.0f, -0.1f * (fall + marginDb));
            }
        }
    }

    std::array<float, maxBands> bandPower (const std::vector<float>& s) const
    {
        std::array<float, maxBands> power {};
        for (int k = 0; k <= size / 2; ++k)
        {
            const float re = s[(size_t) (2 * k)], im = s[(size_t) (2 * k + 1)];
            power[(size_t) bandOfBin[(size_t) k]] += re * re + im * im;
        }
        return power;
    }

    void processFrame (Channel& ch)
    {
        const auto& w = window[0];
        float peak = 0.0f, windowed = 0.0f;
        for (int i = 0; i < size; ++i)
        {
            const float x = ch.input[(size_t) ((position + i) & (size - 1))], v = x * w[(size_t) i];
            work[(size_t) i] = v;
            peak = std::max (peak, std::abs (x));
            windowed = std::max (windowed, std::abs (v));
        }
        // Most frames end here, before any transform. With oversampling, leave 1.4 dB
        // for peaks between samples; the limiter takes care of the rare higher ones.
        if (windowed <= limit * 0.7f || peak <= limit * (factorIndex > 0 ? 0.85f : 1.0f)) return;

        std::fill (work.begin() + size, work.begin() + 2 * size, 0.0f);
        fft[0]->performRealOnlyForwardTransform (work.data(), true);
        const int values = size + 2; // interleaved bins 0 .. size / 2
        std::copy_n (work.begin(), values, spectrum.begin());
        std::fill (error.begin(), error.end(), 0.0f);

        std::array<float, maxBands> allowed {};
        const auto power = bandPower (spectrum);
        for (int b = 0; b < bands; ++b)
        {
            for (int a = 0; a < bands; ++a) allowed[(size_t) b] += power[(size_t) a] * spread[(size_t) b][(size_t) a];
            if (isBass[(size_t) b]) allowed[(size_t) b] *= bassMargin;
        }

        const int factor = 1 << factorIndex, length = size * factor;
        const auto& wide = window[(size_t) factorIndex];
        const auto& transform = *fft[(size_t) factorIndex];
        const float up = (float) factor, down = 1.0f / (float) factor;

        for (int pass = 0; pass < iterations; ++pass)
        {
            for (int i = 0; i < values; ++i) work[(size_t) i] = (spectrum[(size_t) i] + error[(size_t) i]) * up;
            if (factor > 1) { work[(size_t) size] *= 0.5f; work[(size_t) size + 1] *= 0.5f; } // Nyquist bin is shared
            std::fill (work.begin() + values, work.begin() + 2 * length, 0.0f);
            transform.performRealOnlyInverseTransform (work.data());

            float worst = 0.0f;
            for (int i = 0; i < length; ++i)
            {
                const float edge = limit * wide[(size_t) i], v = work[(size_t) i];
                const float cut = std::min (std::max (v, -edge), edge) - v;
                work[(size_t) i] = cut;
                worst = std::max (worst, std::abs (cut));
            }
            if (worst < limit * 1.0e-3f) { if (pass == 0) return; break; } // done early: saves two transforms a pass
            std::fill (work.begin() + length, work.begin() + 2 * length, 0.0f);
            transform.performRealOnlyForwardTransform (work.data(), true);

            for (int i = 0; i < values; ++i) error[(size_t) i] += work[(size_t) i] * down;
            const auto found = bandPower (error);
            std::array<float, maxBands> keep {};
            for (int b = 0; b < bands; ++b)
                keep[(size_t) b] = found[(size_t) b] > allowed[(size_t) b]
                                       ? std::sqrt (allowed[(size_t) b] / found[(size_t) b]) : 1.0f;
            for (int k = 0; k <= size / 2; ++k)
            {
                const float g = keep[(size_t) bandOfBin[(size_t) k]];
                error[(size_t) (2 * k)] *= g;
                error[(size_t) (2 * k + 1)] *= g;
            }
        }

        std::copy_n (error.begin(), values, work.begin());
        std::fill (work.begin() + values, work.begin() + 2 * size, 0.0f);
        fft[0]->performRealOnlyInverseTransform (work.data());
        // Two square-root windows overlapped four times add up to 2.
        for (int i = 0; i < size; ++i)
            ch.added[(size_t) ((position + i) & (size - 1))] += work[(size_t) i] * w[(size_t) i] * 0.5f;
    }

    std::array<std::unique_ptr<juce::dsp::FFT>, 3> fft;
    std::array<std::vector<float>, 3> window;
    std::array<Channel, 2> channel;
    std::vector<float> work, spectrum, error;
    std::vector<int> bandOfBin;
    std::array<std::array<float, maxBands>, maxBands> spread {};
    std::array<bool, maxBands> isBass {};
    int order = 10, size = 1024, hop = 256, bands = 0, position = 0, factorIndex = 1;
    float limit = 1.0f, bassMargin = 0.16f;
};

} // namespace decrest
