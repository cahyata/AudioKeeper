#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "ui/theme.h"

#include <functional>
#include <string>
#include <vector>

namespace ak::ui {

struct DeviceRow {
    std::string id;
    std::string name;
    bool isDefault = false;
    bool isOffline = false;
    bool checked = false;
};

class DeviceListPanel {
public:
    using ToggleCallback = std::function<void(const DeviceRow& row, bool newChecked)>;

    DeviceListPanel() = default;
    ~DeviceListPanel();

    DeviceListPanel(const DeviceListPanel&) = delete;
    DeviceListPanel& operator=(const DeviceListPanel&) = delete;

    bool Create(HWND parent, HINSTANCE hInstance, int id, ToggleCallback onToggle);
    void Destroy();

    HWND Handle() const noexcept { return hwnd_; }
    void SetBounds(int x, int y, int w, int h);
    void SetTheme(const ThemePalette& palette, const ThemeFonts* fonts, UINT dpi);
    void SetItems(std::vector<DeviceRow> items);

private:
    static bool RegisterClassIfNeeded(HINSTANCE hInstance);
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT WndProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void Paint(HDC hdc);
    int RowHeightPx() const;
    int MaxScrollPx(int viewH) const;
    void ClampScroll();
    void EnsureRowVisible(int index);
    int HitTestRow(int x, int y) const;
    void ToggleRow(int index);
    void StartAnimTimerIfNeeded();
    void StopAnimTimer();
    void UpdateHoverAnims(int newHover);

    HWND hwnd_ = nullptr;
    ToggleCallback onToggle_;
    std::vector<DeviceRow> items_;
    std::vector<AnimValue> checkAnims_;
    std::vector<AnimValue> hoverAnims_;

    ThemePalette palette_{};
    const ThemeFonts* fonts_ = nullptr;
    UINT dpi_ = 96;

    int scrollY_ = 0;
    int hoverIndex_ = -1;
    int pressedIndex_ = -1;
    int focusIndex_ = -1;
    bool hasFocus_ = false;
    bool showFocusRing_ = false;
    bool animTimerActive_ = false;
};

} // namespace ak::ui
