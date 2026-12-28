#pragma once
// Decrest DSP engine: automatic crest factor reduction.
//
//   input -> programme analysis (loudest-section RMS and peak level)
//         -> automatic drive
//         -> PsychoClipper: cuts peaks where the music hides the distortion
//         -> PunchClipper: Punch mode only, takes the rest from the band that peaks
//         -> look-ahead, stereo-linked, true-peak limiter -> output
//
// The threshold is never set by the user: it is derived from the programme so
// that (peak - RMS) lands on the target crest factor. Because the reference is
// the loudest section, quiet sections keep their relative level.

#include "PsychoClipper.h"
#include "PunchClipper.h"
#include <atomic>
#include <cstdint>

namespace decrest
{

inline float dbToGain (float db) { return std::pow (10.0f, db * 0.05f); }
inline float gainToDb (float g)  { return g > 1.0e-6f ? 20.0f * std::log10 (g) : -120.0f; }
inline float powerToDb (double p) { return p > 1.0e-12 ? (float) (10.0 * std::log10 (p)) : -120.0f; }

struct Settings
{
    float targetCrestDb  = 9.0f;
    float ceilingDb      = -1.0f;
    int   oversampling   = 1;      // 0, 1, 2: off, 2x, 4x
    bool  punch          = false;  // false: Clean, for masters. true: Punch, for drums and buses
    bool  automatic      = true;   // limits the reduction so the master stays natural
    bool  lock           = false;  // freeze the learned programme levels
    bool  matchLoudness  = false;  // undo the loudness gain, for honest comparison
    bool  bypass         = false;
};

/** What the plug-in has learned about the programme. Saved with the session. */
struct Learned
{
    float rmsDb = -120.0f, peakDb = -120.0f, trimDb = 0.0f;
    float lossDb = 0.0f; // loudness removed by the peak reduction, not counting the drive
    bool valid() const { return rmsDb > -100.0f; }
};

struct Meters
{
    float crestInDb = 0, crestOutDb = 0, reductionDb = 0;
    float overDb = 0; // how far the learned peak is above the threshold
    bool active = false;
};

/** The last seconds of waveform, before and after. Written by the audio thread, read by the screen. */
class Scope
{
public:
    static constexpr int columns = 368, capacity = 512; // a power of two
    static constexpr double seconds = 2.0;
    struct Column { float preHigh = 0, preLow = 0, postHigh = 0, postLow = 0; };

    void push (const Column& c)
    {
        const auto n = count.load (std::memory_order_relaxed);
        auto& s = slots[n % capacity];
        s[0].store (c.preHigh, std::memory_order_relaxed);
        s[1].store (c.preLow, std::memory_order_relaxed);
        s[2].store (c.postHigh, std::memory_order_relaxed);
        s[3].store (c.postLow, std::memory_order_relaxed);
        count.store (n + 1, std::memory_order_release);
    }

    std::uint32_t getCount() const { return count.load (std::memory_order_acquire); }

    /** Column i of the `columns` that end at `end`, oldest first. Columns not yet written are zero. */
    Column get (std::uint32_t end, int i) const
    {
        const auto& s = slots[(end + (std::uint32_t) (capacity - columns + i)) % capacity];
        const auto read = [&s] (size_t k) { return s[k].load (std::memory_order_relaxed); };
        return { read (0), read (1), read (2), read (3) };
    }

private:
    std::array<std::array<std::atomic<float>, 4>, capacity> slots {};
    std::atomic<std::uint32_t> count { 0 };
};

/** Tells held bass notes (0..1). On those, distortion and fast gain changes are easy to hear. */
class SteadyBass
{
public:
    void prepare (double sampleRate)
    {
        blockLength = std::max (1, (int) std::lround (0.0125 * sampleRate));
        attack = (float) (1.0 - std::exp (-0.0125 / 0.03));
        const double w = 6.283185307179586 * 150.0 / sampleRate, alpha = std::sin (w) / std::sqrt (2.0);
        const double a0 = 1.0 + alpha;
        b0 = (float) ((1.0 - std::cos (w)) * 0.5 / a0);
        a1 = (float) (-2.0 * std::cos (w) / a0);
        a2 = (float) ((1.0 - alpha) / a0);
        reset();
    }

    void reset()
    {
        for (auto& s : state) s.fill (0.0f);
        all.fill (0.0); low.fill (0.0); peak.fill (0.0f);
        amount.fill (0.0f);
        slot = count = 0;
    }

