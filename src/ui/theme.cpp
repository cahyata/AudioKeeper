#include "ui/theme.h"

#include <dwmapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cwchar>

namespace ak::ui {

namespace {

constexpr DWORD kDwmUseImmersiveDarkMode = 20;

struct RgbF {
    double r;
    double g;
    double b;
};

RgbF ToRgbF(COLORREF c) {
    return {
        static_cast<double>(GetRValue(c)),
        static_cast<double>(GetGValue(c)),
        static_cast<double>(GetBValue(c))
    };
}

RgbF Blend(const RgbF& dst, const RgbF& src, double alpha) {
    const double a = std::clamp(alpha, 0.0, 1.0);
    return {
        dst.r * (1.0 - a) + src.r * a,
        dst.g * (1.0 - a) + src.g * a,
        dst.b * (1.0 - a) + src.b * a
    };
}

uint32_t PackBgra(const RgbF& c) {
    const auto r = static_cast<uint32_t>(std::clamp(std::lround(c.r), 0L, 255L));
    const auto g = static_cast<uint32_t>(std::clamp(std::lround(c.g), 0L, 255L));
    const auto b = static_cast<uint32_t>(std::clamp(std::lround(c.b), 0L, 255L));
    return (0xFFu << 24) | (r << 16) | (g << 8) | b;
}

double SdRoundedBox(double px, double py, double cx, double cy, double hx, double hy, double rad) {
    const double r = std::clamp(rad, 0.0, std::min(hx, hy));
    const double dx = std::abs(px - cx) - (hx - r);
    const double dy = std::abs(py - cy) - (hy - r);
    const double ox = std::max(dx, 0.0);
    const double oy = std::max(dy, 0.0);
    return std::hypot(ox, oy) + std::min(std::max(dx, dy), 0.0) - r;
}

double DistPointToSegment(double px, double py, double ax, double ay, double bx, double by) {
    const double dx = bx - ax;
    const double dy = by - ay;
    const double lenSq = dx * dx + dy * dy;
    if (lenSq <= 1e-12) {
        return std::hypot(px - ax, py - ay);
    }
    const double t = std::clamp(((px - ax) * dx + (py - ay) * dy) / lenSq, 0.0, 1.0);
    return std::hypot(px - (ax + t * dx), py - (ay + t * dy));
}

double RelativeLuminance(COLORREF c) {
    auto lin = [](double v) {
        return (v <= 0.03928) ? (v / 12.92) : std::pow((v + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * lin(GetRValue(c) / 255.0) +
           0.7152 * lin(GetGValue(c) / 255.0) +
           0.0722 * lin(GetBValue(c) / 255.0);
}

bool ReadWindowsAccentPalette(std::array<COLORREF, 8>& out) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent",
            0,
            KEY_QUERY_VALUE,
            &key) != ERROR_SUCCESS) {
        return false;
    }

    BYTE buf[32]{};
    DWORD type = 0;
    DWORD size = sizeof(buf);
    const LONG rc = RegQueryValueExW(key, L"AccentPalette", nullptr, &type, buf, &size);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS || type != REG_BINARY || size < 32) {
        return false;
    }

    for (size_t i = 0; i < 8; ++i) {
        out[i] = RGB(buf[i * 4 + 0], buf[i * 4 + 1], buf[i * 4 + 2]);
    }
    return true;
}

bool IsFontInstalled(const wchar_t* faceName) {
    struct SearchCtx {
        bool found = false;
    } ctx;

    LOGFONTW lf{};
    lf.lfCharSet = DEFAULT_CHARSET;
    wcsncpy_s(lf.lfFaceName, LF_FACESIZE, faceName, _TRUNCATE);

    HDC hdc = GetDC(nullptr);
    if (!hdc) {
        return false;
    }
    EnumFontFamiliesExW(
        hdc,
        &lf,
        [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM lp) -> int {
            reinterpret_cast<SearchCtx*>(lp)->found = true;
            return 0;
        },
        reinterpret_cast<LPARAM>(&ctx),
        0);
    ReleaseDC(nullptr, hdc);
    return ctx.found;
}

const wchar_t* ResolveTextFontFace() {
    static const wchar_t* cached = nullptr;
    if (!cached) {
        cached = IsFontInstalled(L"Segoe UI Variable Text") ? L"Segoe UI Variable Text" : L"Segoe UI";
    }
    return cached;
}

const wchar_t* ResolveDisplayFontFace() {
    static const wchar_t* cached = nullptr;
    if (!cached) {
        cached = IsFontInstalled(L"Segoe UI Variable Display") ? L"Segoe UI Variable Display" : ResolveTextFontFace();
    }
    return cached;
}

HFONT CreateFacePx(const wchar_t* face, int halfPx, int weight, UINT dpi) {
    const int pixelHeight = -MulDiv(halfPx, static_cast<int>(dpi), 192);
    return CreateFontW(
        pixelHeight,
        0,
        0,
        0,
        weight,
        FALSE,
        FALSE,
        FALSE,
        DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS,
        CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS,
        face);
}

template <typename SampleFn>
void BlitAA(HDC hdc, const RECT& rc, SampleFn&& sample) {
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) {
        return;
    }

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(hdc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        return;
    }

