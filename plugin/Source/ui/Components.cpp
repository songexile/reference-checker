#include "ui/Components.h"

#include <cmath>

namespace rc {

using namespace theme;

namespace {

juce::String formatValue(float v, int decimals = 1) {
    return std::isfinite(v) ? juce::String(v, decimals) : juce::String(juce::CharPointer_UTF8("\xe2\x80\x93"));
}

juce::String formatDelta(float v) {
    if (!std::isfinite(v)) return juce::String(juce::CharPointer_UTF8("\xe2\x80\x93"));
    return (v > 0.05f ? "+" : "") + juce::String(v, 1);
}

float heard(float raw, float gainDb) { return std::isfinite(raw) ? raw + gainDb : raw; }

}  // namespace

// ============================================================ ABSwitch

ABSwitch::ABSwitch(juce::RangedAudioParameter& param)
    : attachment(param, [this](float v) {
          isB = v > 0.5f;
          repaint();
      }) {
    attachment.sendInitialUpdate();
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

void ABSwitch::toggle() { attachment.setValueAsCompleteGesture(isB ? 0.0f : 1.0f); }

void ABSwitch::mouseDown(const juce::MouseEvent& e) {
    const bool clickedB = e.position.x > getWidth() * 0.5f;
    if (clickedB != isB) toggle();
}

void ABSwitch::paint(juce::Graphics& g) {
    auto r = getLocalBounds().toFloat();
    g.setColour(panel);
    g.fillRoundedRectangle(r, 12.0f);
    g.setColour(panelEdge);
    g.drawRoundedRectangle(r.reduced(0.5f), 12.0f, 1.0f);

    auto inner = r.reduced(6.0f);
    auto halfA = inner.removeFromLeft(inner.getWidth() * 0.5f);
    auto halfB = inner;

    auto drawHalf = [&](juce::Rectangle<float> h, bool active, juce::Colour c, const char* letter, const char* label) {
        if (active) {
            g.setColour(c.withAlpha(0.15f));
            g.fillRoundedRectangle(h.reduced(2.0f), 9.0f);
            g.setColour(c.withAlpha(0.8f));
            g.drawRoundedRectangle(h.reduced(2.5f), 9.0f, 1.5f);
        }
        auto content = h.reduced(14.0f, 8.0f);
        g.setColour(active ? c : textFaint);
        g.setFont(font(44.0f, true));
        g.drawText(letter, content.removeFromLeft(44.0f), juce::Justification::centred);
        g.setFont(font(13.0f, true));
        g.setColour(active ? text : textFaint);
        g.drawText(label, content.withTrimmedLeft(10.0f), juce::Justification::centredLeft);
    };
    drawHalf(halfA, !isB, mix, "A", "YOUR MIX");
    drawHalf(halfB, isB, reference, "B", "REFERENCE");
}

// ============================================================ LoudnessPanel

LoudnessPanel::LoudnessPanel() {
    addAndMakeVisible(resetButton);
    resetButton.setTooltip("Restart integrated loudness, range, true peak and averages");
    resetButton.onClick = [this] {
        if (onReset) onReset();
    };
}

void LoudnessPanel::setData(const DisplayData& d) {
    data = d;
    repaint();
}

void LoudnessPanel::resized() { resetButton.setBounds(getWidth() - 70, 10, 58, 22); }

void LoudnessPanel::paint(juce::Graphics& g) {
    drawPanel(g, getLocalBounds().toFloat());
    auto r = getLocalBounds().reduced(14, 10);
    drawPanelTitle(g, r.removeFromTop(22), "Loudness");
    r.removeFromTop(6);

    const int labelW = 82, unitW = 36;
    const int colW = (r.getWidth() - labelW - unitW) / 3;
    auto header = r.removeFromTop(20);
    header.removeFromLeft(labelW + unitW);
    g.setFont(font(11.0f, true));
    g.setColour(mix);
    g.drawText("MIX", header.removeFromLeft(colW), juce::Justification::centredRight);
    g.setColour(data.refLive ? reference : reference.withAlpha(0.5f));
    g.drawText(data.refLive ? "REF" : "REF (HELD)", header.removeFromLeft(colW), juce::Justification::centredRight);
    g.setColour(textDim);
    g.drawText("MIX " + juce::String(juce::CharPointer_UTF8("\xe2\x88\x92")) + " REF", header.removeFromLeft(colW),
               juce::Justification::centredRight);

    struct Row {
        const char* label;
        const char* unit;
        float mixValue, refValue;
        bool showDelta;
    };
    const float gain = data.refGainDb;
    // Loudness range needs 3 s of short-term values before it means anything.
    auto range = [](const AnalysisSnapshot& s) { return s.secondsWithSignal >= 3.0 ? s.loudnessRange : kNegInf; };
    const Row rows[] = {
        {"Momentary", "LUFS", data.mix.momentary, heard(data.ref.momentary, gain), true},
        {"Short-term", "LUFS", data.mix.shortTerm, heard(data.ref.shortTerm, gain), true},
        {"Integrated", "LUFS", data.mix.integrated, heard(data.ref.integrated, gain), true},
        {"Range", "LU", range(data.mix), range(data.ref), true},
        {"True peak", "dBTP", data.mix.truePeakMax, heard(data.ref.truePeakMax, gain), true},
    };

    const int rowH = juce::jmin(34, r.getHeight() / 5);
    for (const auto& row : rows) {
        auto line = r.removeFromTop(rowH);
        g.setColour(grid);
        g.drawHorizontalLine(line.getY(), static_cast<float>(line.getX()), static_cast<float>(line.getRight()));

        auto labelArea = line.removeFromLeft(labelW);
        g.setColour(text);
        g.setFont(font(13.0f));
        g.drawText(row.label, labelArea, juce::Justification::centredLeft);
        g.setColour(textFaint);
        g.setFont(font(10.0f));
        g.drawText(row.unit, line.removeFromLeft(36), juce::Justification::centredLeft);

        g.setFont(font(17.0f, true));
        g.setColour(mix);
        g.drawText(formatValue(row.mixValue), line.removeFromLeft(colW), juce::Justification::centredRight);
        g.setColour(data.refLive ? reference : reference.withAlpha(0.5f));
        g.drawText(formatValue(row.refValue), line.removeFromLeft(colW), juce::Justification::centredRight);

        const float delta = (std::isfinite(row.mixValue) && std::isfinite(row.refValue)) ? row.mixValue - row.refValue
                                                                                         : rc::kNegInf;
        g.setFont(font(15.0f, true));
        g.setColour(std::isfinite(delta) && std::abs(delta) <= 1.0f ? good : textDim);
        g.drawText(row.showDelta ? formatDelta(delta) : juce::String(), line.removeFromLeft(colW),
                   juce::Justification::centredRight);
    }
}

// ============================================================ StereoPanel

void StereoPanel::setData(const DisplayData& d) {
    data = d;
    repaint();
}

void StereoPanel::paint(juce::Graphics& g) {
    drawPanel(g, getLocalBounds().toFloat());
    auto r = getLocalBounds().reduced(14, 10);
    drawPanelTitle(g, r.removeFromTop(22), data.showAverage ? "Stereo (average)" : "Stereo");
    r.removeFromTop(4);

    const bool avg = data.showAverage;
    const float refAlpha = data.refLive ? 1.0f : 0.5f;

    // Bipolar correlation meter: -1 .. +1.
    auto drawCorrelation = [&](juce::Rectangle<int> line) {
        auto labelArea = line.removeFromLeft(78);
        g.setColour(text);
        g.setFont(font(13.0f));
        g.drawText("Correlation", labelArea, juce::Justification::centredLeft);
        auto values = line.removeFromRight(84);
        auto track = line.reduced(6, 0).toFloat().withSizeKeepingCentre(static_cast<float>(line.getWidth() - 12), 10.0f);
        g.setColour(grid);
        g.fillRoundedRectangle(track, 3.0f);
        g.setColour(textFaint);
        g.drawVerticalLine(juce::roundToInt(track.getCentreX()), track.getY() - 3, track.getBottom() + 3);

        const float mixC = avg ? data.mix.averageCorrelation : data.mix.correlation;
        const float refC = avg ? data.ref.averageCorrelation : data.ref.correlation;
        auto marker = [&](float v, juce::Colour c, float yOff) {
            const float x = track.getX() + (v + 1.0f) * 0.5f * track.getWidth();
            g.setColour(c);
            g.fillRoundedRectangle(juce::Rectangle<float>(4.0f, 9.0f).withCentre({x, track.getCentreY() + yOff}), 1.5f);
        };
        marker(mixC, mix, -3.0f);
        marker(refC, reference.withAlpha(refAlpha), 3.0f);

        g.setFont(font(13.0f, true));
        g.setColour(mix);
        g.drawText(juce::String(mixC, 2), values.removeFromLeft(42), juce::Justification::centredRight);
        g.setColour(reference.withAlpha(refAlpha));
        g.drawText(juce::String(refC, 2), values, juce::Justification::centredRight);
    };

    // Width as side-energy share: two thin bars, mix over reference.
    auto drawWidth = [&](juce::Rectangle<int> line, const juce::String& label, float mixW, float refW) {
        auto labelArea = line.removeFromLeft(78);
        g.setColour(text);
        g.setFont(font(13.0f));
        g.drawText(label, labelArea, juce::Justification::centredLeft);
        auto values = line.removeFromRight(84);
        auto track = line.reduced(6, 0).toFloat().withSizeKeepingCentre(static_cast<float>(line.getWidth() - 12), 12.0f);
        const auto top = track.removeFromTop(5.0f);
        track.removeFromTop(2.0f);
        const auto bottom = track;
        g.setColour(grid);
        g.fillRoundedRectangle(top, 2.0f);
        g.fillRoundedRectangle(bottom, 2.0f);
        // Scale: 0 .. 60% side energy fills the bar (beyond that is unusually wide).
        auto fill = [](juce::Rectangle<float> t, float w) { return t.withWidth(t.getWidth() * juce::jlimit(0.0f, 1.0f, w / 0.6f)); };
        g.setColour(mix);
        g.fillRoundedRectangle(fill(top, mixW), 2.0f);
        g.setColour(reference.withAlpha(refAlpha));
        g.fillRoundedRectangle(fill(bottom, refW), 2.0f);

        g.setFont(font(13.0f, true));
        g.setColour(mix);
        g.drawText(juce::String(juce::roundToInt(mixW * 100.0f)) + "%", values.removeFromLeft(42), juce::Justification::centredRight);
        g.setColour(reference.withAlpha(refAlpha));
        g.drawText(juce::String(juce::roundToInt(refW * 100.0f)) + "%", values, juce::Justification::centredRight);
    };

    const int rowH = juce::jmin(30, r.getHeight() / 5);
    drawCorrelation(r.removeFromTop(rowH));
    drawWidth(r.removeFromTop(rowH), "Width", avg ? data.mix.averageWidth : data.mix.width,
              avg ? data.ref.averageWidth : data.ref.width);
    const auto& mixRanges = avg ? data.mix.rangeWidthAverage : data.mix.rangeWidthLive;
    const auto& refRanges = avg ? data.ref.rangeWidthAverage : data.ref.rangeWidthLive;
    const char* names[] = {"  Lows", "  Mids", "  Highs"};
    for (int i = 0; i < 3; ++i)
        drawWidth(r.removeFromTop(rowH), names[i], mixRanges[static_cast<size_t>(i)], refRanges[static_cast<size_t>(i)]);
}

// ============================================================ TonalPanel

TonalPanel::TonalPanel() {
    for (auto* b : {&liveButton, &averageButton}) {
        addAndMakeVisible(b);
        b->setClickingTogglesState(true);
        b->setRadioGroupId(1001);
    }
    liveButton.setToggleState(true, juce::dontSendNotification);
    liveButton.setTooltip("Last few seconds");
    averageButton.setTooltip("Everything since the last reset");
    liveButton.onClick = [this] {
        if (onModeChanged && liveButton.getToggleState()) onModeChanged(false);
    };
    averageButton.onClick = [this] {
        if (onModeChanged && averageButton.getToggleState()) onModeChanged(true);
    };
}

void TonalPanel::resized() {
    averageButton.setBounds(getWidth() - 84, 10, 70, 22);
    liveButton.setBounds(getWidth() - 140, 10, 52, 22);
}

void TonalPanel::ShownCurve::update(bool hasData, const Bands& target) {
    if (!hasData) {
        valid = false;
        return;
    }
    if (!valid) {
        values = target;
        valid = true;
        return;
    }
    // Called at 60 Hz: covers ~90% of a change in about 100 ms.
    constexpr float ease = 0.3f;
    for (size_t b = 0; b < values.size(); ++b) values[b] += ease * (target[b] - values[b]);
}

void TonalPanel::setData(const DisplayData& d) {
    data = d;
    shownMix.update(d.mix.hasTonal, d.showAverage ? d.mix.tonalAverage : d.mix.tonalLive);
    shownRef.update(d.ref.hasTonal, d.showAverage ? d.ref.tonalAverage : d.ref.tonalLive);
    repaint();
}

juce::Rectangle<float> TonalPanel::graphArea() const {
    auto r = getLocalBounds().reduced(14, 10).toFloat();
    r.removeFromTop(34.0f);
    r.removeFromLeft(30.0f);
    r.removeFromBottom(18.0f);
    return r.withTrimmedBottom(r.getHeight() * 0.28f + 10.0f);
}

juce::Rectangle<float> TonalPanel::diffArea() const {
    const auto g = graphArea();
    auto r = getLocalBounds().reduced(14, 10).toFloat();
    r.removeFromBottom(18.0f);
    return juce::Rectangle<float>(g.getX(), g.getBottom() + 10.0f, g.getWidth(), r.getBottom() - g.getBottom() - 10.0f);
}

void TonalPanel::paint(juce::Graphics& g) {
    drawPanel(g, getLocalBounds().toFloat());
    auto titleRow = getLocalBounds().reduced(14, 10).removeFromTop(22);
    drawPanelTitle(g, titleRow, "Tonal balance");

    // Legend
    g.setFont(font(11.0f, true));
    auto legend = titleRow.withTrimmedLeft(120).withTrimmedRight(150);
    g.setColour(mix);
    g.drawText("MIX", legend.removeFromLeft(40), juce::Justification::centredLeft);
    g.setColour(reference);
    g.drawText("REFERENCE", legend.removeFromLeft(80), juce::Justification::centredLeft);

    const auto area = graphArea();
    const auto diff = diffArea();
    constexpr float minHz = 20.0f, maxHz = 20000.0f;
    auto xFor = [&](float hz) {
        return area.getX() + area.getWidth() * std::log(hz / minHz) / std::log(maxHz / minHz);
    };
    constexpr float topDb = 0.0f, bottomDb = -42.0f;
    auto yFor = [&](float db) {
        return area.getY() + area.getHeight() * (topDb - juce::jlimit(bottomDb, topDb, db)) / (topDb - bottomDb);
    };

    // Grid
    g.setFont(font(10.0f));
    for (float hz : {50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f}) {
        const float x = xFor(hz);
        g.setColour(grid);
        g.drawVerticalLine(juce::roundToInt(x), area.getY(), diff.getBottom());
        g.setColour(textFaint);
        const auto label = hz >= 1000.0f ? juce::String(hz / 1000.0f, 0) + "k" : juce::String(juce::roundToInt(hz));
        g.drawText(label, juce::Rectangle<float>(x - 20.0f, diff.getBottom() + 2.0f, 40.0f, 14.0f), juce::Justification::centred);
    }
    for (float db = topDb; db >= bottomDb; db -= 6.0f) {
        const float y = yFor(db);
        g.setColour(grid);
        g.drawHorizontalLine(juce::roundToInt(y), area.getX(), area.getRight());
        g.setColour(textFaint);
        g.drawText(juce::String(juce::roundToInt(db)), juce::Rectangle<float>(area.getX() - 30.0f, y - 7.0f, 26.0f, 14.0f),
                   juce::Justification::centredRight);
    }

    const auto& centres = TonalAnalyser::bandCentres;

    auto drawCurve = [&](const ShownCurve& curve, juce::Colour c) {
        if (!curve.valid) return;
        const auto& bands = curve.values;
        juce::Path p;
        for (size_t b = 0; b < bands.size(); ++b) {
            const juce::Point<float> pt{xFor(centres[b]), yFor(bands[b])};
            if (b == 0) p.startNewSubPath(pt);
            else p.lineTo(pt);
        }
        juce::Path fill(p);
        fill.lineTo(xFor(centres.back()), area.getBottom());
        fill.lineTo(xFor(centres.front()), area.getBottom());
        fill.closeSubPath();
        g.setColour(c.withAlpha(0.08f));
        g.fillPath(fill);
        g.setColour(c);
        g.strokePath(p, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    };
    drawCurve(shownRef, data.refLive ? reference : reference.withAlpha(0.5f));
    drawCurve(shownMix, mix);

    if (!shownMix.valid && !shownRef.valid) {
        g.setColour(textFaint);
        g.setFont(font(13.0f));
        g.drawText("Play your mix and the reference to compare their tonal balance", area, juce::Justification::centred);
    }

    // Difference strip: positive = mix has more energy in that band than the reference.
    g.setColour(background.withAlpha(0.6f));
    g.fillRect(diff);
    const float zeroY = diff.getCentreY();
    g.setColour(textFaint);
    g.drawHorizontalLine(juce::roundToInt(zeroY), diff.getX(), diff.getRight());
    g.setFont(font(10.0f));
    g.drawText("+6", juce::Rectangle<float>(diff.getX() - 30.0f, diff.getY() - 2.0f, 26.0f, 12.0f), juce::Justification::centredRight);
    g.drawText("-6", juce::Rectangle<float>(diff.getX() - 30.0f, diff.getBottom() - 10.0f, 26.0f, 12.0f), juce::Justification::centredRight);
    g.setColour(textDim);
    g.drawText("MIX vs REF", diff.reduced(6.0f, 2.0f), juce::Justification::topLeft);

    if (shownMix.valid && shownRef.valid) {
        const auto& m = shownMix.values;
        const auto& rf = shownRef.values;
        for (size_t b = 0; b < centres.size(); ++b) {
            const float d = juce::jlimit(-6.0f, 6.0f, m[b] - rf[b]);
            const float x0 = b == 0 ? xFor(centres[b]) : (xFor(centres[b - 1]) + xFor(centres[b])) * 0.5f;
            const float x1 = b + 1 == centres.size() ? xFor(centres[b]) : (xFor(centres[b]) + xFor(centres[b + 1])) * 0.5f;
            const float y = zeroY - d / 6.0f * (diff.getHeight() * 0.5f - 2.0f);
            const auto bar = juce::Rectangle<float>::leftTopRightBottom(x0 + 1.0f, juce::jmin(y, zeroY), x1 - 1.0f, juce::jmax(y, zeroY));
            g.setColour((d >= 0 ? mix : reference).withAlpha(std::abs(d) < 1.0f ? 0.35f : 0.85f));
            g.fillRect(bar);
        }
    }

    drawHover(g, xFor, yFor);
}

// ------------------------------------------------------------ hover readout

namespace {
constexpr float kMinHz = 20.0f, kMaxHz = 20000.0f;

juce::String formatHz(float hz) {
    if (hz >= 1000.0f) return juce::String(hz / 1000.0f, hz >= 10000.0f ? 1 : 2) + " kHz";
    return juce::String(juce::roundToInt(hz)) + " Hz";
}
}  // namespace

void TonalPanel::mouseMove(const juce::MouseEvent& e) { updateHover(e.position); }
void TonalPanel::mouseDrag(const juce::MouseEvent& e) { updateHover(e.position); }
void TonalPanel::mouseExit(const juce::MouseEvent&) { updateHover({-1.0f, -1.0f}); }

void TonalPanel::updateHover(juce::Point<float> pos) {
    const auto area = graphArea();
    const auto both = area.getUnion(diffArea());
    const float x = both.contains(pos) ? juce::jlimit(area.getX(), area.getRight(), pos.x) : -1.0f;
    if (x != hoverX) {
        hoverX = x;
        repaint();
    }
}

void TonalPanel::drawHover(juce::Graphics& g, const std::function<float(float)>& xFor,
                           const std::function<float(float)>& yFor) {
    if (hoverX < 0.0f) return;
    const auto area = graphArea();
    const auto diff = diffArea();

    // Frequency under the cursor, and the 1/3-octave band it falls in.
    const float hz = kMinHz * std::pow(kMaxHz / kMinHz, (hoverX - area.getX()) / area.getWidth());
    const auto& centres = TonalAnalyser::bandCentres;
    size_t band = 0;
    for (size_t b = 1; b < centres.size(); ++b)
        if (std::abs(std::log(hz / centres[b])) < std::abs(std::log(hz / centres[band]))) band = b;

    // Cursor line, and the band it reads from.
    const float bx = xFor(centres[band]);
    const float halfBand = (xFor(centres[band] * 1.122f) - xFor(centres[band] / 1.122f)) * 0.5f;
    g.setColour(text.withAlpha(0.06f));
    g.fillRect(juce::Rectangle<float>(bx - halfBand, area.getY(), halfBand * 2.0f, diff.getBottom() - area.getY()));
    g.setColour(text.withAlpha(0.45f));
    g.drawVerticalLine(juce::roundToInt(hoverX), area.getY(), diff.getBottom());

    const bool hasMix = shownMix.valid, hasRef = shownRef.valid;
    auto dot = [&](const ShownCurve& c, juce::Colour col) {
        const float y = yFor(c.values[band]);
        g.setColour(background);
        g.fillEllipse(bx - 5.0f, y - 5.0f, 10.0f, 10.0f);
        g.setColour(col);
        g.fillEllipse(bx - 3.5f, y - 3.5f, 7.0f, 7.0f);
    };
    if (hasRef) dot(shownRef, reference);
    if (hasMix) dot(shownMix, mix);

    // Readout box.
    juce::StringArray lines;
    juce::Array<juce::Colour> colours;
    lines.add(formatHz(hz));
    colours.add(text);
    if (hasMix) {
        lines.add("Mix  " + juce::String(shownMix.values[band], 1) + " dB");
        colours.add(mix);
    }
    if (hasRef) {
        lines.add("Ref  " + juce::String(shownRef.values[band], 1) + " dB");
        colours.add(reference);
    }
    if (hasMix && hasRef) {
        const float d = shownMix.values[band] - shownRef.values[band];
        if (std::abs(d) < 1.0f) {
            lines.add("Matches the reference");
            colours.add(textDim);
        } else {
            lines.add((d < 0 ? "Boost ~" : "Cut ~") + juce::String(std::abs(d), 1) + " dB around " +
                      formatHz(centres[band]));
            colours.add(d < 0 ? reference : mix);
        }
    }

    const juce::Font headFont{font(13.0f, true)}, bodyFont{font(12.0f)};
    float w = 0;
    for (int i = 0; i < lines.size(); ++i)
        w = juce::jmax(w, juce::GlyphArrangement::getStringWidth(i == 0 ? headFont : bodyFont, lines[i]));
    const float lineH = 17.0f, boxW = w + 20.0f, boxH = lines.size() * lineH + 10.0f;
    float boxX = hoverX + 14.0f;
    if (boxX + boxW > area.getRight()) boxX = hoverX - 14.0f - boxW;
    auto box = juce::Rectangle<float>(boxX, area.getY() + 6.0f, boxW, boxH);

    g.setColour(background.withAlpha(0.92f));
    g.fillRoundedRectangle(box, 6.0f);
    g.setColour(textFaint.withAlpha(0.6f));
    g.drawRoundedRectangle(box, 6.0f, 1.0f);
    auto textArea = box.reduced(10.0f, 5.0f);
    for (int i = 0; i < lines.size(); ++i) {
        g.setFont(i == 0 ? headFont : bodyFont);
        g.setColour(colours[i]);
        g.drawText(lines[i], textArea.removeFromTop(lineH), juce::Justification::centredLeft);
    }
}

}  // namespace rc
