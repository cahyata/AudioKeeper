#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "core/config.h"
#include "core/state_machine.h"
#include "ui/device_list.h"
#include "ui/fluent_dropdown.h"
#include "ui/smooth_slider.h"
#include "ui/theme.h"
#include "ui/tray_icon.h"
#include "win/audio_device_monitor.h"
#include "win/session_monitor.h"
#include "win/wasapi_engine.h"

#include <filesystem>
#include <string>
#include <unordered_map>

namespace ak::ui {

inline constexpr wchar_t kMainWindowClass[] = L"AudioKeeperMainWindow";
inline constexpr wchar_t kShowWindowMsgName[] = L"AudioKeeper_ShowWindow";

enum AppWindowMessage : UINT {
    WM_AK_DEFAULT_DEVICE_CHANGED = WM_APP + 1,
    WM_AK_DEVICE_LIST_CHANGED = WM_APP + 2,
    WM_AK_VOLUME_CHANGED = WM_APP + 3,
    WM_AK_ENGINE_ERROR = WM_APP + 4,
    WM_AK_TRAY_CALLBACK = WM_APP + 10
};

class MainWindow {
public:
    MainWindow(
        ak::AppConfig initialConfig,
        std::filesystem::path configPath,
        bool startMinimized,
        UINT showWindowMsg);
    ~MainWindow();

    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    bool Create(HINSTANCE hInstance);
    void ShowAndActivate();
    void ExitApplication();
    HWND Handle() const noexcept { return hwnd_; }

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK ButtonSubclassProc(
        HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR idSubclass, DWORD_PTR refData);
    static LRESULT CALLBACK FreqEditSubclassProc(
        HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR idSubclass, DWORD_PTR refData);

    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void CreateControls();
    void LayoutControls(UINT dpi);
    void RefreshPaletteAndTheme();
    void ApplyThemeAll();
    void DestroyBrushes();
    void RebuildBrushes();
    void UpdateWindowIcons(ak::TrayVisualState state, UINT dpi);
    void UpdateModeHint();
    void InvalidatePresetButtons();

    void PaintWindow(HDC hdc);
    void DrawOwnerButton(const DRAWITEMSTRUCT* dis);
    void DrawToggleRow(const DRAWITEMSTRUCT* dis);

    void SyncControlsFromConfig();
    void RefreshDeviceList();
    void RefreshDefaultEndpointAndState();
    void EvaluateAndApplyState();
    void UpdateSmartPollTimer();
    void UpdateStatusAndTrayUI();
    void SyncStartupState();

    void StartUiAnimTimerIfNeeded();
    void StopUiAnimTimer();
    void StepUiAnimations();
    void AnimateToggleState(int controlId, bool on);
    void AnimateTogglePress(int controlId, bool pressed);
    void AnimateButtonHover(HWND btn, bool hovered);
    double GetHoverAnim(HWND btn) const;

    void ApplyFrequencyFromEdit();
    void SetFrequencyHz(double hz, bool saveDebounced);
    void SetAmplitudeDbfs(double dbfs, bool saveDebounced);
    void SetWaveform(ak::Waveform wf);
    void SetPlaybackMode(ak::PlaybackMode mode);
    void ToggleEnabled();
    void ToggleStartup();
    void HandleDeviceToggled(const DeviceRow& row, bool checked);

    void ScheduleSaveConfig();
    void SaveConfigNow();

    int FreqToSliderPos(double hz) const;
    double SliderPosToFreq(int pos) const;
    int AmpToSliderPos(double dbfs) const;
    double SliderPosToAmp(int pos) const;
    int AmpMaxSteps() const;

    bool IsPresetActive(int controlId) const;
    std::wstring FormatFreqEdit(double hz) const;
    std::wstring FormatAmpLabel(double dbfs) const;
    std::wstring FormatTrayTooltip() const;
    std::wstring FormatStatusHeadline() const;
    std::wstring FormatStatusSubtitle() const;

    HWND hwnd_ = nullptr;
    HINSTANCE hInstance_ = nullptr;
    UINT dpi_ = 96;
    UINT msgShowWindow_ = 0;

