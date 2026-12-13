#include "PluginProcessor.h"
#include "PluginEditor.h"

#include <cmath>

namespace {
// Apps picked automatically (in this order) when no source has been chosen yet.
const char* const kPreferredApps[] = {"Spotify.exe", "TIDAL.exe",  "AppleMusic.exe", "Deezer.exe",
                                      "Qobuz.exe",   "Amazon Music.exe", "chrome.exe", "msedge.exe",
                                      "firefox.exe", "brave.exe",   "opera.exe"};
constexpr float kMinRefGainDb = -30.0f;
}  // namespace

ReferenceCheckerProcessor::ReferenceCheckerProcessor()
    : AudioProcessor(BusesProperties()
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      params(*this, nullptr, "ReferenceChecker", createLayout()) {
    abParam = params.getRawParameterValue(ParamIDs::ab);
    gainParam = params.getRawParameterValue(ParamIDs::refGain);
    autoParam = params.getRawParameterValue(ParamIDs::autoMatch);

    refAnalyser.prepare(StreamSource::captureSampleRate);
    stream = std::make_unique<StreamSource>(
        [this](const float* l, const float* r, int n) { refAnalyser.push(l, r, n); });

    analysisThread.startThread(juce::Thread::Priority::low);
    startTimerHz(4);
}

ReferenceCheckerProcessor::~ReferenceCheckerProcessor() {
    stopTimer();
    analysisThread.stopThread(2000);
    stream.reset();  // restores the streaming app's own mute/volume
}

juce::AudioProcessorValueTreeState::ParameterLayout ReferenceCheckerProcessor::createLayout() {
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;
    layout.add(std::make_unique<AudioParameterBool>(
        ParameterID{ParamIDs::ab, 1}, "A/B", false,
        AudioParameterBoolAttributes().withStringFromValueFunction(
            [](bool b, int) { return String(b ? "B (Reference)" : "A (Mix)"); })));
    layout.add(std::make_unique<AudioParameterFloat>(
        ParameterID{ParamIDs::refGain, 1}, "Reference Level", NormalisableRange<float>(kMinRefGainDb, 0.0f, 0.1f), 0.0f,
        AudioParameterFloatAttributes().withLabel("dB")));
    layout.add(std::make_unique<AudioParameterBool>(ParameterID{ParamIDs::autoMatch, 1}, "Auto Gain Match", true));
    return layout;
}

bool ReferenceCheckerProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::stereo() && out != juce::AudioChannelSet::mono()) return false;
    return layouts.getMainInputChannelSet() == out;
}

void ReferenceCheckerProcessor::prepareToPlay(double sampleRate, int) {
    mixAnalyser.prepare(sampleRate);
    outputGain.reset(sampleRate, 0.03);
    outputGain.setCurrentAndTargetValue(isReferenceSelected() ? 0.0f : 1.0f);
}

void ReferenceCheckerProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    juce::ScopedNoDenormals noDenormals;
    const int numSamples = buffer.getNumSamples();
    for (int ch = getTotalNumInputChannels(); ch < getTotalNumOutputChannels(); ++ch) buffer.clear(ch, 0, numSamples);

    const float* left = buffer.getReadPointer(0);
    const float* right = buffer.getNumChannels() > 1 ? buffer.getReadPointer(1) : left;
    mixAnalyser.push(left, right, numSamples);

    // Never touch the audio during an offline render/bounce.
    if (isNonRealtime()) return;

    const bool reference = isReferenceSelected();
    stream->setEngaged(true);
    stream->setReferenceAudible(reference);
    stream->setReferenceGainDb(gainParam->load());

    // Switch mode: B silences the DAW so only the streaming app is heard.
    outputGain.setTargetValue(reference ? 0.0f : 1.0f);
    if (!outputGain.isSmoothing() && outputGain.getCurrentValue() == 1.0f) return;

    const float start = outputGain.getCurrentValue();
    outputGain.skip(numSamples);
    const float end = outputGain.getCurrentValue();
    for (int ch = 0; ch < buffer.getNumChannels(); ++ch) buffer.applyGainRamp(ch, 0, numSamples, start, end);
}

void ReferenceCheckerProcessor::processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi) {
    stream->setEngaged(false);  // bypassed: give the streaming app back its own settings
    AudioProcessor::processBlockBypassed(buffer, midi);
}

void ReferenceCheckerProcessor::AnalysisThread::run() {
    while (!threadShouldExit()) {
        owner.mixAnalyser.process();
        owner.refAnalyser.process();
        wait(30);
    }
}

void ReferenceCheckerProcessor::setTargetApp(const juce::String& exeName) {
    stream->setTargetApp(exeName);
    refAnalyser.requestReset();
}

void ReferenceCheckerProcessor::resetAnalysis() {
    mixAnalyser.requestReset();
    refAnalyser.requestReset();
}

void ReferenceCheckerProcessor::setParameterValue(const char* id, float plainValue) {
    if (auto* p = params.getParameter(id)) {
        const float normalised = p->convertTo0to1(plainValue);
        if (std::abs(p->getValue() - normalised) < 1.0e-6f) return;
        p->beginChangeGesture();
        p->setValueNotifyingHost(normalised);
        p->endChangeGesture();
    }
}

ReferenceCheckerProcessor::MatchInfo ReferenceCheckerProcessor::getMatchInfo() const {
    const auto mix = mixAnalyser.getSnapshot();
    const auto ref = refAnalyser.getSnapshot();
    MatchInfo info;
    info.valid = std::isfinite(mix.integrated) && std::isfinite(ref.integrated) && mix.secondsWithSignal >= 3.0 &&
                 ref.secondsWithSignal >= 3.0;
    if (info.valid) info.offsetDb = mix.integrated - ref.integrated;
    return info;
}

void ReferenceCheckerProcessor::timerCallback() {
    // Pick a streaming app automatically the first time one shows up.
    if (stream->getTargetApp().isEmpty()) {
        const auto apps = stream->getAvailableApps();
        for (const auto* preferred : kPreferredApps) {
            const auto it = std::find_if(apps.begin(), apps.end(), [&](const StreamSource::AppInfo& a) {
                return a.exeName.equalsIgnoreCase(preferred);
            });
            if (it != apps.end()) {
                setTargetApp(it->exeName);
                break;
            }
        }
    }

    // Auto gain match: bring the reference down to the mix's integrated loudness.
    if (autoParam->load() > 0.5f) {
        const auto match = getMatchInfo();
        if (match.valid) {
            const float target = std::round(juce::jlimit(kMinRefGainDb, 0.0f, match.offsetDb) * 10.0f) / 10.0f;
            if (std::abs(target - gainParam->load()) >= 0.1f) setParameterValue(ParamIDs::refGain, target);
        }
    }
}

void ReferenceCheckerProcessor::getStateInformation(juce::MemoryBlock& destData) {
    auto state = params.copyState();
    state.setProperty("targetApp", stream->getTargetApp(), nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary(*xml, destData);
}

void ReferenceCheckerProcessor::setStateInformation(const void* data, int sizeInBytes) {
    if (auto xml = getXmlFromBinary(data, sizeInBytes)) {
        auto state = juce::ValueTree::fromXml(*xml);
        if (state.isValid() && state.hasType(params.state.getType())) {
            const juce::String target = state.getProperty("targetApp").toString();
            params.replaceState(state);
            if (target.isNotEmpty()) setTargetApp(target);
        }
    }
}

juce::AudioProcessorEditor* ReferenceCheckerProcessor::createEditor() { return new ReferenceCheckerEditor(*this); }

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new ReferenceCheckerProcessor(); }