    /** True at the end of a block, when the amounts have changed. */
    bool process (const float* x, int channels)
    {
        const auto s = (size_t) slot;
        for (int c = 0; c < channels; ++c)
        {
            auto& z = state[(size_t) c];
            const float in = x[c] * b0, y = in + z[0];
            z[0] = 2.0f * in - a1 * y + z[1];
            z[1] = in - a2 * y;
            all[s] += (double) x[c] * x[c];
            low[s] += (double) y * y;
            peak[s] = std::max (peak[s], std::abs (y));
        }
        if (++count < blockLength) return false;
        count = 0;

        double sumAll = 0, sumLow = 0;
        float least = peak[0], most = peak[0];
        for (size_t i = 0; i < blocks; ++i)
        {
            sumAll += all[i]; sumLow += low[i];
            least = std::min (least, peak[i]); most = std::max (most, peak[i]);
        }
        const auto ramp = [] (double v) { return (float) std::clamp ((v - 0.6) / 0.2, 0.0, 1.0); };
        const float now = sumAll > 1.0e-9 ? ramp (least / std::max (most, 1.0e-9f)) * ramp (sumLow / sumAll) : 0.0f;
        amount[2] = amount[1];
        amount[1] = amount[0];
        amount[0] = now > amount[0] ? amount[0] + (now - amount[0]) * attack : now;

        slot = (slot + 1) % (int) blocks;
        all[(size_t) slot] = low[(size_t) slot] = 0.0;
        peak[(size_t) slot] = 0.0f;
        return true;
    }

    void skip (int samples) { count = (int) (((long long) count + samples) % blockLength); }

    /** The clipper works about one block behind the input, the limiter about two. */
    float forClipper() const { return amount[1]; }
    float forLimiter() const { return amount[2]; }

private:
    static constexpr size_t blocks = 6;
    int blockLength = 600, count = 0, slot = 0;
    float attack = 0.3f, b0 = 0, a1 = 0, a2 = 0;
    std::array<std::array<float, 2>, 2> state {};
    std::array<double, blocks> all {}, low {};
    std::array<float, blocks> peak {};
    std::array<float, 3> amount {};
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
        const auto at = [size] (int i) { return (size_t) (i < size ? i : i - size); };
        while (count > 0 && items[at (head + count - 1)].value >= v) --count;
        items[at (head + count)] = { v, now };
        ++count;
        while (now - items[(size_t) head].time >= window) { head = (int) at (head + 1); --count; }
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
        lookahead = std::max (8, (int) std::lround (0.002 * sampleRate));
        blockLength = std::max (1, (int) std::lround (0.1 * sampleRate));
        columnLength = std::max (1, (int) std::lround (Scope::seconds * sampleRate / Scope::columns));
        clipper.prepare (sampleRate);
        punch.prepare (sampleRate);
        bass.prepare (sampleRate);
        for (auto& o : detector) o.setFactor (4, 1.0, 3.0); // it only measures: steep, so it also sees peaks above 16 kHz
        // Extra window samples cover the filter ringing around each peak.
        const int window = lookahead + 2 * guard + 1;
        minimum.prepare (window);
        heldMinimum.prepare (window + (int) std::lround (0.013 * sampleRate));
        box.assign ((size_t) lookahead + 1, 1.0f);
        for (auto& d : delay) d.assign ((size_t) (delayLength() + 1), 0.0f);
        for (auto& d : dryDelay) d.assign ((size_t) getLatency() + 1, 0.0f);
        driveDelay.assign ((size_t) getLatency() + 1, 1.0f);
        release   = coef (0.015);
        holdFade  = coef (0.006);
        driveDown = coef (0.03);
        driveUp   = coef (1.0);
        fade      = coef (0.01);
        matchCoef = coef (0.5);
        meterDecay = std::exp (-(float) (columnLength / (0.2 * sampleRate)));
        reset();
    }

    /** Clears audio state. Learned levels are kept, so a second pass starts right. */
    void reset()
    {
        updateTargets();
        drive = driveTarget;
        ceiling = ceilingTarget;
        match = settings.matchLoudness ? matchTarget : 1.0f;
        wet = settings.bypass ? 0.0f : 1.0f;

        punch.set (settings.punch, 1 << settings.oversampling);
        clearProcessing();
        filling = resting = false;
        for (auto& d : dryDelay) std::fill (d.begin(), d.end(), 0.0f);
        std::fill (driveDelay.begin(), driveDelay.end(), drive);
        dryPos = 0;
        silentFor = 0;
        blockIn = blockOut = 0; blockPeakIn = blockPeakOut = 0; blockCount = 0;
        column = {}; columnCount = 0;
        clearHistory();
        meters.crestInDb = meters.crestOutDb = meters.reductionDb = 0;
        meters.active = false;
    }

