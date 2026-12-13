#pragma once

#include "dsp/Analyser.h"
#include "stream/StreamSource.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace ParamIDs {
inline constexpr const char* ab = "ab";            // false = A (mix), true = B (reference)
inline constexpr const char* refGain = "refGain";  // dB applied to the streaming app, <= 0
inline constexpr const char* autoMatch = "autoMatch";
}  // namespace ParamIDs

class ReferenceCheckerProcessor : public juce::AudioProcessor, private juce::Timer {
public:
    ReferenceCheckerProcessor();
    ~ReferenceCheckerProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // ---- used by the editor
    juce::AudioProcessorValueTreeState params;
    StreamSource& getStream() noexcept { return *stream; }
    rc::AnalysisSnapshot getMixSnapshot() const { return mixAnalyser.getSnapshot(); }
    rc::AnalysisSnapshot getRefSnapshot() const { return refAnalyser.getSnapshot(); }

    void setTargetApp(const juce::String& exeName);
    void resetAnalysis();
    bool isReferenceSelected() const noexcept { return abParam->load() > 0.5f; }
    float getReferenceGainDb() const noexcept { return gainParam->load(); }
    void setParameterValue(const char* id, float plainValue);

    struct MatchInfo {
        bool valid = false;
        float offsetDb = 0.0f;  // mix integrated - reference integrated (reference at 100%)
    };
    MatchInfo getMatchInfo() const;

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void timerCallback() override;

    class AnalysisThread : public juce::Thread {
    public:
        explicit AnalysisThread(ReferenceCheckerProcessor& p) : juce::Thread("Reference analysis"), owner(p) {}
        void run() override;

    private:
        ReferenceCheckerProcessor& owner;
    };

    // Order matters: the stream and the analysis thread use the analysers, so they are
    // declared after them (and destroyed before them).
    rc::Analyser mixAnalyser, refAnalyser;
    std::unique_ptr<StreamSource> stream;
    AnalysisThread analysisThread{*this};

    std::atomic<float>* abParam = nullptr;
    std::atomic<float>* gainParam = nullptr;
    std::atomic<float>* autoParam = nullptr;
    juce::SmoothedValue<float, juce::ValueSmoothingTypes::Linear> outputGain;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ReferenceCheckerProcessor)
};
