// Windows stream source: per-app audio sessions (mute/level) + WASAPI process loopback capture.
#include "StreamSource.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_data_structures/juce_data_structures.h>

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <audiopolicy.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <set>

using Microsoft::WRL::ComPtr;

namespace {

// ------------------------------------------------------------------ processes

struct ProcInfo {
    DWORD parent = 0;
    juce::String name;
};

using ProcessMap = std::map<DWORD, ProcInfo>;

ProcessMap snapshotProcesses() {
    ProcessMap procs;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return procs;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            procs[pe.th32ProcessID] = {pe.th32ParentProcessID, juce::String(pe.szExeFile)};
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return procs;
}

// Walks up the parent chain while the parent has the same executable name, so that e.g. a
// browser's audio child process maps to the browser's main process.
DWORD rootOf(const ProcessMap& procs, DWORD pid) {
    auto it = procs.find(pid);
    if (it == procs.end()) return 0;
    for (int guard = 0; guard < 64; ++guard) {
        auto parent = procs.find(it->second.parent);
        if (parent == procs.end() || parent->first == it->first ||
            !parent->second.name.equalsIgnoreCase(it->second.name))
            return it->first;
        it = parent;
    }
    return it->first;
}

DWORD findRootByName(const ProcessMap& procs, const juce::String& exe) {
    for (const auto& [pid, info] : procs)
        if (info.name.equalsIgnoreCase(exe) && rootOf(procs, pid) == pid) return pid;
    return 0;
}

// ------------------------------------------------------------------ sessions

struct FoundSession {
    ComPtr<ISimpleAudioVolume> volume;
    juce::String instanceId;
    DWORD rootPid = 0;
    juce::String rootExe;
};

std::vector<FoundSession> enumerateSessions(const ProcessMap& procs) {
    std::vector<FoundSession> out;
    ComPtr<IMMDeviceEnumerator> devEnum;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devEnum))))
        return out;
    ComPtr<IMMDeviceCollection> devices;
    if (FAILED(devEnum->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices))) return out;

    UINT deviceCount = 0;
    devices->GetCount(&deviceCount);
    for (UINT d = 0; d < deviceCount; ++d) {
        ComPtr<IMMDevice> device;
        ComPtr<IAudioSessionManager2> manager;
        ComPtr<IAudioSessionEnumerator> sessions;
        if (FAILED(devices->Item(d, &device))) continue;
        if (FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, &manager))) continue;
        if (FAILED(manager->GetSessionEnumerator(&sessions))) continue;

        int count = 0;
        sessions->GetCount(&count);
        for (int i = 0; i < count; ++i) {
            ComPtr<IAudioSessionControl> control;
            ComPtr<IAudioSessionControl2> control2;
            if (FAILED(sessions->GetSession(i, &control)) || FAILED(control.As(&control2))) continue;
            if (control2->IsSystemSoundsSession() == S_OK) continue;

            AudioSessionState state{};
            if (FAILED(control->GetState(&state)) || state == AudioSessionStateExpired) continue;

            DWORD pid = 0;
            if (FAILED(control2->GetProcessId(&pid)) || pid == 0) continue;
            const DWORD root = rootOf(procs, pid);
            if (root == 0) continue;

            FoundSession found;
            if (FAILED(control.As(&found.volume))) continue;
            LPWSTR id = nullptr;
            if (SUCCEEDED(control2->GetSessionInstanceIdentifier(&id)) && id != nullptr) {
                found.instanceId = juce::String(id);
                CoTaskMemFree(id);
            }
            found.rootPid = root;
            found.rootExe = procs.at(root).name;
            out.push_back(std::move(found));
        }
    }
    return out;
}

// ------------------------------------------------------------------ loopback activation

class ActivationHandler
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          Microsoft::WRL::FtmBase, IActivateAudioInterfaceCompletionHandler> {
public:
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HRESULT result = E_FAIL;
    ComPtr<IAudioClient> client;

    ~ActivationHandler() override { CloseHandle(done); }

    STDMETHOD(ActivateCompleted)(IActivateAudioInterfaceAsyncOperation* op) override {
        HRESULT activateResult = E_FAIL;
        ComPtr<IUnknown> unknown;
        result = op->GetActivateResult(&activateResult, &unknown);
        if (SUCCEEDED(result)) result = activateResult;
        if (SUCCEEDED(result)) result = unknown.As(&client);
        SetEvent(done);
        return S_OK;
    }
};

