#pragma once

#include <juce_dsp/juce_dsp.h>

#include <array>
#include <memory>
#include <vector>

namespace rc {

// Tonal balance (1/3-octave band energy, normalised to the signal's total energy so level
// differences don't matter) plus stereo width per frequency range, from mid/side FFTs.
class TonalAnalyser {
public:
    static constexpr int numBands = 31;  // ISO 1/3-octave, 20 Hz .. 20 kHz
    static constexpr int numWidthRanges = 3;  // low < 150 Hz, mid < 2.5 kHz, high
    static const std::array<float, numBands> bandCentres;

    void prepare(double sampleRate);
    void reset();
    void process(const float* left, const float* right, int numSamples);

    // Band levels in dB relative to the total (live = ~3 s average, average = since reset).
    bool hasData() const noexcept { return framesAnalysed > 0; }
    long getFramesAnalysed() const noexcept { return framesAnalysed; }
    std::array<float, numBands> liveBalance() const;
    std::array<float, numBands> averageBalance() const;
    // Side energy share per range, 0 (mono) .. 1 (all side); 0.5 = uncorrelated.
    std::array<float, numWidthRanges> liveWidth() const;
    std::array<float, numWidthRanges> averageWidth() const;

private:
    void analyseFrame();

    struct BandBins {
        int begin = 0, end = 0;
        float weight = 1.0f;
    };

    double sampleRate = 48000.0;
    int fftOrder = 14, fftSize = 1 << 14, hopSize = 1 << 13;
    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> window, midInput, sideInput, fftBuffer, midPower, sidePower;
    int inputFill = 0;

    std::array<BandBins, numBands> bands{};
    std::array<int, numWidthRanges + 1> widthEdges{};  // bin edges

    double liveAlpha = 0.1;
    std::array<double, numBands> livePower{}, sumPower{};
    std::array<double, numWidthRanges> liveMid{}, liveSide{}, sumMid{}, sumSide{};
    long framesAnalysed = 0;
};

// Correlation and overall width with a ~300 ms time constant, plus averages since reset.
class StereoMeter {
public:
    void prepare(double sampleRate);
    void reset();
    void process(const float* left, const float* right, int numSamples) noexcept;

    float correlation() const noexcept;
    float width() const noexcept;  // side energy share 0..1
    float averageCorrelation() const noexcept;
    float averageWidth() const noexcept;

private:
    double coeff = 0.9999;
    double ll = 0, rr = 0, lr = 0;
    double sumLL = 0, sumRR = 0, sumLR = 0;
};

}  // namespace rc
