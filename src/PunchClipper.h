#pragma once
// The extra stage of Punch mode: a multiband clipper that acts only where the
// sum is over the limit, and takes the excess from the bands that make the peak,
// largest first. A kick over the limit gives way; the voice on top of it does not.

#include "Oversampler.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace decrest
{

class PunchClipper
{
public:
    static constexpr int latency = Oversampler::latency; // the same at every setting

    void prepare (double newSampleRate) { sampleRate = newSampleRate; fade = (float) (1.0 - std::exp (-1.0 / (0.01 * sampleRate))); reset(); }

    void reset()
    {
        for (auto& d : dry) d.fill (0.0f);
        position = 0;
        filled = on ? 3 * latency : 0; // everything is silent, so it can be heard at once
        mix = on ? 1.0f : 0.0f;
        setFactor (wantedFactor);
    }

    void set (bool shouldBeOn, int factor) { on = shouldBeOn; wantedFactor = factor; }

    void process (float* samples, int channels, float limit)
    {
        // A new factor is taken up only while the stage is faded out, so nothing clicks.
        if (factorInUse != wantedFactor && mix <= 0.0f) setFactor (wantedFactor);
        const bool wanted = on && factorInUse == wantedFactor;
        if (! wanted && mix <= 0.0f) filled = 0;
        if (wanted && filled == 0) clearFilters();
        if (wanted && filled < 3 * latency) ++filled; // let the filters fill before they are heard
        const float target = wanted && filled == 3 * latency ? 1.0f : 0.0f;
        mix += (target - mix) * fade;
        if (std::abs (target - mix) < 1.0e-3f) mix = target;

        // Only what the clipper takes away goes through the filters, so the signal
        // itself stays untouched, and nothing is computed while nothing is cut.
        float cut[2] {};
        if (mix > 0.0f || filled > 0) findCut (samples, cut, channels, limit);
        for (int c = 0; c < channels; ++c)
        {
            const auto p = (size_t) position;
            if (factorInUse == 1) std::swap (cut[c], cutDelay[(size_t) c][p]);
            std::swap (samples[c], dry[(size_t) c][p]);
            samples[c] += cut[c] * mix;
        }
        position = (position + 1) % latency;
    }

private:
    static constexpr int bands = 4;

    void setFactor (int factor)
    {
        factorInUse = factor;
        for (auto& o : oversampler) o.setFactor (factor);
        constexpr double crossover[bands - 1] = { 120.0, 600.0, 4000.0 };
        for (int b = 0; b < bands - 1; ++b)
        {
            const double t = std::tan (3.14159265358979323846 * crossover[b] / (sampleRate * factor));
            gain[(size_t) b] = (float) (t / (1.0 + t));
        }
        clearFilters();
    }

    void clearFilters()
    {
        for (auto& o : oversampler) o.reset();
        for (auto& c : low) c.fill (0.0f);
        for (auto& d : cutDelay) d.fill (0.0f);
    }

    /** First-order split. Each band is the input minus the ones below it, so they always add back exactly. */
    void split (float x, int c, float* out)
    {
        for (int b = 0; b < bands - 1; ++b)
        {
            float& s = low[(size_t) c][(size_t) b];
            const float v = (x - s) * gain[(size_t) b], y = v + s;
            s = y + v;
            out[b] = y;
            x -= y;
        }
        out[bands - 1] = x;
    }

    static void share (const float* part, float sum, float limit, float* g)
    {
        const float peak = std::abs (sum);
        if (peak <= limit) return;
        const float sign = sum > 0 ? 1.0f : -1.0f;
        float against = 0.0f;                  // bands that already pull the other way
        std::array<float, bands> with {};
        for (int b = 0; b < bands; ++b)
        {
            const float v = part[b] * sign;
            with[(size_t) b] = std::max (v, 0.0f);
            against += std::min (v, 0.0f);
        }
        auto sorted = with;
        std::sort (sorted.begin(), sorted.end());
        float left = limit - against, level = 0.0f;
        for (int b = 0; b < bands; ++b)
        {
            level = left / (float) (bands - b);
            if (sorted[(size_t) b] >= level) break;
            left -= sorted[(size_t) b];
        }
        for (int b = 0; b < bands; ++b)
            if (with[(size_t) b] > level) g[b] = std::min (g[b], level / with[(size_t) b]);
    }

    void findCut (const float* in, float* out, int channels, float limit)
    {
        float os[2][4] {};
        for (int c = 0; c < channels; ++c)
        {
            if (factorInUse == 1) os[c][0] = in[c];
            else oversampler[(size_t) c].upsample (in[c], os[c]);
        }
        for (int i = 0; i < factorInUse; ++i)
        {
            float part[2][bands], g[bands];
            std::fill_n (g, bands, 1.0f);
            for (int c = 0; c < channels; ++c)
            {
                split (os[c][i], c, part[c]);
                share (part[c], os[c][i], limit, g); // one gain for both sides keeps the stereo image
            }
            for (int c = 0; c < channels; ++c)
            {
                os[c][i] = 0.0f;
                for (int b = 0; b < bands; ++b) os[c][i] += part[c][b] * (g[b] - 1.0f); // exactly 0 when nothing is cut
            }
        }
        for (int c = 0; c < channels; ++c)
            out[c] = factorInUse == 1 ? os[c][0] : oversampler[(size_t) c].downsample (os[c]);
    }

    double sampleRate = 48000;
    bool on = false;
    int factorInUse = 2, wantedFactor = 2, position = 0, filled = 0;
    float mix = 0.0f, fade = 0.002f;
    std::array<Oversampler, 2> oversampler;
    std::array<std::array<float, bands - 1>, 2> low {};
    std::array<float, bands - 1> gain {};
    std::array<std::array<float, latency>, 2> dry {}, cutDelay {};
};

} // namespace decrest