    /** The same in every mode, so switching never shifts the song. */
    int getLatency() const { return clipper.getLatency() + PunchClipper::latency + delayLength(); }

    void setSettings (const Settings& s)
    {
        settings = s;
        settings.oversampling = std::clamp (s.oversampling, 0, 2);
        punch.set (settings.punch, 1 << settings.oversampling);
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
    const Scope& getScope() const { return scope; }

    /** In-place. `right` may be null for mono. */
    void process (float* left, float* right, int numSamples)
    {
        float* ch[2] = { left, right };
        const int channels = right != nullptr ? 2 : 1;
        if (standBy (ch, channels, numSamples)) return;
        if (settings.bypass && wet <= 0.0f) { resting = true; filling = false; }
        else if (resting)
        {
            clearProcessing();
            resting = false;
            filling = true;
            fillLeft = getLatency() + (int) (0.02 * sampleRate);
        }

        for (int n = 0; n < numSamples; ++n)
        {
            drive += (driveTarget - drive) * (driveTarget < drive ? driveDown : driveUp);
            ceiling += (ceilingTarget - ceiling) * driveDown;

            double inPower = 0;
            float wetSample[2] {}, drySample[2] {};
            for (int c = 0; c < channels; ++c)
            {
                float x = ch[c][n];
                if (! std::isfinite (x)) x = 0;
                inPower += (double) x * x;
                blockPeakIn = std::max (blockPeakIn, std::abs (x));
                drySample[c] = x;
                wetSample[c] = x * drive;
            }

            // The oldest slot is the one to play now: read it after writing the new sample.
            const int next = dryPos + 1 == (int) driveDelay.size() ? 0 : dryPos + 1;
            for (int c = 0; c < channels; ++c)
            {
                auto& dry = dryDelay[(size_t) c];
                dry[(size_t) dryPos] = drySample[c];
                drySample[c] = dry[(size_t) next];
            }
            driveDelay[(size_t) dryPos] = drive;
            const float dryDrive = driveDelay[(size_t) next];
            dryPos = next;

            const float g = resting ? 1.0f : processWet (wetSample, channels);

            // In bypass the whole engine rests once the fade is over. Coming back, it
            // first fills up out of sight, then fades in.
            const float bypassTarget = settings.bypass || filling ? 0.0f : 1.0f;
            wet += (bypassTarget - wet) * fade;
            if (std::abs (wet - bypassTarget) < 1.0e-4f) wet = bypassTarget;
            if (filling && --fillLeft <= 0)
            {
                filling = false;
                clearHistory();
                blockIn = blockOut = 0; blockPeakIn = blockPeakOut = 0; blockCount = 0;
            }
            match += (matchTarget - match) * matchCoef;

            const float toScreen = 1.0f / ceiling;
            double outPower = 0;
            for (int c = 0; c < channels; ++c)
            {
                const float y = resting ? drySample[c] : std::clamp (wetSample[c] * g, -ceiling, ceiling);
                outPower += (double) y * y;
                blockPeakOut = std::max (blockPeakOut, std::abs (y));

                const float pre = drySample[c] * dryDrive * toScreen;
                const float post = pre + (y * toScreen - pre) * wet;
                column.preHigh = std::max (column.preHigh, pre);
                column.preLow = std::min (column.preLow, pre);
                column.postHigh = std::max (column.postHigh, post);
                column.postLow = std::min (column.postLow, post);

                const float out = y * match;
                ch[c][n] = wet <= 0.0f ? drySample[c] : wet >= 1.0f ? out : drySample[c] + (out - drySample[c]) * wet;
            }
            if (++columnCount == columnLength) endColumn();

            blockIn += inPower / channels;
            blockOut += outPower / channels;
            if (++blockCount == blockLength) endAnalysisBlock();
        }
    }

private:
    static constexpr int guard = 4, historyLength = 30; // 30 x 100 ms
    static constexpr int detectorDelay = Oversampler::latency / 2;
    int delayLength() const { return lookahead + detectorDelay + guard; }

    struct Block { double in = 0, out = 0; float peakIn = 0, peakOut = 0; };

    /** After a few seconds without signal everything inside has died away and the screen is flat.
        From then on nothing is computed, until the first block with sound, which is processed in full. */
    bool standBy (float* const* ch, int channels, int numSamples)
    {
        const float floor = settings.bypass ? 0.0f : 3.0e-7f; // -130 dB: 24-bit dither counts as silence
        for (int c = 0; c < channels; ++c)
            for (int n = 0; n < numSamples; ++n)
                if (! (std::abs (ch[c][n]) <= floor)) { silentFor = 0; return false; }

        const auto needed = (int) ((Scope::seconds + 0.5) * sampleRate) + getLatency();
        if (silentFor < needed) { silentFor += std::min (numSamples, needed); return false; }

        for (int c = 0; c < channels; ++c) std::fill_n (ch[c], numSamples, 0.0f);
        clipper.skip (numSamples);
        bass.skip (numSamples);
        blockCount = (int) (((long long) blockCount + numSamples) % blockLength);
        return true;
    }

    /** Empties the clippers and the limiter. The dry path is not touched. */
    void clearProcessing()
    {
        clipper.reset();
        punch.reset();
        bass.reset();
        for (auto& o : detector) o.reset();
        lastPoints = {};
        minimum.reset();
        heldMinimum.reset();
        std::fill (box.begin(), box.end(), 1.0f);
        boxSum = (double) box.size();
        for (auto& d : delay) std::fill (d.begin(), d.end(), 0.0f);
        boxPos = delayPos = 0;
        quietFor = 0;
        gain = 1.0f;
        hold = 0.0f;
    }

    /** Clippers and limiter for one sample per channel. Returns the limiter's gain, still to be applied. */
    float processWet (float* samples, int channels)
    {
        if (bass.process (samples, channels))
            bassAllowance = settings.punch ? dbToGain (-24.0f) : dbToGain (-2.0f * (8.0f + 6.0f * bass.forClipper()));
        clipper.setFrame (ceiling * 0.98f, settings.oversampling, bassAllowance);
        clipper.process (samples, channels);
        punch.process (samples, channels, ceiling * 1.122018f); // 1 dB above: the limiter does the rest
        return limit (samples, channels);
    }

    float coef (double seconds) const { return (float) (1.0 - std::exp (-1.0 / (seconds * sampleRate))); }

    /** Delays the samples by delayLength() and returns the gain that holds them under the ceiling. */
    float limit (float* samples, int channels)
    {
        const float threshold = ceiling * margin;
        const int size = (int) delay[0].size();
        float peak = 0;
        for (int c = 0; c < channels; ++c) peak = std::max (peak, std::abs (samples[c]));

        // Peaks between samples need the 4x filter, but only near samples that are
        // within 6 dB of the threshold. Elsewhere the filter is left out to save CPU.
        quietFor = peak > threshold * 0.5f ? 0 : std::min (quietFor + 1, Oversampler::tapsPerPhase + 1);
        const bool quiet = quietFor > Oversampler::tapsPerPhase;
        peak = 0;

        const int centre = delayPos >= detectorDelay ? delayPos - detectorDelay : delayPos - detectorDelay + size;
        const int next = delayPos + 1 == size ? 0 : delayPos + 1;
        for (int c = 0; c < channels; ++c)
        {
            auto& d = delay[(size_t) c];
            const float y = samples[c];
            d[(size_t) delayPos] = y;
            samples[c] = d[(size_t) next];
            if (quiet) { detector[(size_t) c].skip (y); lastPoints[(size_t) c] = {}; continue; }

            float between[4];
            detector[(size_t) c].upsample (y, between);
            peak = std::max (peak, std::abs (d[(size_t) centre]));
            // The top of a peak can lie between two of the 4 points, by up to 0.7 dB at the
            // very top of the band. A parabola through three points finds it for almost nothing.
            auto& last = lastPoints[(size_t) c];
            for (float v : between)
            {
                const float a = std::abs (last[0]), b = std::abs (last[1]), d2 = std::abs (v);
                peak = std::max (peak, d2);
                if (b > threshold * 0.8f && b >= a && b >= d2)
                {
                    const float bend = 2.0f * b - a - d2, slope = d2 - a;
                    if (bend > 0.0f) peak = std::max (peak, b + slope * slope / (8.0f * bend));
                }
                last = { last[1], v };
            }
        }
        delayPos = next;

        // Falls at once, recovers in 15 ms, so the music around a peak is hardly touched.
        // On a held bass note the gain is kept down between its half waves instead.
        const float needed = peak > threshold ? threshold / peak : 1.0f;
        const float lowest = minimum.process (needed), lowestHeld = heldMinimum.process (needed);
        hold += ((settings.punch ? 0.0f : bass.forLimiter()) - hold) * holdFade;
        const float held = lowest + (lowestHeld - lowest) * hold;
        gain = held < gain ? held : gain + (held - gain) * release;

        boxSum += (double) gain - box[(size_t) boxPos];
        box[(size_t) boxPos] = gain;
        boxPos = boxPos + 1 == (int) box.size() ? 0 : boxPos + 1;
        return std::min (1.0f, (float) (boxSum / (double) box.size()));
    }

    void endColumn()
    {
        const float before = std::max (column.preHigh, -column.preLow), after = std::max (column.postHigh, -column.postLow);
        const float cut = before > 0.1f && after > 0.0f ? std::max (0.0f, gainToDb (before / after)) : 0.0f;
        meters.reductionDb = std::max (cut, meters.reductionDb * meterDecay);
        scope.push (column);
        column = {};
        columnCount = 0;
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

        if (! settings.lock && ! resting && ! filling && historyFill >= 4)
        {
            const float rmsNow = std::max (inDb, powerToDb (momentary) - 3.0f);
            const float peakNow = gainToDb (peakIn);
            if (! learned.valid())
                learned = { rmsNow, peakNow, 0.0f, 0.0f };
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

                // Learned here so that Lock freezes the Match gain as well.
                if (rmsNow > learned.rmsDb - 3.0f)
                {
                    const float lossNow = std::clamp (powerToDb (out) - inDb - gainToDb (drive), -12.0f, 0.0f);
                    learned.lossDb += (lossNow - learned.lossDb) * 0.05f;
                }
            }
        }
        updateTargets();
    }

