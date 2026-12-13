#include "Analyser.h"

namespace rc {

void Analyser::prepare(double newSampleRate) {
    const std::lock_guard<std::mutex> guard(processMutex);
    sampleRate = newSampleRate;
    const int capacity = static_cast<int>(sampleRate * 2.0) + 1;  // 2 s of headroom
    fifoBuffer.setSize(2, capacity);
    fifo.setTotalSize(capacity);
    fifo.reset();
    scratchL.resize(4096);
    scratchR.resize(4096);

    loudness.prepare(sampleRate);
    stereo.prepare(sampleRate);
    tonal.prepare(sampleRate);
    secondsWithSignal = 0.0;
    resetRequested = false;

    const juce::SpinLock::ScopedLockType sl(snapshotLock);
    snapshot = {};
}

void Analyser::push(const float* left, const float* right, int numSamples) noexcept {
    int start1, size1, start2, size2;
    fifo.prepareToWrite(numSamples, start1, size1, start2, size2);
    if (size1 > 0) {
        fifoBuffer.copyFrom(0, start1, left, size1);
        fifoBuffer.copyFrom(1, start1, right, size1);
    }
    if (size2 > 0) {
        fifoBuffer.copyFrom(0, start2, left + size1, size2);
        fifoBuffer.copyFrom(1, start2, right + size1, size2);
    }
    fifo.finishedWrite(size1 + size2);
}

void Analyser::process() {
    const std::lock_guard<std::mutex> guard(processMutex);
    if (sampleRate <= 0.0) return;

    if (resetRequested.exchange(false)) {
        loudness.reset();
        stereo.reset();
        tonal.reset();
        secondsWithSignal = 0.0;
    }

    bool anything = false;
    while (fifo.getNumReady() > 0) {
        const int chunk = juce::jmin(fifo.getNumReady(), static_cast<int>(scratchL.size()));
        int start1, size1, start2, size2;
        fifo.prepareToRead(chunk, start1, size1, start2, size2);
        std::copy_n(fifoBuffer.getReadPointer(0, start1), size1, scratchL.begin());
        std::copy_n(fifoBuffer.getReadPointer(1, start1), size1, scratchR.begin());
        if (size2 > 0) {
            std::copy_n(fifoBuffer.getReadPointer(0, start2), size2, scratchL.begin() + size1);
            std::copy_n(fifoBuffer.getReadPointer(1, start2), size2, scratchR.begin() + size1);
        }
        fifo.finishedRead(size1 + size2);

        const int n = size1 + size2;
        loudness.process(scratchL.data(), scratchR.data(), n);
        stereo.process(scratchL.data(), scratchR.data(), n);
        tonal.process(scratchL.data(), scratchR.data(), n);

        const auto rangeL = juce::FloatVectorOperations::findMinAndMax(scratchL.data(), n);
        const auto rangeR = juce::FloatVectorOperations::findMinAndMax(scratchR.data(), n);
        const float peak = juce::jmax(rangeL.getEnd(), -rangeL.getStart(), rangeR.getEnd(), -rangeR.getStart());
        if (peak > 1.0e-4f) {
            secondsWithSignal += n / sampleRate;
            lastSignalMs = juce::Time::getMillisecondCounter();
        }
        anything = true;
    }
    if (!anything) return;

    AnalysisSnapshot s;
    s.momentary = loudness.momentary();
    s.shortTerm = loudness.shortTerm();
    s.integrated = loudness.integrated();
    s.loudnessRange = loudness.loudnessRange();
    s.truePeakMax = loudness.truePeakMax();
    s.correlation = stereo.correlation();
    s.width = stereo.width();
    s.averageCorrelation = stereo.averageCorrelation();
    s.averageWidth = stereo.averageWidth();
    s.hasTonal = tonal.hasData();
    if (s.hasTonal) {
        s.tonalLive = tonal.liveBalance();
        s.tonalAverage = tonal.averageBalance();
        s.rangeWidthLive = tonal.liveWidth();
        s.rangeWidthAverage = tonal.averageWidth();
    }
    s.secondsWithSignal = secondsWithSignal;
    s.lastSignalMs = lastSignalMs;

    const juce::SpinLock::ScopedLockType sl(snapshotLock);
    snapshot = s;
}

AnalysisSnapshot Analyser::getSnapshot() const {
    const juce::SpinLock::ScopedLockType sl(snapshotLock);
    return snapshot;
}

}  // namespace rc