    auto* pixels = static_cast<uint32_t*>(bits);
    constexpr int kSuper = 4;
    constexpr double kInv = 1.0 / static_cast<double>(kSuper);
    constexpr double kInvSq = 1.0 / static_cast<double>(kSuper * kSuper);

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            double sr = 0.0;
            double sg = 0.0;
            double sb = 0.0;
            for (int sy = 0; sy < kSuper; ++sy) {
                const double py = static_cast<double>(y) + (static_cast<double>(sy) + 0.5) * kInv - 0.5;
                for (int sx = 0; sx < kSuper; ++sx) {
                    const double px = static_cast<double>(x) + (static_cast<double>(sx) + 0.5) * kInv - 0.5;
                    const RgbF c = sample(px, py, w, h);
                    sr += c.r;
                    sg += c.g;
                    sb += c.b;
                }
            }
            pixels[y * w + x] = PackBgra({ sr * kInvSq, sg * kInvSq, sb * kInvSq });
        }
    }

    HDC memDc = CreateCompatibleDC(hdc);
    HGDIOBJ oldBmp = SelectObject(memDc, dib);
    BitBlt(hdc, rc.left, rc.top, w, h, memDc, 0, 0, SRCCOPY);
    SelectObject(memDc, oldBmp);
    DeleteDC(memDc);
    DeleteObject(dib);
}

} // namespace

void AnimValue::AnimateTo(double nextTarget, uint32_t durMs, uint64_t nowMs, bool enabled) noexcept {
    if (!enabled || durMs == 0) {
        Snap(nextTarget);
        return;
    }
    if (active && std::abs(target - nextTarget) < 1e-6) {
        return;
    }
    if (!active && std::abs(value - nextTarget) < 1e-6) {
        return;
    }
    start = value;
    target = nextTarget;
    startMs = nowMs;
    durationMs = durMs;
    active = true;
}

bool AnimValue::Step(uint64_t nowMs) noexcept {
    if (!active) {
        return false;
    }
    const uint64_t elapsed = (nowMs >= startMs) ? (nowMs - startMs) : 0;
    if (elapsed >= durationMs) {
        value = target;
        start = target;
        active = false;
        return false;
    }
    const double t = static_cast<double>(elapsed) / static_cast<double>(durationMs);
    value = start + (target - start) * EaseOutCubic(t);
    return true;
}

bool AreSystemAnimationsEnabled() {
    BOOL enabled = TRUE;
    if (SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &enabled, 0)) {
        return enabled != FALSE;
    }
    return true;
}

double EaseOutCubic(double t) {
    const double c = std::clamp(t, 0.0, 1.0);
    const double inv = 1.0 - c;
    return 1.0 - inv * inv * inv;
}

double ApproachExp(double current, double target, double dtSec, double tauSec) {
    if (tauSec <= 1e-6 || dtSec <= 0.0) {
        return target;
    }
    const double factor = 1.0 - std::exp(-dtSec / tauSec);
    const double next = current + (target - current) * factor;
    return (std::abs(target - next) < 1e-3) ? target : next;
}

