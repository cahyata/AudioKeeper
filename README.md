<div align="center">

# AudioKeeper

**Keep noise-gated and auto-standby speakers awake without audible hum or bloat.**

Stop speakers, soundbars, monitor audio, DACs, and Bluetooth headsets from clipping the first second of every notification, video, or call.

[![Platform](https://img.shields.io/badge/Windows-10%20%2F%2011%20x64-0067C0?style=flat-square&logo=windows)](https://github.com)
[![Stack](https://img.shields.io/badge/C%2B%2B20-Win32%20%2B%20WASAPI-22C55E?style=flat-square)](https://github.com)
[![Size](https://img.shields.io/badge/Portable-~475%20KB-F59E0B?style=flat-square)](https://github.com)
[![License](https://img.shields.io/badge/License-MIT-71717A?style=flat-square)](LICENSE)

</div>

---

## The Problem

Many modern speakers, monitor audio outputs, soundbars, and Bluetooth receivers ship with an aggressive internal **noise gate** or **auto-standby** circuit. After a brief moment of silence, the amp shuts off, cutting off the first syllable of speech, UI pings, and video playback every time audio resumes.

Existing workarounds are often either headless CLI scripts with no calibration UI, or heavy Electron / `.NET` background apps burning 60-150 MB of RAM just to play a quiet tone.

## Why AudioKeeper?

AudioKeeper is engineered in pure **native C++20 (Win32 + WASAPI)** so you can leave it running at startup and completely forget it exists.

| Metric | AudioKeeper | Typical Electron / .NET Utility |
| :--- | :--- | :--- |
| **Executable Size** | **~475 KB** (single portable `.exe`) | 50 - 150 MB |
| **Private RAM** | **~2.8 MB** | 40 - 120 MB |
| **Idle CPU** | **0.0%** | 0.5 - 2.0% |
| **Runtime Dependencies** | **None** (built-in Windows DLLs only) | `.NET` / Chromium / VC++ Redist |
| **Admin / Installer** | **Not required** (portable) | Often required |
| **Network / Telemetry** | **Zero** (100% offline) | Varies |

<!-- Tip: Drop a screenshot at docs/screenshot.png and uncomment below for instant visual appeal
<p align="center">
  <img src="docs/screenshot.png" alt="AudioKeeper on Windows 11" width="420" />
</p>
-->

## Key Features

- **Precision Signal Calibration**:
  - Phase-continuous **Sine wave** (`1 Hz` - `22,000 Hz`, Nyquist-clamped) with quick frequency presets (`1 Hz`, `20 Hz`, `50 Hz`, `100 Hz`, `19 kHz`).
  - **Pink noise** and **White noise** fallback for speakers whose DSP filters out pure tones.
  - Logarithmic **dBFS** level control (`-90.0` to `-12.0 dBFS` safe ceiling, unlockable to `-3.0 dBFS`) with `0.5 dB` fine steppers and `25 ms` raised-cosine anti-click ramping.
- **Smart-on-Silence Mode**:
  - Uses Windows Core Audio session metering (`IAudioSessionManager2`, excluding its own PID) to smoothly fade out whenever music, videos, or calls are playing, then fades back in after `200 ms` of silence so the speaker's noise gate never gets a chance to close.
  - Or switch to **Continuous** mode for zero-latency hardware keep-alive.
- **Output Device Allowlist**:
  - Tracks your Windows default playback device in real time (`IMMNotificationClient`) and activates **only** when a checked speaker is the default output.
  - Switch to headphones? AudioKeeper drops cleanly to Standby (releasing the WASAPI stream for 0% CPU). Unplugged speakers stay saved as `Offline` and resume automatically on reconnect.
- **Smart Power & System Awareness**:
  - Automatically pauses when Windows output is muted, on Lock Screen (`Win+L`), or during System Sleep, and recovers cleanly on wake.
  - Dynamic **System Tray** icon (Emerald Active, Amber Standby, Slate Paused) with right-click quick controls.
- **Native Windows 11 Fluent 2 Interface**:
  - Uses `Segoe UI Variable`, live Light/Dark mode switching, live Windows System Accent Color, Per-Monitor DPI v2 scaling, custom Fluent dropdowns, anti-aliased sliders, and 60fps on-demand micro-animations.
- **Zero-Footprint Portability**:
  - Saves settings to `audiokeeper.ini` next to `AudioKeeper.exe` (falls back to `%APPDATA%\AudioKeeper\config.ini` in read-only folders).
  - Optional **Run at Windows startup** via user-scope `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` (no UAC prompt). To uninstall, turn off startup and delete the `.exe`.

## 30-Second Calibration Guide

1. Download or build `AudioKeeper.exe` and launch it.
2. Under **Output devices**, check your noise-gated speaker (your current output is tagged `Default`).
3. Pick `20 Hz` or `50 Hz` (or `19 kHz` if your speaker passes ultrasonic audio), then tap `-` / `+` (`0.5 dB` steps) until you find the lowest `dBFS` level that keeps the speaker awake without audible hum.
4. If your speaker's DSP rejects pure sine waves, switch **Waveform** to `Pink noise` or `White noise`.
5. Close the window (`X`) to minimize quietly to the system tray. Use tray right-click -> **Exit** to quit.

## Advanced Configuration (`audiokeeper.ini`)

```ini
[AudioKeeper]
# Set to 1 to unlock amplitude ceiling from -12.0 dBFS up to -3.0 dBFS
allow_high_gain=0

# Release hold delay (ms) in Smart-on-Silence mode before fading keep-alive back in
smart_hold_ms=200

# Peak detection threshold (dBFS) for other apps in Smart-on-Silence mode
smart_threshold_dbfs=-70.0
```

## Building from Source

### Prerequisites
- Windows 10 or Windows 11 (x64)
- Visual Studio 2022 or Visual Studio Build Tools with **Desktop development with C++** (MSVC + Windows SDK + CMake)

### 1-Click Build & Unit Tests

```cmd
build.bat
```

Debug build:

```cmd
build.bat debug
```

Artifacts:
- Release binary: `build\Release\AudioKeeper.exe`
- Core unit tests: `build\Release\audiokeeper_tests.exe` (run automatically via `ctest`)

## Architecture

```text
src/
  main.cpp                  Single-instance guard, CLI flags (--minimized), portable config bootstrap
  core/                     Platform-independent DSP, UTF-8 INI config, and playback state machine
  win/                      Event-driven WASAPI render engine, device/volume/session monitors, startup
  ui/                       Native Windows 11 Fluent 2 UI, SmoothSlider, FluentDropdown, DeviceList, TrayIcon
resources/                  Per-Monitor DPI v2 manifest & version metadata
tests/                      Zero-dependency C++20 unit test suite for DSP, config, and state machine
```

## License

MIT License. See [LICENSE](LICENSE) for details.
