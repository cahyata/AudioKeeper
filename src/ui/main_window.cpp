#include "ui/main_window.h"
#include "win/startup_manager.h"
#include "win/utf8_util.h"

#include <commctrl.h>
#include <windowsx.h>
#include <wtsapi32.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <vector>

#ifndef WM_DWMCOLORIZATIONCOLORCHANGED
#define WM_DWMCOLORIZATIONCOLORCHANGED 0x0320
#endif

namespace ak::ui {

namespace {

constexpr int kClientLogicalW = 420;
constexpr int kClientLogicalH = 660;

constexpr UINT_PTR kTimerSmartPoll = 1;
constexpr UINT_PTR kTimerSaveDebounce = 2;
constexpr UINT_PTR kTimerUiAnim = 3;
constexpr UINT kSmartPollIntervalMs = 50;
constexpr UINT kSaveDebounceMs = 250;
constexpr UINT kUiAnimIntervalMs = 16;

constexpr UINT_PTR kBtnSubclassId = 100;
constexpr UINT_PTR kFreqEditSubclassId = 101;

enum ControlId : int {
    kIdToggleEnable = 1001,
    kIdWaveformDropdown = 1002,
    kIdFreqEdit = 1005,
    kIdFreqSlider = 1006,
    kIdPreset1 = 1007,
    kIdPreset20 = 1008,
    kIdPreset50 = 1009,
    kIdPreset100 = 1010,
    kIdPreset19k = 1011,
    kIdAmpDown = 1012,
    kIdAmpSlider = 1013,
    kIdAmpUp = 1014,
    kIdModeDropdown = 1015,
    kIdRowPauseMuted = 1017,
    kIdRowPauseLock = 1018,
    kIdRowRunStartup = 1019,
    kIdBtnRefresh = 1020,
    kIdDeviceList = 1021
};

RECT ComputeWindowRectForClient(int clientW, int clientH, DWORD style, DWORD exStyle, UINT dpi) {
    RECT rc{ 0, 0, clientW, clientH };
    AdjustWindowRectExForDpi(&rc, style, FALSE, exStyle, dpi);
    return rc;
}

const wchar_t* WaveformShortLabel(ak::Waveform wf) {
    switch (wf) {
        case ak::Waveform::Sine:
            return L"Sine";
        case ak::Waveform::PinkNoise:
            return L"Pink";
        case ak::Waveform::WhiteNoise:
            return L"White";
    }
    return L"Sine";
}

double PresetFrequencyForId(int id) {
    switch (id) {
        case kIdPreset1: return 1.0;
        case kIdPreset20: return 20.0;
        case kIdPreset50: return 50.0;
        case kIdPreset100: return 100.0;
        case kIdPreset19k: return 19000.0;
        default: return -1.0;
    }
}

bool IsPresetButton(int id) {
    return id == kIdPreset1 || id == kIdPreset20 || id == kIdPreset50 ||
           id == kIdPreset100 || id == kIdPreset19k;
}

bool IsToggleRowButton(int id) {
    return id == kIdRowPauseMuted || id == kIdRowPauseLock || id == kIdRowRunStartup;
}

void FillSolidRect(HDC hdc, const RECT& rc, COLORREF color) {
    HBRUSH br = CreateSolidBrush(color);
    FillRect(hdc, &rc, br);
    DeleteObject(br);
}

} // namespace

MainWindow::MainWindow(
    ak::AppConfig initialConfig,
    std::filesystem::path configPath,
    bool startMinimized,
    UINT showWindowMsg)
    : cfg_(std::move(initialConfig)),
      configPath_(std::move(configPath)),
      startMinimized_(startMinimized),
      msgShowWindow_(showWindowMsg) {
    themeDark_ = IsSystemDarkTheme();
    palette_ = BuildPalette(themeDark_);
    startupEnabled_ = ak::win::IsStartupEnabled();
}

MainWindow::~MainWindow() {
    if (hwnd_) {
        KillTimer(hwnd_, kTimerSmartPoll);
        KillTimer(hwnd_, kTimerSaveDebounce);
        StopUiAnimTimer();
        WTSUnRegisterSessionNotification(hwnd_);
    }
    tray_.Destroy();
    audioEngine_.Stop();
    deviceMonitor_.Stop();
    ddWaveform_.Destroy();
    ddMode_.Destroy();
    sliderFreq_.Destroy();
    sliderAmp_.Destroy();
    deviceList_.Destroy();
    DestroyBrushes();
    fonts_.Destroy();
    if (appIconBig_) {
        DestroyIcon(appIconBig_);
        appIconBig_ = nullptr;
    }
    if (appIconSmall_) {
        DestroyIcon(appIconSmall_);
        appIconSmall_ = nullptr;
    }
}

void MainWindow::DestroyBrushes() {
    auto kill = [](HBRUSH& b) {
        if (b) {
            DeleteObject(b);
            b = nullptr;
        }
    };
    kill(bgBrush_);
    kill(cardBrush_);
    kill(inputBrush_);
}

void MainWindow::RebuildBrushes() {
    DestroyBrushes();
    bgBrush_ = CreateSolidBrush(palette_.bg);
    cardBrush_ = CreateSolidBrush(palette_.cardBg);
    inputBrush_ = CreateSolidBrush(palette_.inputBg);
}

void MainWindow::UpdateWindowIcons(ak::TrayVisualState state, UINT dpi) {
    const int bigPx = std::clamp(GetSystemMetricsForDpi(SM_CXICON, dpi), 32, 64);
    const int smallPx = std::clamp(GetSystemMetricsForDpi(SM_CXSMICON, dpi), 16, 48);

    HICON nextBig = TrayIcon::CreateSineWaveIcon(state, bigPx);
    HICON nextSmall = TrayIcon::CreateSineWaveIcon(state, smallPx);

    if (nextBig) {
        if (appIconBig_) DestroyIcon(appIconBig_);
        appIconBig_ = nextBig;
        if (hwnd_) SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(appIconBig_));
    }
    if (nextSmall) {
        if (appIconSmall_) DestroyIcon(appIconSmall_);
        appIconSmall_ = nextSmall;
        if (hwnd_) SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(appIconSmall_));
    }
    lastTrayState_ = state;
}

bool MainWindow::Create(HINSTANCE hInstance) {
    hInstance_ = hInstance;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &MainWindow::StaticWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kMainWindowClass;
    wc.style = CS_HREDRAW | CS_VREDRAW;

    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    const DWORD exStyle = WS_EX_APPWINDOW;
    const UINT initialDpi = GetWindowDpiSafe(nullptr);
    const RECT wrc = ComputeWindowRectForClient(
        ScaleDpi(kClientLogicalW, initialDpi),
        ScaleDpi(kClientLogicalH, initialDpi),
        style,
        exStyle,
        initialDpi);

    hwnd_ = CreateWindowExW(
        exStyle,
        kMainWindowClass,
        L"AudioKeeper",
        style,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        wrc.right - wrc.left,
        wrc.bottom - wrc.top,
        nullptr,
        nullptr,
        hInstance,
        this);

    if (!hwnd_) {
        return false;
    }

    dpi_ = GetWindowDpiSafe(hwnd_);
    const RECT adjusted = ComputeWindowRectForClient(
        ScaleDpi(kClientLogicalW, dpi_),
        ScaleDpi(kClientLogicalH, dpi_),
        style,
        exStyle,
        dpi_);
    SetWindowPos(
        hwnd_,
        nullptr,
        0,
        0,
        adjusted.right - adjusted.left,
        adjusted.bottom - adjusted.top,
        SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);

    RebuildBrushes();
    fonts_.Rebuild(dpi_);
    ApplyWindowTheme(hwnd_, themeDark_);
    UpdateWindowIcons(ak::TrayVisualState::Standby, dpi_);

    CreateControls();
    LayoutControls(dpi_);
    ApplyThemeAll();

    // Snap initial toggle progress directly so there is zero startup flicker
    headerToggleOn_.Snap(cfg_.enabled ? 1.0 : 0.0);
    mutedToggleOn_.Snap(cfg_.pauseWhenMuted ? 1.0 : 0.0);
    lockToggleOn_.Snap(cfg_.pauseOnLockOrSleep ? 1.0 : 0.0);
    startupToggleOn_.Snap(startupEnabled_ ? 1.0 : 0.0);
    headerTogglePress_.Snap(0.0);
    mutedTogglePress_.Snap(0.0);
    lockTogglePress_.Snap(0.0);
    startupTogglePress_.Snap(0.0);

    WTSRegisterSessionNotification(hwnd_, NOTIFY_FOR_THIS_SESSION);

    ak::win::AudioMonitorMessages msgs;
    msgs.defaultDeviceChanged = WM_AK_DEFAULT_DEVICE_CHANGED;
    msgs.deviceListChanged = WM_AK_DEVICE_LIST_CHANGED;
    msgs.volumeChanged = WM_AK_VOLUME_CHANGED;
    deviceMonitor_.Start(hwnd_, msgs);

    audioEngine_.Start(hwnd_, WM_AK_ENGINE_ERROR);

    RefreshDeviceList();
    RefreshDefaultEndpointAndState();
    SyncControlsFromConfig();

    tray_.Create(hwnd_, WM_AK_TRAY_CALLBACK, ak::StatusToTrayState(currentStatus_), FormatTrayTooltip());
    UpdateWindowIcons(ak::StatusToTrayState(currentStatus_), dpi_);

    if (!startMinimized_) {
        ShowAndActivate();
    } else {
        ShowWindow(hwnd_, SW_HIDE);
    }

    return true;
}

