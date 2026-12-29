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
            return { 138.0, 147.0, 162.0 }; // #8A93A2 Slate
    }
    return { 138.0, 147.0, 162.0 };
}

double SdRoundedBox(double px, double py, double cx, double cy, double hx, double hy, double rad) {
    const double r = std::clamp(rad, 0.0, std::min(hx, hy));
    const double dx = std::abs(px - cx) - (hx - r);
    const double dy = std::abs(py - cy) - (hy - r);
    const double ox = std::max(dx, 0.0);
    const double oy = std::max(dy, 0.0);
    return std::hypot(ox, oy) + std::min(std::max(dx, dy), 0.0) - r;
}

double SdArc(double px, double py, double cx, double cy, double radius, double halfAngleRad) {
    const double dx = px - cx;
    const double dy = py - cy;
    const double ang = std::atan2(dy, dx);
    if (std::abs(ang) <= halfAngleRad) {
        return std::abs(std::hypot(dx, dy) - radius);
    }
    const double ex = cx + radius * std::cos(halfAngleRad);
    const double ey = cy + (dy >= 0.0 ? 1.0 : -1.0) * radius * std::sin(halfAngleRad);
    return std::hypot(px - ex, py - ey);
}

// Signed distance to speaker trapezoid cone: (22.5,25.5)-(34.5,16.5)-(34.5,47.5)-(22.5,38.5) in 64x64 space
double SdSpeakerCone(double u, double v) {
    constexpr double x0 = 22.5;
    constexpr double x1 = 34.5;
    const double t = std::clamp((u - x0) / (x1 - x0), 0.0, 1.0);
    const double halfH = 6.5 + t * 9.0; // 6.5 at x0 (y=25.5..38.5) -> 15.5 at x1 (y=16.5..47.5)
    const double dv = std::abs(v - 32.0);

    // Distance to the 4 edges of the symmetric trapezoid
    const double dLeft = x0 - u;
    const double dRight = u - x1;
    // Slanted top/bottom edge normal: slope = 9/12 = 0.75 -> unit normal = (-0.6, 0.8)
    const double dSlant = (dv - halfH) * 0.8;
    const double signedMax = std::max({ dLeft, dRight, dSlant });
    if (signedMax <= 0.0) {
        return signedMax;
    }
    // Outside: exact distance to nearest edge/corner
    const double cx = std::clamp(u, x0, x1);
    const double cy = 32.0 + (v >= 32.0 ? 1.0 : -1.0) * std::min(dv, 6.5 + ((cx - x0) / (x1 - x0)) * 9.0);
    // Project onto slanted edge if outside slant
    double best = std::hypot(u - cx, v - cy);
    if (u >= x0 && u <= x1 && dv > halfH) {
        best = std::min(best, dSlant);
    }
    return best;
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

    const Rgb bg = BadgeColor(state);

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
    const double pxToUnit = 64.0 / static_cast<double>(size);
    const double aaUnit = pxToUnit * 0.45; // smooth edge feather in 64x64 units

    constexpr double kWave1Rad = 10.5;
    constexpr double kWave2Rad = 18.0;
    constexpr double kWaveHalfStroke = 2.35;
    constexpr double kWave1HalfAng = 42.0 * kPi / 180.0;
    constexpr double kWave2HalfAng = 45.0 * kPi / 180.0;

    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            double accA = 0.0;
            double accR = 0.0;
            double accG = 0.0;
            double accB = 0.0;

            for (int sy = 0; sy < kSuper; ++sy) {
                const double v = (static_cast<double>(y) + (static_cast<double>(sy) + 0.5) / kSuper) * pxToUnit;
                for (int sx = 0; sx < kSuper; ++sx) {
                    const double u = (static_cast<double>(x) + (static_cast<double>(sx) + 0.5) / kSuper) * pxToUnit;

                    // Option C: Windows 11 rounded squircle (3..61, rx=15)
                    const double dSquircle = SdRoundedBox(u, v, 32.0, 32.0, 29.0, 29.0, 15.0);
                    const double badgeCov = std::clamp(0.5 - dSquircle / (2.0 * aaUnit), 0.0, 1.0);
                    if (badgeCov <= 0.0) {
                        continue;
                    }

                    // Speaker body (rounded rect 12.5..24, 25.5..38.5) + trapezoid cone
                    const double dBody = SdRoundedBox(u, v, 18.25, 32.0, 5.75, 6.5, 2.5);
                    const double dCone = SdSpeakerCone(u, v);
                    const double dSpeaker = std::min(dBody, dCone);
                    const double spkCov = std::clamp(0.5 - dSpeaker / (2.0 * aaUnit), 0.0, 1.0);

                    // Inner & outer sound wave arcs
                    const double dArc1 = SdArc(u, v, 34.5, 32.0, kWave1Rad, kWave1HalfAng) - kWaveHalfStroke;
                    const double dArc2 = SdArc(u, v, 34.5, 32.0, kWave2Rad, kWave2HalfAng) - kWaveHalfStroke;
                    const double arc1Cov = std::clamp(0.5 - dArc1 / (2.0 * aaUnit), 0.0, 1.0);
                    const double arc2Cov = std::clamp(0.5 - dArc2 / (2.0 * aaUnit), 0.0, 1.0) * 0.85;

                    const double fgCov = std::max({ spkCov, arc1Cov, arc2Cov });

                    const double r = bg.r * (1.0 - fgCov) + 255.0 * fgCov;
                    const double g = bg.g * (1.0 - fgCov) + 255.0 * fgCov;
                    const double b = bg.b * (1.0 - fgCov) + 255.0 * fgCov;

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
