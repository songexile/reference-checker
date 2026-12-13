#pragma once

#include "LoudnessMeter.h"
#include "TonalAnalyser.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <array>
#include <atomic>
#include <mutex>

namespace rc {

struct AnalysisSnapshot {
    // Loudness (LUFS / LU / dBTP); kNegInf when there is no measurement yet.
    float momentary = kNegInf, shortTerm = kNegInf, integrated = kNegInf;
    float loudnessRange = 0.0f, truePeakMax = kNegInf;

    // Stereo
    float correlation = 0.0f, width = 0.0f;
    float averageCorrelation = 0.0f, averageWidth = 0.0f;
    std::array<float, TonalAnalyser::numWidthRanges> rangeWidthLive{}, rangeWidthAverage{};

    // Tonal balance, dB relative to total
    bool hasTonal = false;
    std::array<float, TonalAnalyser::numBands> tonalLive{}, tonalAverage{};

    double secondsWithSignal = 0.0;   // audio above -80 dBFS analysed since reset
    juce::uint32 lastSignalMs = 0;    // millisecond counter when signal was last seen
};

// Runs all analysis for one stereo signal. Audio is pushed lock-free from a producer thread
// (audio thread or capture thread) and analysed later on the analysis thread.
class Analyser {
public:
    // Not concurrent with push(); safe to call while process() runs on another thread.
    void prepare(double sampleRate);

    // Single producer. Drops audio if the analysis thread falls behind.
    void push(const float* left, const float* right, int numSamples) noexcept;

    // Analysis thread.
    void process();

    void requestReset() noexcept { resetRequested = true; }
    AnalysisSnapshot getSnapshot() const;

private:
    std::mutex processMutex;
    double sampleRate = 0.0;
    juce::AbstractFifo fifo{1};
    juce::AudioBuffer<float> fifoBuffer;
    std::vector<float> scratchL, scratchR;

    LoudnessMeter loudness;
    StereoMeter stereo;
    TonalAnalyser tonal;
    std::atomic<bool> resetRequested{false};
    double secondsWithSignal = 0.0;
    juce::uint32 lastSignalMs = 0;

    mutable juce::SpinLock snapshotLock;
    AnalysisSnapshot snapshot;
};

}  // namespace rc
