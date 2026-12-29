#include "ui/tray_icon.h"
#include "ui/theme.h"

#include <shellapi.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace ak::ui {

namespace {

constexpr UINT kTrayIconId = 1;
constexpr double kPi = 3.14159265358979323846;

struct Rgb {
    double r;
    double g;
    double b;
};

Rgb BadgeColor(ak::TrayVisualState state) {
    switch (state) {
        case ak::TrayVisualState::Active:
            return { 34.0, 197.0, 94.0 };   // #22C55E Emerald
        case ak::TrayVisualState::Standby:
            return { 245.0, 158.0, 11.0 };  // #F59E0B Amber
        case ak::TrayVisualState::Paused:
            return { 113.0, 113.0, 122.0 }; // #71717A Slate
    }
    return { 113.0, 113.0, 122.0 };
}

double DistancePointToSegment(
    double px, double py,
    double ax, double ay,
    double bx, double by) {
    const double dx = bx - ax;
    const double dy = by - ay;
    const double lenSq = dx * dx + dy * dy;
    if (lenSq <= 1e-12) {
        return std::hypot(px - ax, py - ay);
    }
    double t = ((px - ax) * dx + (py - ay) * dy) / lenSq;
    t = std::clamp(t, 0.0, 1.0);
    const double projX = ax + t * dx;
    const double projY = ay + t * dy;
    return std::hypot(px - projX, py - projY);
}

void CopyTooltip(wchar_t* dst, size_t dstCount, const std::wstring& text) {
    if (!dst || dstCount == 0) {
        return;
    }
    const size_t maxCopy = dstCount - 1;
    const size_t n = std::min(text.size(), maxCopy);
    if (n > 0) {
        std::memcpy(dst, text.data(), n * sizeof(wchar_t));
    }
    dst[n] = L'\0';
}

} // namespace

