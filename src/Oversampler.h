#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace decrest
{

/** Written in four lanes so the compiler can use SIMD without relaxing the maths. */
inline float dotProduct (const float* a, const float* b, int n)
{
    float lane[4] {};
    int i = 0;
    for (; i + 4 <= n; i += 4)
        for (int k = 0; k < 4; ++k) lane[k] += a[i + k] * b[i + k];
    float sum = (lane[0] + lane[1]) + (lane[2] + lane[3]);
    for (; i < n; ++i) sum += a[i] * b[i];
    return sum;
}

/** Linear-phase polyphase oversampler, 2x or 4x, one channel. */
class Oversampler
{
public:
    static constexpr int tapsPerPhase = 32, maxFactor = 4, maxTaps = maxFactor * tapsPerPhase + 1;
    static constexpr int latency = tapsPerPhase; // up + down, in base-rate samples, for either factor

    Oversampler() { setFactor (4); }

    /** bandEdge: end of the audible band as a share of half the sample rate. 1 hides no peak, but lets a little aliasing in.
        beta: shape of the window. Lower is steeper, with less rejection. */
    void setFactor (int newFactor, double bandEdge = 0.92, double beta = 8.0)
    {
        factor = std::clamp (newFactor, 1, maxFactor);
        numTaps = factor * tapsPerPhase + 1;
        const double pi = 3.14159265358979323846, cutoff = bandEdge / factor;
        const int mid = numTaps / 2;
        double sum = 0;
        h.fill (0.0f);
        for (int i = 0; i < numTaps; ++i)
        {
            const double x = i - mid;
            const double sinc = i == mid ? cutoff : std::sin (pi * cutoff * x) / (pi * x);
            const double r = x / (mid + 1.0);
            h[(size_t) i] = (float) (sinc * bessel (beta * std::sqrt (1.0 - r * r)) / bessel (beta));
            sum += h[(size_t) i];
        }
        for (auto& v : h) v = (float) (v / sum);
        for (int p = 0; p < factor; ++p)
        {
            phase[(size_t) p].fill (0.0f);
            for (int k = 0, t = p; t < numTaps; ++k, t += factor)
                phase[(size_t) p][(size_t) k] = h[(size_t) t] * (float) factor;
        }
        reset();
    }

    void reset() { up.fill (0); down.fill (0); upPos = downPos = 0; silentFor = tapsPerPhase + 1; }

    /** Remembers a sample without working out what lies around it. */
    void skip (float in)
    {
        upPos = upPos == 0 ? upLength - 1 : upPos - 1;
        up[(size_t) upPos] = up[(size_t) (upPos + upLength)] = in;
    }

    void upsample (float in, float* out)
    {
        skip (in);
        for (int p = 0; p < factor; ++p)
            out[p] = dotProduct (phase[(size_t) p].data(), up.data() + upPos, p == 0 ? upLength : upLength - 1);
    }

    float downsample (const float* in)
    {
        // The kept output is aligned with the first of the group.
        bool silent = true;
        for (int p = 0; p < factor; ++p) silent = silent && in[p] == 0.0f;
        if (! silent) silentFor = 0;
        else if (silentFor > tapsPerPhase) return 0.0f; // the filter is empty: nothing to work out
        else ++silentFor;

        float result = 0;
        for (int p = 0; p < factor; ++p)
        {
            downPos = downPos == 0 ? numTaps - 1 : downPos - 1;
            down[(size_t) downPos] = down[(size_t) (downPos + numTaps)] = in[p];
            if (p == 0) result = dotProduct (h.data(), down.data() + downPos, numTaps);
        }
        return result;
    }

private:
    static constexpr int upLength = tapsPerPhase + 1;

    static double bessel (double x)
    {
        double s = 1, term = 1;
        for (int k = 1; k < 40; ++k) { term *= (x / (2 * k)) * (x / (2 * k)); s += term; }
        return s;
    }

    int factor = 4, numTaps = maxTaps, upPos = 0, downPos = 0, silentFor = tapsPerPhase + 1;
    std::array<float, maxTaps> h {};
    std::array<std::array<float, upLength>, maxFactor> phase {};
    std::array<float, 2 * upLength> up {};
    std::array<float, 2 * maxTaps> down {};
};

} // namespace decrest