void ThemeFonts::Destroy() {
    auto kill = [](HFONT& f) {
        if (f) {
            DeleteObject(f);
            f = nullptr;
        }
    };
    kill(headerTitle);
    kill(section);
    kill(body);
    kill(bodySemi);
    kill(caption);
    kill(captionSemi);
    kill(badge);
}

void ThemeFonts::Rebuild(UINT dpi) {
    Destroy();
    if (dpi == 0) {
        dpi = 96;
    }
    const wchar_t* displayFace = ResolveDisplayFontFace();
    const wchar_t* textFace = ResolveTextFontFace();

    headerTitle = CreateFacePx(displayFace, 30, FW_SEMIBOLD, dpi); // 15.0 px Display
    section = CreateFacePx(textFace, 25, FW_SEMIBOLD, dpi);        // 12.5 px Text
    body = CreateFacePx(textFace, 26, FW_NORMAL, dpi);             // 13.0 px Text
    bodySemi = CreateFacePx(textFace, 26, FW_SEMIBOLD, dpi);       // 13.0 px Text
    caption = CreateFacePx(textFace, 23, FW_NORMAL, dpi);          // 11.5 px Text
    captionSemi = CreateFacePx(textFace, 24, FW_SEMIBOLD, dpi);    // 12.0 px Text
    badge = CreateFacePx(textFace, 22, FW_SEMIBOLD, dpi);          // 11.0 px Text
}

bool IsSystemDarkTheme() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            0,
            KEY_QUERY_VALUE,
            &key) != ERROR_SUCCESS) {
        return false;
    }

    DWORD value = 1;
    DWORD type = 0;
    DWORD size = sizeof(value);
    const LONG rc = RegQueryValueExW(
        key, L"AppsUseLightTheme", nullptr, &type, reinterpret_cast<BYTE*>(&value), &size);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS || type != REG_DWORD) {
        return false;
    }
    return value == 0;
}

