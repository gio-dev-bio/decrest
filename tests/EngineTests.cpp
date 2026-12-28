// Offline checks of the DSP engine on synthetic programme material.
#include "../src/DecrestEngine.h"
#include <cstdio>
#include <limits>
#include <random>
#include <string>

using namespace decrest;
using Buffer = std::vector<float>;
struct Stereo { Buffer l, r; };

static int failures = 0;
static void check (bool ok, const std::string& what)
{
    std::printf ("%s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (! ok) ++failures;
}
static std::string num (double v) { char b[32]; std::snprintf (b, sizeof b, "%.2f", v); return b; }

/** White noise. Unless rawNoise, it ends at 20 kHz, as converters and sample libraries leave it. */
struct Noise
{
    Noise (double sr, bool rawNoise) : raw (rawNoise)
    {
        const double pi = 3.14159265358979323846, cutoff = std::min (20000.0, 0.45 * sr) / sr;
        for (int k = 0; k < taps; ++k)
        {
            const double d = k - taps / 2;
            h[(size_t) k] = (d == 0 ? 2 * cutoff : std::sin (2 * pi * cutoff * d) / (pi * d)) * (0.5 + 0.5 * std::cos (2 * pi * d / (taps + 1)));
        }
    }
    double next()
    {
        const double x = white (rng);
        if (raw) return x;
        past[(size_t) pos] = x;
        double y = 0;
        for (int k = 0; k < taps; ++k) y += h[(size_t) k] * past[(size_t) ((pos + taps - k) % taps)];
        pos = (pos + 1) % taps;
        return y;
    }
    static constexpr int taps = 63;
    bool raw;
    int pos = 0;
    std::array<double, taps> h {}, past {};
    std::mt19937 rng { 7 };
    std::uniform_real_distribution<double> white { -1, 1 };
};

/** Kick, snare, hats, bass and a detuned pad, 120 bpm. Gain in dB per section. */
static Stereo makeMusic (double sr, double seconds, double gainDb, double introSeconds = 0, bool rawNoise = false)
{
    const int n = (int) (sr * seconds);
    Stereo s { Buffer ((size_t) n), Buffer ((size_t) n) };
    Noise noise (sr, rawNoise);
    const double tau = 6.283185307179586;
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr, kt = std::fmod (t, 0.5), st = std::fmod (t + 0.5, 1.0), ht = std::fmod (t, 0.125);
        const double kick = 0.9 * std::exp (-kt * 14) * std::sin (tau * (50 * kt + 4.5 * (1 - std::exp (-kt * 35))));
        const double snare = 0.65 * std::exp (-st * 22) * (0.6 * noise.next() + 0.5 * std::sin (tau * 190 * st));
        const double hat = 0.18 * std::exp (-ht * 70) * noise.next();
        const double bass = 0.12 * std::sin (tau * 55 * t) + 0.05 * std::sin (tau * 110 * t);
        double padL = 0, padR = 0;
        for (double f : { 220.0, 277.2, 329.6, 440.0 })
        {
            padL += 0.02 * std::sin (tau * f * t);
            padR += 0.02 * std::sin (tau * f * 1.003 * t);
        }
        const double g = std::pow (10, (gainDb - (t < introSeconds ? 12 : 0)) / 20);
        s.l[(size_t) i] = (float) (g * (kick + snare + hat + bass + padL));
        s.r[(size_t) i] = (float) (g * (kick + snare - hat + bass + padR));
    }
    return s;
}

static void run (Engine& e, Stereo& s, int block = 512)
{
    const int n = (int) s.l.size();
    for (int i = 0; i < n; i += block)
        e.process (s.l.data() + i, s.r.data() + i, std::min (block, n - i));
}

struct Level { double rms, peak; double crest() const { return peak - rms; } };
static Level measure (const Stereo& s, double sr, double from, double to)
{
    double sum = 0, peak = 0;
    const size_t a = (size_t) (from * sr), b = (size_t) (to * sr);
    for (size_t i = a; i < b; ++i)
    {
        sum += (double) s.l[i] * s.l[i] + (double) s.r[i] * s.r[i];
        peak = std::max ({ peak, (double) std::abs (s.l[i]), (double) std::abs (s.r[i]) });
    }
    return { 10 * std::log10 (sum / (2.0 * (double) (b - a))), 20 * std::log10 (peak) };
}

/** 8x windowed-sinc interpolation, independent of the engine's own filter. */
static double truePeakDb (const Buffer& x)
{
    const double pi = 3.14159265358979323846;
    double peak = 0;
    for (int p = 0; p < 8; ++p)
    {
        double h[48];
        for (int k = 0; k < 48; ++k)
        {
            const double d = k - 23 - p / 8.0;
            h[k] = (d == 0 ? 1 : std::sin (pi * d) / (pi * d)) * (0.5 + 0.5 * std::cos (pi * d / 24.5));
        }
        for (size_t i = 0; i + 48 < x.size(); ++i)
        {
            double y = 0;
            for (int k = 0; k < 48; ++k) y += h[k] * x[i + (size_t) k];
            peak = std::max (peak, std::abs (y));
        }
    }
    return 20 * std::log10 (peak);
}

