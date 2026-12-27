#pragma once
// Decrest DSP engine: automatic crest factor reduction. Plain C++17, no JUCE.
//
//   input -> programme analysis (loudest-section RMS and peak level)
//         -> automatic drive -> 4x oversampled soft clipper
//         -> look-ahead stereo-linked limiter (true-peak aware) -> output
//
// The threshold is never set by the user: it is derived from the programme so
// that (peak - RMS) lands on the target crest factor. Because the reference is
// the loudest section, quiet sections keep their relative level.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace decrest
{

inline float dbToGain (float db) { return std::pow (10.0f, db * 0.05f); }
inline float gainToDb (float g)  { return g > 1.0e-6f ? 20.0f * std::log10 (g) : -120.0f; }
inline float powerToDb (double p) { return p > 1.0e-12 ? (float) (10.0 * std::log10 (p)) : -120.0f; }

struct Settings
{
    float targetCrestDb  = 9.0f;
    float ceilingDb      = -1.0f;
    bool  automatic      = true;   // limits the reduction so the master stays natural
    bool  lock           = false;  // freeze the learned programme levels
    bool  matchLoudness  = false;  // undo the loudness gain, for honest comparison
    bool  bypass         = false;
};

/** What the plug-in has learned about the programme. Saved with the session. */
struct Learned
{
    float rmsDb = -120.0f, peakDb = -120.0f, trimDb = 0.0f;
    bool valid() const { return rmsDb > -100.0f; }
};

struct Meters
{
    float crestInDb = 0, crestOutDb = 0, reductionDb = 0, driveDb = 0;
    bool active = false;
};

/** 4x linear-phase polyphase oversampler, one channel. */
class Oversampler4
{
public:
    static constexpr int factor = 4, tapsPerPhase = 32, numTaps = factor * tapsPerPhase + 1;
    static constexpr int latency = tapsPerPhase; // up + down, in base-rate samples

    Oversampler4()
    {
        const double pi = 3.14159265358979323846, cutoff = 0.92 / factor;
        const int mid = numTaps / 2;
        double sum = 0;
        for (int i = 0; i < numTaps; ++i)
        {
            const double x = i - mid;
            const double sinc = i == mid ? cutoff : std::sin (pi * cutoff * x) / (pi * x);
            const double r = x / (mid + 1.0);
            h[(size_t) i] = (float) (sinc * bessel (8.0 * std::sqrt (1.0 - r * r)) / bessel (8.0));
            sum += h[(size_t) i];
        }
        for (auto& v : h) v = (float) (v / sum);
        reset();
    }

    void reset() { up.fill (0); down.fill (0); upPos = downPos = 0; }

    void upsample (float in, float* out)
    {
        constexpr int n = tapsPerPhase + 1;
        upPos = (upPos + n - 1) % n;
        up[(size_t) upPos] = up[(size_t) (upPos + n)] = in;
        const float* x = up.data() + upPos;
        for (int p = 0; p < factor; ++p)
        {
            float acc = 0;
            for (int k = 0, t = p; t < numTaps; ++k, t += factor) acc += h[(size_t) t] * x[k];
            out[p] = acc * (float) factor;
        }
    }

    float downsample (const float* in)
    {
        // The kept output is aligned with the first of the four samples.
        float result = 0;
        for (int p = 0; p < factor; ++p)
        {
            downPos = (downPos + numTaps - 1) % numTaps;
            down[(size_t) downPos] = down[(size_t) (downPos + numTaps)] = in[p];
            if (p == 0)
            {
                const float* x = down.data() + downPos;
                for (int t = 0; t < numTaps; ++t) result += h[(size_t) t] * x[t];
            }
        }
        return result;
    }

private:
    static double bessel (double x)
    {
        double s = 1, term = 1;
        for (int k = 1; k < 40; ++k) { term *= (x / (2 * k)) * (x / (2 * k)); s += term; }
        return s;
    }

    std::array<float, numTaps> h {};
    std::array<float, 2 * (tapsPerPhase + 1)> up {};
    std::array<float, 2 * numTaps> down {};
    int upPos = 0, downPos = 0;
};

/** Sliding-window minimum in amortised constant time. */
class SlidingMin
{
public:
    void prepare (int windowLength) { window = windowLength; items.assign ((size_t) window + 1, {}); reset(); }
    void reset() { head = count = 0; now = 0; }

    float process (float v)
    {
        const int size = (int) items.size();
        while (count > 0 && items[(size_t) ((head + count - 1) % size)].value >= v) --count;
        items[(size_t) ((head + count) % size)] = { v, now };
        ++count;
        while (now - items[(size_t) head].time >= window) { head = (head + 1) % size; --count; }
        ++now;
        return items[(size_t) head].value;
    }

private:
    struct Item { float value = 1; long long time = 0; };
    std::vector<Item> items;
    int window = 1, head = 0, count = 0;
    long long now = 0;
};

class Engine
{
public:
    void prepare (double newSampleRate)
    {
        sampleRate = newSampleRate;
        lookahead = std::max (8, (int) std::lround (0.004 * sampleRate));
        blockLength = std::max (1, (int) std::lround (0.1 * sampleRate));
        // Extra window samples cover the filter ringing around each peak.
        minimum.prepare (lookahead + 2 * guard + 1);
        box.assign ((size_t) lookahead + 1, 1.0f);
        for (auto& d : delay) d.assign ((size_t) (delayLength() + 1), 0.0f);
        for (auto& d : dryDelay) d.assign ((size_t) getLatency() + 1, 0.0f);
        fastRelease = coef (0.05);
        slowRelease = coef (0.35);
        slowAttack  = coef (0.08);
        driveDown = coef (0.03);
        driveUp   = coef (1.0);
        fade      = coef (0.01);
        matchCoef = coef (0.5);
        meterDecay = 1.0f - coef (0.2);
        reset();
    }

    /** Clears audio state. Learned levels are kept, so a second pass starts right. */
    void reset()
    {
        for (auto& o : oversampler) o.reset();
        for (auto& o : detector) o.reset();
        minimum.reset();
        std::fill (box.begin(), box.end(), 1.0f);
        boxSum = (double) box.size();
        for (auto& d : delay) std::fill (d.begin(), d.end(), 0.0f);
        for (auto& d : dryDelay) std::fill (d.begin(), d.end(), 0.0f);
        boxPos = delayPos = dryPos = 0;
        fastGain = slowGain = 1.0f;
        blockIn = blockOut = 0; blockPeakIn = blockPeakOut = 0; blockCount = 0;
        clearHistory();
        updateTargets();
        drive = driveTarget;
        match = 1.0f;
        wet = settings.bypass ? 0.0f : 1.0f;
        meters = {};
        limiterMeter = clipMeter = 0;
    }

    int getLatency() const { return Oversampler4::latency + delayLength(); }

    void setSettings (const Settings& s)
    {
        settings = s;
        updateTargets();
    }

    Learned getLearned() const { return learned; }

    void setLearned (const Learned& l)
    {
        learned = l;
        clearHistory();
        updateTargets();
        drive = driveTarget;
    }

    Meters getMeters() const { return meters; }

    /** In-place. `right` may be null for mono. */
    void process (float* left, float* right, int numSamples)
    {
        float* ch[2] = { left, right };
        const int channels = right != nullptr ? 2 : 1;
        const float ceiling = dbToGain (settings.ceilingDb);

        for (int n = 0; n < numSamples; ++n)
        {
            double inPower = 0;
            float peak = 0, clipRatio = 1;
            float wetSample[2] = {}, drySample[2] = {};

            drive += (driveTarget - drive) * (driveTarget < drive ? driveDown : driveUp);

            for (int c = 0; c < channels; ++c)
            {
                float x = ch[c][n];
                if (! std::isfinite (x)) x = 0;

                inPower += (double) x * x;
                blockPeakIn = std::max (blockPeakIn, std::abs (x));

                auto& dry = dryDelay[(size_t) c];
                dry[(size_t) dryPos] = x;
                drySample[c] = dry[(size_t) ((dryPos + 1) % (int) dry.size())];

                float os[4];
                oversampler[(size_t) c].upsample (x * drive, os);
                for (auto& v : os)
                {
                    const float before = std::abs (v);
                    v = softClip (v, ceiling);
                    if (before > ceiling) clipRatio = std::max (clipRatio, before / std::abs (v));
                }
                const float y = oversampler[(size_t) c].downsample (os);

                auto& d = delay[(size_t) c];
                const int size = (int) d.size();
                d[(size_t) delayPos] = y;

                // Inter-sample peaks of the clipped signal, plus the sample itself.
                detector[(size_t) c].upsample (y, os);
                peak = std::max (peak, std::abs (d[(size_t) ((delayPos + size - detectorDelay) % size)]));
                for (float v : os) peak = std::max (peak, std::abs (v));
                wetSample[c] = d[(size_t) ((delayPos + 1) % size)];
            }
            dryPos = (dryPos + 1) % (int) dryDelay[0].size();
            delayPos = (delayPos + 1) % (int) delay[0].size();

            const float g = limiterGain (peak, ceiling * margin);
            const float bypassTarget = settings.bypass ? 0.0f : 1.0f;
            wet += (bypassTarget - wet) * fade;
            if (std::abs (wet - bypassTarget) < 1.0e-4f) wet = bypassTarget;
            match += (matchTarget - match) * matchCoef;

            limiterMeter = std::max (limiterMeter * meterDecay, -gainToDb (g));
            clipMeter = std::max (clipMeter * meterDecay, gainToDb (clipRatio));

            double outPower = 0;
            for (int c = 0; c < channels; ++c)
            {
                float y = std::clamp (wetSample[c] * g, -ceiling, ceiling);
                outPower += (double) y * y;
                blockPeakOut = std::max (blockPeakOut, std::abs (y));
                y *= match;
                ch[c][n] = wet <= 0.0f ? drySample[c] : wet >= 1.0f ? y : drySample[c] + (y - drySample[c]) * wet;
            }

            blockIn += inPower / channels;
            blockOut += outPower / channels;
            if (++blockCount == blockLength) endAnalysisBlock();
        }
        meters.reductionDb = limiterMeter + clipMeter;
        meters.driveDb = gainToDb (drive);
    }

private:
    static constexpr int guard = 4, historyLength = 30; // 30 x 100 ms
    static constexpr int detectorDelay = Oversampler4::latency / 2;
    static constexpr float margin = 0.955f; // 0.4 dB for peaks the 4x detector misses
    int delayLength() const { return lookahead + detectorDelay + guard; }

    struct Block { double in = 0, out = 0; float peakIn = 0, peakOut = 0; };

    float coef (double seconds) const { return (float) (1.0 - std::exp (-1.0 / (seconds * sampleRate))); }

    /** Transparent up to the knee, then a parabola that flattens at clipLimit. */
    float softClip (float x, float ceiling) const
    {
        const float limit = ceiling * clipLimit;
        const float a = std::abs (x);
        const float knee = limit * 0.8f;
        if (a <= knee) return x;
        const float span = limit - knee;                    // slope 1 at knee, 0 at knee + 2 span
        const float u = std::min (a - knee, 2.0f * span);
        const float y = knee + u - u * u / (4.0f * span);
        return x < 0 ? -y : y;
    }

    float limiterGain (float peak, float ceiling)
    {
        const float needed = peak > ceiling ? ceiling / peak : 1.0f;
        const float held = minimum.process (needed);

        // Programme-dependent release: short peaks recover quickly, sustained
        // reduction recovers slowly, which avoids pumping.
        fastGain = held < fastGain ? held : fastGain + (held - fastGain) * fastRelease;
        slowGain += (held - slowGain) * (held < slowGain ? slowAttack : slowRelease);
        const float env = std::min (fastGain, std::max (slowGain, held));

        boxSum += (double) env - box[(size_t) boxPos];
        box[(size_t) boxPos] = env;
        boxPos = (boxPos + 1) % (int) box.size();
        return std::min (1.0f, (float) (boxSum / (double) box.size()));
    }

    void clearHistory() { history.fill ({}); historyPos = 0; historyFill = 0; }

    void endAnalysisBlock()
    {
        Block b;
        b.in = blockIn / blockLength;
        b.out = blockOut / blockLength;
        b.peakIn = blockPeakIn;
        b.peakOut = blockPeakOut;
        blockIn = blockOut = 0; blockPeakIn = blockPeakOut = 0; blockCount = 0;

        if (powerToDb (b.in) < -60.0f) { meters.active = false; return; } // silence teaches nothing

        history[(size_t) historyPos] = b;
        historyPos = (historyPos + 1) % historyLength;
        historyFill = std::min (historyFill + 1, historyLength);

        double in = 0, out = 0, momentary = 0;
        float peakIn = 0, peakOut = 0;
        for (int i = 0; i < historyFill; ++i)
        {
            const auto& h = history[(size_t) ((historyPos + historyLength - 1 - i) % historyLength)];
            in += h.in; out += h.out;
            peakIn = std::max (peakIn, h.peakIn);
            peakOut = std::max (peakOut, h.peakOut);
            if (i < 4) momentary += h.in;
        }
        in /= historyFill; out /= historyFill;
        momentary /= std::min (historyFill, 4);

        const float inDb = powerToDb (in);
        meters.active = true;
        meters.crestInDb = gainToDb (peakIn) - inDb;
        meters.crestOutDb = gainToDb (peakOut) - powerToDb (out);
        measuredGainDb = powerToDb (out) - inDb;

        if (! settings.lock && historyFill >= 4)
        {
            const float rmsNow = std::max (inDb, powerToDb (momentary) - 3.0f);
            const float peakNow = gainToDb (peakIn);
            if (! learned.valid())
                learned = { rmsNow, peakNow, 0.0f };
            else
            {
                // Rise with the loudest section, forget it over about a minute.
                learned.rmsDb  += (rmsNow  - learned.rmsDb)  * (rmsNow  > learned.rmsDb  ? 0.4f : 0.0017f);
                learned.peakDb += (peakNow - learned.peakDb) * (peakNow > learned.peakDb ? 0.7f : 0.0017f);

                // Limiting also removes some RMS, so trim the threshold until the
                // measured output crest lands on the target. Loud sections only,
                // and not while the reduction limit is what sets the threshold.
                const float error = meters.crestOutDb - settings.targetCrestDb;
                if (rmsNow > learned.rmsDb - 3.0f && ! (reductionCapped && error > 0))
                    learned.trimDb = std::clamp (learned.trimDb + 0.02f * error, 0.0f, 10.0f);
            }
        }
        updateTargets();
    }

    void updateTargets()
    {
        driveTarget = 1.0f;
        clipLimit = 2.0f;
        if (learned.valid())
        {
            const float maxReduction = settings.automatic ? 8.0f : 18.0f;
            const float wanted = learned.rmsDb - learned.trimDb + settings.targetCrestDb;
            const float threshold = std::min (std::max (wanted, learned.peakDb - maxReduction), learned.peakDb);
            reductionCapped = wanted < learned.peakDb - maxReduction;
            const float over = learned.peakDb - threshold;
            driveTarget = dbToGain (std::clamp (settings.ceilingDb - threshold, -24.0f, 24.0f));
            // The clipper shaves up to 2.5 dB off the tallest transients and the
            // limiter does the rest. Its knee moves out of reach as `over` nears 0.
            const float clipDb = std::min (0.4f * over, 2.5f);
            clipLimit = dbToGain (over - clipDb + std::max (4.0f - over, 0.0f));
        }
        matchTarget = settings.matchLoudness ? dbToGain (std::clamp (-measuredGainDb, -30.0f, 0.0f)) : 1.0f;
    }

    Settings settings;
    Learned learned;
    Meters meters;
    double sampleRate = 48000;
    int lookahead = 192, blockLength = 4800;

    std::array<Oversampler4, 2> oversampler, detector;
    SlidingMin minimum;
    std::vector<float> box { 1.0f };
    double boxSum = 1;
    std::array<std::vector<float>, 2> delay, dryDelay;
    int boxPos = 0, delayPos = 0, dryPos = 0;
    float fastGain = 1, slowGain = 1;
    float fastRelease = 0, slowRelease = 0, slowAttack = 0, driveDown = 0, driveUp = 0, fade = 0, matchCoef = 0;
    float drive = 1, driveTarget = 1, match = 1, matchTarget = 1, wet = 1;
    float clipLimit = 2, measuredGainDb = 0;
    float limiterMeter = 0, clipMeter = 0, meterDecay = 0.9999f;

    double blockIn = 0, blockOut = 0;
    float blockPeakIn = 0, blockPeakOut = 0;
    int blockCount = 0;
    bool reductionCapped = false;
    std::array<Block, historyLength> history;
    int historyPos = 0, historyFill = 0;
};

} // namespace decrest