HICON TrayIcon::CreateSineWaveIcon(ak::TrayVisualState state, int sizePx) {
    const int size = std::clamp(sizePx, 16, 128);
    constexpr int kSuper = 4;
    const int hiSize = size * kSuper;

    const double cx = (hiSize - 1) * 0.5;
    const double cy = (hiSize - 1) * 0.5;
    const double radius = hiSize * 0.455;
    const double waveHalfWidth = radius * 0.62;
    const double waveAmp = radius * 0.36;
    const double strokeHalfWidth = hiSize * 0.068;

    // Precompute single-cycle sine polyline in supersampled coordinates
    constexpr int kSegments = 48;
    std::array<double, kSegments + 1> wx{};
    std::array<double, kSegments + 1> wy{};
    for (int i = 0; i <= kSegments; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(kSegments);
        wx[i] = cx - waveHalfWidth + t * (2.0 * waveHalfWidth);
        wy[i] = cy - std::sin(2.0 * kPi * t) * waveAmp;
    }

    const Rgb bg = BadgeColor(state);

    // Subtle crisp inner depth tint at edges + clean flat badge fill
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(BITMAPV5HEADER);
    bi.bV5Width = size;
    bi.bV5Height = -size; // top-down
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    void* bits = nullptr;
    HDC screenDc = GetDC(nullptr);
    HBITMAP colorBmp = CreateDIBSection(
        screenDc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDc);
    if (!colorBmp || !bits) {
        if (colorBmp) {
            DeleteObject(colorBmp);
        }
        return nullptr;
    }

    auto* pixels = static_cast<uint32_t*>(bits);
    constexpr double invSuperSq = 1.0 / static_cast<double>(kSuper * kSuper);

    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            double accA = 0.0;
            double accR = 0.0;
            double accG = 0.0;
            double accB = 0.0;

            for (int sy = 0; sy < kSuper; ++sy) {
                const double py = static_cast<double>(y * kSuper + sy);
                for (int sx = 0; sx < kSuper; ++sx) {
                    const double px = static_cast<double>(x * kSuper + sx);
                    const double distCenter = std::hypot(px - cx, py - cy);

                    // Anti-aliased circular badge coverage (1.5 px feather in 4x space)
                    const double badgeCov = std::clamp((radius + 0.75 - distCenter) / 1.5, 0.0, 1.0);
                    if (badgeCov <= 0.0) {
                        continue;
                    }

                    double strokeCov = 0.0;
                    // Quick bounding box reject before polyline distance loop
                    if (std::abs(px - cx) <= waveHalfWidth + strokeHalfWidth + 2.0 &&
                        std::abs(py - cy) <= waveAmp + strokeHalfWidth + 2.0) {
                        double minDist = 1e9;
                        for (int i = 0; i < kSegments; ++i) {
                            const double d = DistancePointToSegment(
                                px, py, wx[i], wy[i], wx[i + 1], wy[i + 1]);
                            if (d < minDist) {
                                minDist = d;
                            }
                        }
                        strokeCov = std::clamp((strokeHalfWidth + 0.75 - minDist) / 1.5, 0.0, 1.0);
                    }

                    // Composite white sine wave over status badge color
                    const double r = bg.r * (1.0 - strokeCov) + 255.0 * strokeCov;
                    const double g = bg.g * (1.0 - strokeCov) + 255.0 * strokeCov;
                    const double b = bg.b * (1.0 - strokeCov) + 255.0 * strokeCov;

                    // Premultiplied accumulation
                    accR += r * badgeCov;
                    accG += g * badgeCov;
                    accB += b * badgeCov;
                    accA += badgeCov;
                }
            }

            const double alpha = std::clamp(accA * invSuperSq, 0.0, 1.0);
            const auto aByte = static_cast<uint32_t>(std::lround(alpha * 255.0));
            const auto rByte = static_cast<uint32_t>(std::clamp(std::lround(accR * invSuperSq), 0L, 255L));
            const auto gByte = static_cast<uint32_t>(std::clamp(std::lround(accG * invSuperSq), 0L, 255L));
            const auto bByte = static_cast<uint32_t>(std::clamp(std::lround(accB * invSuperSq), 0L, 255L));

            pixels[y * size + x] = (aByte << 24) | (rByte << 16) | (gByte << 8) | bByte;
        }
    }

    // Empty 1-bit AND mask (all zeros) since alpha channel defines transparency
    const size_t maskStride = ((static_cast<size_t>(size) + 15) / 16) * 2;
    std::vector<BYTE> maskBits(maskStride * static_cast<size_t>(size), 0);
    HBITMAP maskBmp = CreateBitmap(size, size, 1, 1, maskBits.data());
    if (!maskBmp) {
        DeleteObject(colorBmp);
        return nullptr;
    }

    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmMask = maskBmp;
    ii.hbmColor = colorBmp;
    HICON hIcon = CreateIconIndirect(&ii);

    DeleteObject(maskBmp);
    DeleteObject(colorBmp);
    return hIcon;
}

TrayIcon::TrayIcon()
    : msgTaskbarCreated_(RegisterWindowMessageW(L"TaskbarCreated")) {}

TrayIcon::~TrayIcon() {
    Destroy();
}

int TrayIcon::QuerySmallIconSize(UINT dpi) const {
    const int sm = GetSystemMetricsForDpi(SM_CXSMICON, dpi > 0 ? dpi : 96);
    if (sm >= 16 && sm <= 64) {
        return sm;
    }
    return std::clamp(ScaleDpi(16, dpi), 16, 64);
}

void TrayIcon::RebuildIcon(ak::TrayVisualState state, int sizePx) {
    HICON next = CreateSineWaveIcon(state, sizePx);
    if (!next) {
        return;
    }
    if (icon_) {
        DestroyIcon(icon_);
    }
    icon_ = next;
    state_ = state;
    iconSizePx_ = sizePx;
}

bool TrayIcon::AddIconInternal() {
    if (!hwnd_ || !icon_) {
        return false;
    }
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = callbackMsg_;
    nid.hIcon = icon_;
    CopyTooltip(nid.szTip, ARRAYSIZE(nid.szTip), tooltip_);
    return Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
}

