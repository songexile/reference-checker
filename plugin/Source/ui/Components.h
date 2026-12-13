#pragma once

#include "dsp/Analyser.h"
#include "ui/Theme.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace rc {

// What the analysis panels show; refreshed by the editor's timer.
struct DisplayData {
    AnalysisSnapshot mix, ref;
    float refGainDb = 0.0f;   // reference values are shown as heard (raw + gain)
    bool refLive = false;     // reference audio arrived recently (otherwise values are held)
    bool showAverage = false; // whole-session averages instead of live values
};

// Big two-segment A/B switch bound to the A/B parameter.
class ABSwitch : public juce::Component, public juce::SettableTooltipClient {
public:
    explicit ABSwitch(juce::RangedAudioParameter& param);
    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void toggle();

private:
    juce::ParameterAttachment attachment;
    bool isB = false;
};

class LoudnessPanel : public juce::Component {
public:
    LoudnessPanel();
    void setData(const DisplayData& d);
    void paint(juce::Graphics&) override;
    void resized() override;
    std::function<void()> onReset;

private:
    DisplayData data;
    juce::TextButton resetButton{"Reset"};
};

class StereoPanel : public juce::Component {
public:
    void setData(const DisplayData& d);
    void paint(juce::Graphics&) override;

private:
    DisplayData data;
};

class TonalPanel : public juce::Component {
public:
    TonalPanel();
    void setData(const DisplayData& d);
    void paint(juce::Graphics&) override;
    void resized() override;
    std::function<void(bool showAverage)> onModeChanged;

private:
    juce::Rectangle<float> graphArea() const;
    juce::Rectangle<float> diffArea() const;
    DisplayData data;

    // Curves as drawn: eased toward the latest analysis each frame so motion is smooth.
    using Bands = std::array<float, TonalAnalyser::numBands>;
    struct ShownCurve {
        Bands values{};
        bool valid = false;
        void update(bool hasData, const Bands& target);
    };
    ShownCurve shownMix, shownRef;
    juce::TextButton liveButton{"Live"}, averageButton{"Average"};
};

}  // namespace rc
