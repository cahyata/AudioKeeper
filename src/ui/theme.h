#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "core/state_machine.h"

#include <cstdint>

namespace ak::ui {

struct ThemePalette {
    bool isDark = false;
    COLORREF bg = RGB(243, 243, 243);
    COLORREF cardBg = RGB(255, 255, 255);
    COLORREF cardBorder = RGB(229, 229, 229);
    COLORREF divider = RGB(239, 239, 239);
    COLORREF text = RGB(26, 26, 26);
    COLORREF textMuted = RGB(96, 96, 96);
    COLORREF controlBg = RGB(255, 255, 255);
    COLORREF controlHover = RGB(249, 249, 249);
    COLORREF controlPressed = RGB(245, 245, 245);
    COLORREF controlBorder = RGB(224, 224, 224);
    COLORREF controlBevel = RGB(191, 191, 191);
    COLORREF inputBg = RGB(255, 255, 255);
    COLORREF flyoutBg = RGB(252, 252, 252);
    COLORREF flyoutBorder = RGB(224, 224, 224);
    COLORREF flyoutHover = RGB(240, 240, 240);
    COLORREF flyoutSelected = RGB(243, 243, 243);
    COLORREF ghostBg = RGB(243, 243, 243);
    COLORREF ghostHover = RGB(232, 232, 232);
    COLORREF ghostPressed = RGB(222, 222, 222);
    COLORREF rowHover = RGB(245, 245, 245);
    COLORREF presetActiveBg = RGB(227, 240, 251);
    COLORREF badgeDefaultBg = RGB(230, 244, 234);
    COLORREF badgeDefaultText = RGB(21, 128, 61);
    COLORREF badgeOfflineBg = RGB(241, 241, 241);
    COLORREF badgeOfflineText = RGB(102, 102, 102);
    COLORREF knobBg = RGB(255, 255, 255);
    COLORREF knobBorder = RGB(200, 200, 200);
    COLORREF accent = RGB(0, 103, 192);
    COLORREF accentHover = RGB(0, 92, 172);
    COLORREF accentFg = RGB(255, 255, 255);
    COLORREF statusActive = RGB(22, 163, 74);
    COLORREF statusStandby = RGB(217, 119, 6);
    COLORREF statusPaused = RGB(113, 113, 122);
};

struct ThemeFonts {
    HFONT headerTitle = nullptr;
    HFONT section = nullptr;
    HFONT body = nullptr;
    HFONT bodySemi = nullptr;
    HFONT caption = nullptr;
    HFONT captionSemi = nullptr;
    HFONT badge = nullptr;

    void Destroy();
    void Rebuild(UINT dpi);
};

// Lightweight time-based animation value (EaseOutCubic, zero idle CPU)
struct AnimValue {
    double value = 0.0;
    double start = 0.0;
    double target = 0.0;
    uint64_t startMs = 0;
    uint32_t durationMs = 120;
    bool active = false;

    void Snap(double v) noexcept {
        value = v;
        start = v;
        target = v;
        active = false;
    }

    void AnimateTo(double nextTarget, uint32_t durMs, uint64_t nowMs, bool enabled) noexcept;
    bool Step(uint64_t nowMs) noexcept; // returns true while still animating
};

bool AreSystemAnimationsEnabled();
double EaseOutCubic(double t);
double ApproachExp(double current, double target, double dtSec, double tauSec);

bool IsSystemDarkTheme();
ThemePalette BuildPalette(bool isDark);
COLORREF StatusColor(const ThemePalette& palette, ak::TrayVisualState state);
COLORREF MixColor(COLORREF a, COLORREF b, double t);

void ApplyWindowTheme(HWND hwnd, bool isDark);
void ApplyControlTheme(HWND hwnd, bool isDark, bool isExplorer = true);

UINT GetWindowDpiSafe(HWND hwnd);
int ScaleDpi(int px, UINT dpi);

// Anti-aliased DIB drawing helpers (zero GDI leaks)
void DrawRoundedRectAA(
    HDC hdc,
    const RECT& rc,
    double radius,
    COLORREF fill,
    COLORREF border,
    double borderWidth,
    COLORREF backdrop);

void DrawBeveledRectAA(
    HDC hdc,
    const RECT& rc,
    double radius,
    COLORREF fill,
    COLORREF border,
    COLORREF bevelEdge,
    bool bevelOnBottom,
    COLORREF backdrop);

void DrawCircleDotAA(HDC hdc, const RECT& rc, COLORREF color, COLORREF backdrop);

void DrawCheckBoxAA(
    HDC hdc,
    const RECT& rc,
    double checkProgress,
    bool hovered,
    bool pressed,
    const ThemePalette& palette,
    UINT dpi,
    COLORREF backdrop);

void DrawToggleSwitchAA(
    HDC hdc,
    const RECT& rc,
    double onProgress,
    bool hovered,
    double pressStretch,
    const ThemePalette& palette,
    UINT dpi,
    COLORREF backdrop);

void DrawChevronDownAA(
    HDC hdc,
    const RECT& rc,
    COLORREF strokeColor,
    COLORREF backdrop,
    UINT dpi,
    double offsetYPx = 0.0);

void DrawFluentFocusRing(
    HDC hdc,
    const RECT& rc,
    int radiusPx,
    COLORREF color,
    UINT dpi);

} // namespace ak::ui
