// capture-probe: milestone 0 feasibility spike.
//
// Answers two questions on Windows:
//   1. Can we capture one app's audio (e.g. Spotify.exe) with WASAPI process loopback?
//   2. If we mute that app's audio session (so it no longer reaches the speakers),
//      does the loopback capture keep receiving audio? If yes, "no routing" works:
//      the plugin can silence the app and play it back through the DAW instead.
//
// It never writes audio anywhere; it only prints levels.
//
// Usage:
//   capture-probe <process.exe | pid> [--seconds N] [--mute-test]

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
#include <cstdio>
#include <cwchar>
#include <map>
#include <set>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

static std::atomic<bool> g_stop{false};

static BOOL WINAPI onCtrl(DWORD) {
    g_stop = true;
    return TRUE;
}

static void fail(const char* what, HRESULT hr) {
    std::fprintf(stderr, "ERROR: %s failed (hr=0x%08lX)\n", what, static_cast<unsigned long>(hr));
}

// ---------------------------------------------------------------- process tree

struct ProcInfo {
    DWORD parent;
    std::wstring name;
};

static std::map<DWORD, ProcInfo> snapshotProcesses() {
    std::map<DWORD, ProcInfo> procs;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return procs;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            procs[pe.th32ProcessID] = {pe.th32ParentProcessID, pe.szExeFile};
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return procs;
}

// Root process: a process with the given name whose parent does not share that name.
static DWORD findRootPid(const std::map<DWORD, ProcInfo>& procs, const std::wstring& name) {
    for (const auto& [pid, info] : procs) {
        if (_wcsicmp(info.name.c_str(), name.c_str()) != 0) continue;
        auto parent = procs.find(info.parent);
        if (parent == procs.end() || _wcsicmp(parent->second.name.c_str(), name.c_str()) != 0) return pid;
    }
    return 0;
}

static std::set<DWORD> processTree(const std::map<DWORD, ProcInfo>& procs, DWORD root) {
    std::set<DWORD> tree{root};
    bool grew = true;
    while (grew) {
        grew = false;
        for (const auto& [pid, info] : procs)
            if (tree.count(info.parent) && !tree.count(pid)) {
                tree.insert(pid);
                grew = true;
            }
    }
    return tree;
}

// ---------------------------------------------------------------- session volume

struct SessionVol {
    ComPtr<ISimpleAudioVolume> vol;
    BOOL origMute = FALSE;
    float origLevel = 1.0f;
};

static std::vector<SessionVol> findSessions(const std::set<DWORD>& pids) {
    std::vector<SessionVol> out;
    ComPtr<IMMDeviceEnumerator> devEnum;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devEnum)))) return out;
    ComPtr<IMMDeviceCollection> devices;
    if (FAILED(devEnum->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &devices))) return out;
    UINT devCount = 0;
    devices->GetCount(&devCount);
    for (UINT d = 0; d < devCount; ++d) {
        ComPtr<IMMDevice> dev;
        ComPtr<IAudioSessionManager2> mgr;
        ComPtr<IAudioSessionEnumerator> sessions;
        if (FAILED(devices->Item(d, &dev))) continue;
        if (FAILED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, &mgr))) continue;
        if (FAILED(mgr->GetSessionEnumerator(&sessions))) continue;
        int count = 0;
        sessions->GetCount(&count);
        for (int i = 0; i < count; ++i) {
            ComPtr<IAudioSessionControl> ctl;
            ComPtr<IAudioSessionControl2> ctl2;
            DWORD pid = 0;
            if (FAILED(sessions->GetSession(i, &ctl)) || FAILED(ctl.As(&ctl2))) continue;
            if (FAILED(ctl2->GetProcessId(&pid)) || !pids.count(pid)) continue;
            SessionVol sv;
            if (FAILED(ctl.As(&sv.vol))) continue;
            sv.vol->GetMute(&sv.origMute);
            sv.vol->GetMasterVolume(&sv.origLevel);
            out.push_back(sv);
        }
    }
    return out;
}

static void setSessions(std::vector<SessionVol>& s, bool mute, float level) {
    for (auto& sv : s) {
        sv.vol->SetMute(mute, nullptr);
        sv.vol->SetMasterVolume(level, nullptr);
    }
}