static void testCrest (double sr)
{
    {
        const auto dry = makeMusic (sr, 30, -6);
        const auto in = measure (dry, sr, 22, 30);
        struct Case { bool automatic, punch; int oversampling; float target = 9.0f; };
        for (const auto& [automatic, punch, oversampling, target] : { Case { true, false, 1 }, Case { false, false, 1 }, Case { true, false, 0 },
                                                              Case { true, true, 1 }, Case { true, true, 2 }, Case { false, true, 0 }, Case { false, true, 1, 6.0f } })
        {
            Engine e; e.prepare (sr);
            Settings st; st.automatic = automatic; st.punch = punch; st.oversampling = oversampling; st.targetCrestDb = target; e.setSettings (st);
            auto wet = dry;
            run (e, wet);
            const auto out = measure (wet, sr, 22, 30);
            const double tp = std::max (truePeakDb (wet.l), truePeakDb (wet.r));
            const std::string tag = num (sr / 1000) + "k " + (automatic ? "auto   " : "manual ") + (punch ? "punch " : "clean ")
                                  + std::to_string (1 << oversampling) + "x " + num (target);
            std::printf ("      %s crest %.2f -> %.2f dB, rms %.2f -> %.2f, true peak %.2f\n",
                         tag.c_str(), in.crest(), out.crest(), in.rms, out.rms, tp);
            // Automatic mode caps the peak reduction at 6 dB. Limiting costs RMS too, so
            // the crest falls by less than that on drum-heavy material like this.
            if (automatic) check (in.crest() - out.crest() > 3 && in.crest() - out.crest() < 6.5, tag + " crest falls by 3 to 6.5 dB");
            else           check (std::abs (out.crest() - target) < (target < 8 ? 2.0 : 0.75), tag + " crest reaches the target");
            check (out.peak <= -0.99, tag + " sample peak under the ceiling");
            check (tp < -0.95, tag + " true peak under the ceiling");
        }

        // Worst case: noise at full strength up to half the sample rate, pushed as hard as it goes.
        Engine e; e.prepare (sr);
        Settings st; st.automatic = false; st.punch = true; st.oversampling = 1; st.targetCrestDb = 6.0f; e.setSettings (st);
        auto wet = makeMusic (sr, 30, -6, 0, true);
        run (e, wet);
        const double tp = std::max (truePeakDb (wet.l), truePeakDb (wet.r));
        check (tp < -0.95, num (sr / 1000) + "k raw white noise stays under the ceiling (" + num (tp) + ")");
    }

}