ThemePalette BuildPalette(bool isDark) {
    ThemePalette p;
    p.isDark = isDark;

    std::array<COLORREF, 8> sysAccent{};
    const bool hasSysAccent = ReadWindowsAccentPalette(sysAccent);

    if (isDark) {
        p.bg = RGB(32, 32, 32);                 // #202020
        p.cardBg = RGB(43, 43, 43);             // #2B2B2B
        p.cardBorder = RGB(56, 56, 56);         // #383838
        p.divider = RGB(53, 53, 53);            // #353535
        p.text = RGB(243, 243, 243);            // #F3F3F3
        p.textMuted = RGB(163, 163, 163);       // #A3A3A3
        p.controlBg = RGB(52, 52, 52);          // #343434
        p.controlHover = RGB(59, 59, 59);       // #3B3B3B
        p.controlPressed = RGB(48, 48, 48);     // #303030
        p.controlBorder = RGB(69, 69, 69);      // #454545
        p.controlBevel = RGB(82, 82, 82);       // #525252
        p.inputBg = RGB(43, 43, 43);            // #2B2B2B
        p.flyoutBg = RGB(44, 44, 44);           // #2C2C2C
        p.flyoutBorder = RGB(66, 66, 66);       // #424242
        p.flyoutHover = RGB(56, 56, 56);        // #383838
        p.flyoutSelected = RGB(60, 60, 60);     // #3C3C3C
        p.ghostBg = RGB(52, 52, 52);            // #343434
        p.ghostHover = RGB(64, 64, 64);         // #404040
        p.ghostPressed = RGB(74, 74, 74);       // #4A4A4A
        p.rowHover = RGB(53, 53, 53);           // #353535
        p.badgeDefaultBg = RGB(27, 59, 43);     // #1B3B2B
        p.badgeDefaultText = RGB(74, 222, 128); // #4ADE80
        p.badgeOfflineBg = RGB(56, 56, 56);     // #383838
        p.badgeOfflineText = RGB(163, 163, 163);// #A3A3A3
        p.knobBg = RGB(69, 69, 69);
        p.knobBorder = RGB(96, 96, 96);
        p.statusActive = RGB(34, 197, 94);      // #22C55E
        p.statusStandby = RGB(245, 158, 11);    // #F59E0B
        p.statusPaused = RGB(113, 113, 122);    // #71717A

        p.accent = hasSysAccent ? sysAccent[1] : RGB(76, 194, 255);      // AccentLight2
        p.accentHover = hasSysAccent ? sysAccent[2] : MixColor(p.accent, RGB(255, 255, 255), 0.14);
        p.presetActiveBg = MixColor(p.cardBg, p.accent, 0.20);
    } else {
        p.bg = RGB(243, 243, 243);              // #F3F3F3
        p.cardBg = RGB(255, 255, 255);          // #FFFFFF
        p.cardBorder = RGB(229, 229, 229);      // #E5E5E5
        p.divider = RGB(239, 239, 239);         // #EFEFEF
        p.text = RGB(26, 26, 26);               // #1A1A1A
        p.textMuted = RGB(96, 96, 96);          // #606060
        p.controlBg = RGB(255, 255, 255);       // #FFFFFF
        p.controlHover = RGB(249, 249, 249);    // #F9F9F9
        p.controlPressed = RGB(245, 245, 245);  // #F5F5F5
        p.controlBorder = RGB(224, 224, 224);   // #E0E0E0
        p.controlBevel = RGB(191, 191, 191);    // #BFBFBF
        p.inputBg = RGB(255, 255, 255);
        p.flyoutBg = RGB(252, 252, 252);        // #FCFCFC
        p.flyoutBorder = RGB(224, 224, 224);    // #E0E0E0
        p.flyoutHover = RGB(240, 240, 240);     // #F0F0F0
        p.flyoutSelected = RGB(242, 242, 242);  // #F2F2F2
        p.ghostBg = RGB(243, 243, 243);         // #F3F3F3
        p.ghostHover = RGB(232, 232, 232);      // #E8E8E8
        p.ghostPressed = RGB(222, 222, 222);
        p.rowHover = RGB(245, 245, 245);        // #F5F5F5
        p.badgeDefaultBg = RGB(230, 244, 234);  // #E6F4EA
        p.badgeDefaultText = RGB(21, 128, 61);  // #15803D
        p.badgeOfflineBg = RGB(241, 241, 241);  // #F1F1F1
        p.badgeOfflineText = RGB(102, 102, 102);// #666666
        p.knobBg = RGB(255, 255, 255);
        p.knobBorder = RGB(200, 200, 200);
        p.statusActive = RGB(22, 163, 74);      // #16A34A
        p.statusStandby = RGB(217, 119, 6);     // #D97706
        p.statusPaused = RGB(113, 113, 122);    // #71717A

        p.accent = hasSysAccent ? sysAccent[4] : RGB(0, 103, 192);       // AccentDark1
        p.accentHover = hasSysAccent ? sysAccent[5] : MixColor(p.accent, RGB(0, 0, 0), 0.12);
        p.presetActiveBg = MixColor(p.cardBg, p.accent, 0.12);
    }

    p.accentFg = (RelativeLuminance(p.accent) > 0.52) ? RGB(0, 0, 0) : RGB(255, 255, 255);
    return p;
}

COLORREF StatusColor(const ThemePalette& palette, ak::TrayVisualState state) {
    switch (state) {
        case ak::TrayVisualState::Active:
            return palette.statusActive;
        case ak::TrayVisualState::Standby:
            return palette.statusStandby;
        case ak::TrayVisualState::Paused:
            return palette.statusPaused;
    }
    return palette.statusPaused;
}

COLORREF MixColor(COLORREF a, COLORREF b, double t) {
    const double c = std::clamp(t, 0.0, 1.0);
    const double r = GetRValue(a) * (1.0 - c) + GetRValue(b) * c;
    const double g = GetGValue(a) * (1.0 - c) + GetGValue(b) * c;
    const double bl = GetBValue(a) * (1.0 - c) + GetBValue(b) * c;
    return RGB(
        static_cast<int>(std::clamp(std::lround(r), 0L, 255L)),
        static_cast<int>(std::clamp(std::lround(g), 0L, 255L)),
        static_cast<int>(std::clamp(std::lround(bl), 0L, 255L)));
}

void ApplyWindowTheme(HWND hwnd, bool isDark) {
    if (!hwnd) {
        return;
    }
    const BOOL darkFlag = isDark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, kDwmUseImmersiveDarkMode, &darkFlag, sizeof(darkFlag));
}

