#include "TonalAnalyser.h"

#include <algorithm>
#include <cmath>

namespace rc {

const std::array<float, TonalAnalyser::numBands> TonalAnalyser::bandCentres{
    20.f,   25.f,   31.5f,  40.f,   50.f,   63.f,   80.f,   100.f,  125.f,   160.f,   200.f,
    250.f,  315.f,  400.f,  500.f,  630.f,  800.f,  1000.f, 1250.f, 1600.f,  2000.f,  2500.f,
    3150.f, 4000.f, 5000.f, 6300.f, 8000.f, 10000.f, 12500.f, 16000.f, 20000.f};

namespace {
constexpr double kSilencePower = 1e-9;  // per-bin-sum threshold below which a frame is ignored
constexpr double kLiveSeconds = 0.25;   // time constant of the live tonal curve and range widths
constexpr double kStereoSeconds = 0.15; // time constant of live correlation and width

float toDb(double power, double total) {
    return (power > 0 && total > 0) ? static_cast<float>(10.0 * std::log10(power / total)) : -100.0f;
}
}  // namespace

// ============================================================ TonalAnalyser

void TonalAnalyser::prepare(double sr) {
    sampleRate = sr;
    // ~0.34 s frames regardless of sample rate, so low bands get enough resolution.
    fftOrder = 14 + std::max(0, static_cast<int>(std::ceil(std::log2(sampleRate / 48000.0) - 0.01)));
    fftSize = 1 << fftOrder;
    // 87.5% overlap: ~23 updates/s at any sample rate, so the display moves smoothly.
    hopSize = fftSize / 8;
    fft = std::make_unique<juce::dsp::FFT>(fftOrder);

    window.resize(static_cast<size_t>(fftSize));
    juce::dsp::WindowingFunction<float>::fillWindowingTables(window.data(), static_cast<size_t>(fftSize),
                                                             juce::dsp::WindowingFunction<float>::hann, false);
    midInput.assign(static_cast<size_t>(fftSize), 0.0f);
    sideInput.assign(static_cast<size_t>(fftSize), 0.0f);
    fftBuffer.assign(static_cast<size_t>(fftSize * 2), 0.0f);
    midPower.assign(static_cast<size_t>(fftSize / 2 + 1), 0.0f);
    sidePower.assign(static_cast<size_t>(fftSize / 2 + 1), 0.0f);

    const double binWidth = sampleRate / fftSize;
    const int maxBin = fftSize / 2;
    for (int b = 0; b < numBands; ++b) {
        const double lo = bandCentres[static_cast<size_t>(b)] * std::pow(2.0, -1.0 / 6.0);
        const double hi = std::min(bandCentres[static_cast<size_t>(b)] * std::pow(2.0, 1.0 / 6.0), sampleRate / 2.0);
        auto& band = bands[static_cast<size_t>(b)];
        band.begin = std::clamp(static_cast<int>(std::ceil(lo / binWidth)), 1, maxBin);
        band.end = std::clamp(static_cast<int>(std::ceil(hi / binWidth)), 1, maxBin + 1);
        band.weight = 1.0f;
        if (band.end <= band.begin) {
            // Narrower than one bin: use the nearest bin, scaled by the band's share of it.
            band.begin = std::clamp(static_cast<int>(std::lround(bandCentres[static_cast<size_t>(b)] / binWidth)), 1, maxBin);
            band.end = band.begin + 1;
            band.weight = static_cast<float>(std::max(0.0, hi - lo) / binWidth);
        }
    }

    const double edgesHz[] = {20.0, 150.0, 2500.0, std::min(20000.0, sampleRate / 2.0)};
    for (int i = 0; i <= numWidthRanges; ++i)
        widthEdges[static_cast<size_t>(i)] = std::clamp(static_cast<int>(std::lround(edgesHz[i] / binWidth)), 1, maxBin + 1);

    const double hopSeconds = hopSize / sampleRate;
    // Live curve follows the music closely: the 0.34 s FFT frame already smooths it, so only a
    // short extra average is needed. (The old 3 s average lagged the music by over 2 s.)
    liveAlpha = 1.0 - std::exp(-hopSeconds / kLiveSeconds);
    reset();
}

void TonalAnalyser::reset() {
    std::fill(midInput.begin(), midInput.end(), 0.0f);
    std::fill(sideInput.begin(), sideInput.end(), 0.0f);
    inputFill = 0;
    livePower.fill(0);
    sumPower.fill(0);
    liveMid.fill(0);
    liveSide.fill(0);
    sumMid.fill(0);
    sumSide.fill(0);
    framesAnalysed = 0;
}

void TonalAnalyser::process(const float* left, const float* right, int numSamples) {
    int i = 0;
    while (i < numSamples) {
        const int n = std::min(numSamples - i, fftSize - inputFill);
        for (int k = 0; k < n; ++k) {
            midInput[static_cast<size_t>(inputFill + k)] = 0.5f * (left[i + k] + right[i + k]);
            sideInput[static_cast<size_t>(inputFill + k)] = 0.5f * (left[i + k] - right[i + k]);
        }
        inputFill += n;
        i += n;
        if (inputFill == fftSize) {
            analyseFrame();
            std::copy(midInput.begin() + hopSize, midInput.end(), midInput.begin());
            std::copy(sideInput.begin() + hopSize, sideInput.end(), sideInput.begin());
            inputFill = fftSize - hopSize;
        }
    }
}

void TonalAnalyser::analyseFrame() {
    const int numBins = fftSize / 2 + 1;

    auto spectrum = [&](const std::vector<float>& input, std::vector<float>& out) {
        std::fill(fftBuffer.begin(), fftBuffer.end(), 0.0f);
        for (int k = 0; k < fftSize; ++k)
            fftBuffer[static_cast<size_t>(k)] = input[static_cast<size_t>(k)] * window[static_cast<size_t>(k)];
        fft->performFrequencyOnlyForwardTransform(fftBuffer.data(), true);
        for (int k = 0; k < numBins; ++k) {
            const float m = fftBuffer[static_cast<size_t>(k)];
            out[static_cast<size_t>(k)] = m * m;
        }
    };
    spectrum(midInput, midPower);
    spectrum(sideInput, sidePower);

    std::array<double, numBands> frameBands{};
    double frameTotal = 0;
    for (int b = 0; b < numBands; ++b) {
        const auto& band = bands[static_cast<size_t>(b)];
        double p = 0;
        for (int k = band.begin; k < band.end && k < numBins; ++k)
            p += midPower[static_cast<size_t>(k)] + sidePower[static_cast<size_t>(k)];
        frameBands[static_cast<size_t>(b)] = p * band.weight;
        frameTotal += frameBands[static_cast<size_t>(b)];
    }

    // Normalise by the FFT size so the silence threshold is independent of it.
    if (frameTotal / (static_cast<double>(fftSize) * fftSize) < kSilencePower) return;

    for (int b = 0; b < numBands; ++b) {
        const auto idx = static_cast<size_t>(b);
        livePower[idx] = framesAnalysed == 0 ? frameBands[idx] : livePower[idx] + liveAlpha * (frameBands[idx] - livePower[idx]);
        sumPower[idx] += frameBands[idx];
    }

    for (int r = 0; r < numWidthRanges; ++r) {
        double m = 0, s = 0;
        for (int k = widthEdges[static_cast<size_t>(r)]; k < widthEdges[static_cast<size_t>(r + 1)] && k < numBins; ++k) {
            m += midPower[static_cast<size_t>(k)];
            s += sidePower[static_cast<size_t>(k)];
        }
        const auto idx = static_cast<size_t>(r);
        if (framesAnalysed == 0) {
            liveMid[idx] = m;
            liveSide[idx] = s;
        } else {
            liveMid[idx] += liveAlpha * (m - liveMid[idx]);
            liveSide[idx] += liveAlpha * (s - liveSide[idx]);
        }
        sumMid[idx] += m;
        sumSide[idx] += s;
    }
    ++framesAnalysed;
}

std::array<float, TonalAnalyser::numBands> TonalAnalyser::liveBalance() const {
    std::array<float, numBands> out{};
    double total = 0;
    for (auto p : livePower) total += p;
    for (int b = 0; b < numBands; ++b) out[static_cast<size_t>(b)] = toDb(livePower[static_cast<size_t>(b)], total);
    return out;
}

std::array<float, TonalAnalyser::numBands> TonalAnalyser::averageBalance() const {
    std::array<float, numBands> out{};
    double total = 0;
    for (auto p : sumPower) total += p;
    for (int b = 0; b < numBands; ++b) out[static_cast<size_t>(b)] = toDb(sumPower[static_cast<size_t>(b)], total);
    return out;
}

std::array<float, TonalAnalyser::numWidthRanges> TonalAnalyser::liveWidth() const {
    std::array<float, numWidthRanges> out{};
    for (size_t r = 0; r < out.size(); ++r) {
        const double t = liveMid[r] + liveSide[r];
        out[r] = t > 0 ? static_cast<float>(liveSide[r] / t) : 0.0f;
    }
    return out;
}

std::array<float, TonalAnalyser::numWidthRanges> TonalAnalyser::averageWidth() const {
    std::array<float, numWidthRanges> out{};
    for (size_t r = 0; r < out.size(); ++r) {
        const double t = sumMid[r] + sumSide[r];
        out[r] = t > 0 ? static_cast<float>(sumSide[r] / t) : 0.0f;
    }
    return out;
}

// ============================================================ StereoMeter

void StereoMeter::prepare(double sampleRate) {
    coeff = std::exp(-1.0 / (kStereoSeconds * sampleRate));
    reset();
}

void StereoMeter::reset() { ll = rr = lr = sumLL = sumRR = sumLR = 0; }

void StereoMeter::process(const float* left, const float* right, int numSamples) noexcept {
    const double a = 1.0 - coeff;
    for (int i = 0; i < numSamples; ++i) {
        const double l = left[i], r = right[i];
        ll += a * (l * l - ll);
        rr += a * (r * r - rr);
        lr += a * (l * r - lr);
        sumLL += l * l;
        sumRR += r * r;
        sumLR += l * r;
    }
}

namespace {
float corr(double ll, double rr, double lr) {
    const double d = std::sqrt(ll * rr);
    return d > 1e-12 ? static_cast<float>(std::clamp(lr / d, -1.0, 1.0)) : 0.0f;
}
// Side share: S^2 / (M^2 + S^2) with M=(L+R)/2, S=(L-R)/2.
float sideShare(double ll, double rr, double lr) {
    const double m = ll + rr + 2 * lr, s = ll + rr - 2 * lr, t = m + s;
    return t > 1e-12 ? static_cast<float>(std::clamp(s / t, 0.0, 1.0)) : 0.0f;
}
}  // namespace

float StereoMeter::correlation() const noexcept { return corr(ll, rr, lr); }
float StereoMeter::width() const noexcept { return sideShare(ll, rr, lr); }
float StereoMeter::averageCorrelation() const noexcept { return corr(sumLL, sumRR, sumLR); }
float StereoMeter::averageWidth() const noexcept { return sideShare(sumLL, sumRR, sumLR); }

}  // namespace rc
