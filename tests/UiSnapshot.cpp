// Renders UI panels to PNG files with made-up data, so layout can be checked without running
// the plugin or touching the mouse. Usage: UiSnapshot.exe <output folder>
#include "ui/Components.h"

#include <cmath>

namespace {

rc::AnalysisSnapshot fakeSignal(float lowShelfDb, float presenceDb) {
    rc::AnalysisSnapshot s;
    s.hasTonal = true;
    for (size_t b = 0; b < s.tonalLive.size(); ++b) {
        const float hz = rc::TonalAnalyser::bandCentres[b];
        float db = -14.0f - 3.0f * std::log2(hz / 100.0f) * (hz > 100.0f ? 1.0f : -0.6f);  // rough music slope
        if (hz <= 250.0f) db += lowShelfDb;
        if (hz >= 2000.0f && hz <= 5000.0f) db += presenceDb;
        s.tonalLive[b] = s.tonalAverage[b] = db;
    }
    s.momentary = s.shortTerm = s.integrated = -12.0f;
    s.secondsWithSignal = 10.0;
    return s;
}

void hover(juce::Component& c, juce::Point<float> pos) {
    auto source = juce::Desktop::getInstance().getMainMouseSource();
    const auto now = juce::Time::getCurrentTime();
    const juce::MouseEvent e(source, pos, {}, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, pos, now, 0, false);
    c.mouseMove(e);
}

void save(juce::Component& c, const juce::File& file) {
    const auto image = c.createComponentSnapshot(c.getLocalBounds(), true, 1.0f);
    file.deleteFile();
    juce::FileOutputStream out(file);
    juce::PNGImageFormat().writeImageToStream(image, out);
    std::printf("saved %s\n", file.getFullPathName().toRawUTF8());
}

}  // namespace

int main(int argc, char** argv) {
    const juce::ScopedJuceInitialiser_GUI gui;
    const juce::File dir = argc > 1 ? juce::File(juce::String(argv[1])) : juce::File::getCurrentWorkingDirectory();
    dir.createDirectory();

    rc::theme::LookAndFeel lnf;
    juce::LookAndFeel::setDefaultLookAndFeel(&lnf);

    rc::TonalPanel panel;
    panel.setSize(620, 300);
    rc::DisplayData d;
    d.mix = fakeSignal(3.0f, -4.0f);  // mix: too much low end, not enough presence
    d.ref = fakeSignal(0.0f, 0.0f);
    d.refLive = true;
    panel.setData(d);

    // Frequency -> x inside the graph, mirroring TonalPanel's log axis (graph spans x = 44..606).
    auto xAt = [](float hz) { return 44.0f + 562.0f * std::log(hz / 20.0f) / std::log(1000.0f); };
    hover(panel, {xAt(160.0f), 120.0f});
    save(panel, dir.getChildFile("tonal-hover-low.png"));
    hover(panel, {xAt(3150.0f), 120.0f});
    save(panel, dir.getChildFile("tonal-hover-presence.png"));
    hover(panel, {xAt(12500.0f), 200.0f});
    save(panel, dir.getChildFile("tonal-hover-right-edge.png"));

    juce::LookAndFeel::setDefaultLookAndFeel(nullptr);
    return 0;
}