void ApplyControlTheme(HWND hwnd, bool isDark, bool isExplorer) {
    if (!hwnd) {
        return;
    }
    if (isExplorer) {
        SetWindowTheme(hwnd, isDark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    } else {
        SetWindowTheme(hwnd, L"", L"");
    }
}

UINT GetWindowDpiSafe(HWND hwnd) {
    if (hwnd) {
        const UINT dpi = GetDpiForWindow(hwnd);
        if (dpi > 0) {
            return dpi;
        }
    }
    HDC hdc = GetDC(nullptr);
    UINT dpi = 96;
    if (hdc) {
        dpi = static_cast<UINT>(GetDeviceCaps(hdc, LOGPIXELSX));
        ReleaseDC(nullptr, hdc);
    }
    return dpi > 0 ? dpi : 96;
}

int ScaleDpi(int px, UINT dpi) {
    return MulDiv(px, static_cast<int>(dpi > 0 ? dpi : 96), 96);
}

void DrawRoundedRectAA(
    HDC hdc,
    const RECT& rc,
    double radius,
    COLORREF fill,
    COLORREF border,
    double borderWidth,
    COLORREF backdrop) {
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) {
        return;
    }

    if (w * h > 16000) {
        HBRUSH br = CreateSolidBrush(fill);
        HPEN pen = CreatePen(PS_SOLID, std::max(1, static_cast<int>(std::lround(borderWidth))),
                             borderWidth > 0.0 ? border : fill);
        HGDIOBJ oldBr = SelectObject(hdc, br);
        HGDIOBJ oldPen = SelectObject(hdc, pen);
        const int d = static_cast<int>(std::lround(radius * 2.0));
        RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, d, d);
        SelectObject(hdc, oldBr);
        SelectObject(hdc, oldPen);
        DeleteObject(br);
        DeleteObject(pen);
        return;
    }

    const RgbF bg = ToRgbF(backdrop);
    const RgbF fl = ToRgbF(fill);
    const RgbF bd = ToRgbF(border);

    BlitAA(hdc, rc, [&](double px, double py, int bw, int bh) -> RgbF {
        const double cx = (bw - 1) * 0.5;
        const double cy = (bh - 1) * 0.5;
        const double hx = bw * 0.5 - 0.1;
        const double hy = bh * 0.5 - 0.1;
        const double d = SdRoundedBox(px, py, cx, cy, hx, hy, radius);
        const double outerCov = std::clamp(0.5 - d, 0.0, 1.0);
        if (outerCov <= 0.0) {
            return bg;
        }
        RgbF inside = fl;
        if (borderWidth > 0.0) {
            const double innerCov = std::clamp(0.5 - (d + borderWidth), 0.0, 1.0);
            inside = Blend(bd, fl, innerCov);
        }
        return Blend(bg, inside, outerCov);
    });
}

void DrawBeveledRectAA(
    HDC hdc,
    const RECT& rc,
    double radius,
    COLORREF fill,
    COLORREF border,
    COLORREF bevelEdge,
    bool bevelOnBottom,
    COLORREF backdrop) {
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) {
        return;
    }

    const RgbF bg = ToRgbF(backdrop);
    const RgbF fl = ToRgbF(fill);
    const RgbF bd = ToRgbF(border);
    const RgbF bv = ToRgbF(bevelEdge);

    BlitAA(hdc, rc, [&](double px, double py, int bw, int bh) -> RgbF {
        const double cx = (bw - 1) * 0.5;
        const double cy = (bh - 1) * 0.5;
        const double hx = bw * 0.5 - 0.1;
        const double hy = bh * 0.5 - 0.1;
        const double d = SdRoundedBox(px, py, cx, cy, hx, hy, radius);
        const double outerCov = std::clamp(0.5 - d, 0.0, 1.0);
        if (outerCov <= 0.0) {
            return bg;
        }
        const double innerCov = std::clamp(0.5 - (d + 1.0), 0.0, 1.0);
        const double tEdge = bevelOnBottom
                                 ? std::clamp((py - (bh - 2.6)) / 1.4, 0.0, 1.0)
                                 : std::clamp((1.6 - py) / 1.4, 0.0, 1.0);
        const RgbF edgeCol = Blend(bd, bv, tEdge);
        const RgbF inside = Blend(edgeCol, fl, innerCov);
        return Blend(bg, inside, outerCov);
    });
}

