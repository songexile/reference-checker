#pragma once

#include <array>
#include <cstdint>
#include <limits>
#include <vector>

namespace rc {

inline constexpr float kNegInf = -std::numeric_limits<float>::infinity();

struct Biquad {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1 = 0, z2 = 0;

    inline double process(double x) noexcept {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
    void reset() noexcept { z1 = z2 = 0; }
};

// Inter-sample peak detection by polyphase oversampling (ITU-R BS.1770-4 Annex 2):
// 4x below 96 kHz, 2x below 192 kHz, none above.
class TruePeakDetector {
public:
    void prepare(double sampleRate);
    void reset();
    float process(float x, int channel) noexcept;  // returns the peak (linear) of this sample's oversampled points

private:
    int factor = 4;
    int taps = 12;
    std::vector<float> coeffs;                 // [phase][tap]
    std::array<std::vector<float>, 2> history;  // doubled circular buffers
    std::array<int, 2> pos{};
};

// 0.1 LU histogram for gated loudness measurements (integrated loudness, loudness range).
class LoudnessHistogram {
public:
    void add(double loudness, double power) noexcept;
    void clear() noexcept;
    float gatedLoudness(double relativeGateLU) const noexcept;  // integrated: gate -10 LU
    float loudnessRange() const noexcept;                         // EBU Tech 3342

private:
    static constexpr double minDb = -70.0, step = 0.1;
    static constexpr int numBins = 800;  // -70 .. +10
    std::array<std::uint32_t, numBins> counts{};
    std::array<double, numBins> powers{};
    std::uint64_t total = 0;
    double totalPower = 0;

    static int binFor(double db) noexcept;
};

// EBU R128 / ITU-R BS.1770-4 loudness meter for a stereo signal.
class LoudnessMeter {
public:
    void prepare(double sampleRate);
    void reset();  // clears everything, including integrated loudness, LRA and true-peak max
    void process(const float* left, const float* right, int numSamples) noexcept;

    float momentary() const noexcept { return momentaryLufs; }
    float shortTerm() const noexcept { return shortTermLufs; }
    float integrated() const noexcept { return integratedLufs; }
    float loudnessRange() const noexcept { return lraLu; }
    float truePeakMax() const noexcept { return truePeakMaxDb; }

    static float powerToLufs(double meanSquare) noexcept;

private:
    void finishBlock() noexcept;

    double sampleRate = 48000.0;
    std::array<Biquad, 2> shelf, highPass;
    int blockLength = 4800, blockPos = 0;
    double blockAccum = 0;
    float blockPeak = 0;

    std::array<double, 30> blockPowers{};  // last 3 s of 100 ms block powers
    int ringPos = 0, blocksFilled = 0;

    LoudnessHistogram integratedHist, rangeHist;
    TruePeakDetector truePeak;

    float momentaryLufs = kNegInf, shortTermLufs = kNegInf, integratedLufs = kNegInf;
    float lraLu = 0.0f, truePeakMaxDb = kNegInf;
};

}  // namespace rc