bool TrayIcon::Create(
    HWND hwnd,
    UINT callbackMsg,
    ak::TrayVisualState initialState,
    const std::wstring& tooltip) {
    Destroy();
    hwnd_ = hwnd;
    callbackMsg_ = callbackMsg;
    tooltip_ = tooltip;

    const UINT dpi = GetWindowDpiSafe(hwnd_);
    RebuildIcon(initialState, QuerySmallIconSize(dpi));
    created_ = AddIconInternal();
    return created_;
}

void TrayIcon::Destroy() {
    if (created_ && hwnd_) {
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = hwnd_;
        nid.uID = kTrayIconId;
        Shell_NotifyIconW(NIM_DELETE, &nid);
        created_ = false;
    }
    if (icon_) {
        DestroyIcon(icon_);
        icon_ = nullptr;
    }
    hwnd_ = nullptr;
}

void TrayIcon::Update(ak::TrayVisualState state, const std::wstring& tooltip) {
    tooltip_ = tooltip;
    if (!created_ || !hwnd_) {
        return;
    }
    if (state != state_) {
        RebuildIcon(state, iconSizePx_);
    }
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_ICON | NIF_TIP;
    nid.hIcon = icon_;
    CopyTooltip(nid.szTip, ARRAYSIZE(nid.szTip), tooltip_);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void TrayIcon::HandleTaskbarCreated() {
    if (!hwnd_) {
        return;
    }
    created_ = AddIconInternal();
}

void TrayIcon::HandleDpiChanged(UINT dpi) {
    const int newSize = QuerySmallIconSize(dpi);
    if (newSize == iconSizePx_ && icon_) {
        return;
    }
    RebuildIcon(state_, newSize);
    if (created_ && hwnd_) {
        NOTIFYICONDATAW nid{};
        nid.cbSize = sizeof(nid);
        nid.hWnd = hwnd_;
        nid.uID = kTrayIconId;
        nid.uFlags = NIF_ICON;
        nid.hIcon = icon_;
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }
}

void TrayIcon::ShowContextMenu(const TrayMenuState& state) const {
    if (!hwnd_) {
        return;
    }

    HMENU menu = CreatePopupMenu();
    if (!menu) {
        return;
    }

    const std::wstring header = state.statusText.empty() ? L"AudioKeeper" : state.statusText;
    AppendMenuW(menu, MF_STRING | MF_GRAYED | MF_DISABLED, 0, header.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kTrayCmdOpenSettings, L"Open Settings");
    SetMenuDefaultItem(menu, kTrayCmdOpenSettings, FALSE);

    AppendMenuW(
        menu,
        MF_STRING,
        kTrayCmdToggleEnabled,
        state.enabled ? L"Pause" : L"Enable");

    HMENU modeMenu = CreatePopupMenu();
    if (modeMenu) {
        AppendMenuW(modeMenu, MF_STRING, kTrayCmdModeContinuous, L"Continuous");
        AppendMenuW(modeMenu, MF_STRING, kTrayCmdModeSmart, L"Smart-on-Silence");
        const UINT checkedMode = (state.mode == ak::PlaybackMode::SmartOnSilence)
                                     ? kTrayCmdModeSmart
                                     : kTrayCmdModeContinuous;
        CheckMenuRadioItem(modeMenu, kTrayCmdModeContinuous, kTrayCmdModeSmart, checkedMode, MF_BYCOMMAND);
        AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(modeMenu), L"Mode");
    }

    AppendMenuW(
        menu,
        MF_STRING | (state.startupEnabled ? MF_CHECKED : MF_UNCHECKED),
        kTrayCmdToggleStartup,
        L"Run at Startup");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kTrayCmdExit, L"Exit");

    POINT pt{};
    GetCursorPos(&pt);

    SetForegroundWindow(hwnd_);
    TrackPopupMenu(
        menu,
        TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN,
        pt.x,
        pt.y,
        0,
        hwnd_,
        nullptr);
    PostMessageW(hwnd_, WM_NULL, 0, 0);

    DestroyMenu(menu);
}

} // namespace ak::ui
