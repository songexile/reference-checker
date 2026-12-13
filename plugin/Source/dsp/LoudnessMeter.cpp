#include "LoudnessMeter.h"

#include <algorithm>
#include <cmath>

namespace rc {

namespace {
constexpr double kPi = 3.14159265358979323846;

double besselI0(double x) {
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 50; ++k) {
        term *= (x / (2.0 * k)) * (x / (2.0 * k));
        sum += term;
        if (term < 1e-12 * sum) break;
    }
    return sum;
}
}  // namespace

// ============================================================ TruePeakDetector

void TruePeakDetector::prepare(double sampleRate) {
    factor = sampleRate < 96000.0 ? 4 : (sampleRate < 192000.0 ? 2 : 1);
    taps = 12;
    const int length = factor * taps;
    coeffs.assign(static_cast<size_t>(length), 0.0f);

    if (factor > 1) {
        const double cutoff = 0.5 / factor;  // original Nyquist, relative to the oversampled rate
        const double centre = (length - 1) / 2.0;
        const double beta = 7.0;
        std::vector<double> h(static_cast<size_t>(length));
        for (int n = 0; n < length; ++n) {
            const double t = n - centre;
            const double sinc = t == 0.0 ? 1.0 : std::sin(2.0 * kPi * cutoff * t) / (2.0 * kPi * cutoff * t);
            const double r = 2.0 * n / (length - 1) - 1.0;
            const double window = besselI0(beta * std::sqrt(std::max(0.0, 1.0 - r * r))) / besselI0(beta);
            h[static_cast<size_t>(n)] = 2.0 * cutoff * sinc * window * factor;
        }
        for (int p = 0; p < factor; ++p)
            for (int j = 0; j < taps; ++j)
                coeffs[static_cast<size_t>(p * taps + j)] = static_cast<float>(h[static_cast<size_t>(p + factor * j)]);
    }
    for (auto& hist : history) hist.assign(static_cast<size_t>(2 * taps), 0.0f);
    pos = {};
}

void TruePeakDetector::reset() {
    for (auto& hist : history) std::fill(hist.begin(), hist.end(), 0.0f);
    pos = {};
}

float TruePeakDetector::process(float x, int channel) noexcept {
    if (factor == 1) return std::abs(x);

    auto& hist = history[static_cast<size_t>(channel)];
    int& p = pos[static_cast<size_t>(channel)];
    p = (p == 0 ? taps - 1 : p - 1);
    hist[static_cast<size_t>(p)] = x;
    hist[static_cast<size_t>(p + taps)] = x;

    const float* recent = hist.data() + p;  // recent[j] = x[n - j]
    float peak = 0.0f;
    for (int phase = 0; phase < factor; ++phase) {
        const float* c = coeffs.data() + phase * taps;
        float acc = 0.0f;
        for (int j = 0; j < taps; ++j) acc += c[j] * recent[j];
        peak = std::max(peak, std::abs(acc));
    }
    return peak;
}

// ============================================================ LoudnessHistogram

int LoudnessHistogram::binFor(double db) noexcept {
    return std::clamp(static_cast<int>(std::floor((db - minDb) / step)), 0, numBins - 1);
}

void LoudnessHistogram::add(double loudness, double power) noexcept {
    const int i = binFor(loudness);
    ++counts[static_cast<size_t>(i)];
    powers[static_cast<size_t>(i)] += power;
    ++total;
    totalPower += power;
}

void LoudnessHistogram::clear() noexcept {
    counts.fill(0);
    powers.fill(0.0);
    total = 0;
    totalPower = 0;
}

float LoudnessHistogram::gatedLoudness(double relativeGateLU) const noexcept {
    if (total == 0) return kNegInf;
    const double gate = LoudnessMeter::powerToLufs(totalPower / static_cast<double>(total)) + relativeGateLU;
    const int first = std::clamp(static_cast<int>(std::ceil((gate - minDb) / step)), 0, numBins - 1);
    double power = 0;
    std::uint64_t n = 0;
    for (int i = first; i < numBins; ++i) {
        power += powers[static_cast<size_t>(i)];
        n += counts[static_cast<size_t>(i)];
    }
    return n == 0 ? kNegInf : LoudnessMeter::powerToLufs(power / static_cast<double>(n));
}

float LoudnessHistogram::loudnessRange() const noexcept {
    if (total < 2) return 0.0f;
    const double gate = LoudnessMeter::powerToLufs(totalPower / static_cast<double>(total)) - 20.0;
    const int first = std::clamp(static_cast<int>(std::ceil((gate - minDb) / step)), 0, numBins - 1);
    std::uint64_t n = 0;
    for (int i = first; i < numBins; ++i) n += counts[static_cast<size_t>(i)];
    if (n < 2) return 0.0f;

    auto percentile = [&](double fraction) {
        const auto target = static_cast<std::uint64_t>(std::ceil(fraction * static_cast<double>(n)));
        std::uint64_t cumulative = 0;
        for (int i = first; i < numBins; ++i) {
            cumulative += counts[static_cast<size_t>(i)];
            if (cumulative >= target) return minDb + (i + 0.5) * step;
        }
        return minDb + (numBins - 0.5) * step;
    };
    return static_cast<float>(percentile(0.95) - percentile(0.10));
}