HRESULT activateProcessLoopback(DWORD pid, ComPtr<IAudioClient>& client) {
    AUDIOCLIENT_ACTIVATION_PARAMS params{};
    params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    params.ProcessLoopbackParams.TargetProcessId = pid;
    params.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;

    PROPVARIANT pv{};
    pv.vt = VT_BLOB;
    pv.blob.cbSize = sizeof(params);
    pv.blob.pBlobData = reinterpret_cast<BYTE*>(&params);

    auto handler = Microsoft::WRL::Make<ActivationHandler>();
    ComPtr<IActivateAudioInterfaceAsyncOperation> op;
    HRESULT hr = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient), &pv,
                                             handler.Get(), &op);
    if (FAILED(hr)) return hr;
    if (WaitForSingleObject(handler->done, 5000) != WAIT_OBJECT_0) return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    if (FAILED(handler->result)) return handler->result;
    client = handler->client;
    return S_OK;
}

}  // namespace

// ------------------------------------------------------------------ crash journal
//
// Before changing an app's session we record its original mute/level on disk, and remove
// the record once restored. If the host crashes while the app is muted, the next run finds
// the record and restores the real originals instead of treating "muted" as normal.
class SessionJournal {
public:
    SessionJournal() {
        juce::PropertiesFile::Options o;
        o.applicationName = "session-journal";
        o.filenameSuffix = ".xml";
        o.folderName = "Reference Checker";
        o.osxLibrarySubFolder = "Application Support";
        file = std::make_unique<juce::PropertiesFile>(o);
    }

    bool lookup(const juce::String& id, BOOL& mute, float& level) const {
        const auto v = file->getValue(key(id));
        if (v.isEmpty()) return false;
        mute = v.upToFirstOccurrenceOf("|", false, false).getIntValue() != 0 ? TRUE : FALSE;
        level = v.fromFirstOccurrenceOf("|", false, false).getFloatValue();
        return true;
    }

    void record(const juce::String& id, BOOL mute, float level) {
        file->setValue(key(id), juce::String(mute ? 1 : 0) + "|" + juce::String(level, 4));
        file->saveIfNeeded();
    }

    void forget(const juce::String& id) {
        file->removeValue(key(id));
        file->saveIfNeeded();
    }

private:
    static juce::String key(const juce::String& id) { return "s" + juce::String::toHexString(id.hashCode64()); }
    std::unique_ptr<juce::PropertiesFile> file;
};

// ====================================================================== Impl

struct StreamSource::Impl : public juce::Thread {
    explicit Impl(AudioCallback cb) : juce::Thread("Reference stream"), callback(std::move(cb)) {
        startThread(juce::Thread::Priority::high);
    }

    ~Impl() override { stopThread(3000); }

    // ---- shared state
    AudioCallback callback;
    mutable juce::CriticalSection lock;
    juce::String targetExe;           // guarded by lock
    std::vector<AppInfo> availableApps;  // guarded by lock

    std::atomic<bool> engaged{true};
    std::atomic<bool> audible{false};
    std::atomic<float> gainDb{0.0f};
    std::atomic<int> status{static_cast<int>(Status::noTarget)};
    std::atomic<juce::uint32> lastAudioMs{0};

    // ---- capture-thread state
    struct ManagedSession {
        ComPtr<ISimpleAudioVolume> volume;
        juce::String instanceId;
        BOOL originalMute = FALSE;
        float originalLevel = 1.0f;
    };

    struct AppliedState {
        bool engaged = false, mute = false;
        float level = -1.0f;
        bool operator!=(const AppliedState& o) const {
            return engaged != o.engaged || mute != o.mute || level != o.level;
        }
    };

    // -120 dB: inaudible, yet Windows still passes the audio to the capture as exact floats
    // (verified down to 1e-6 with prototypes/capture-probe --stealth-test).
    static constexpr float hiddenLevel = 1.0e-6f;

    std::vector<ManagedSession> sessions;
    SessionJournal journal;
    AppliedState applied;
    bool hasApplied = false;
    juce::uint32 settleUntilMs = 0;

    DWORD capturedPid = 0;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    HANDLE captureEvent = nullptr;
    std::vector<float> left, right;

