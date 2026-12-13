// Checks the meters against EBU Tech 3341/3342-style test signals.
#include "dsp/Analyser.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <vector>

namespace {

constexpr double kPi = 3.14159265358979323846;
int failures = 0;

void check(const char* name, double value, double expected, double tolerance) {
    const bool ok = std::isfinite(value) ? std::abs(value - expected) <= tolerance : false;
    std::printf("%s %-46s got %8.2f  expected %8.2f +/- %.2f\n", ok ? "PASS" : "FAIL", name, value, expected, tolerance);
    if (!ok) ++failures;
}

void checkTrue(const char* name, bool ok) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++failures;
}

struct Segment {
    double seconds, dbfs, hz;
};

// Feeds stereo sine segments (same in both channels) to a loudness meter in 512-sample blocks.
rc::LoudnessMeter runSine(double sr, const std::vector<Segment>& segments, double phase = 0.0) {
    rc::LoudnessMeter meter;
    meter.prepare(sr);
    std::vector<float> l(512), r(512);
    long n = 0;
    for (const auto& s : segments) {
        const long total = static_cast<long>(s.seconds * sr);
        const double amp = std::pow(10.0, s.dbfs / 20.0);
        for (long done = 0; done < total;) {
            const int block = static_cast<int>(std::min<long>(512, total - done));
            for (int i = 0; i < block; ++i, ++n) l[i] = r[i] = static_cast<float>(amp * std::sin(2 * kPi * s.hz * n / sr + phase));
            meter.process(l.data(), r.data(), block);
            done += block;
        }
    }
    return meter;
}

}  // namespace

int main() {
    for (double sr : {44100.0, 48000.0, 96000.0}) {
        std::printf("\n--- %.0f Hz ---\n", sr);
        auto m = runSine(sr, {{20.0, -23.0, 1000.0}});
        check("3341 #1: 1 kHz -23 dBFS integrated", m.integrated(), -23.0, 0.1);
        check("3341 #1: momentary", m.momentary(), -23.0, 0.1);
        check("3341 #1: short-term", m.shortTerm(), -23.0, 0.1);

        m = runSine(sr, {{10.0, -36.0, 1000.0}, {60.0, -23.0, 1000.0}, {10.0, -36.0, 1000.0}});
        check("3341 #3: relative gate (-36/-23/-36)", m.integrated(), -23.0, 0.1);

        m = runSine(sr, {{10.0, -72.0, 1000.0}, {10.0, -36.0, 1000.0}, {60.0, -23.0, 1000.0},
                         {10.0, -36.0, 1000.0}, {10.0, -72.0, 1000.0}});
        check("3341 #4: absolute + relative gate", m.integrated(), -23.0, 0.1);

        m = runSine(sr, {{20.0, -20.0, 1000.0}, {20.0, -30.0, 1000.0}});
        check("3342 #1: LRA 10 LU", m.loudnessRange(), 10.0, 1.0);

        m = runSine(sr, {{20.0, -20.0, 1000.0}, {20.0, -15.0, 1000.0}});
        check("3342 #2: LRA 5 LU", m.loudnessRange(), 5.0, 1.0);

        // Sine at fs/4 sampled 45 degrees off its peaks: sample peak -3 dB, true peak 0 dBTP.
        m = runSine(sr, {{2.0, 0.0, sr / 4.0}}, kPi / 4.0);
        if (sr < 96000.0) check("true peak: fs/4 at 45 deg phase (0 dBTP)", m.truePeakMax(), 0.0, 0.6);

        m = runSine(sr, {{2.0, -6.0, 997.0}});
        check("true peak: 997 Hz -6 dBFS", m.truePeakMax(), -6.0, 0.2);
    }

    std::printf("\n--- silence ---\n");
    {
        rc::LoudnessMeter m;
        m.prepare(48000.0);
        std::vector<float> z(48000, 0.0f);
        m.process(z.data(), z.data(), 48000);
        checkTrue("silence: integrated is -inf", !std::isfinite(m.integrated()));
    }

    std::printf("\n--- stereo ---\n");
    {
        const double sr = 48000.0;
        std::vector<float> l(48000), r(48000), inv(48000);
        for (int i = 0; i < 48000; ++i) {
            l[i] = static_cast<float>(0.5 * std::sin(2 * kPi * 440.0 * i / sr));
            inv[i] = -l[i];
            r[i] = static_cast<float>(0.5 * std::sin(2 * kPi * 777.0 * i / sr));
        }
        rc::StereoMeter s;
        s.prepare(sr);
        s.process(l.data(), l.data(), 48000);
        check("mono: correlation", s.correlation(), 1.0, 0.01);
        check("mono: width", s.width(), 0.0, 0.01);
        s.reset();
        s.process(l.data(), inv.data(), 48000);
        check("out of phase: correlation", s.correlation(), -1.0, 0.01);
        check("out of phase: width", s.width(), 1.0, 0.01);
        s.reset();
        s.process(l.data(), r.data(), 48000);
        check("uncorrelated: correlation", s.correlation(), 0.0, 0.1);
        check("uncorrelated: width", s.width(), 0.5, 0.05);
    }

    std::printf("\n--- tonal balance ---\n");
    {
        const double sr = 48000.0;
        rc::TonalAnalyser t;
        t.prepare(sr);
        std::vector<float> l(48000 * 3);
        for (size_t i = 0; i < l.size(); ++i) l[i] = static_cast<float>(0.3 * std::sin(2 * kPi * 1000.0 * i / sr));
        t.process(l.data(), l.data(), static_cast<int>(l.size()));
        const auto bands = t.averageBalance();
        check("1 kHz sine: 1k band holds the energy", bands[17], 0.0, 0.5);
        check("1 kHz sine: 100 Hz band is far below", bands[7] < -40.0f ? -50.0 : bands[7], -50.0, 0.01);
        check("mono sine: low-mid-high width", t.averageWidth()[1], 0.0, 0.01);
    }

    std::printf("\n%s (%d failure%s)\n", failures ? "FAILED" : "ALL PASSED", failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
