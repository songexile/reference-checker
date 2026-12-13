# Reference Checker

A/B your mix against your streaming app of choice (Spotify, Apple Music, TIDAL, YouTube in a browser, and more), with no routing and no extra setup.

- One-click A/B between your mix and the streaming app
- Gain match the reference, automatically or by hand
- Compare loudness (momentary, short-term and integrated LUFS, loudness range, true peak), stereo (correlation and width per range) and tonal balance

## How it works (Windows, "switch mode")

Put the plugin last on your master bus and play a reference in your streaming app.

- **A (your mix):** the plugin mutes the streaming app through its Windows audio session, and your mix plays as normal.
- **B (reference):** the plugin silences the DAW and unmutes the app at the reference level.

While B is on, the app's audio is also captured with WASAPI process loopback and analysed. Its level is compensated so auto-match sees the app at 100%.

Windows applies an app's mute before the capture, so true pass-through into the DAW would need a virtual audio driver. That remains a possible later step.

Set your streaming app to 100% volume and turn off its loudness normalization for accurate matching.

## Building

Requirements: Windows 10 (build 20348+) or Windows 11, Visual Studio 2022 Build Tools (C++ workload), CMake 3.22+ and Ninja.

```powershell
git clone --recurse-submodules <repo-url>
cd reference-checker
.\build.ps1            # Release; add -Debug for a debug build
```

Outputs:

- `build\Release\ReferenceChecker_artefacts\Release\VST3\Reference Checker.vst3`
- `build\Release\ReferenceChecker_artefacts\Release\Standalone\Reference Checker.exe`
- `build\Release\DspTests_artefacts\Release\DspTests.exe`: meter tests against EBU Tech 3341/3342 signals

## Layout

| Path | What |
|---|---|
| `plugin/Source/stream/` | Streaming-app connection: finding the app, mute/level, loopback capture |
| `plugin/Source/dsp/` | Loudness (BS.1770-4 / EBU R128), true peak, stereo and tonal-balance analysis |
| `plugin/Source/ui/` | Editor components and theme |
| `tests/` | DSP tests |
| `prototypes/capture-probe/` | Command-line spike used to test process-loopback capture and session muting |
| `external/JUCE` | JUCE 9.0.7 (git submodule) |

## Licence note

JUCE 9 is dual-licensed under the AGPLv3 and a commercial licence. A closed-source release needs a JUCE licence.