    void updateTargets()
    {
        driveTarget = 1.0f;
        meters.overDb = 0.0f;
        reductionCapped = false;
        ceilingTarget = dbToGain (settings.ceilingDb);
        if (learned.valid())
        {
            const float maxReduction = settings.automatic ? 6.0f : 18.0f;
            const float wanted = learned.rmsDb - learned.trimDb + settings.targetCrestDb;
            const float threshold = std::min (std::max (wanted, learned.peakDb - maxReduction), learned.peakDb);
            reductionCapped = wanted < learned.peakDb - maxReduction;
            meters.overDb = learned.peakDb - threshold;
            // With nothing to cut, stay just below the clipper, so the signal passes untouched.
            const float room = 0.25f * std::max (0.0f, 1.0f - meters.overDb);
            driveTarget = dbToGain (std::clamp (settings.ceilingDb - threshold - room, -24.0f, 24.0f));
        }
        // Room for the peaks between samples that the detector misses. Strong gain changes make new ones.
        margin = dbToGain (-0.15f - 0.01f * std::max (0.0f, meters.overDb - 6.0f));
        matchTarget = settings.matchLoudness ? dbToGain (std::clamp (-gainToDb (driveTarget) - learned.lossDb, -30.0f, 0.0f)) : 1.0f;
    }