void DrawCircleDotAA(HDC hdc, const RECT& rc, COLORREF color, COLORREF backdrop) {
    const RgbF bg = ToRgbF(backdrop);
    const RgbF fg = ToRgbF(color);
    BlitAA(hdc, rc, [&](double px, double py, int bw, int bh) -> RgbF {
        const double cx = (bw - 1) * 0.5;
        const double cy = (bh - 1) * 0.5;
        const double rad = std::min(bw, bh) * 0.48;
        const double d = std::hypot(px - cx, py - cy) - rad;
        const double cov = std::clamp(0.5 - d, 0.0, 1.0);
        return Blend(bg, fg, cov);
    });
}

void DrawCheckBoxAA(
    HDC hdc,
    const RECT& rc,
    double checkProgress,
    bool hovered,
    bool pressed,
    const ThemePalette& palette,
    UINT dpi,
    COLORREF backdrop) {
    const double t = std::clamp(checkProgress, 0.0, 1.0);
    const double s = static_cast<double>(dpi > 0 ? dpi : 96) / 96.0;
    const RgbF bg = ToRgbF(backdrop);

    const COLORREF offFill = pressed ? palette.controlPressed
                                     : (hovered ? palette.rowHover : palette.inputBg);
    const COLORREF onFill = pressed ? MixColor(palette.accent, RGB(0, 0, 0), 0.14)
                                    : (hovered ? palette.accentHover : palette.accent);
    const COLORREF offBorder = hovered ? palette.text
                                       : (palette.isDark ? RGB(130, 130, 130) : RGB(138, 138, 138));

    const RgbF fl = Blend(ToRgbF(offFill), ToRgbF(onFill), t);
    const RgbF bd = Blend(ToRgbF(offBorder), ToRgbF(onFill), t);
    const RgbF ck = ToRgbF(palette.accentFg);

    const double borderW = (1.0 - t) * (1.35 * s);
    const double radius = 3.5 * s;
    const double strokeHW = 0.85 * s;
    const double checkScale = 0.65 + 0.35 * t;

    BlitAA(hdc, rc, [&](double px, double py, int bw, int bh) -> RgbF {
        const double cx = (bw - 1) * 0.5;
        const double cy = (bh - 1) * 0.5;
        const double hx = std::min(bw, bh) * 0.48;
        const double d = SdRoundedBox(px, py, cx, cy, hx, hx, radius);
        const double outerCov = std::clamp(0.5 - d, 0.0, 1.0);
        if (outerCov <= 0.0) {
            return bg;
        }
        RgbF inside = fl;
        if (borderW > 0.05) {
            const double innerCov = std::clamp(0.5 - (d + borderW), 0.0, 1.0);
            inside = Blend(bd, fl, innerCov);
        }
        if (t > 0.02) {
            const double x1 = cx - 3.6 * s * checkScale;
            const double y1 = cy + 0.1 * s * checkScale;
            const double x2 = cx - 1.0 * s * checkScale;
            const double y2 = cy + 2.8 * s * checkScale;
            const double x3 = cx + 3.9 * s * checkScale;
            const double y3 = cy - 2.6 * s * checkScale;
            const double d1 = DistPointToSegment(px, py, x1, y1, x2, y2);
            const double d2 = DistPointToSegment(px, py, x2, y2, x3, y3);
            const double minD = std::min(d1, d2) - strokeHW;
            const double ckCov = std::clamp(0.5 - minD, 0.0, 1.0) * t;
            inside = Blend(inside, ck, ckCov);
        }
        return Blend(bg, inside, outerCov);
    });
}

