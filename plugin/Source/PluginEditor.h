#pragma once

#include "PluginProcessor.h"
#include "ui/Components.h"
#include "ui/Theme.h"

class ReferenceCheckerEditor : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit ReferenceCheckerEditor(ReferenceCheckerProcessor&);
    ~ReferenceCheckerEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void visibilityChanged() override;

private:
    void timerCallback() override;
    void refreshSourceList();
    void updateStatus();

    ReferenceCheckerProcessor& processor;
    rc::theme::LookAndFeel lookAndFeel;
    juce::TooltipWindow tooltips{this, 600};

    juce::ComboBox sourceBox;
    std::vector<juce::String> sourceExes;  // parallel to the combo items

    rc::ABSwitch abSwitch;
    juce::Slider gainSlider;
    juce::TextButton autoButton{"AUTO"};
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> gainAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> autoAttachment;

    rc::LoudnessPanel loudnessPanel;
    rc::StereoPanel stereoPanel;
    rc::TonalPanel tonalPanel;
    bool showAverage = false;

    juce::String statusText, matchText;
    juce::Colour statusColour, matchColour;
    int timerTicks = 0;

    juce::Rectangle<int> statusArea, gainArea, matchArea, footerArea;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ReferenceCheckerEditor)
};
