#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "ui/theme.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ak::ui {

class FluentDropdown {
public:
    using SelectCallback = std::function<void(int index)>;

    FluentDropdown() = default;
    ~FluentDropdown();

    FluentDropdown(const FluentDropdown&) = delete;
    FluentDropdown& operator=(const FluentDropdown&) = delete;

    bool Create(
        HWND parent,
        HINSTANCE hInstance,
        int id,
        std::vector<std::wstring> items,
        int selectedIndex,
        SelectCallback onSelect);
    void Destroy();

    HWND Handle() const noexcept { return hwnd_; }
    void SetBounds(int x, int y, int w, int h);
    void SetTheme(const ThemePalette& palette, const ThemeFonts* fonts, UINT dpi);
    void SetSelectedIndex(int index, bool redraw = true);
    int SelectedIndex() const noexcept { return selectedIndex_; }
    void ClosePopup();

private:
    static bool RegisterClassesIfNeeded(HINSTANCE hInstance);
    static LRESULT CALLBACK ButtonStaticProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK PopupStaticProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    LRESULT ButtonProc(UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT PopupProc(UINT msg, WPARAM wParam, LPARAM lParam);

    void PaintButton(HDC hdc);
    void PaintPopup(HDC hdc);
    void OpenPopup();
    void SelectAndClose(int index);
    int PopupHitTest(int x, int y) const;
    void UpdateButtonAnims();
    void StopButtonAnimTimer();

    HWND hwnd_ = nullptr;
    HWND popup_ = nullptr;
    HWND parent_ = nullptr;
    HINSTANCE hInstance_ = nullptr;

    std::vector<std::wstring> items_;
    int selectedIndex_ = 0;
    int popupHover_ = -1;
    int popupPressed_ = -1;
    SelectCallback onSelect_;

    ThemePalette palette_{};
    const ThemeFonts* fonts_ = nullptr;
    UINT dpi_ = 96;

    bool hovered_ = false;
    bool pressed_ = false;
    bool focused_ = false;
    bool showFocusRing_ = false;
    bool btnAnimTimerActive_ = false;
    AnimValue hoverAnim_{ 0.0, 0.0, 0.0, 0, 90, false };
    AnimValue openAnim_{ 0.0, 0.0, 0.0, 0, 120, false };

    int popTargetX_ = 0;
    int popTargetY_ = 0;
    int popOffsetY_ = 0;
    uint64_t popAnimStartMs_ = 0;
    bool popAnimActive_ = false;

    uint64_t lastCloseTick_ = 0;
};

} // namespace ak::ui