static void testBehaviour()
{
    const double sr = 48000;
    {
        // Changing mode or oversampling must not move the song in time, nor click.
        Engine e; e.prepare (sr);
        const int latency = e.getLatency(), n = (int) sr * 12;
        Stereo s { Buffer ((size_t) n), Buffer ((size_t) n) };
        for (int i = 0; i < n; ++i) s.l[(size_t) i] = s.r[(size_t) i] = 0.25f * (float) std::sin (6.283185307179586 * 100.0 * i / sr);
        bool same = true;
        for (int i = 0, k = 0; i < n; i += 12000, ++k)
        {
            Settings st; st.punch = k % 2 == 1; st.oversampling = k % 3; e.setSettings (st);
            e.process (s.l.data() + i, s.r.data() + i, 12000);
            same = same && e.getLatency() == latency;
        }
        double jump = 0, peak = 0;
        for (int i = n / 2; i + 1 < n; ++i)
        {
            jump = std::max (jump, (double) std::abs (s.l[(size_t) i + 1] - s.l[(size_t) i]));
            peak = std::max (peak, (double) std::abs (s.l[(size_t) i]));
        }
        check (same, "latency is the same in every mode");
        check (jump < 1.1 * peak * 6.283185307179586 * 100.0 / sr, "switching modes does not click");
    }
    {
        // Input level must not matter: there is no threshold to set.
        double crest[2]; int k = 0;
        for (double g : { -18.0, 0.0 })
        {
            Engine e; e.prepare (sr);
            auto s = makeMusic (sr, 16, g); run (e, s);
            crest[k++] = measure (s, sr, 8, 16).crest();
        }
        check (std::abs (crest[0] - crest[1]) < 0.3, "same result for quiet and hot input (" + num (crest[0]) + " / " + num (crest[1]) + ")");
    }
    {
        // Second pass: intro stays quieter than the main section.
        Engine e; e.prepare (sr);
        auto first = makeMusic (sr, 20, -6, 8), second = first, third = first;
        const auto dry = first;
        run (e, first); 
        Settings st; st.lock = true; e.setSettings (st);
        e.reset(); run (e, second);
        e.reset(); run (e, third, 77);
        const double before = measure (dry, sr, 12, 20).rms - measure (dry, sr, 1, 7).rms;
        const double after = measure (second, sr, 12, 20).rms - measure (second, sr, 1, 7).rms;
        check (after > before - 4 && after < before + 0.5, "intro/chorus contrast kept: " + num (before) + " -> " + num (after) + " dB");
        double diff = 0;
        for (size_t i = 0; i < second.l.size(); ++i) diff = std::max (diff, (double) std::abs (second.l[i] - third.l[i]));
        check (diff < 1e-4, "locked render repeats, any block size (max diff " + std::to_string (diff) + ")");
    }
    {
        // Standby in a pause: silent, wakes in time, and does not depend on the block size.
        Engine e; e.prepare (sr);
        auto s = makeMusic (sr, 20, -6);
        run (e, s);
        Settings st; st.lock = true; e.setSettings (st);
        auto first = makeMusic (sr, 14, -6);
        for (size_t i = (size_t) (4 * sr); i < (size_t) (10 * sr); ++i) first.l[i] = first.r[i] = 0.0f;
        auto second = first;
        e.reset(); run (e, first);
        e.reset(); run (e, second, 77);
        double pause = 0, diff = 0;
        for (size_t i = (size_t) (5 * sr); i < (size_t) (10 * sr); ++i) pause = std::max (pause, (double) std::abs (first.l[i]));
        for (size_t i = 0; i < first.l.size(); ++i) diff = std::max (diff, (double) std::abs (first.l[i] - second.l[i]));
        check (pause < 1e-6, "standby is silent");
        check (measure (first, sr, 11, 14).rms > -30, "standby wakes when the music returns");
        check (diff < 1e-4, "a pause renders the same at any block size (max diff " + std::to_string (diff) + ")");
    }
    {
        // Low-crest material is only scaled: residual after gain matching is tiny.
        Engine e; e.prepare (sr);
        const int n = (int) sr * 12, lat = e.getLatency();
        Stereo s { Buffer ((size_t) n), Buffer ((size_t) n) };
        for (int i = 0; i < n; ++i) s.l[(size_t) i] = s.r[(size_t) i] = 0.25f * (float) std::sin (6.283185307179586 * 1000.0 * i / sr);
        const auto dry = s; run (e, s);
        double xy = 0, xx = 0, err = 0, yy = 0;
        for (int i = n - 48000; i < n; ++i) { const double x = dry.l[(size_t) (i - lat)], y = s.l[(size_t) i]; xy += x * y; xx += x * x; }
        for (int i = n - 48000; i < n; ++i) { const double x = dry.l[(size_t) (i - lat)], y = s.l[(size_t) i]; err += (y - x * xy / xx) * (y - x * xy / xx); yy += y * y; }
        const double residual = 10 * std::log10 (err / yy);
        check (residual < -70, "1 kHz sine passes clean at the reported latency (residual " + num (residual) + " dB)");
    }
    {
        Engine e; e.prepare (sr);
        Settings st; st.bypass = true; e.setSettings (st); e.reset();
        auto s = makeMusic (sr, 4, -6); const auto dry = s; run (e, s);
        const size_t lat = (size_t) e.getLatency(); bool same = true;
        for (size_t i = lat; i < s.l.size(); ++i) same = same && s.l[i] == dry.l[i - lat];
        check (same, "bypass is bit-identical, delayed by the reported latency");

        // The engine rests in bypass. Coming back must not leave a hole or a jump in level.
        st.bypass = false; e.setSettings (st);
        auto back = makeMusic (sr, 8, -6); run (e, back);
        double quietest = 0;
        for (double t = 0.05; t < 0.5; t += 0.05) quietest = std::min (quietest, measure (back, sr, t, t + 0.05).rms - measure (dry, sr, t - (double) lat / sr, t + 0.05 - (double) lat / sr).rms);
        check (quietest > -3.0, "coming back from bypass leaves no gap (" + num (quietest) + " dB)");
    }
    {
        Engine e; e.prepare (sr);
        Settings st; st.matchLoudness = true; e.setSettings (st);
        auto s = makeMusic (sr, 20, -6); const auto dry = s; run (e, s);
        const double d = measure (s, sr, 12, 20).rms - measure (dry, sr, 12, 20).rms;
        check (std::abs (d) < 0.5, "match mode keeps loudness (" + num (d) + " dB)");
    }
    {
        Engine e; e.prepare (sr);
        Buffer x (96000, 0.0f);
        x[10] = std::numeric_limits<float>::quiet_NaN(); x[20] = std::numeric_limits<float>::infinity(); x[30] = 50.0f;
        e.process (x.data(), nullptr, (int) x.size());
        bool finite = true; for (float v : x) finite = finite && std::isfinite (v);
        check (finite && x.back() == 0.0f, "mono, silence, NaN and overs are handled");
        check (! e.getLearned().valid(), "silence teaches nothing");
    }
}

/** No argument runs everything; a sample rate or "behaviour" runs one group. */
int main (int argc, char** argv)
{
    const std::string only = argc > 1 ? argv[1] : "";
    for (int sr : { 44100, 48000, 96000, 192000 })
        if (only.empty() || only == std::to_string (sr)) testCrest (sr);
    if (only.empty() || only == "behaviour") testBehaviour();

    std::printf (failures ? "\n%d FAILED\n" : "\nall passed\n", failures);
    return failures ? 1 : 0;
}