    void run() override {
        if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {
            status = static_cast<int>(Status::error);
            return;
        }
        captureEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        left.resize(48000);
        right.resize(48000);

        juce::uint32 lastScan = 0;
        juce::String lastTarget = "\x01";  // force an initial scan

        while (!threadShouldExit()) {
            const auto now = juce::Time::getMillisecondCounter();
            juce::String target;
            {
                const juce::ScopedLock sl(lock);
                target = targetExe;
            }
            if (target != lastTarget || now - lastScan > 1000) {
                scan(target, target != lastTarget);
                lastScan = now;
                lastTarget = target;
            }

            applyState();

            if (client != nullptr) {
                WaitForSingleObject(captureEvent, 10);
                drainCapture();
            } else {
                wait(20);
            }
        }

        releaseTarget();
        CloseHandle(captureEvent);
        CoUninitialize();
    }

    void scan(const juce::String& target, bool targetChanged) {
        const auto procs = snapshotProcesses();
        const auto found = enumerateSessions(procs);
        const DWORD ownRoot = rootOf(procs, GetCurrentProcessId());

        std::vector<AppInfo> apps;
        for (const auto& s : found) {
            if (s.rootPid == ownRoot) continue;
            AppInfo info{s.rootExe, displayNameFor(s.rootExe)};
            if (std::find(apps.begin(), apps.end(), info) == apps.end()) apps.push_back(info);
        }
        std::sort(apps.begin(), apps.end(),
                  [](const AppInfo& a, const AppInfo& b) { return a.displayName.compareIgnoreCase(b.displayName) < 0; });
        {
            const juce::ScopedLock sl(lock);
            availableApps = std::move(apps);
        }

        if (targetChanged) releaseTarget();
        if (target.isEmpty()) {
            status = static_cast<int>(Status::noTarget);
            return;
        }

        const DWORD rootPid = findRootByName(procs, target);
        if (rootPid == 0) {
            releaseTarget();
            status = static_cast<int>(Status::notRunning);
            return;
        }

        if (rootPid != capturedPid) {
            releaseTarget();
            if (!startCapture(rootPid)) {
                status = static_cast<int>(Status::error);
                return;
            }
        }

        // Track the target's sessions; new ones get the current state applied right away.
        std::vector<ManagedSession> current;
        for (const auto& s : found) {
            if (s.rootPid != rootPid) continue;
            auto existing = std::find_if(sessions.begin(), sessions.end(),
                                         [&](const ManagedSession& m) { return m.instanceId == s.instanceId; });
            if (existing != sessions.end()) {
                current.push_back(*existing);
                continue;
            }
            ManagedSession m;
            m.volume = s.volume;
            m.instanceId = s.instanceId;
            if (!journal.lookup(m.instanceId, m.originalMute, m.originalLevel)) {
                m.volume->GetMute(&m.originalMute);
                m.volume->GetMasterVolume(&m.originalLevel);
                journal.record(m.instanceId, m.originalMute, m.originalLevel);
            }
            if (hasApplied) applyTo(m, applied);
            current.push_back(std::move(m));
        }
        sessions = std::move(current);
        status = static_cast<int>(Status::connected);
    }

