# AudioKeeper

Ultra-lightweight native Windows utility that keeps noise-gated or auto-standby speakers awake by emitting a configurable low-level signal (Sine wave, Pink noise, or White noise) via WASAPI.

Built in native C++20 (Win32 + WASAPI) with zero external runtime dependencies.

## Highlights

- **Tiny & Portable**: Single self-contained `AudioKeeper.exe` (~475 KB, ~2.8 MB private RAM, 0% idle CPU, zero `.NET` or `VCRUNTIME140` dependencies).
- **Precision Signal Calibration**:
  - **Sine wave** (`1 Hz` to `22000 Hz`, phase-continuous, Nyquist-clamped) plus **Pink noise** and **White noise** fallback for speakers whose DSP filters pure tones.
  - Logarithmic **dBFS** level control (`-90.0` to `-12.0 dBFS` safe default, unlockable to `-3.0 dBFS` via `audiokeeper.ini`) with `-0.5` / `+0.5 dB` steppers and quick frequency presets (`1 Hz`, `20 Hz`, `50 Hz`, `100 Hz`, `19 kHz`).
  - 25 ms raised-cosine anti-click ramping on every start, stop, fade, and live adjustment.
- **Output Allowlist**: Monitors the Windows default playback device via `IMMNotificationClient` and only activates when a checked speaker is the active default output. Disconnected allowlisted devices stay saved as `Offline` and resume automatically on reconnect.
- **Continuous & Smart-on-Silence Modes**:
  - **Continuous**: Always active while an allowed speaker is the default output.
  - **Smart-on-Silence**: Monitors other active Windows audio sessions (`IAudioSessionManager2`, excluding AudioKeeper's own PID), smoothly fades out when music/videos/calls play, and resumes after a short hold (`200 ms` default) before the speaker's noise gate closes.
- **Lifecycle & Windows 11 Integration**:
  - Auto-pause when Windows output is muted, on Lock Screen (`WTS_SESSION_LOCK`), or during System Sleep (`PBT_APMSUSPEND`) with automatic recovery on wake.
  - Dynamic System Tray icon (Emerald Active, Amber Standby, Slate Paused) with quick right-click menu.
  - Native Windows 11 Fluent 2 UI (`Segoe UI Variable`, live Light/Dark mode, live Windows System Accent Color, Per-Monitor DPI v2, 60fps on-demand micro-animations).
  - Optional **Run at Windows startup** via user-scope `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` (no admin/UAC required).

## Quick Start & Calibration

1. Launch `AudioKeeper.exe`.
2. Under **Output devices**, check the speaker that has a hardware noise gate (your active output is marked with a `Default` badge).
3. Start around `20 Hz` or `50 Hz` (or `19 kHz` if your speaker passes ultrasonic frequencies) and use `-` / `+` (`0.5 dB` steps) to find the lowest `dBFS` level that keeps the speaker's noise gate reliably open without audible hum.
4. If your speaker's DSP ignores pure sine waves, switch **Waveform** to `Pink noise` or `White noise`.
5. Closing the window (`X`) hides AudioKeeper to the system tray. Use the tray right-click menu -> **Exit** to quit completely.

## Portable Configuration

AudioKeeper saves settings to `audiokeeper.ini` next to `AudioKeeper.exe` when the directory is writable, and automatically falls back to `%APPDATA%\AudioKeeper\config.ini` when placed in a read-only folder (such as `Program Files`).

Advanced options in `audiokeeper.ini`:

```ini
[AudioKeeper]
# Set to 1 to unlock maximum level from -12.0 dBFS up to -3.0 dBFS
allow_high_gain=0
# Release hold delay (ms) in Smart-on-Silence mode before fading keep-alive back in
smart_hold_ms=200
# Peak detection threshold (dBFS) for other audio sessions in Smart-on-Silence mode
smart_threshold_dbfs=-70.0
```

## Building from Source

### Requirements
- Windows 10/11 (x64)
- Visual Studio 2022 or Visual Studio Build Tools with the **Desktop development with C++** workload (MSVC + Windows SDK + CMake)

### 1-Click Build & Test

```cmd
build.bat
```

For a Debug build:

```cmd
build.bat debug
```

Output binary: `build\Release\AudioKeeper.exe`
Unit tests: `build\Release\audiokeeper_tests.exe` (automatically executed via `ctest` by `build.bat`).

## Project Structure

```text
src/
  main.cpp                  Single-instance entry point & portable config bootstrap
  core/                     Platform-independent DSP, INI config, and state machine
  win/                      WASAPI render engine, device/volume/session monitors, startup
  ui/                       Windows 11 Fluent 2 UI, SmoothSlider, FluentDropdown, DeviceList, TrayIcon
resources/                  Per-Monitor DPI v2 manifest & Win32 version info
tests/                      Zero-dependency C++20 unit test suite for core logic
```

## License

MIT License. See [LICENSE](LICENSE).
