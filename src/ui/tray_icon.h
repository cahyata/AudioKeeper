#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "core/config.h"
#include "core/state_machine.h"

#include <string>

namespace ak::ui {

enum TrayMenuCommand : UINT {
    kTrayCmdOpenSettings = 4001,
    kTrayCmdToggleEnabled = 4002,
    kTrayCmdModeContinuous = 4003,
    kTrayCmdModeSmart = 4004,
    kTrayCmdToggleStartup = 4005,
    kTrayCmdExit = 4006
};

struct TrayMenuState {
    std::wstring statusText;
    bool enabled = true;
    ak::PlaybackMode mode = ak::PlaybackMode::Continuous;
    bool startupEnabled = false;
};

class TrayIcon {
public:
    TrayIcon();
    ~TrayIcon();

    TrayIcon(const TrayIcon&) = delete;
    TrayIcon& operator=(const TrayIcon&) = delete;

    bool Create(HWND hwnd, UINT callbackMsg, ak::TrayVisualState initialState, const std::wstring& tooltip);
    void Destroy();

    void Update(ak::TrayVisualState state, const std::wstring& tooltip);
    void HandleTaskbarCreated();
    void HandleDpiChanged(UINT dpi);

    void ShowContextMenu(const TrayMenuState& state) const;
    HICON CurrentIcon() const noexcept { return icon_; }
    UINT TaskbarCreatedMessage() const noexcept { return msgTaskbarCreated_; }

    static HICON CreateSineWaveIcon(ak::TrayVisualState state, int sizePx);

private:
    bool AddIconInternal();
    void RebuildIcon(ak::TrayVisualState state, int sizePx);
    int QuerySmallIconSize(UINT dpi) const;

    HWND hwnd_ = nullptr;
    UINT callbackMsg_ = 0;
    UINT msgTaskbarCreated_ = 0;
    HICON icon_ = nullptr;
    ak::TrayVisualState state_ = ak::TrayVisualState::Standby;
    int iconSizePx_ = 16;
    std::wstring tooltip_;
    bool created_ = false;
};

} // namespace ak::ui