    bool startCapture(DWORD pid) {
        if (FAILED(activateProcessLoopback(pid, client))) return false;

        WAVEFORMATEX fmt{};
        fmt.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
        fmt.nChannels = 2;
        fmt.nSamplesPerSec = static_cast<DWORD>(captureSampleRate);
        fmt.wBitsPerSample = 32;
        fmt.nBlockAlign = 8;
        fmt.nAvgBytesPerSec = fmt.nSamplesPerSec * fmt.nBlockAlign;

        const DWORD flags =
            AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM;
        if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 1000000, 0, &fmt, nullptr)) ||
            FAILED(client->SetEventHandle(captureEvent)) || FAILED(client->GetService(IID_PPV_ARGS(&capture))) ||
            FAILED(client->Start())) {
            capture.Reset();
            client.Reset();
            return false;
        }
        capturedPid = pid;
        return true;
    }

    void releaseTarget() {
        for (auto& s : sessions) {
            s.volume->SetMute(s.originalMute, nullptr);
            s.volume->SetMasterVolume(s.originalLevel, nullptr);
            journal.forget(s.instanceId);
        }
        sessions.clear();
        hasApplied = false;
        if (client != nullptr) client->Stop();
        capture.Reset();
        client.Reset();
        capturedPid = 0;
    }

    static void applyTo(ManagedSession& s, const AppliedState& state) {
        if (!state.engaged) {
            s.volume->SetMute(s.originalMute, nullptr);
            s.volume->SetMasterVolume(s.originalLevel, nullptr);
        } else {
            s.volume->SetMasterVolume(state.level, nullptr);
            s.volume->SetMute(FALSE, nullptr);
        }
    }

    void applyState() {
        AppliedState wanted;
        wanted.engaged = engaged.load();
        // Never mute: muting also silences the capture. While A is selected the app is
        // turned down to an inaudible level instead, and the capture is scaled back up.
        wanted.mute = false;
        wanted.level = audible.load()
                           ? juce::jlimit(hiddenLevel, 1.0f, juce::Decibels::decibelsToGain(gainDb.load(), -100.0f))
                           : hiddenLevel;

        if (hasApplied && !(wanted != applied)) return;

        for (auto& s : sessions) applyTo(s, wanted);
        applied = wanted;
        hasApplied = true;

        // Windows ramps session volume changes; skip captured audio until the ramp is over
        // so the compensation (1 / level) is right for every sample delivered.
        settleUntilMs = juce::Time::getMillisecondCounter() + 150;
    }

    void drainCapture() {
        UINT32 packet = 0;
        while (SUCCEEDED(capture->GetNextPacketSize(&packet)) && packet > 0) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            if (FAILED(capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;

            const int n = static_cast<int>(juce::jmin<UINT32>(frames, static_cast<UINT32>(left.size())));
            float peak = 0.0f;
            if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) == 0) {
                const auto* interleaved = reinterpret_cast<const float*>(data);
                for (int i = 0; i < n; ++i) {
                    left[(size_t) i] = interleaved[2 * i];
                    right[(size_t) i] = interleaved[2 * i + 1];
                    peak = juce::jmax(peak, std::abs(left[(size_t) i]), std::abs(right[(size_t) i]));
                }
            } else {
                std::fill_n(left.begin(), n, 0.0f);
                std::fill_n(right.begin(), n, 0.0f);
            }
            capture->ReleaseBuffer(frames);

            const auto now = juce::Time::getMillisecondCounter();
            const bool deliver = hasApplied && applied.engaged && now >= settleUntilMs;
            if (!deliver) continue;

            // Undo the session gain so analysis sees the app's level at 100%.
            const float compensation = 1.0f / applied.level;
            if (peak * compensation > 1.0e-5f) lastAudioMs = now;

            if (callback) {
                juce::FloatVectorOperations::multiply(left.data(), compensation, n);
                juce::FloatVectorOperations::multiply(right.data(), compensation, n);
                callback(left.data(), right.data(), n);
            }
        }
    }
};

// ====================================================================== public API

StreamSource::StreamSource(AudioCallback callback) : impl(std::make_unique<Impl>(std::move(callback))) {}
StreamSource::~StreamSource() = default;

void StreamSource::setTargetApp(const juce::String& exeName) {
    const juce::ScopedLock sl(impl->lock);
    impl->targetExe = exeName;
}

juce::String StreamSource::getTargetApp() const {
    const juce::ScopedLock sl(impl->lock);
    return impl->targetExe;
}

std::vector<StreamSource::AppInfo> StreamSource::getAvailableApps() const {
    const juce::ScopedLock sl(impl->lock);
    return impl->availableApps;
}

void StreamSource::setEngaged(bool engaged) noexcept { impl->engaged = engaged; }
void StreamSource::setReferenceAudible(bool audible) noexcept { impl->audible = audible; }
void StreamSource::setReferenceGainDb(float gainDb) noexcept { impl->gainDb = juce::jmin(gainDb, 0.0f); }

StreamSource::Status StreamSource::getStatus() const noexcept { return static_cast<Status>(impl->status.load()); }

bool StreamSource::isReceivingAudio() const noexcept {
    return juce::Time::getMillisecondCounter() - impl->lastAudioMs.load() < 500;
}

juce::String StreamSource::displayNameFor(const juce::String& exeName) {
    static const std::map<juce::String, juce::String> known{
        {"spotify.exe", "Spotify"},       {"applemusic.exe", "Apple Music"}, {"tidal.exe", "TIDAL"},
        {"deezer.exe", "Deezer"},         {"qobuz.exe", "Qobuz"},             {"amazon music.exe", "Amazon Music"},
        {"chrome.exe", "Chrome"},         {"msedge.exe", "Edge"},             {"firefox.exe", "Firefox"},
        {"brave.exe", "Brave"},           {"opera.exe", "Opera"},             {"vivaldi.exe", "Vivaldi"},
        {"arc.exe", "Arc"},               {"soundcloud.exe", "SoundCloud"},   {"youtube music.exe", "YouTube Music"},
    };
    const auto it = known.find(exeName.toLowerCase());
    if (it != known.end()) return it->second;
    return exeName.upToLastOccurrenceOf(".", false, true);
}