static void restoreSessions(std::vector<SessionVol>& s) {
    for (auto& sv : s) {
        sv.vol->SetMute(sv.origMute, nullptr);
        sv.vol->SetMasterVolume(sv.origLevel, nullptr);
    }
}

// ---------------------------------------------------------------- process loopback activation

class ActivationHandler
    : public Microsoft::WRL::RuntimeClass<Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
                                          Microsoft::WRL::FtmBase, IActivateAudioInterfaceCompletionHandler> {
public:
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HRESULT result = E_FAIL;
    ComPtr<IAudioClient> client;

    ~ActivationHandler() override { CloseHandle(done); }

    STDMETHOD(ActivateCompleted)(IActivateAudioInterfaceAsyncOperation* op) override {
        HRESULT activateHr = E_FAIL;
        ComPtr<IUnknown> unk;
        result = op->GetActivateResult(&activateHr, &unk);
        if (SUCCEEDED(result)) result = activateHr;
        if (SUCCEEDED(result)) result = unk.As(&client);
        SetEvent(done);
        return S_OK;
    }
};

static HRESULT activateProcessLoopback(DWORD pid, ComPtr<IAudioClient>& client) {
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

// ---------------------------------------------------------------- main

struct Phase {
    const char* label;
    double start, end;  // seconds
    bool mute;
    float level;
};

static double toDb(double x) { return x > 1e-10 ? 20.0 * std::log10(x) : -200.0; }

// Alternates the app's session volume between 1.0 and a test level every 250 ms for 12 s
// and compares captured energy, to learn whether SetMasterVolume is a linear amplitude scale.
static int volumeTest(const std::wstring& target, bool stealth) {
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 1;
    auto procs = snapshotProcesses();
    DWORD pid = iswdigit(target[0]) ? static_cast<DWORD>(_wtoi(target.c_str())) : findRootPid(procs, target);
    if (!pid) { std::fprintf(stderr, "process not found\n"); return 1; }
    auto sessions = findSessions(processTree(procs, pid));
    if (sessions.empty()) { std::fprintf(stderr, "no audio session (is it playing?)\n"); return 1; }

    ComPtr<IAudioClient> client;
    if (FAILED(activateProcessLoopback(pid, client))) return 1;
    WAVEFORMATEX fmt{WAVE_FORMAT_IEEE_FLOAT, 2, 48000, 48000 * 8, 8, 32, 0};
    if (FAILED(client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                                  AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM, 1000000, 0,
                                  &fmt, nullptr)))
        return 1;
    ComPtr<IAudioCaptureClient> capture;
    client->GetService(IID_PPV_ARGS(&capture));
    client->Start();

    const std::vector<float> levels = stealth ? std::vector<float>{1e-3f, 1e-4f, 1e-5f, 1e-6f}
                                              : std::vector<float>{0.5f, 0.25f, 0.1f};
    for (float testLevel : levels) {
        double energy[2] = {0, 0};
        unsigned long long count[2] = {0, 0};
        // Precision check at the test level: is the stream still float, or quantised to 16/24-bit?
        unsigned long long zeros = 0, offGrid16 = 0, offGrid24 = 0, lowSamples = 0, silentPackets = 0;
        for (int step = 0; step < 32 && !g_stop; ++step) {
            int which = step & 1;  // 0 = full volume, 1 = test level
            setSessions(sessions, false, which ? testLevel : 1.0f);
            DWORD stepStart = GetTickCount();
            while (GetTickCount() - stepStart < 250) {
                Sleep(5);
                UINT32 packet = 0;
                while (SUCCEEDED(capture->GetNextPacketSize(&packet)) && packet > 0) {
                    BYTE* data;
                    UINT32 frames;
                    DWORD flags;
                    capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
                    bool settled = GetTickCount() - stepStart > 60;  // skip the volume ramp
                    if (settled && (flags & AUDCLNT_BUFFERFLAGS_SILENT) && which) ++silentPackets;
                    if (settled && !(flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
                        const float* s = reinterpret_cast<const float*>(data);
                        for (UINT32 i = 0; i < frames * 2; ++i) {
                            energy[which] += double(s[i]) * s[i];
                            if (which) {
                                ++lowSamples;
                                if (s[i] == 0.0f) ++zeros;
                                const double q16 = double(s[i]) * 32768.0, q24 = double(s[i]) * 8388608.0;
                                if (q16 != std::floor(q16)) ++offGrid16;
                                if (q24 != std::floor(q24)) ++offGrid24;
                            }
                        }
                        count[which] += frames * 2;
                    }
                    capture->ReleaseBuffer(frames);
                }
            }
        }
        double ratioDb = 10.0 * std::log10((energy[1] / count[1]) / (energy[0] / count[0]));
        std::printf("level %g: measured %7.2f dB, linear predicts %7.2f dB", testLevel, ratioDb,
                    20.0 * std::log10(testLevel));
        if (lowSamples)
            std::printf("  | zeros %5.1f%%  finer than 16-bit %5.1f%%  finer than 24-bit %5.1f%%  silent pkts %llu",
                        100.0 * zeros / lowSamples, 100.0 * offGrid16 / lowSamples, 100.0 * offGrid24 / lowSamples,
                        silentPackets);
        std::printf("\n");
    }
    client->Stop();
    restoreSessions(sessions);
    CoUninitialize();
    return 0;
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: capture-probe <process.exe | pid> [--seconds N] [--mute-test]\n");
        return 2;
    }
    std::wstring target = argv[1];
    double seconds = 10.0;
    bool muteTest = false;
    for (int i = 2; i < argc; ++i) {
        if (!wcscmp(argv[i], L"--seconds") && i + 1 < argc) seconds = _wtof(argv[++i]);
        else if (!wcscmp(argv[i], L"--mute-test")) muteTest = true;
        else if (!wcscmp(argv[i], L"--vol-test")) return volumeTest(argv[1], false);
        else if (!wcscmp(argv[i], L"--stealth-test")) return volumeTest(argv[1], true);
        else if (!wcscmp(argv[i], L"--restore")) {
            // Unmute the app and put its session volume back to 100%.
            if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 1;
            auto procs = snapshotProcesses();
            auto sessions = findSessions(processTree(procs, findRootPid(procs, argv[1])));
            for (auto& s : sessions)
                std::printf("session was: mute=%d level=%.2f\n", s.origMute, s.origLevel);
            setSessions(sessions, false, 1.0f);
            std::printf("restored %zu session(s)\n", sessions.size());
            return 0;
        }
    }

    SetConsoleCtrlHandler(onCtrl, TRUE);
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return 1;

    auto procs = snapshotProcesses();
    DWORD pid = 0;
    if (iswdigit(target[0])) pid = static_cast<DWORD>(_wtoi(target.c_str()));
    else pid = findRootPid(procs, target);
    if (!pid || !procs.count(pid)) {
        std::fwprintf(stderr, L"ERROR: process '%ls' not found. Is it running?\n", target.c_str());
        return 1;
    }
    auto tree = processTree(procs, pid);
    std::wprintf(L"Target: %ls (pid %lu, %zu processes in tree)\n", procs[pid].name.c_str(), pid, tree.size());

    ComPtr<IAudioClient> client;
    HRESULT hr = activateProcessLoopback(pid, client);
    if (FAILED(hr)) { fail("ActivateAudioInterfaceAsync (process loopback)", hr); return 1; }

    WAVEFORMATEX fmt{};
    fmt.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    fmt.nChannels = 2;
    fmt.nSamplesPerSec = 48000;
    fmt.wBitsPerSample = 32;
    fmt.nBlockAlign = fmt.nChannels * fmt.wBitsPerSample / 8;
    fmt.nAvgBytesPerSec = fmt.nSamplesPerSec * fmt.nBlockAlign;

    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                            AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
                                AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM,
                            1000000 /* 100 ms in 100-ns units */, 0, &fmt, nullptr);
    if (FAILED(hr)) { fail("IAudioClient::Initialize", hr); return 1; }

    HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ComPtr<IAudioCaptureClient> capture;
    if (FAILED(hr = client->SetEventHandle(ready))) { fail("SetEventHandle", hr); return 1; }
    if (FAILED(hr = client->GetService(IID_PPV_ARGS(&capture)))) { fail("GetService(IAudioCaptureClient)", hr); return 1; }

    std::vector<Phase> phases;
    std::vector<SessionVol> sessions;
    if (muteTest) {
        sessions = findSessions(tree);
        std::printf("Found %zu audio session(s) for the target.\n", sessions.size());
        if (sessions.empty())
            std::printf("WARNING: no session found; make sure the app is playing before starting.\n");
        phases = {{"normal         ", 0, 5, false, -1},
                  {"session MUTED  ", 5, 10, true, -1},
                  {"session vol 0  ", 10, 15, false, 0.0f},
                  {"restored       ", 15, 20, false, -1}};
        seconds = 20;
    } else {
        phases = {{"capture        ", 0, seconds, false, -1}};
    }

    std::vector<double> phaseSumSq(phases.size(), 0.0);
    std::vector<unsigned long long> phaseFrames(phases.size(), 0);
    int currentPhase = -1;

    if (FAILED(hr = client->Start())) { fail("IAudioClient::Start", hr); return 1; }
    std::printf("Capturing %.0f s at 48 kHz float stereo. Ctrl+C to stop.\n\n", seconds);

    LARGE_INTEGER freq, t0, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    double winSumSq = 0, winPeak = 0, lastPrint = 0;
    unsigned long long winFrames = 0, totalFrames = 0, silentPackets = 0, glitches = 0;

    while (!g_stop) {
        QueryPerformanceCounter(&now);
        double t = double(now.QuadPart - t0.QuadPart) / double(freq.QuadPart);
        if (t >= seconds) break;

        int p = 0;
        while (p + 1 < int(phases.size()) && t >= phases[p].end) ++p;
        if (p != currentPhase) {
            currentPhase = p;
            const auto& ph = phases[p];
            if (muteTest) {
                if (p == int(phases.size()) - 1) restoreSessions(sessions);
                else if (ph.mute) setSessions(sessions, true, 1.0f);
                else if (ph.level >= 0) setSessions(sessions, false, ph.level);
                else restoreSessions(sessions);
            }
            std::printf("--- phase: %s---\n", ph.label);
        }

        WaitForSingleObject(ready, 100);
        UINT32 packet = 0;
        while (SUCCEEDED(capture->GetNextPacketSize(&packet)) && packet > 0) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            if (FAILED(capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
            if (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) ++glitches;
            if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                ++silentPackets;
            } else {
                const float* s = reinterpret_cast<const float*>(data);
                for (UINT32 i = 0; i < frames * 2; ++i) {
                    double v = s[i];
                    winSumSq += v * v;
                    phaseSumSq[currentPhase] += v * v;
                    winPeak = std::max(winPeak, std::abs(v));
                }
            }
            winFrames += frames;
            phaseFrames[currentPhase] += frames;
            totalFrames += frames;
            capture->ReleaseBuffer(frames);
        }

        if (t - lastPrint >= 0.5) {
            double rms = winFrames ? std::sqrt(winSumSq / double(winFrames * 2)) : 0;
            std::printf("t=%5.1fs  rms %7.1f dBFS  peak %7.1f dBFS  frames %6llu\n", t, toDb(rms), toDb(winPeak),
                        winFrames);
            winSumSq = winPeak = 0;
            winFrames = 0;
            lastPrint = t;
        }
    }

    client->Stop();
    restoreSessions(sessions);

    std::printf("\n=== summary ===\n");
    std::printf("total frames %llu (%.1f s), silent packets %llu, discontinuities %llu\n", totalFrames,
                totalFrames / 48000.0, silentPackets, glitches);
    for (size_t i = 0; i < phases.size(); ++i) {
        double rms = phaseFrames[i] ? std::sqrt(phaseSumSq[i] / double(phaseFrames[i] * 2)) : 0;
        std::printf("%s avg rms %7.1f dBFS\n", phases[i].label, toDb(rms));
    }
    if (muteTest) {
        std::printf("\nIf 'session MUTED' is close to 'normal', capture is pre-mute: the plugin can silence\n"
                    "the app at the speakers and still receive its audio (no routing needed).\n"
                    "If it drops to about -200 dBFS, capture is post-mute and we need a different approach.\n");
    }
    CloseHandle(ready);
    CoUninitialize();
    return 0;
}
