#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "ui/theme.h"

namespace ak::ui {

class SmoothSlider {
public:
    SmoothSlider() = default;
    ~SmoothSlider();

    SmoothSlider(const SmoothSlider&) = delete;
    SmoothSlider& operator=(const SmoothSlider&) = delete;

    bool Create(
        HWND parent,
        HINSTANCE hInstance,
        int id,
        int minVal,
        int maxVal,
        int wheelStep = 1,
        int pageStep = 10);
    void Destroy();

    HWND Handle() const noexcept { return hwnd_; }
    void SetRange(int minVal, int maxVal);
    void SetPos(int pos, bool redraw = true);
    int GetPos() const noexcept { return pos_; }
    void SetBounds(int x, int y, int w, int h);
    void SetTheme(const ThemePalette& palette, UINT dpi);

private:
    static bool RegisterClassIfNeeded(HINSTANCE hInstance);
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void Paint(HDC hdc);
    int ValueToCenterX(int width, int value) const;
    int PointToValue(int width, int x) const;
    void NotifyParent(UINT code);
    void SetPosInternal(int newPos, bool notify, UINT code);
    void UpdateKnobTarget();
    void StopAnimTimer();

    HWND hwnd_ = nullptr;
    HWND parent_ = nullptr;
    int id_ = 0;
    int minVal_ = 0;
    int maxVal_ = 100;
    int pos_ = 0;
    int wheelStep_ = 1;
    int pageStep_ = 10;

    bool hovered_ = false;
    bool dragging_ = false;
    bool focused_ = false;
    bool showFocusRing_ = false;
    bool animTimerActive_ = false;
    AnimValue innerDiam_{ 8.0, 8.0, 8.0, 0, 110, false };

    ThemePalette palette_{};
    UINT dpi_ = 96;
};

} // namespace ak::ui
