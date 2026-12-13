#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace rc::theme {

inline const juce::Colour background{0xff0f1114};
inline const juce::Colour panel{0xff171a1f};
inline const juce::Colour panelEdge{0xff23272e};
inline const juce::Colour grid{0xff252a31};
inline const juce::Colour text{0xffe7e9ec};
inline const juce::Colour textDim{0xff8b929c};
inline const juce::Colour textFaint{0xff5a616b};
inline const juce::Colour mix{0xfff2a541};        // A: warm amber
inline const juce::Colour reference{0xff4cc9f0};  // B: cyan
inline const juce::Colour good{0xff5bd68a};
inline const juce::Colour warn{0xfff0c24c};
inline const juce::Colour bad{0xffef5b5b};

inline juce::FontOptions font(float height, bool bold = false) {
    return juce::FontOptions(height, bold ? juce::Font::bold : juce::Font::plain);
}

inline void drawPanel(juce::Graphics& g, juce::Rectangle<float> r) {
    g.setColour(panel);
    g.fillRoundedRectangle(r, 8.0f);
    g.setColour(panelEdge);
    g.drawRoundedRectangle(r.reduced(0.5f), 8.0f, 1.0f);
}

inline void drawPanelTitle(juce::Graphics& g, juce::Rectangle<int> r, const juce::String& title) {
    g.setColour(textDim);
    g.setFont(font(11.0f, true));
    g.drawText(title.toUpperCase(), r, juce::Justification::centredLeft);
}

class LookAndFeel : public juce::LookAndFeel_V4 {
public:
    LookAndFeel() {
        setColour(juce::ResizableWindow::backgroundColourId, background);
        setColour(juce::ComboBox::backgroundColourId, panel);
        setColour(juce::ComboBox::outlineColourId, panelEdge);
        setColour(juce::ComboBox::textColourId, text);
        setColour(juce::ComboBox::arrowColourId, textDim);
        setColour(juce::PopupMenu::backgroundColourId, panel);
        setColour(juce::PopupMenu::textColourId, text);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, panelEdge);
        setColour(juce::PopupMenu::highlightedTextColourId, text);
        setColour(juce::TextButton::buttonColourId, panel);
        setColour(juce::TextButton::buttonOnColourId, reference.withAlpha(0.2f));
        setColour(juce::TextButton::textColourOffId, textDim);
        setColour(juce::TextButton::textColourOnId, reference);
        setColour(juce::Slider::textBoxTextColourId, text);
        setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour(juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        setColour(juce::Label::textColourId, text);
    }

    juce::Font getComboBoxFont(juce::ComboBox&) override { return font(14.0f, true); }
    juce::Font getPopupMenuFont() override { return font(14.0f); }
    juce::Font getTextButtonFont(juce::TextButton&, int) override { return font(12.0f, true); }
    juce::Font getLabelFont(juce::Label&) override { return font(13.0f); }

    void drawButtonBackground(juce::Graphics& g, juce::Button& b, const juce::Colour&, bool over, bool down) override {
        auto r = b.getLocalBounds().toFloat().reduced(0.5f);
        const bool on = b.getToggleState();
        g.setColour(on ? reference.withAlpha(0.16f) : (over || down ? panelEdge : panel));
        g.fillRoundedRectangle(r, 5.0f);
        g.setColour(on ? reference.withAlpha(0.7f) : panelEdge.brighter(0.2f));
        g.drawRoundedRectangle(r, 5.0f, 1.0f);
    }

    void drawLinearSlider(juce::Graphics& g, int x, int y, int w, int h, float sliderPos, float, float,
                          juce::Slider::SliderStyle, juce::Slider& s) override {
        const auto track = juce::Rectangle<float>(static_cast<float>(x), y + h * 0.5f - 3.0f, static_cast<float>(w), 6.0f);
        g.setColour(grid);
        g.fillRoundedRectangle(track, 3.0f);
        const auto filled = track.withRight(sliderPos);
        g.setColour(s.isEnabled() ? reference : textFaint);
        g.fillRoundedRectangle(filled, 3.0f);
        g.setColour(text);
        g.fillEllipse(juce::Rectangle<float>(14.0f, 14.0f).withCentre({sliderPos, y + h * 0.5f}));
    }
};

}  // namespace rc::theme
