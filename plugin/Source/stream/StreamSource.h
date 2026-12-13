#pragma once

#include <juce_core/juce_core.h>

#include <functional>
#include <memory>
#include <vector>

// Connects the plugin to a streaming app running on the same computer.
//
// "Switch mode" (Windows): the app keeps playing to the speakers itself. When A (mix) is
// selected the app is muted through its Windows audio session; when B (reference) is
// selected it is unmuted at the chosen reference level. While audible, the app's audio is
// also captured (WASAPI process loopback) so the plugin can analyse it.
//
// All public methods are thread-safe; the setters are cheap enough for the audio thread.
class StreamSource {
public:
    enum class Status { noTarget, notRunning, connected, error };

    struct AppInfo {
        juce::String exeName;      // e.g. "Spotify.exe"
        juce::String displayName;  // e.g. "Spotify"
        bool operator==(const AppInfo& o) const { return exeName == o.exeName; }
    };

    // Called on the capture thread with the reference audio, already compensated for the
    // reference gain (so it is the app's level at 100% volume).
    using AudioCallback = std::function<void(const float* left, const float* right, int numFrames)>;

    static constexpr double captureSampleRate = 48000.0;

    explicit StreamSource(AudioCallback callback);
    ~StreamSource();

    void setTargetApp(const juce::String& exeName);
    juce::String getTargetApp() const;

    // Apps that currently have an audio session (i.e. have played sound since they started).
    std::vector<AppInfo> getAvailableApps() const;

    // When not engaged (plugin bypassed or removed) the app's own mute/volume are restored.
    void setEngaged(bool engaged) noexcept;
    void setReferenceAudible(bool audible) noexcept;
    void setReferenceGainDb(float gainDb) noexcept;  // <= 0 dB

    Status getStatus() const noexcept;
    bool isReceivingAudio() const noexcept;  // non-silent audio captured in the last 0.5 s

    static juce::String displayNameFor(const juce::String& exeName);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;

    JUCE_DECLARE_NON_COPYABLE(StreamSource)
};