// ============================================================ LoudnessMeter

float LoudnessMeter::powerToLufs(double meanSquare) noexcept {
    return meanSquare > 1e-20 ? static_cast<float>(-0.691 + 10.0 * std::log10(meanSquare)) : kNegInf;
}

void LoudnessMeter::prepare(double sr) {
    sampleRate = sr;

    // K-weighting, stage 1: high shelf (+4 dB above ~1.7 kHz).
    {
        const double f0 = 1681.974450955533, gainDb = 3.999843853973347, q = 0.7071752369554196;
        const double k = std::tan(kPi * f0 / sampleRate);
        const double vh = std::pow(10.0, gainDb / 20.0);
        const double vb = std::pow(vh, 0.4996667741545416);
        const double a0 = 1.0 + k / q + k * k;
        for (auto& f : shelf) {
            f.b0 = (vh + vb * k / q + k * k) / a0;
            f.b1 = 2.0 * (k * k - vh) / a0;
            f.b2 = (vh - vb * k / q + k * k) / a0;
            f.a1 = 2.0 * (k * k - 1.0) / a0;
            f.a2 = (1.0 - k / q + k * k) / a0;
        }
    }
    // Stage 2: RLB high-pass (~38 Hz).
    {
        const double f0 = 38.13547087602444, q = 0.5003270373238773;
        const double k = std::tan(kPi * f0 / sampleRate);
        const double a0 = 1.0 + k / q + k * k;
        for (auto& f : highPass) {
            f.b0 = 1.0;
            f.b1 = -2.0;
            f.b2 = 1.0;
            f.a1 = 2.0 * (k * k - 1.0) / a0;
            f.a2 = (1.0 - k / q + k * k) / a0;
        }
    }

    blockLength = std::max(1, static_cast<int>(std::lround(sampleRate * 0.1)));
    truePeak.prepare(sampleRate);
    reset();
}

void LoudnessMeter::reset() {
    for (auto& f : shelf) f.reset();
    for (auto& f : highPass) f.reset();
    truePeak.reset();
    blockPos = 0;
    blockAccum = 0;
    blockPeak = 0;
    blockPowers.fill(0.0);
    ringPos = blocksFilled = 0;
    integratedHist.clear();
    rangeHist.clear();
    momentaryLufs = shortTermLufs = integratedLufs = kNegInf;
    lraLu = 0.0f;
    truePeakMaxDb = kNegInf;
}

void LoudnessMeter::process(const float* left, const float* right, int numSamples) noexcept {
    for (int i = 0; i < numSamples; ++i) {
        const double l = highPass[0].process(shelf[0].process(left[i]));
        const double r = highPass[1].process(shelf[1].process(right[i]));
        blockAccum += l * l + r * r;
        blockPeak = std::max({blockPeak, truePeak.process(left[i], 0), truePeak.process(right[i], 1)});
        if (++blockPos >= blockLength) finishBlock();
    }
}

void LoudnessMeter::finishBlock() noexcept {
    blockPowers[static_cast<size_t>(ringPos)] = blockAccum / blockLength;
    ringPos = (ringPos + 1) % static_cast<int>(blockPowers.size());
    blocksFilled = std::min(blocksFilled + 1, static_cast<int>(blockPowers.size()));
    blockAccum = 0;
    blockPos = 0;

    if (blockPeak > 0.0f) {
        const float peakDb = 20.0f * std::log10(blockPeak);
        truePeakMaxDb = std::max(truePeakMaxDb, peakDb);
    }
    blockPeak = 0.0f;

    auto meanOfLast = [&](int count) {
        double sum = 0;
        for (int k = 1; k <= count; ++k) {
            const int idx = (ringPos - k + static_cast<int>(blockPowers.size())) % static_cast<int>(blockPowers.size());
            sum += blockPowers[static_cast<size_t>(idx)];
        }
        return sum / count;
    };

    if (blocksFilled >= 4) {
        // Momentary: 400 ms window. Each 100 ms step is also a 75%-overlapped gating block.
        const double momentaryPower = meanOfLast(4);
        momentaryLufs = powerToLufs(momentaryPower);
        if (momentaryLufs >= -70.0f) integratedHist.add(momentaryLufs, momentaryPower);
        integratedLufs = integratedHist.gatedLoudness(-10.0);

        // Short-term: 3 s window (partial until 3 s have elapsed).
        const double shortPower = meanOfLast(blocksFilled);
        shortTermLufs = powerToLufs(shortPower);
        if (blocksFilled >= 30 && shortTermLufs >= -70.0f) {
            rangeHist.add(shortTermLufs, shortPower);
            lraLu = rangeHist.loudnessRange();
        }
    }
}

}  // namespace rc