void DrawToggleSwitchAA(
    HDC hdc,
    const RECT& rc,
    double onProgress,
    bool hovered,
    double pressStretch,
    const ThemePalette& palette,
    UINT dpi,
    COLORREF backdrop) {
    const double t = std::clamp(onProgress, 0.0, 1.0);
    const double st = std::clamp(pressStretch, 0.0, 1.0);
    const double s = static_cast<double>(dpi > 0 ? dpi : 96) / 96.0;
    const RgbF bg = ToRgbF(backdrop);

    const COLORREF offTrack = hovered ? MixColor(backdrop, palette.text, 0.06) : backdrop;
    const COLORREF onTrack = hovered ? palette.accentHover : palette.accent;
    const COLORREF offBorder = hovered ? palette.text
                                       : (palette.isDark ? RGB(152, 152, 152) : RGB(130, 130, 130));
    const COLORREF offKnob = palette.isDark ? RGB(206, 206, 206) : RGB(96, 96, 96);

    const RgbF tf = Blend(ToRgbF(offTrack), ToRgbF(onTrack), t);
    const RgbF tb = Blend(ToRgbF(offBorder), ToRgbF(onTrack), t);
    const RgbF kn = Blend(ToRgbF(offKnob), ToRgbF(palette.accentFg), t);
    const double borderW = (1.0 - t) * (1.35 * s);
    const double stretchHalfW = st * 1.25 * s; // classic WinUI 3 horizontal pill elongation (~2.5 px)

    BlitAA(hdc, rc, [&](double px, double py, int bw, int bh) -> RgbF {
        const double cx = (bw - 1) * 0.5;
        const double cy = (bh - 1) * 0.5;
        const double hy = static_cast<double>(bh) * 0.48;
        const double hx = static_cast<double>(bw) * 0.49;
        const double knobR = (0.54 + (hovered ? 0.07 : 0.0) + st * 0.06) * hy;
        const double d = SdRoundedBox(px, py, cx, cy, hx, hy, hy);
        const double outerCov = std::clamp(0.5 - d, 0.0, 1.0);
        if (outerCov <= 0.0) {
            return bg;
        }
        RgbF inside = tf;
        if (borderW > 0.05) {
            const double innerCov = std::clamp(0.5 - (d + borderW), 0.0, 1.0);
            inside = Blend(tb, tf, innerCov);
        }

        const double leftX = cx - hx + hy + stretchHalfW * 0.6;
        const double rightX = cx + hx - hy - stretchHalfW * 0.6;
        const double knobX = leftX + (rightX - leftX) * t;
        const double dk = SdRoundedBox(px, py, knobX, cy, knobR + stretchHalfW, knobR, knobR);
        const double knobCov = std::clamp(0.5 - dk, 0.0, 1.0);
        inside = Blend(inside, kn, knobCov);
        return Blend(bg, inside, outerCov);
    });
}

void DrawChevronDownAA(
    HDC hdc,
    const RECT& rc,
    COLORREF strokeColor,
    COLORREF backdrop,
    UINT dpi,
    double offsetYPx) {
    const double s = static_cast<double>(dpi > 0 ? dpi : 96) / 96.0;
    const RgbF bg = ToRgbF(backdrop);
    const RgbF st = ToRgbF(strokeColor);
    const double halfW = 3.8 * s;
    const double halfH = 1.9 * s;
    const double strokeHW = 0.58 * s;

    BlitAA(hdc, rc, [&](double px, double py, int bw, int bh) -> RgbF {
        const double cx = (bw - 1) * 0.5;
        const double cy = (bh - 1) * 0.5 + offsetYPx;
        const double d1 = DistPointToSegment(px, py, cx - halfW, cy - halfH, cx, cy + halfH);
        const double d2 = DistPointToSegment(px, py, cx, cy + halfH, cx + halfW, cy - halfH);
        const double cov = std::clamp(0.5 - (std::min(d1, d2) - strokeHW), 0.0, 1.0);
        return Blend(bg, st, cov);
    });
}

void DrawFluentFocusRing(
    HDC hdc,
    const RECT& rc,
    int radiusPx,
    COLORREF color,
    UINT dpi) {
    const int penW = std::max(1, ScaleDpi(2, dpi) - (dpi >= 120 ? 0 : 1));
    HPEN pen = CreatePen(PS_SOLID, penW, color);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    HGDIOBJ oldBr = SelectObject(hdc, GetStockObject(NULL_BRUSH));
    const int d = std::max(2, radiusPx * 2);
    RoundRect(hdc, rc.left, rc.top, rc.right, rc.bottom, d, d);
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(pen);
}

} // namespace ak::ui