    Settings settings;
    Learned learned;
    Meters meters;
    Scope scope;
    double sampleRate = 48000;
    int lookahead = 96, blockLength = 4800, columnLength = 261;

    PsychoClipper clipper;
    PunchClipper punch;
    SteadyBass bass;
    std::array<Oversampler, 2> detector;
    std::array<std::array<float, 2>, 2> lastPoints {};
    SlidingMin minimum, heldMinimum;
    std::vector<float> box { 1.0f }, driveDelay;
    std::array<std::vector<float>, 2> delay, dryDelay;
    double boxSum = 1;
    int boxPos = 0, delayPos = 0, dryPos = 0, quietFor = 0, silentFor = 0, fillLeft = 0;
    bool resting = false, filling = false; // resting: bypassed, nothing is computed
    float gain = 1, hold = 0, margin = 0.98288f, bassAllowance = 0.158f;
    float release = 0, holdFade = 0, driveDown = 0, driveUp = 0, fade = 0, matchCoef = 0, meterDecay = 0.97f;
    float drive = 1, driveTarget = 1, ceiling = 0.891f, ceilingTarget = 0.891f, match = 1, matchTarget = 1, wet = 1;

    Scope::Column column;
    int columnCount = 0;
    double blockIn = 0, blockOut = 0;
    float blockPeakIn = 0, blockPeakOut = 0;
    int blockCount = 0;
    bool reductionCapped = false;
    std::array<Block, historyLength> history;
    int historyPos = 0, historyFill = 0;
};

} // namespace decrest
