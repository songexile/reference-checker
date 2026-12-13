// Placeholder for platforms without a stream implementation yet (macOS: Core Audio process taps).
#include "StreamSource.h"

struct StreamSource::Impl {
    juce::String target;
};

StreamSource::StreamSource(AudioCallback) : impl(std::make_unique<Impl>()) {}
StreamSource::~StreamSource() = default;

void StreamSource::setTargetApp(const juce::String& exeName) { impl->target = exeName; }
juce::String StreamSource::getTargetApp() const { return impl->target; }
std::vector<StreamSource::AppInfo> StreamSource::getAvailableApps() const { return {}; }
void StreamSource::setEngaged(bool) noexcept {}
void StreamSource::setReferenceAudible(bool) noexcept {}
void StreamSource::setReferenceGainDb(float) noexcept {}
StreamSource::Status StreamSource::getStatus() const noexcept { return Status::error; }
bool StreamSource::isReceivingAudio() const noexcept { return false; }

juce::String StreamSource::displayNameFor(const juce::String& exeName) {
    return exeName.upToLastOccurrenceOf(".", false, true);
}
