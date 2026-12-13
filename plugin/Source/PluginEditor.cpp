#include "PluginEditor.h"

#include <cmath>

using namespace rc::theme;

ReferenceCheckerEditor::ReferenceCheckerEditor(ReferenceCheckerProcessor& p)
    : AudioProcessorEditor(&p), processor(p), abSwitch(*p.params.getParameter(ParamIDs::ab)) {
    setLookAndFeel(&lookAndFeel);
    setWantsKeyboardFocus(true);

    addAndMakeVisible(sourceBox);
    sourceBox.setTextWhenNothingSelected("Choose a streaming app");
    sourceBox.setTooltip("The app you stream references from. It shows up here once it has played audio.");
    sourceBox.onChange = [this] {
        const int index = sourceBox.getSelectedItemIndex();
        if (index >= 0 && index < static_cast<int>(sourceExes.size()) &&
            sourceExes[static_cast<size_t>(index)] != processor.getStream().getTargetApp())
            processor.setTargetApp(sourceExes[static_cast<size_t>(index)]);
    };

    addAndMakeVisible(abSwitch);
    abSwitch.setTooltip("A = your mix, B = the streaming app. Shortcut: B key. MIDI-learn the A/B parameter in your DAW.");

    addAndMakeVisible(gainSlider);
    gainSlider.setSliderStyle(juce::Slider::LinearHorizontal);
    gainSlider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 72, 24);
    gainSlider.setTextValueSuffix(" dB");
    gainSlider.setTooltip("Level of the reference. Drag to match by hand (turns AUTO off).");
    gainSlider.onDragStart = [this] { processor.setParameterValue(ParamIDs::autoMatch, 0.0f); };
    gainAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor.params, ParamIDs::refGain, gainSlider);

    addAndMakeVisible(autoButton);
    autoButton.setClickingTogglesState(true);
    autoButton.setTooltip("Automatically match the reference's integrated loudness to your mix");
    autoAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        processor.params, ParamIDs::autoMatch, autoButton);

    addAndMakeVisible(loudnessPanel);
    loudnessPanel.onReset = [this] { processor.resetAnalysis(); };
    addAndMakeVisible(stereoPanel);
    addAndMakeVisible(tonalPanel);
    tonalPanel.onModeChanged = [this](bool average) { showAverage = average; };

    for (juce::Component* c : {static_cast<juce::Component*>(&sourceBox), static_cast<juce::Component*>(&gainSlider),
                               static_cast<juce::Component*>(&autoButton)})
        c->setWantsKeyboardFocus(false);
    // Clicking anywhere in the plugin (re)focuses the editor.
    for (juce::Component* c : {static_cast<juce::Component*>(&abSwitch), static_cast<juce::Component*>(&loudnessPanel),
                               static_cast<juce::Component*>(&stereoPanel), static_cast<juce::Component*>(&tonalPanel)})
        c->addMouseListener(this, true);

    setSize(1000, 660);
    refreshSourceList();
    updateStatus();
    startTimerHz(60);
}

ReferenceCheckerEditor::~ReferenceCheckerEditor() {
    stopTimer();
    setLookAndFeel(nullptr);
}

void ReferenceCheckerEditor::resized() {
    auto r = getLocalBounds().reduced(16, 12);

    auto top = r.removeFromTop(44);
    sourceBox.setBounds(top.removeFromRight(240).withSizeKeepingCentre(240, 32));
    top.removeFromRight(12);
    statusArea = top.removeFromRight(360);
    r.removeFromTop(12);

    auto hero = r.removeFromTop(104);
    abSwitch.setBounds(hero.removeFromLeft(440));
    hero.removeFromLeft(14);
    gainArea = hero;
    auto inner = hero.reduced(14, 10);
    inner.removeFromTop(22);
    auto sliderRow = inner.removeFromTop(34);
    autoButton.setBounds(sliderRow.removeFromRight(64).withSizeKeepingCentre(64, 26));
    sliderRow.removeFromRight(10);
    gainSlider.setBounds(sliderRow);
    matchArea = inner;

    footerArea = r.removeFromBottom(22);
    r.removeFromBottom(6);
    r.removeFromTop(14);

    auto left = r.removeFromLeft(400);
    loudnessPanel.setBounds(left.removeFromTop(226));
    left.removeFromTop(12);
    stereoPanel.setBounds(left);
    r.removeFromLeft(14);
    tonalPanel.setBounds(r);
}

void ReferenceCheckerEditor::paint(juce::Graphics& g) {
    g.fillAll(background);

    // Title
    auto title = getLocalBounds().reduced(16, 12).removeFromTop(44);
    g.setColour(text);
    g.setFont(font(20.0f, true));
    g.drawText("REFERENCE CHECKER", title, juce::Justification::centredLeft);

    // Status: coloured dot + message
    g.setColour(statusColour);
    g.fillEllipse(juce::Rectangle<float>(8.0f, 8.0f).withCentre(
        {static_cast<float>(statusArea.getX()) + 6.0f, static_cast<float>(statusArea.getCentreY())}));
    g.setColour(textDim);
    g.setFont(font(13.0f));
    g.drawText(statusText, statusArea.withTrimmedLeft(18), juce::Justification::centredLeft);

    // Gain section
    drawPanel(g, gainArea.toFloat());
    drawPanelTitle(g, gainArea.reduced(14, 10).removeFromTop(22), "Reference level");
    g.setColour(matchColour);
    g.setFont(font(12.0f));
    g.drawFittedText(matchText, matchArea, juce::Justification::centredLeft, 2);

    // Footer
    g.setColour(textFaint);
    g.setFont(font(11.0f));
    const auto app = processor.getStream().getTargetApp();
    const auto appName = app.isEmpty() ? juce::String("your streaming app") : StreamSource::displayNameFor(app);
    g.drawText("Set " + appName + " to 100% volume and turn off its volume normalization for accurate matching.   "
               "B key toggles A/B.",
               footerArea, juce::Justification::centredLeft);
}