    ak::AppConfig cfg_;
    std::filesystem::path configPath_;
    bool startMinimized_ = false;
    bool realExit_ = false;
    bool centeredOnce_ = false;
    bool locked_ = false;
    bool sleeping_ = false;
    bool smartTimerActive_ = false;
    bool updatingControls_ = false;
    bool startupEnabled_ = false;
    bool themeDark_ = false;
    bool freqEditFocused_ = false;

    ak::RuntimeSignals signals_;
    ak::EngineStatus currentStatus_ = ak::EngineStatus::StandbyNoDefaultDevice;
    ak::TrayVisualState lastTrayState_ = ak::TrayVisualState::Standby;

    ThemePalette palette_;
    ThemeFonts fonts_;
    HBRUSH bgBrush_ = nullptr;
    HBRUSH cardBrush_ = nullptr;
    HBRUSH inputBrush_ = nullptr;
    HICON appIconBig_ = nullptr;
    HICON appIconSmall_ = nullptr;

    ak::win::AudioDeviceMonitor deviceMonitor_;
    ak::win::SessionMonitor sessionMonitor_;
    ak::win::WasapiEngine audioEngine_;
    TrayIcon tray_;

    // Layout rects (client coords, updated in LayoutControls)
    RECT rcStatusDot_{};
    RECT rcSignalCard_{};
    RECT rcSignalDiv1_{};
    RECT rcSignalDiv2_{};
    RECT rcFreqEditBox_{};

    RECT rcBehaviorCard_{};
    RECT rcBehDiv1_{};
    RECT rcBehDiv2_{};
    RECT rcBehDiv3_{};

    RECT rcDevicesCard_{};

    // Header strip (no card box)
    HWND lblStatusTitle_ = nullptr;
    HWND lblStatusSub_ = nullptr;
    HWND lblHeaderToggleState_ = nullptr;
    HWND btnToggleEnable_ = nullptr;

    // Section 1: Signal
    HWND lblSignalSection_ = nullptr;
    HWND lblWaveformTitle_ = nullptr;
    FluentDropdown ddWaveform_;

    HWND lblFreqTitle_ = nullptr;
    HWND editFreq_ = nullptr;
    HWND lblFreqUnit_ = nullptr;
    SmoothSlider sliderFreq_;
    HWND btnPreset1_ = nullptr;
    HWND btnPreset20_ = nullptr;
    HWND btnPreset50_ = nullptr;
    HWND btnPreset100_ = nullptr;
    HWND btnPreset19k_ = nullptr;

    HWND lblAmpTitle_ = nullptr;
    HWND btnAmpDown_ = nullptr;
    HWND lblAmpValue_ = nullptr;
    HWND btnAmpUp_ = nullptr;
    SmoothSlider sliderAmp_;

    // Section 2: Behavior
    HWND lblBehaviorSection_ = nullptr;
    HWND lblModeTitle_ = nullptr;
    HWND lblModeHint_ = nullptr;
    FluentDropdown ddMode_;
    HWND rowPauseMuted_ = nullptr;
    HWND rowPauseLock_ = nullptr;
    HWND rowRunStartup_ = nullptr;

    // Section 3: Output devices
    HWND lblDevicesSection_ = nullptr;
    HWND btnRefreshDevices_ = nullptr;
    DeviceListPanel deviceList_;
    HWND lblDevicesHint_ = nullptr;

    HWND hoveredButton_ = nullptr;
    HWND pressedToggleBtn_ = nullptr;
    HWND mouseFocusedBtn_ = nullptr;

    // On-demand 60fps UI animation state (timer killed immediately when settled)
    bool uiAnimTimerActive_ = false;
    AnimValue headerToggleOn_{};
    AnimValue headerTogglePress_{};
    AnimValue mutedToggleOn_{};
    AnimValue mutedTogglePress_{};
    AnimValue lockToggleOn_{};
    AnimValue lockTogglePress_{};
    AnimValue startupToggleOn_{};
    AnimValue startupTogglePress_{};
    std::unordered_map<HWND, AnimValue> btnHoverAnims_;
};

} // namespace ak::ui