void MainWindow::ShowAndActivate() {
    if (!hwnd_) {
        return;
    }
    if (!centeredOnce_) {
        HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(mon, &mi)) {
            RECT wr{};
            GetWindowRect(hwnd_, &wr);
            const int w = wr.right - wr.left;
            const int h = wr.bottom - wr.top;
            const int x = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - w) / 2;
            const int y = mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - h) / 2;
            SetWindowPos(hwnd_, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        centeredOnce_ = true;
    }

    if (IsIconic(hwnd_)) {
        ShowWindow(hwnd_, SW_RESTORE);
    } else {
        ShowWindow(hwnd_, SW_SHOW);
    }
    SetForegroundWindow(hwnd_);
}

void MainWindow::ExitApplication() {
    realExit_ = true;
    ddWaveform_.ClosePopup();
    ddMode_.ClosePopup();
    if (hwnd_) {
        KillTimer(hwnd_, kTimerSaveDebounce);
        KillTimer(hwnd_, kTimerSmartPoll);
        SaveConfigNow();
        DestroyWindow(hwnd_);
    }
}

LRESULT CALLBACK MainWindow::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    MainWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<MainWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->WndProc(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK MainWindow::ButtonSubclassProc(
    HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR refData) {
    auto* self = reinterpret_cast<MainWindow*>(refData);
    switch (msg) {
        case WM_SETCURSOR:
            if (IsWindowEnabled(hwnd)) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;
        case WM_LBUTTONDOWN:
            if (self && IsWindowEnabled(hwnd)) {
                self->mouseFocusedBtn_ = hwnd;
                const int id = GetDlgCtrlID(hwnd);
                if (id == kIdToggleEnable || IsToggleRowButton(id)) {
                    self->pressedToggleBtn_ = hwnd;
                    self->AnimateTogglePress(id, true);
                }
            }
            break;
        case WM_KEYDOWN:
            if (self && self->mouseFocusedBtn_ == hwnd) {
                self->mouseFocusedBtn_ = nullptr;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            break;
        case WM_KILLFOCUS:
            if (self && self->mouseFocusedBtn_ == hwnd) {
                self->mouseFocusedBtn_ = nullptr;
            }
            break;
        case WM_LBUTTONUP:
        case WM_CAPTURECHANGED:
            if (self && self->pressedToggleBtn_ == hwnd) {
                const int id = GetDlgCtrlID(hwnd);
                self->pressedToggleBtn_ = nullptr;
                self->AnimateTogglePress(id, false);
            }
            break;
        case WM_MOUSEMOVE:
            if (self && self->hoveredButton_ != hwnd) {
                HWND prev = self->hoveredButton_;
                self->hoveredButton_ = hwnd;
                if (prev) self->AnimateButtonHover(prev, false);
                self->AnimateButtonHover(hwnd, true);
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
            }
            break;
        case WM_MOUSELEAVE:
            if (self && self->hoveredButton_ == hwnd) {
                self->hoveredButton_ = nullptr;
                self->AnimateButtonHover(hwnd, false);
            }
            if (self && self->pressedToggleBtn_ == hwnd) {
                const int id = GetDlgCtrlID(hwnd);
                self->pressedToggleBtn_ = nullptr;
                self->AnimateTogglePress(id, false);
            }
            break;
        case WM_NCDESTROY:
            RemoveWindowSubclass(hwnd, &MainWindow::ButtonSubclassProc, kBtnSubclassId);
            break;
        default:
            break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK MainWindow::FreqEditSubclassProc(
    HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR refData) {
    auto* self = reinterpret_cast<MainWindow*>(refData);
    if (msg == WM_SETFOCUS) {
        if (self) {
            self->freqEditFocused_ = true;
            InvalidateRect(self->hwnd_, &self->rcFreqEditBox_, FALSE);
        }
    } else if (msg == WM_KILLFOCUS) {
        if (self) {
            self->freqEditFocused_ = false;
            InvalidateRect(self->hwnd_, &self->rcFreqEditBox_, FALSE);
        }
    } else if (msg == WM_KEYDOWN && wParam == VK_RETURN) {
        if (self) {
            self->ApplyFrequencyFromEdit();
        }
        return 0;
    } else if (msg == WM_KEYDOWN && wParam == VK_ESCAPE) {
        if (self) {
            SetWindowTextW(hwnd, self->FormatFreqEdit(self->cfg_.frequencyHz).c_str());
            SetFocus(self->hwnd_);
        }
        return 0;
    } else if (msg == WM_CHAR && (wParam == VK_RETURN || wParam == VK_ESCAPE)) {
        return 0;
    } else if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, &MainWindow::FreqEditSubclassProc, kFreqEditSubclassId);
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void MainWindow::CreateControls() {
    auto makeLabel = [&](const wchar_t* text, DWORD extra = 0) {
        return CreateWindowExW(
            0, L"STATIC", text,
            WS_CHILD | WS_VISIBLE | SS_NOPREFIX | extra,
            0, 0, 10, 10, hwnd_, nullptr, hInstance_, nullptr);
    };

    auto makeButton = [&](const wchar_t* text, int id) {
        HWND b = CreateWindowExW(
            0, L"BUTTON", text,
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 10, 10, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInstance_, nullptr);
        SetWindowSubclass(b, &MainWindow::ButtonSubclassProc, kBtnSubclassId, reinterpret_cast<DWORD_PTR>(this));
        return b;
    };

    // Header strip (sits directly on window canvas)
    lblStatusTitle_ = makeLabel(L"Standby", SS_ENDELLIPSIS);
    lblStatusSub_ = makeLabel(L"Initializing...", SS_ENDELLIPSIS);
    lblHeaderToggleState_ = makeLabel(L"On", SS_RIGHT);
    btnToggleEnable_ = makeButton(L"", kIdToggleEnable);

    // Section 1: Signal
    lblSignalSection_ = makeLabel(L"Signal");
    lblWaveformTitle_ = makeLabel(L"Waveform");
    ddWaveform_.Create(
        hwnd_,
        hInstance_,
        kIdWaveformDropdown,
        { L"Sine wave", L"Pink noise", L"White noise" },
        static_cast<int>(cfg_.waveform),
        [this](int idx) {
            if (idx >= 0 && idx <= 2) {
                SetWaveform(static_cast<ak::Waveform>(idx));
            }
        });

    lblFreqTitle_ = makeLabel(L"Frequency");
    editFreq_ = CreateWindowExW(
        0, L"EDIT", L"50",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_RIGHT | ES_AUTOHSCROLL,
        0, 0, 10, 10, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdFreqEdit)), hInstance_, nullptr);
    SetWindowSubclass(editFreq_, &MainWindow::FreqEditSubclassProc, kFreqEditSubclassId, reinterpret_cast<DWORD_PTR>(this));
    lblFreqUnit_ = makeLabel(L"Hz");
    sliderFreq_.Create(hwnd_, hInstance_, kIdFreqSlider, 0, 1000, 10, 25);

    btnPreset1_ = makeButton(L"1 Hz", kIdPreset1);
    btnPreset20_ = makeButton(L"20 Hz", kIdPreset20);
    btnPreset50_ = makeButton(L"50 Hz", kIdPreset50);
    btnPreset100_ = makeButton(L"100 Hz", kIdPreset100);
    btnPreset19k_ = makeButton(L"19 kHz", kIdPreset19k);

    lblAmpTitle_ = makeLabel(L"Level");
    btnAmpDown_ = makeButton(L"\u2212", kIdAmpDown);
    lblAmpValue_ = makeLabel(L"\u221248.0 dBFS", SS_CENTER);
    btnAmpUp_ = makeButton(L"+", kIdAmpUp);
    sliderAmp_.Create(hwnd_, hInstance_, kIdAmpSlider, 0, AmpMaxSteps(), 1, 6);

    // Section 2: Behavior
    lblBehaviorSection_ = makeLabel(L"Behavior");
    lblModeTitle_ = makeLabel(L"Mode");
    lblModeHint_ = makeLabel(L"", SS_ENDELLIPSIS);
    ddMode_.Create(
        hwnd_,
        hInstance_,
        kIdModeDropdown,
        { L"Continuous", L"Smart-on-Silence" },
        static_cast<int>(cfg_.mode),
        [this](int idx) {
            if (idx == 0 || idx == 1) {
                SetPlaybackMode(static_cast<ak::PlaybackMode>(idx));
            }
        });

    rowPauseMuted_ = makeButton(L"Pause when system is muted", kIdRowPauseMuted);
    rowPauseLock_ = makeButton(L"Pause on lock screen or sleep", kIdRowPauseLock);
    rowRunStartup_ = makeButton(L"Run at Windows startup", kIdRowRunStartup);

    // Section 3: Output devices
    lblDevicesSection_ = makeLabel(L"Output devices");
    btnRefreshDevices_ = makeButton(L"Refresh", kIdBtnRefresh);
    deviceList_.Create(
        hwnd_,
        hInstance_,
        kIdDeviceList,
        [this](const DeviceRow& row, bool checked) {
            HandleDeviceToggled(row, checked);
        });
    lblDevicesHint_ = makeLabel(L"Only checked devices activate keep-alive.", SS_ENDELLIPSIS);
}

void MainWindow::LayoutControls(UINT dpi) {
    auto s = [dpi](int v) { return ScaleDpi(v, dpi); };

    const int outerPad = s(16);
    const int cardW = s(kClientLogicalW - 32);
    const int innerPad = s(14);
    const int innerX = outerPad + innerPad;
    const int innerW = cardW - innerPad * 2;

    auto move = [](HWND h, int x, int y, int w, int hgt) {
        if (h) MoveWindow(h, x, y, w, hgt, TRUE);
    };
    auto setFont = [](HWND h, HFONT f) {
        if (h && f) SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE);
    };

    // 1. Header Strip (no card box, y=8..54, h=46)
    const int hdrTop = s(8);
    const int hdrH = s(46);
    const int dotSize = s(10);
    const int toggleW = s(44);
    const int toggleH = s(22);
    const int stateLblW = s(26);
    const int textBlockH = s(36);
    const int textTop = hdrTop + (hdrH - textBlockH) / 2;
    const int dotY = textTop + (textBlockH - dotSize) / 2;
    rcStatusDot_ = { outerPad, dotY, outerPad + dotSize, dotY + dotSize };

    const int rightToggleX = outerPad + cardW - toggleW;
    const int rightStateX = rightToggleX - s(8) - stateLblW;
    const int statusTextX = outerPad + dotSize + s(10);
    const int statusTextW = rightStateX - statusTextX - s(8);

    move(lblStatusTitle_, statusTextX, textTop, statusTextW, s(20));
    move(lblStatusSub_, statusTextX, textTop + s(20), statusTextW, s(16));
    move(lblHeaderToggleState_, rightStateX, hdrTop + (hdrH - s(16)) / 2, stateLblW, s(16));
    move(btnToggleEnable_, rightToggleX, hdrTop + (hdrH - toggleH) / 2, toggleW, toggleH);

    // 2. Section 1: Signal (+6 px separation below header strip, +4 px bottom pad inside card)
    move(lblSignalSection_, outerPad + s(2), s(64), cardW, s(17));
    rcSignalCard_ = { outerPad, s(84), outerPad + cardW, s(84 + 202) };
    const int sigTop = rcSignalCard_.top;

    // Row 1: Waveform + FluentDropdown (h=45)
    const int ddW = s(148);
    const int ddH = s(30);
    move(lblWaveformTitle_, innerX, sigTop + s(13), innerW - ddW - s(10), s(18));
    ddWaveform_.SetBounds(innerX + innerW - ddW, sigTop + s(7), ddW, ddH);

    // Divider 1
    rcSignalDiv1_ = { innerX, sigTop + s(45), innerX + innerW, sigTop + s(45) + 1 };

    // Row 2: Frequency (h=92)
    const int freqTop = sigTop + s(46);
    move(lblFreqTitle_, innerX, freqTop + s(12), s(120), s(18));
    const int unitW = s(18);
    const int editBoxW = s(56);
    const int editBoxH = s(26);
    move(lblFreqUnit_, innerX + innerW - unitW, freqTop + s(12), unitW, s(18));
    const int editBoxRight = innerX + innerW - unitW - s(4);
    rcFreqEditBox_ = { editBoxRight - editBoxW, freqTop + s(8), editBoxRight, freqTop + s(8) + editBoxH };
    move(editFreq_, rcFreqEditBox_.left + s(2), rcFreqEditBox_.top + s(4), editBoxW - s(4), editBoxH - s(7));
    SendMessageW(
        editFreq_,
        EM_SETMARGINS,
        EC_LEFTMARGIN | EC_RIGHTMARGIN,
        MAKELPARAM(s(4), s(4)));

    sliderFreq_.SetBounds(innerX, freqTop + s(37), innerW, s(22));

    const int pGap = s(6);
    const int pW = (innerW - pGap * 4) / 5;
    const int pWLast = innerW - (pW + pGap) * 4;
    const int py = freqTop + s(62);
    move(btnPreset1_, innerX, py, pW, s(22));
    move(btnPreset20_, innerX + (pW + pGap), py, pW, s(22));
    move(btnPreset50_, innerX + (pW + pGap) * 2, py, pW, s(22));
    move(btnPreset100_, innerX + (pW + pGap) * 3, py, pW, s(22));
    move(btnPreset19k_, innerX + (pW + pGap) * 4, py, pWLast, s(22));

    // Divider 2
    rcSignalDiv2_ = { innerX, sigTop + s(138), innerX + innerW, sigTop + s(138) + 1 };

    // Row 3: Level (h=59) - slider 100% flush with Frequency slider
    const int ampTop = sigTop + s(139);
    move(lblAmpTitle_, innerX, ampTop + s(10), s(100), s(18));
    const int stepBtnSize = s(22);
    const int readoutW = s(76);
    const int stepGap = s(5);
    const int groupRight = innerX + innerW;
    move(btnAmpUp_, groupRight - stepBtnSize, ampTop + s(7), stepBtnSize, stepBtnSize);
    move(lblAmpValue_, groupRight - stepBtnSize - stepGap - readoutW, ampTop + s(9), readoutW, s(18));
    move(
        btnAmpDown_,
        groupRight - stepBtnSize - stepGap - readoutW - stepGap - stepBtnSize,
        ampTop + s(7),
        stepBtnSize,
        stepBtnSize);
    sliderAmp_.SetBounds(innerX, ampTop + s(32), innerW, s(22));

    // 3. Section 2: Behavior
    move(lblBehaviorSection_, outerPad + s(2), s(297), cardW, s(17));
    rcBehaviorCard_ = { outerPad, s(317), outerPad + cardW, s(317 + 166) };
    const int behTop = rcBehaviorCard_.top;

    // Row 1: Mode + FluentDropdown (h=52)
    move(lblModeTitle_, innerX, behTop + s(8), innerW - ddW - s(10), s(18));
    move(lblModeHint_, innerX, behTop + s(27), innerW - ddW - s(10), s(16));
    ddMode_.SetBounds(innerX + innerW - ddW, behTop + s(11), ddW, ddH);

    // Dividers + 3 Windows 11 Settings Toggle Rows (37 px each)
    rcBehDiv1_ = { innerX, behTop + s(52), innerX + innerW, behTop + s(52) + 1 };
    move(rowPauseMuted_, outerPad + s(4), behTop + s(53), cardW - s(8), s(36));
    rcBehDiv2_ = { innerX, behTop + s(90), innerX + innerW, behTop + s(90) + 1 };
    move(rowPauseLock_, outerPad + s(4), behTop + s(91), cardW - s(8), s(36));
    rcBehDiv3_ = { innerX, behTop + s(128), innerX + innerW, behTop + s(128) + 1 };
    move(rowRunStartup_, outerPad + s(4), behTop + s(129), cardW - s(8), s(36));

    // 4. Section 3: Output devices
    const int devHeaderY = s(494);
    const int refreshW = s(64);
    move(lblDevicesSection_, outerPad + s(2), devHeaderY, cardW - refreshW - s(8), s(18));
    move(btnRefreshDevices_, outerPad + cardW - refreshW, devHeaderY - s(3), refreshW, s(24));

    rcDevicesCard_ = { outerPad, s(517), outerPad + cardW, s(517 + 110) };
    deviceList_.SetBounds(
        rcDevicesCard_.left + s(6),
        rcDevicesCard_.top + s(4),
        cardW - s(12),
        s(102));

    move(lblDevicesHint_, outerPad + s(2), s(633), cardW, s(16));

    // Fonts
    setFont(lblStatusTitle_, fonts_.headerTitle);
    setFont(lblStatusSub_, fonts_.caption);
    setFont(lblHeaderToggleState_, fonts_.caption);

    setFont(lblSignalSection_, fonts_.section);
    setFont(lblWaveformTitle_, fonts_.body);

    setFont(lblFreqTitle_, fonts_.body);
    setFont(editFreq_, fonts_.body);
    setFont(lblFreqUnit_, fonts_.caption);
    setFont(btnPreset1_, fonts_.caption);
    setFont(btnPreset20_, fonts_.caption);
    setFont(btnPreset50_, fonts_.caption);
    setFont(btnPreset100_, fonts_.caption);
    setFont(btnPreset19k_, fonts_.caption);

    setFont(lblAmpTitle_, fonts_.body);
    setFont(btnAmpDown_, fonts_.bodySemi);
    setFont(lblAmpValue_, fonts_.bodySemi);
    setFont(btnAmpUp_, fonts_.bodySemi);

    setFont(lblBehaviorSection_, fonts_.section);
    setFont(lblModeTitle_, fonts_.body);
    setFont(lblModeHint_, fonts_.caption);

    setFont(lblDevicesSection_, fonts_.section);
    setFont(btnRefreshDevices_, fonts_.caption);
    setFont(lblDevicesHint_, fonts_.caption);
}

void MainWindow::RefreshPaletteAndTheme() {
    themeDark_ = IsSystemDarkTheme();
    palette_ = BuildPalette(themeDark_);
    RebuildBrushes();
    ApplyThemeAll();
}

void MainWindow::UpdateModeHint() {
    if (!lblModeHint_) {
        return;
    }
    if (cfg_.mode == ak::PlaybackMode::SmartOnSilence) {
        SetWindowTextW(lblModeHint_, L"Auto-fades during other audio");
    } else {
        SetWindowTextW(lblModeHint_, L"Always active on selected devices");
    }
}

void MainWindow::InvalidatePresetButtons() {
    HWND presets[] = { btnPreset1_, btnPreset20_, btnPreset50_, btnPreset100_, btnPreset19k_ };
    for (HWND h : presets) {
        if (h) {
            InvalidateRect(h, nullptr, FALSE);
        }
    }
}

bool MainWindow::IsPresetActive(int controlId) const {
    if (cfg_.waveform != ak::Waveform::Sine) {
        return false;
    }
    const double target = PresetFrequencyForId(controlId);
    if (target < 0.0) {
        return false;
    }
    return std::abs(cfg_.frequencyHz - target) <= 0.15;
}

void MainWindow::ApplyThemeAll() {
    ApplyWindowTheme(hwnd_, themeDark_);
    ApplyControlTheme(editFreq_, themeDark_, true);

    ddWaveform_.SetTheme(palette_, &fonts_, dpi_);
    ddMode_.SetTheme(palette_, &fonts_, dpi_);
    sliderFreq_.SetTheme(palette_, dpi_);
    sliderAmp_.SetTheme(palette_, dpi_);
    deviceList_.SetTheme(palette_, &fonts_, dpi_);

    InvalidateRect(hwnd_, nullptr, TRUE);
    EnumChildWindows(
        hwnd_,
        [](HWND child, LPARAM) -> BOOL {
            InvalidateRect(child, nullptr, TRUE);
            return TRUE;
        },
        0);
}

void MainWindow::PaintWindow(HDC hdc) {
    RECT client{};
    GetClientRect(hwnd_, &client);

    HDC memDc = CreateCompatibleDC(hdc);
    HBITMAP backBmp = CreateCompatibleBitmap(hdc, client.right, client.bottom);
    HGDIOBJ oldBmp = SelectObject(memDc, backBmp);

    FillRect(memDc, &client, bgBrush_);

    const double cardRadius = static_cast<double>(ScaleDpi(8, dpi_));
    DrawRoundedRectAA(memDc, rcSignalCard_, cardRadius, palette_.cardBg, palette_.cardBorder, 1.0, palette_.bg);
    DrawRoundedRectAA(memDc, rcBehaviorCard_, cardRadius, palette_.cardBg, palette_.cardBorder, 1.0, palette_.bg);
    DrawRoundedRectAA(memDc, rcDevicesCard_, cardRadius, palette_.cardBg, palette_.cardBorder, 1.0, palette_.bg);

    // 1 px hairline dividers inside Signal and Behavior cards
    FillSolidRect(memDc, rcSignalDiv1_, palette_.divider);
    FillSolidRect(memDc, rcSignalDiv2_, palette_.divider);
    FillSolidRect(memDc, rcBehDiv1_, palette_.divider);
    FillSolidRect(memDc, rcBehDiv2_, palette_.divider);
    FillSolidRect(memDc, rcBehDiv3_, palette_.divider);

    // Fluent beveled Frequency input box (4 px radius + 2 px system accent bottom bar on focus)
    const bool freqEnabled = IsWindowEnabled(editFreq_) != FALSE;
    const COLORREF editFill = freqEnabled ? palette_.inputBg : palette_.cardBg;
    const COLORREF editBorder = freqEnabled ? palette_.controlBorder : palette_.divider;
    const COLORREF editBevel = freqEnabled ? palette_.controlBevel : palette_.divider;
    DrawBeveledRectAA(
        memDc,
        rcFreqEditBox_,
        static_cast<double>(ScaleDpi(4, dpi_)),
        editFill,
        editBorder,
        editBevel,
        !palette_.isDark,
        palette_.cardBg);

    if (freqEditFocused_ && freqEnabled) {
        const int barH = std::max(2, ScaleDpi(2, dpi_));
        RECT accentBar{
            rcFreqEditBox_.left + ScaleDpi(2, dpi_),
            rcFreqEditBox_.bottom - barH,
            rcFreqEditBox_.right - ScaleDpi(2, dpi_),
            rcFreqEditBox_.bottom
        };
        FillSolidRect(memDc, accentBar, palette_.accent);
    }

    // Vertically centered 10 px AA status dot on window canvas
    const COLORREF dotColor = StatusColor(palette_, ak::StatusToTrayState(currentStatus_));
    DrawCircleDotAA(memDc, rcStatusDot_, dotColor, palette_.bg);

    BitBlt(hdc, 0, 0, client.right, client.bottom, memDc, 0, 0, SRCCOPY);
    SelectObject(memDc, oldBmp);
    DeleteObject(backBmp);
    DeleteDC(memDc);
}

void MainWindow::DrawOwnerButton(const DRAWITEMSTRUCT* dis) {
    const int id = static_cast<int>(dis->CtlID);
    const bool disabled = (dis->itemState & ODS_DISABLED) != 0;
    const bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    const bool hovered = (hoveredButton_ == dis->hwndItem) && !disabled;

    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;

    const bool showKbFocus = (dis->itemState & ODS_FOCUS) &&
                             !(dis->itemState & ODS_NOFOCUSRECT) &&
                             (dis->hwndItem != mouseFocusedBtn_);

    // 1. Header Fluent Toggle Switch (44 x 22 px, 4x AA)
    if (id == kIdToggleEnable) {
        DrawToggleSwitchAA(
            hdc, rc,
            headerToggleOn_.value,
            hovered,
            headerTogglePress_.value,
            palette_, dpi_, palette_.bg);
        if (showKbFocus) {
            RECT frc = rc;
            InflateRect(&frc, 1, 1);
            DrawFluentFocusRing(hdc, frc, ScaleDpi(12, dpi_), palette_.text, dpi_);
        }
        return;
    }

    wchar_t text[128]{};
    GetWindowTextW(dis->hwndItem, text, ARRAYSIZE(text));

    auto drawLabel = [&](COLORREF col, HFONT fontToUse) {
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, col);
        HGDIOBJ oldFont = fontToUse ? SelectObject(hdc, fontToUse) : nullptr;
        DrawTextW(hdc, text, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (oldFont) SelectObject(hdc, oldFont);
    };

    const double fluentRadius = static_cast<double>(ScaleDpi(4, dpi_));
    const double hoverT = GetHoverAnim(dis->hwndItem);

    // 2. Subtle Fluent "Refresh" button on window canvas (Regular weight, muted -> accent on hover)
    if (id == kIdBtnRefresh) {
        const COLORREF fill = pressed ? palette_.ghostPressed
                                      : MixColor(palette_.bg, palette_.ghostHover, hoverT);
        if (fill != palette_.bg) {
            DrawRoundedRectAA(hdc, rc, fluentRadius, fill, fill, 0.0, palette_.bg);
        } else {
            FillRect(hdc, &rc, bgBrush_);
        }
        drawLabel(MixColor(palette_.textMuted, palette_.accent, hoverT), fonts_.caption);
        if (showKbFocus) {
            DrawFluentFocusRing(hdc, rc, ScaleDpi(4, dpi_), palette_.text, dpi_);
        }
        return;
    }

    // 3. Fluent 4 px-radius Preset Chips (follow live Windows accent color)
    if (IsPresetButton(id)) {
        if (IsPresetActive(id)) {
            const COLORREF hoverTint = MixColor(palette_.presetActiveBg, palette_.accent, 0.07);
            const COLORREF fill = pressed ? MixColor(palette_.presetActiveBg, palette_.accent, 0.14)
                                          : MixColor(palette_.presetActiveBg, hoverTint, hoverT);
            DrawRoundedRectAA(hdc, rc, fluentRadius, fill, palette_.accent, 1.0, palette_.cardBg);
            drawLabel(palette_.accent, fonts_.captionSemi);
        } else if (disabled) {
            DrawRoundedRectAA(hdc, rc, fluentRadius, palette_.cardBg, palette_.cardBg, 0.0, palette_.cardBg);
            drawLabel(palette_.textMuted, fonts_.caption);
        } else {
            const COLORREF fill = pressed ? palette_.ghostPressed
                                          : MixColor(palette_.ghostBg, palette_.ghostHover, hoverT);
            DrawRoundedRectAA(hdc, rc, fluentRadius, fill, fill, 0.0, palette_.cardBg);
            drawLabel(MixColor(palette_.textMuted, palette_.text, hoverT), fonts_.caption);
        }
        if (showKbFocus) {
            RECT frc = rc;
            InflateRect(&frc, -ScaleDpi(1, dpi_), -ScaleDpi(1, dpi_));
            DrawFluentFocusRing(hdc, frc, ScaleDpi(4, dpi_), palette_.text, dpi_);
        }
        return;
    }

    // 4. Flat Fluent 4 px-radius Level Steppers (− and +)
    if (id == kIdAmpDown || id == kIdAmpUp) {
        const COLORREF fill = pressed ? palette_.ghostPressed
                                      : MixColor(palette_.ghostBg, palette_.ghostHover, hoverT);
        DrawRoundedRectAA(hdc, rc, fluentRadius, fill, fill, 0.0, palette_.cardBg);
        drawLabel(palette_.text, fonts_.bodySemi);
        if (showKbFocus) {
            RECT frc = rc;
            InflateRect(&frc, -ScaleDpi(1, dpi_), -ScaleDpi(1, dpi_));
            DrawFluentFocusRing(hdc, frc, ScaleDpi(4, dpi_), palette_.text, dpi_);
        }
        return;
    }
}

void MainWindow::DrawToggleRow(const DRAWITEMSTRUCT* dis) {
    const int id = static_cast<int>(dis->CtlID);
    const bool hovered = (hoveredButton_ == dis->hwndItem);
    const bool pressed = (dis->itemState & ODS_SELECTED) != 0;

    bool on = false;
    double onT = 0.0;
    double pressT = 0.0;
    if (id == kIdRowPauseMuted) {
        on = cfg_.pauseWhenMuted;
        onT = mutedToggleOn_.value;
        pressT = mutedTogglePress_.value;
    } else if (id == kIdRowPauseLock) {
        on = cfg_.pauseOnLockOrSleep;
        onT = lockToggleOn_.value;
        pressT = lockTogglePress_.value;
    } else if (id == kIdRowRunStartup) {
        on = startupEnabled_;
        onT = startupToggleOn_.value;
        pressT = startupTogglePress_.value;
    }

    const double hoverT = GetHoverAnim(dis->hwndItem);
    HDC hdc = dis->hDC;
    RECT rc = dis->rcItem;
    const COLORREF rowBg = pressed ? MixColor(palette_.cardBg, palette_.text, 0.07)
                                   : MixColor(palette_.cardBg, palette_.rowHover, hoverT);
    if (rowBg != palette_.cardBg) {
        DrawRoundedRectAA(hdc, rc, static_cast<double>(ScaleDpi(5, dpi_)), rowBg, rowBg, 0.0, palette_.cardBg);
    } else {
        FillRect(hdc, &rc, cardBrush_);
    }

    // Right-aligned 40 x 20 px 4x-AA Fluent Toggle Switch
    const int padX = ScaleDpi(10, dpi_);
    const int swW = ScaleDpi(40, dpi_);
    const int swH = ScaleDpi(20, dpi_);
    const int swY = rc.top + ((rc.bottom - rc.top) - swH) / 2;
    RECT swRc{ rc.right - padX - swW, swY, rc.right - padX, swY + swH };
    DrawToggleSwitchAA(hdc, swRc, onT, hovered, pressT, palette_, dpi_, rowBg);

    // Subtle "On" / "Off" caption to the left of the switch
    const int stateW = ScaleDpi(26, dpi_);
    RECT stateRc{ swRc.left - ScaleDpi(8, dpi_) - stateW, rc.top, swRc.left - ScaleDpi(8, dpi_), rc.bottom };
    SetBkMode(hdc, TRANSPARENT);
    HGDIOBJ oldFont = SelectObject(hdc, fonts_.caption);
    SetTextColor(hdc, palette_.textMuted);
    DrawTextW(hdc, on ? L"On" : L"Off", -1, &stateRc, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    // Row label on left
    wchar_t text[160]{};
    GetWindowTextW(dis->hwndItem, text, ARRAYSIZE(text));
    RECT textRc{ rc.left + padX, rc.top, stateRc.left - ScaleDpi(8, dpi_), rc.bottom };
    SelectObject(hdc, fonts_.body);
    SetTextColor(hdc, palette_.text);
    DrawTextW(hdc, text, -1, &textRc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    SelectObject(hdc, oldFont);

    const bool showKbFocus = (dis->itemState & ODS_FOCUS) &&
                             !(dis->itemState & ODS_NOFOCUSRECT) &&
                             (dis->hwndItem != mouseFocusedBtn_);
    if (showKbFocus) {
        RECT frc = rc;
        InflateRect(&frc, -ScaleDpi(1, dpi_), -ScaleDpi(1, dpi_));
        DrawFluentFocusRing(hdc, frc, ScaleDpi(5, dpi_), palette_.text, dpi_);
    }
}

int MainWindow::FreqToSliderPos(double hz) const {
    const double clamped = std::clamp(hz, ak::kMinFrequencyHz, ak::kMaxFrequencyHz);
    const double ratio = std::log(clamped / ak::kMinFrequencyHz) / std::log(ak::kMaxFrequencyHz / ak::kMinFrequencyHz);
    return static_cast<int>(std::clamp(std::llround(ratio * 1000.0), 0LL, 1000LL));
}

double MainWindow::SliderPosToFreq(int pos) const {
    const double t = std::clamp(static_cast<double>(pos) / 1000.0, 0.0, 1.0);
    const double hz = ak::kMinFrequencyHz * std::pow(ak::kMaxFrequencyHz / ak::kMinFrequencyHz, t);
    return std::clamp(hz, ak::kMinFrequencyHz, ak::kMaxFrequencyHz);
}

int MainWindow::AmpMaxSteps() const {
    const double maxDb = cfg_.allowHighGain ? ak::kUnlockedMaxDbfs : ak::kDefaultMaxDbfs;
    return static_cast<int>(std::llround((maxDb - ak::kMinDbfs) * 2.0));
}

int MainWindow::AmpToSliderPos(double dbfs) const {
    const double clamped = ak::ClampDbfs(dbfs, cfg_.allowHighGain);
    return static_cast<int>(std::clamp(
        std::llround((clamped - ak::kMinDbfs) * 2.0),
        0LL,
        static_cast<long long>(AmpMaxSteps())));
}

double MainWindow::SliderPosToAmp(int pos) const {
    const int clamped = std::clamp(pos, 0, AmpMaxSteps());
    return ak::ClampDbfs(ak::kMinDbfs + clamped * 0.5, cfg_.allowHighGain);
}

std::wstring MainWindow::FormatFreqEdit(double hz) const {
    wchar_t buf[32]{};
    if (hz >= 100.0) {
        std::swprintf(buf, ARRAYSIZE(buf), L"%.0f", hz);
    } else if (hz >= 10.0) {
        std::swprintf(buf, ARRAYSIZE(buf), L"%.1f", hz);
    } else {
        std::swprintf(buf, ARRAYSIZE(buf), L"%.2f", hz);
    }
    return buf;
}

std::wstring MainWindow::FormatAmpLabel(double dbfs) const {
    wchar_t buf[32]{};
    const double absVal = std::abs(dbfs);
    if (dbfs < -0.05) {
        std::swprintf(buf, ARRAYSIZE(buf), L"\u2212%.1f dBFS", absVal);
    } else {
        std::swprintf(buf, ARRAYSIZE(buf), L"%.1f dBFS", absVal);
    }
    return buf;
}

std::wstring MainWindow::FormatTrayTooltip() const {
    if (currentStatus_ == ak::EngineStatus::Active) {
        wchar_t buf[128]{};
        const std::wstring lvl = FormatAmpLabel(cfg_.amplitudeDbfs);
        if (cfg_.waveform == ak::Waveform::Sine) {
            const std::wstring f = FormatFreqEdit(cfg_.frequencyHz);
            std::swprintf(
                buf, ARRAYSIZE(buf),
                L"AudioKeeper - Active (%s, %s Hz Sine)",
                lvl.c_str(),
                f.c_str());
        } else {
            std::swprintf(
                buf, ARRAYSIZE(buf),
                L"AudioKeeper - Active (%s, %s Noise)",
                lvl.c_str(),
                WaveformShortLabel(cfg_.waveform));
        }
        return buf;
    }

    const std::string summary = ak::StatusSummaryText(currentStatus_, signals_.defaultDeviceName);
    return L"AudioKeeper - " + ak::win::Utf8ToWide(summary);
}

std::wstring MainWindow::FormatStatusHeadline() const {
    switch (currentStatus_) {
        case ak::EngineStatus::Active:
            return L"Active";
        case ak::EngineStatus::PausedManual:
            return L"Paused";
        default:
            return L"Standby";
    }
}

std::wstring MainWindow::FormatStatusSubtitle() const {
    switch (currentStatus_) {
        case ak::EngineStatus::Active:
            return signals_.defaultDeviceName.empty()
                       ? L"Default audio output"
                       : ak::win::Utf8ToWide(signals_.defaultDeviceName);
        case ak::EngineStatus::PausedManual:
            return L"Keep-alive is off";
        case ak::EngineStatus::StandbyNoDefaultDevice:
            return L"No default output device";
        case ak::EngineStatus::StandbyDeviceNotAllowed:
            return L"Unlisted output";
        case ak::EngineStatus::StandbyOtherAudio:
            return L"Other audio playing";
        case ak::EngineStatus::StandbyMuted:
            return L"Output is muted";
        case ak::EngineStatus::StandbyLockedOrSleep:
            return L"Screen locked or sleeping";
        case ak::EngineStatus::ErrorAudioDevice:
            return L"Reconnecting audio stream";
    }
    return L"Standby";
}

void MainWindow::SyncControlsFromConfig() {
    updatingControls_ = true;

    const bool isSine = (cfg_.waveform == ak::Waveform::Sine);
    if (sliderFreq_.Handle()) {
        EnableWindow(sliderFreq_.Handle(), isSine ? TRUE : FALSE);
    }
    EnableWindow(editFreq_, isSine ? TRUE : FALSE);
    EnableWindow(lblFreqTitle_, isSine ? TRUE : FALSE);
    EnableWindow(lblFreqUnit_, isSine ? TRUE : FALSE);
    EnableWindow(btnPreset1_, isSine ? TRUE : FALSE);
    EnableWindow(btnPreset20_, isSine ? TRUE : FALSE);
    EnableWindow(btnPreset50_, isSine ? TRUE : FALSE);
    EnableWindow(btnPreset100_, isSine ? TRUE : FALSE);
    EnableWindow(btnPreset19k_, isSine ? TRUE : FALSE);

    ddWaveform_.SetSelectedIndex(static_cast<int>(cfg_.waveform));
    ddMode_.SetSelectedIndex(static_cast<int>(cfg_.mode));

    SetWindowTextW(editFreq_, FormatFreqEdit(cfg_.frequencyHz).c_str());
    sliderFreq_.SetPos(FreqToSliderPos(cfg_.frequencyHz));

    sliderAmp_.SetRange(0, AmpMaxSteps());
    sliderAmp_.SetPos(AmpToSliderPos(cfg_.amplitudeDbfs));
    SetWindowTextW(lblAmpValue_, FormatAmpLabel(cfg_.amplitudeDbfs).c_str());

    SetWindowTextW(lblHeaderToggleState_, cfg_.enabled ? L"On" : L"Off");
    UpdateModeHint();

    InvalidateRect(hwnd_, &rcFreqEditBox_, FALSE);
    InvalidateRect(btnToggleEnable_, nullptr, FALSE);
    InvalidatePresetButtons();
    InvalidateRect(rowPauseMuted_, nullptr, FALSE);
    InvalidateRect(rowPauseLock_, nullptr, FALSE);
    InvalidateRect(rowRunStartup_, nullptr, FALSE);

    updatingControls_ = false;
}

void MainWindow::RefreshDeviceList() {
    std::vector<DeviceRow> rows;
    const auto activeDevices = deviceMonitor_.EnumerateRenderDevices();
    rows.reserve(activeDevices.size() + cfg_.allowedDevices.size());

    for (const auto& dev : activeDevices) {
        DeviceRow r;
        r.id = dev.id;
        r.name = dev.name;
        r.isDefault = dev.isDefault;
        r.isOffline = false;
        r.checked = ak::IsDeviceAllowed(cfg_, r.id, r.name);
        rows.push_back(std::move(r));
    }

    for (const auto& saved : cfg_.allowedDevices) {
        bool found = false;
        for (const auto& existing : rows) {
            if ((!saved.id.empty() && saved.id == existing.id) ||
                (!saved.name.empty() && saved.name == existing.name)) {
                found = true;
                break;
            }
        }
        if (!found) {
            DeviceRow offline;
            offline.id = saved.id;
            offline.name = saved.name.empty() ? saved.id : saved.name;
            offline.isDefault = false;
            offline.isOffline = true;
            offline.checked = true;
            rows.push_back(std::move(offline));
        }
    }

    deviceList_.SetItems(std::move(rows));
}

void MainWindow::RefreshDefaultEndpointAndState() {
    const auto ep = deviceMonitor_.RefreshDefaultEndpoint();
    signals_.hasDefaultDevice = ep.hasDevice;
    signals_.defaultDeviceId = ep.id;
    signals_.defaultDeviceName = ep.name;
    signals_.endpointMuted = ep.isMuted;
    signals_.systemLockedOrSleeping = locked_ || sleeping_;
    signals_.audioEngineError = audioEngine_.HasError();

    EvaluateAndApplyState();
}

void MainWindow::UpdateSmartPollTimer() {
    const bool needSmartPoll =
        cfg_.enabled &&
        cfg_.mode == ak::PlaybackMode::SmartOnSilence &&
        !(cfg_.pauseOnLockOrSleep && (locked_ || sleeping_)) &&
        signals_.hasDefaultDevice &&
        ak::IsDeviceAllowed(cfg_, signals_.defaultDeviceId, signals_.defaultDeviceName) &&
        !(cfg_.pauseWhenMuted && signals_.endpointMuted) &&
        !signals_.audioEngineError;

    if (needSmartPoll && !smartTimerActive_) {
        SetTimer(hwnd_, kTimerSmartPoll, kSmartPollIntervalMs, nullptr);
        smartTimerActive_ = true;
    } else if (!needSmartPoll && smartTimerActive_) {
        KillTimer(hwnd_, kTimerSmartPoll);
        smartTimerActive_ = false;
        signals_.otherAudioPlaying = false;
    }
}

void MainWindow::EvaluateAndApplyState() {
    UpdateSmartPollTimer();

    if (smartTimerActive_) {
        signals_.otherAudioPlaying = sessionMonitor_.IsOtherAudioPlaying(
            cfg_.smartHoldMs, cfg_.smartThresholdDbfs);
    } else {
        signals_.otherAudioPlaying = false;
    }

    currentStatus_ = ak::EvaluatePlaybackState(cfg_, signals_);

    const bool keepOpen = ak::ShouldKeepStreamOpen(currentStatus_);
    const bool audible = ak::ShouldAudioBeAudible(currentStatus_);
    const double targetGain = audible ? ak::DbfsToLinear(cfg_.amplitudeDbfs) : 0.0;

    audioEngine_.SetTarget(cfg_.waveform, cfg_.frequencyHz, targetGain, keepOpen);
    UpdateStatusAndTrayUI();
}

void MainWindow::UpdateStatusAndTrayUI() {
    SetWindowTextW(lblStatusTitle_, FormatStatusHeadline().c_str());
    SetWindowTextW(lblStatusSub_, FormatStatusSubtitle().c_str());
    InvalidateRect(hwnd_, &rcStatusDot_, FALSE);

    const auto trayState = ak::StatusToTrayState(currentStatus_);
    tray_.Update(trayState, FormatTrayTooltip());
    if (trayState != lastTrayState_) {
        UpdateWindowIcons(trayState, dpi_);
    }
}

void MainWindow::SyncStartupState() {
    startupEnabled_ = ak::win::IsStartupEnabled();
    AnimateToggleState(kIdRowRunStartup, startupEnabled_);
    if (rowRunStartup_) {
        InvalidateRect(rowRunStartup_, nullptr, FALSE);
    }
}

void MainWindow::StopUiAnimTimer() {
    if (uiAnimTimerActive_ && hwnd_) {
        KillTimer(hwnd_, kTimerUiAnim);
    }
    uiAnimTimerActive_ = false;
}

void MainWindow::StartUiAnimTimerIfNeeded() {
    bool anyActive =
        headerToggleOn_.active || headerTogglePress_.active ||
        mutedToggleOn_.active || mutedTogglePress_.active ||
        lockToggleOn_.active || lockTogglePress_.active ||
        startupToggleOn_.active || startupTogglePress_.active;
    if (!anyActive) {
        for (const auto& kv : btnHoverAnims_) {
            if (kv.second.active) {
                anyActive = true;
                break;
            }
        }
    }
    if (anyActive) {
        if (!uiAnimTimerActive_ && hwnd_) {
            SetTimer(hwnd_, kTimerUiAnim, kUiAnimIntervalMs, nullptr);
            uiAnimTimerActive_ = true;
        }
    } else {
        StopUiAnimTimer();
    }
}

void MainWindow::AnimateToggleState(int controlId, bool on) {
    const uint64_t now = GetTickCount64();
    const bool enabled = AreSystemAnimationsEnabled();
    const double target = on ? 1.0 : 0.0;
    if (controlId == kIdToggleEnable) {
        headerToggleOn_.AnimateTo(target, 140, now, enabled);
    } else if (controlId == kIdRowPauseMuted) {
        mutedToggleOn_.AnimateTo(target, 140, now, enabled);
    } else if (controlId == kIdRowPauseLock) {
        lockToggleOn_.AnimateTo(target, 140, now, enabled);
    } else if (controlId == kIdRowRunStartup) {
        startupToggleOn_.AnimateTo(target, 140, now, enabled);
    }
    StartUiAnimTimerIfNeeded();
}

void MainWindow::AnimateTogglePress(int controlId, bool pressed) {
    const uint64_t now = GetTickCount64();
    const bool enabled = AreSystemAnimationsEnabled();
    const double target = pressed ? 1.0 : 0.0;
    HWND targetHwnd = nullptr;
    if (controlId == kIdToggleEnable) {
        headerTogglePress_.AnimateTo(target, 70, now, enabled);
        targetHwnd = btnToggleEnable_;
    } else if (controlId == kIdRowPauseMuted) {
        mutedTogglePress_.AnimateTo(target, 70, now, enabled);
        targetHwnd = rowPauseMuted_;
    } else if (controlId == kIdRowPauseLock) {
        lockTogglePress_.AnimateTo(target, 70, now, enabled);
        targetHwnd = rowPauseLock_;
    } else if (controlId == kIdRowRunStartup) {
        startupTogglePress_.AnimateTo(target, 70, now, enabled);
        targetHwnd = rowRunStartup_;
    }
    if (targetHwnd) {
        InvalidateRect(targetHwnd, nullptr, FALSE);
    }
    StartUiAnimTimerIfNeeded();
}

void MainWindow::AnimateButtonHover(HWND btn, bool hovered) {
    if (!btn) {
        return;
    }
    auto& av = btnHoverAnims_[btn];
    av.AnimateTo(hovered ? 1.0 : 0.0, 90, GetTickCount64(), AreSystemAnimationsEnabled());
    InvalidateRect(btn, nullptr, FALSE);
    StartUiAnimTimerIfNeeded();
}

double MainWindow::GetHoverAnim(HWND btn) const {
    const auto it = btnHoverAnims_.find(btn);
    if (it != btnHoverAnims_.end()) {
        return it->second.value;
    }
    return (hoveredButton_ == btn) ? 1.0 : 0.0;
}

void MainWindow::StepUiAnimations() {
    const uint64_t now = GetTickCount64();
    bool anyActive = false;

    auto stepAndInvalidate = [&](HWND h, AnimValue& a, AnimValue& b) {
        const bool wasA = a.active;
        const bool wasB = b.active;
        const bool runA = a.Step(now);
        const bool runB = b.Step(now);
        if (wasA || wasB) {
            if (h) InvalidateRect(h, nullptr, FALSE);
        }
        if (runA || runB) anyActive = true;
    };

    stepAndInvalidate(btnToggleEnable_, headerToggleOn_, headerTogglePress_);
    stepAndInvalidate(rowPauseMuted_, mutedToggleOn_, mutedTogglePress_);
    stepAndInvalidate(rowPauseLock_, lockToggleOn_, lockTogglePress_);
    stepAndInvalidate(rowRunStartup_, startupToggleOn_, startupTogglePress_);

    for (auto& kv : btnHoverAnims_) {
        if (kv.second.active) {
            const bool still = kv.second.Step(now);
            if (kv.first) InvalidateRect(kv.first, nullptr, FALSE);
            if (still) anyActive = true;
        }
    }

    if (!anyActive) {
        StopUiAnimTimer();
    }
}

void MainWindow::ApplyFrequencyFromEdit() {
    wchar_t buf[64]{};
    GetWindowTextW(editFreq_, buf, ARRAYSIZE(buf));
    for (wchar_t* p = buf; *p != L'\0'; ++p) {
        if (*p == L',') {
            *p = L'.';
        }
    }
    wchar_t* endPtr = nullptr;
    const double parsed = std::wcstod(buf, &endPtr);
    if (endPtr == buf || !std::isfinite(parsed)) {
        SetWindowTextW(editFreq_, FormatFreqEdit(cfg_.frequencyHz).c_str());
        return;
    }
    SetFrequencyHz(parsed, false);
}

void MainWindow::SetFrequencyHz(double hz, bool saveDebounced) {
    cfg_.frequencyHz = std::clamp(hz, ak::kMinFrequencyHz, ak::kMaxFrequencyHz);
    updatingControls_ = true;
    SetWindowTextW(editFreq_, FormatFreqEdit(cfg_.frequencyHz).c_str());
    sliderFreq_.SetPos(FreqToSliderPos(cfg_.frequencyHz));
    InvalidatePresetButtons();
    updatingControls_ = false;

    EvaluateAndApplyState();
    if (saveDebounced) {
        ScheduleSaveConfig();
    } else {
        SaveConfigNow();
    }
}

void MainWindow::SetAmplitudeDbfs(double dbfs, bool saveDebounced) {
    cfg_.amplitudeDbfs = ak::ClampDbfs(dbfs, cfg_.allowHighGain);
    updatingControls_ = true;
    sliderAmp_.SetPos(AmpToSliderPos(cfg_.amplitudeDbfs));
    SetWindowTextW(lblAmpValue_, FormatAmpLabel(cfg_.amplitudeDbfs).c_str());
    updatingControls_ = false;

    EvaluateAndApplyState();
    if (saveDebounced) {
        ScheduleSaveConfig();
    } else {
        SaveConfigNow();
    }
}

void MainWindow::SetWaveform(ak::Waveform wf) {
    if (cfg_.waveform == wf) {
        return;
    }
    cfg_.waveform = wf;
    SyncControlsFromConfig();
    EvaluateAndApplyState();
    SaveConfigNow();
}

void MainWindow::SetPlaybackMode(ak::PlaybackMode mode) {
    if (cfg_.mode == mode) {
        return;
    }
    cfg_.mode = mode;
    if (mode != ak::PlaybackMode::SmartOnSilence) {
        sessionMonitor_.ResetForDeviceChange();
        signals_.otherAudioPlaying = false;
    }
    SyncControlsFromConfig();
    EvaluateAndApplyState();
    SaveConfigNow();
}

void MainWindow::ToggleEnabled() {
    cfg_.enabled = !cfg_.enabled;
    AnimateToggleState(kIdToggleEnable, cfg_.enabled);
    SyncControlsFromConfig();
    EvaluateAndApplyState();
    SaveConfigNow();
}

void MainWindow::ToggleStartup() {
    const bool desired = !ak::win::IsStartupEnabled();
    ak::win::SetStartupEnabled(desired);
    SyncStartupState();
}

void MainWindow::HandleDeviceToggled(const DeviceRow& row, bool checked) {
    auto matches = [&row](const ak::DeviceEntry& entry) {
        return (!row.id.empty() && entry.id == row.id) ||
               (!row.name.empty() && entry.name == row.name);
    };

    if (checked) {
        bool exists = false;
        for (auto& entry : cfg_.allowedDevices) {
            if (matches(entry)) {
                if (!row.id.empty()) entry.id = row.id;
                if (!row.name.empty()) entry.name = row.name;
                exists = true;
                break;
            }
        }
        if (!exists) {
            cfg_.allowedDevices.push_back({ row.id, row.name });
        }
    } else {
        cfg_.allowedDevices.erase(
            std::remove_if(cfg_.allowedDevices.begin(), cfg_.allowedDevices.end(), matches),
            cfg_.allowedDevices.end());
        if (row.isOffline) {
            RefreshDeviceList();
        }
    }

    EvaluateAndApplyState();
    SaveConfigNow();
}

void MainWindow::ScheduleSaveConfig() {
    if (hwnd_) {
        SetTimer(hwnd_, kTimerSaveDebounce, kSaveDebounceMs, nullptr);
    }
}

void MainWindow::SaveConfigNow() {
    if (hwnd_) {
        KillTimer(hwnd_, kTimerSaveDebounce);
    }
    ak::SaveConfigFile(configPath_, cfg_);
}

LRESULT MainWindow::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == tray_.TaskbarCreatedMessage() && msg != 0) {
        tray_.HandleTaskbarCreated();
        return 0;
    }
    if (msg == msgShowWindow_ && msg != 0) {
        ShowAndActivate();
        return 0;
    }

    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd_, &ps);
            PaintWindow(hdc);
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_DRAWITEM: {
            const auto* dis = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
            if (!dis || dis->CtlType != ODT_BUTTON) {
                break;
            }
            const int id = static_cast<int>(dis->CtlID);
            if (IsToggleRowButton(id)) {
                DrawToggleRow(dis);
            } else {
                DrawOwnerButton(dis);
            }
            return TRUE;
        }

        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            HWND ctl = reinterpret_cast<HWND>(lParam);
            SetBkMode(hdc, TRANSPARENT);

            // Labels sitting directly on window canvas
            if (ctl == lblStatusTitle_ || ctl == lblSignalSection_ ||
                ctl == lblBehaviorSection_ || ctl == lblDevicesSection_) {
                SetTextColor(hdc, palette_.text);
                return reinterpret_cast<LRESULT>(bgBrush_);
            }
            if (ctl == lblStatusSub_ || ctl == lblHeaderToggleState_ || ctl == lblDevicesHint_) {
                SetTextColor(hdc, palette_.textMuted);
                return reinterpret_cast<LRESULT>(bgBrush_);
            }

            // Labels inside cards
            if (ctl == lblWaveformTitle_ || ctl == lblFreqTitle_ ||
                ctl == lblAmpTitle_ || ctl == lblAmpValue_ || ctl == lblModeTitle_) {
                const bool isDisabled = !IsWindowEnabled(ctl);
                SetTextColor(hdc, isDisabled ? palette_.textMuted : palette_.text);
                return reinterpret_cast<LRESULT>(cardBrush_);
            }
            SetTextColor(hdc, palette_.textMuted);
            return reinterpret_cast<LRESULT>(cardBrush_);
        }

        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            HWND ctl = reinterpret_cast<HWND>(lParam);
            const bool isDisabled = !IsWindowEnabled(ctl);
            SetBkColor(hdc, isDisabled ? palette_.cardBg : palette_.inputBg);
            SetTextColor(hdc, isDisabled ? palette_.textMuted : palette_.text);
            return reinterpret_cast<LRESULT>(isDisabled ? cardBrush_ : inputBrush_);
        }

        case WM_HSCROLL: {
            if (updatingControls_) {
                return 0;
            }
            HWND slider = reinterpret_cast<HWND>(lParam);
            const UINT scrollCode = LOWORD(wParam);
            const bool saveDebounced =
                (scrollCode == TB_THUMBTRACK ||
                 scrollCode == TB_THUMBPOSITION ||
                 scrollCode == TB_LINEUP ||
                 scrollCode == TB_LINEDOWN ||
                 scrollCode == TB_PAGEUP ||
                 scrollCode == TB_PAGEDOWN);
            if (slider == sliderFreq_.Handle()) {
                const double hz = SliderPosToFreq(sliderFreq_.GetPos());
                SetFrequencyHz(hz, saveDebounced);
                return 0;
            }
            if (slider == sliderAmp_.Handle()) {
                const double dbfs = SliderPosToAmp(sliderAmp_.GetPos());
                SetAmplitudeDbfs(dbfs, saveDebounced);
                return 0;
            }
            break;
        }

        case WM_COMMAND: {
            const int id = LOWORD(wParam);
            const int code = HIWORD(wParam);

            if (id == IDOK && GetFocus() == editFreq_) {
                ApplyFrequencyFromEdit();
                return 0;
            }
            if (id == IDCANCEL && GetFocus() == editFreq_) {
                SetWindowTextW(editFreq_, FormatFreqEdit(cfg_.frequencyHz).c_str());
                SetFocus(hwnd_);
                return 0;
            }
            if (id == kIdFreqEdit && code == EN_KILLFOCUS && !updatingControls_) {
                ApplyFrequencyFromEdit();
                return 0;
            }

            switch (id) {
                case kIdToggleEnable:
                case kTrayCmdToggleEnabled:
                    ToggleEnabled();
                    return 0;
                case kIdPreset1:
                    SetFrequencyHz(1.0, false);
                    return 0;
                case kIdPreset20:
                    SetFrequencyHz(20.0, false);
                    return 0;
                case kIdPreset50:
                    SetFrequencyHz(50.0, false);
                    return 0;
                case kIdPreset100:
                    SetFrequencyHz(100.0, false);
                    return 0;
                case kIdPreset19k:
                    SetFrequencyHz(19000.0, false);
                    return 0;
                case kIdAmpDown:
                    SetAmplitudeDbfs(cfg_.amplitudeDbfs - 0.5, false);
                    return 0;
                case kIdAmpUp:
                    SetAmplitudeDbfs(cfg_.amplitudeDbfs + 0.5, false);
                    return 0;
                case kTrayCmdModeContinuous:
                    SetPlaybackMode(ak::PlaybackMode::Continuous);
                    return 0;
                case kTrayCmdModeSmart:
                    SetPlaybackMode(ak::PlaybackMode::SmartOnSilence);
                    return 0;
                case kIdRowPauseMuted:
                    cfg_.pauseWhenMuted = !cfg_.pauseWhenMuted;
                    AnimateToggleState(kIdRowPauseMuted, cfg_.pauseWhenMuted);
                    InvalidateRect(rowPauseMuted_, nullptr, FALSE);
                    EvaluateAndApplyState();
                    SaveConfigNow();
                    return 0;
                case kIdRowPauseLock:
                    cfg_.pauseOnLockOrSleep = !cfg_.pauseOnLockOrSleep;
                    AnimateToggleState(kIdRowPauseLock, cfg_.pauseOnLockOrSleep);
                    InvalidateRect(rowPauseLock_, nullptr, FALSE);
                    EvaluateAndApplyState();
                    SaveConfigNow();
                    return 0;
                case kIdRowRunStartup:
                case kTrayCmdToggleStartup:
                    ToggleStartup();
                    return 0;
                case kIdBtnRefresh:
                    RefreshDeviceList();
                    RefreshDefaultEndpointAndState();
                    return 0;
                case kTrayCmdOpenSettings:
                    ShowAndActivate();
                    return 0;
                case kTrayCmdExit:
                    ExitApplication();
                    return 0;
                default:
                    break;
            }
            break;
        }

        case WM_TIMER:
            if (wParam == kTimerSmartPoll) {
                EvaluateAndApplyState();
                return 0;
            }
            if (wParam == kTimerSaveDebounce) {
                SaveConfigNow();
                return 0;
            }
            if (wParam == kTimerUiAnim) {
                StepUiAnimations();
                return 0;
            }
            break;

        case WM_AK_DEFAULT_DEVICE_CHANGED:
            sessionMonitor_.ResetForDeviceChange();
            audioEngine_.NotifyDeviceChanged();
            RefreshDeviceList();
            RefreshDefaultEndpointAndState();
            return 0;

        case WM_AK_DEVICE_LIST_CHANGED:
            RefreshDeviceList();
            RefreshDefaultEndpointAndState();
            return 0;

        case WM_AK_VOLUME_CHANGED:
            signals_.endpointMuted = (wParam != 0);
            EvaluateAndApplyState();
            return 0;

        case WM_AK_ENGINE_ERROR:
            signals_.audioEngineError = (wParam != 0);
            EvaluateAndApplyState();
            return 0;

        case WM_AK_TRAY_CALLBACK:
            if (lParam == WM_LBUTTONUP || lParam == WM_LBUTTONDBLCLK) {
                ShowAndActivate();
            } else if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) {
                TrayMenuState ms;
                ms.statusText = FormatStatusHeadline();
                ms.enabled = cfg_.enabled;
                ms.mode = cfg_.mode;
                ms.startupEnabled = ak::win::IsStartupEnabled();
                tray_.ShowContextMenu(ms);
            }
            return 0;

        case WM_WTSSESSION_CHANGE:
            if (wParam == WTS_SESSION_LOCK) {
                locked_ = true;
                signals_.systemLockedOrSleeping = true;
                EvaluateAndApplyState();
            } else if (wParam == WTS_SESSION_UNLOCK) {
                locked_ = false;
                signals_.systemLockedOrSleeping = sleeping_;
                RefreshDefaultEndpointAndState();
            }
            return 0;

        case WM_POWERBROADCAST:
            if (wParam == PBT_APMSUSPEND) {
                sleeping_ = true;
                signals_.systemLockedOrSleeping = true;
                EvaluateAndApplyState();
                return TRUE;
            }
            if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND) {
                sleeping_ = false;
                signals_.systemLockedOrSleeping = locked_;
                sessionMonitor_.ResetForDeviceChange();
                audioEngine_.NotifyDeviceChanged();
                RefreshDeviceList();
                RefreshDefaultEndpointAndState();
                return TRUE;
            }
            break;

        case WM_SETTINGCHANGE:
        case WM_DWMCOLORIZATIONCOLORCHANGED:
            RefreshPaletteAndTheme();
            return 0;

        case WM_MOVE:
            ddWaveform_.ClosePopup();
            ddMode_.ClosePopup();
            break;

        case WM_DPICHANGED: {
            dpi_ = HIWORD(wParam);
            const auto* suggested = reinterpret_cast<const RECT*>(lParam);
            if (suggested) {
                SetWindowPos(
                    hwnd_,
                    nullptr,
                    suggested->left,
                    suggested->top,
                    suggested->right - suggested->left,
                    suggested->bottom - suggested->top,
                    SWP_NOZORDER | SWP_NOACTIVATE);
            }
            fonts_.Rebuild(dpi_);
            LayoutControls(dpi_);
            tray_.HandleDpiChanged(dpi_);
            UpdateWindowIcons(ak::StatusToTrayState(currentStatus_), dpi_);
            ApplyThemeAll();
            return 0;
        }

        case WM_CLOSE:
            ddWaveform_.ClosePopup();
            ddMode_.ClosePopup();
            if (!realExit_) {
                SaveConfigNow();
                ShowWindow(hwnd_, SW_HIDE);
                return 0;
            }
            DestroyWindow(hwnd_);
            return 0;

        case WM_DESTROY:
            KillTimer(hwnd_, kTimerSmartPoll);
            KillTimer(hwnd_, kTimerSaveDebounce);
            StopUiAnimTimer();
            WTSUnRegisterSessionNotification(hwnd_);
            tray_.Destroy();
            audioEngine_.Stop();
            deviceMonitor_.Stop();
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }

    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} // namespace ak::ui