// Keep keyboard focus on the editor so the B shortcut works; child controls don't take focus.
void ReferenceCheckerEditor::mouseDown(const juce::MouseEvent&) { grabKeyboardFocus(); }

void ReferenceCheckerEditor::visibilityChanged() {
    if (isShowing())
        juce::MessageManager::callAsync([safe = juce::Component::SafePointer<ReferenceCheckerEditor>(this)] {
            if (safe != nullptr && safe->isShowing()) safe->grabKeyboardFocus();
        });
}

bool ReferenceCheckerEditor::keyPressed(const juce::KeyPress& key) {
    if (key.getTextCharacter() == 'b' || key.getTextCharacter() == 'B') {
        abSwitch.toggle();
        return true;
    }
    return false;
}

void ReferenceCheckerEditor::refreshSourceList() {
    auto apps = processor.getStream().getAvailableApps();
    const auto target = processor.getStream().getTargetApp();

    std::vector<juce::String> exes;
    juce::StringArray names;
    for (const auto& a : apps) {
        exes.push_back(a.exeName);
        names.add(a.displayName);
    }
    const bool targetListed = std::any_of(exes.begin(), exes.end(), [&](const juce::String& e) { return e.equalsIgnoreCase(target); });
    if (target.isNotEmpty() && !targetListed) {
        exes.push_back(target);
        names.add(StreamSource::displayNameFor(target) + " (not playing)");
    }

    if (exes != sourceExes || sourceBox.getNumItems() != names.size()) {
        sourceExes = exes;
        sourceBox.clear(juce::dontSendNotification);
        for (int i = 0; i < names.size(); ++i) sourceBox.addItem(names[i], i + 1);
    }
    for (size_t i = 0; i < sourceExes.size(); ++i)
        if (sourceExes[i].equalsIgnoreCase(target) && sourceBox.getSelectedItemIndex() != static_cast<int>(i))
            sourceBox.setSelectedItemIndex(static_cast<int>(i), juce::dontSendNotification);
}

void ReferenceCheckerEditor::updateStatus() {
    auto& stream = processor.getStream();
    const auto target = stream.getTargetApp();
    const auto name = target.isEmpty() ? juce::String() : StreamSource::displayNameFor(target);
    const bool b = processor.isReferenceSelected();

    switch (stream.getStatus()) {
        case StreamSource::Status::noTarget:
            statusText = "Play something in your streaming app, then pick it here";
            statusColour = textFaint;
            break;
        case StreamSource::Status::notRunning:
            statusText = name + " isn't running";
            statusColour = warn;
            break;
        case StreamSource::Status::error:
            statusText = "Can't connect to " + (name.isEmpty() ? juce::String("the app") : name);
            statusColour = bad;
            break;
        case StreamSource::Status::connected:
            if (!stream.isReceivingAudio()) {
                statusText = "No audio from " + name + " " + juce::String(juce::CharPointer_UTF8("\xe2\x80\x94")) + " press play";
                statusColour = warn;
            } else if (!b) {
                statusText = "Listening to your mix " + juce::String(juce::CharPointer_UTF8("\xc2\xb7")) + " " + name +
                             " analysed silently";
                statusColour = mix;
            } else {
                statusText = "Listening to " + name;
                statusColour = good;
            }
            break;
    }

    const auto match = processor.getMatchInfo();
    const bool autoOn = processor.params.getRawParameterValue(ParamIDs::autoMatch)->load() > 0.5f;
    if (!match.valid) {
        matchText = "Play your mix and the reference for a few seconds to measure the match.";
        matchColour = textFaint;
    } else if (match.offsetDb > 0.5f) {
        matchText = "Reference is " + juce::String(match.offsetDb, 1) + " LU quieter than your mix. Turn " + name +
                    " up to 100% and switch off its volume normalization.";
        matchColour = warn;
    } else {
        matchText = juce::String(autoOn ? "Auto-matched: " : "Suggested match: ") + juce::String(match.offsetDb, 1) +
                    " dB (integrated loudness)";
        matchColour = autoOn ? good : textDim;
    }
}

void ReferenceCheckerEditor::timerCallback() {
    rc::DisplayData d;
    d.mix = processor.getMixSnapshot();
    d.ref = processor.getRefSnapshot();
    d.refGainDb = processor.getReferenceGainDb();
    d.refLive = processor.getStream().isReceivingAudio();  // analysed on A and B alike
    d.showAverage = showAverage;
    loudnessPanel.setData(d);
    stereoPanel.setData(d);
    tonalPanel.setData(d);

    if (++timerTicks % 20 == 0) {  // status text and source list: ~3 times a second
        refreshSourceList();
        updateStatus();
        repaint(statusArea);
        repaint(gainArea);
        repaint(footerArea);
    }
}
