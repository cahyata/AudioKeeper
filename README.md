<div align="center">

# AudioKeeper

**Keep noise-gated and auto-standby speakers awake without audible hum or bloat.**

Stop speakers, soundbars, monitor audio, DACs, and Bluetooth headsets from clipping the first second of every notification, video, or call.

[![Platform](https://img.shields.io/badge/Windows-10%20%2F%2011%20x64-0067C0?style=flat-square&logo=windows)](https://github.com/cahyata/AudioKeeper/releases/latest)
[![Stack](https://img.shields.io/badge/C%2B%2B20-Win32%20%2B%20WASAPI-22C55E?style=flat-square)](https://github.com/cahyata/AudioKeeper)
[![Size](https://img.shields.io/badge/Portable-~500%20KB-F59E0B?style=flat-square)](https://github.com/cahyata/AudioKeeper/releases/latest)
[![License](https://img.shields.io/badge/License-MIT-71717A?style=flat-square)](LICENSE)

</div>

---

## The Problem

Many modern speakers, monitor audio outputs, soundbars, and Bluetooth receivers ship with an aggressive internal **noise gate** or **auto-standby** circuit. After a brief moment of silence, the amp shuts off, cutting off the first syllable of speech, UI pings, and video playback every time audio resumes.

Existing workarounds are often headless CLI utilities without a live calibration interface, making it tedious to dial in the exact frequency and dBFS threshold for a specific speaker.

## Why AudioKeeper?

AudioKeeper is engineered in pure **native C++20 (Win32 + WASAPI)** so you get a live Windows 11 calibration UI while keeping background overhead practically invisible:

- **~475 KB** single portable `.exe` (no installer, no admin/UAC)
- **~2.8 MB** private RAM, **0.0%** idle CPU
- **Zero external dependencies** (built-in Windows DLLs only; no `.NET` or VC++ Redist)
- **100% offline** (no network calls, no telemetry, no virtual audio drivers)

<p align="center">
  <img src="docs/screenshot.png" alt="AudioKeeper on Windows 11" width="420" />
</p>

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
  - Dynamic **System Tray** icon (Active, Standby, Paused) with right-click quick controls.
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

<details>
<summary>Build from source</summary>

Requires Windows 10/11 (x64) and Visual Studio 2022 / Build Tools with the **Desktop development with C++** workload.

```cmd
build.bat
```

Outputs `build\Release\AudioKeeper.exe` and runs the unit test suite via `ctest`.

</details>

## License

MIT License. See [LICENSE](LICENSE) for details.
