#include "ui/fluent_dropdown.h"

#include <dwmapi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace ak::ui {

namespace {

constexpr wchar_t kDropdownBtnClass[] = L"AudioKeeper_FluentDropdown";
constexpr wchar_t kDropdownPopupClass[] = L"AudioKeeper_FluentDropdownPopup";

constexpr DWORD kDwmWindowCornerPreference = 33;
constexpr DWORD kDwmwcpRound = 2;

constexpr UINT_PTR kTimerBtnAnim = 1;
constexpr UINT_PTR kTimerPopupAnim = 2;
constexpr UINT kAnimIntervalMs = 16;
constexpr uint32_t kPopupAnimDurMs = 110;

} // namespace

FluentDropdown::~FluentDropdown() {
    Destroy();
}

bool FluentDropdown::RegisterClassesIfNeeded(HINSTANCE hInstance) {
    static bool registered = false;
    if (registered) {
        return true;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &FluentDropdown::ButtonStaticProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kDropdownBtnClass;
    wc.style = CS_HREDRAW | CS_VREDRAW;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    WNDCLASSEXW pc{};
    pc.cbSize = sizeof(pc);
    pc.lpfnWndProc = &FluentDropdown::PopupStaticProc;
    pc.hInstance = hInstance;
    pc.hCursor = LoadCursorW(nullptr, IDC_HAND);
    pc.hbrBackground = nullptr;
    pc.lpszClassName = kDropdownPopupClass;
    pc.style = CS_HREDRAW | CS_VREDRAW | CS_DROPSHADOW;
    if (!RegisterClassExW(&pc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    registered = true;
    return true;
}

bool FluentDropdown::Create(
    HWND parent,
    HINSTANCE hInstance,
    int id,
    std::vector<std::wstring> items,
    int selectedIndex,
    SelectCallback onSelect) {
    Destroy();
    if (!RegisterClassesIfNeeded(hInstance)) {
        return false;
    }

    parent_ = parent;
    hInstance_ = hInstance;
    items_ = std::move(items);
    onSelect_ = std::move(onSelect);
    selectedIndex_ = items_.empty() ? -1 : std::clamp(selectedIndex, 0, static_cast<int>(items_.size()) - 1);
    dpi_ = GetWindowDpiSafe(parent);
    palette_ = BuildPalette(IsSystemDarkTheme());

    hwnd_ = CreateWindowExW(
        0,
        kDropdownBtnClass,
        L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        0, 0, 10, 10,
        parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        hInstance,
        this);

    return hwnd_ != nullptr;
}

void FluentDropdown::Destroy() {
    ClosePopup();
    StopButtonAnimTimer();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

void FluentDropdown::StopButtonAnimTimer() {
    if (btnAnimTimerActive_ && hwnd_) {
        KillTimer(hwnd_, kTimerBtnAnim);
    }
    btnAnimTimerActive_ = false;
}

void FluentDropdown::UpdateButtonAnims() {
    const uint64_t now = GetTickCount64();
    const bool enabled = AreSystemAnimationsEnabled();
    hoverAnim_.AnimateTo(hovered_ ? 1.0 : 0.0, 90, now, enabled);
    openAnim_.AnimateTo(popup_ ? 1.0 : 0.0, 120, now, enabled);
    if (hoverAnim_.active || openAnim_.active) {
        if (!btnAnimTimerActive_ && hwnd_) {
            SetTimer(hwnd_, kTimerBtnAnim, kAnimIntervalMs, nullptr);
            btnAnimTimerActive_ = true;
        }
    } else {
        StopButtonAnimTimer();
    }
    if (hwnd_) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void FluentDropdown::SetBounds(int x, int y, int w, int h) {
    ClosePopup();
    if (hwnd_) {
        MoveWindow(hwnd_, x, y, w, h, TRUE);
    }
}

void FluentDropdown::SetTheme(const ThemePalette& palette, const ThemeFonts* fonts, UINT dpi) {
    palette_ = palette;
    fonts_ = fonts;
    dpi_ = dpi > 0 ? dpi : 96;
    if (hwnd_) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    if (popup_) {
        ApplyWindowTheme(popup_, palette_.isDark);
        InvalidateRect(popup_, nullptr, FALSE);
    }
}

void FluentDropdown::SetSelectedIndex(int index, bool redraw) {
    if (items_.empty()) {
        selectedIndex_ = -1;
        return;
    }
    const int clamped = std::clamp(index, 0, static_cast<int>(items_.size()) - 1);
    selectedIndex_ = clamped;
    if (redraw && hwnd_) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    if (redraw && popup_) {
        InvalidateRect(popup_, nullptr, FALSE);
    }
}

void FluentDropdown::ClosePopup() {
    popupPressed_ = -1;
    popAnimActive_ = false;
    if (popup_) {
        HWND p = popup_;
        popup_ = nullptr;
        lastCloseTick_ = GetTickCount64();
        KillTimer(p, kTimerPopupAnim);
        DestroyWindow(p);
        UpdateButtonAnims();
    }
}

void FluentDropdown::OpenPopup() {
    if (!hwnd_ || items_.empty() || popup_) {
        return;
    }

    RECT btnRc{};
    GetWindowRect(hwnd_, &btnRc);
    const int btnW = btnRc.right - btnRc.left;
    const int rowH = ScaleDpi(32, dpi_);
    const int pad = ScaleDpi(4, dpi_);
    const int popW = std::max(btnW, ScaleDpi(148, dpi_));
    const int popH = static_cast<int>(items_.size()) * rowH + pad * 2;

    // Position cleanly over/aligned with button (WinUI 3 centers selected item when possible),
    // clamped inside monitor work area
    int popX = btnRc.left;
    const int selectedOffset = (selectedIndex_ >= 0) ? (selectedIndex_ * rowH + pad) : 0;
    int popY = btnRc.top - selectedOffset;

    HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        if (popX + popW > mi.rcWork.right) {
            popX = mi.rcWork.right - popW;
        }
        if (popX < mi.rcWork.left) {
            popX = mi.rcWork.left;
        }
        if (popY + popH > mi.rcWork.bottom) {
            popY = mi.rcWork.bottom - popH;
        }
        if (popY < mi.rcWork.top) {
            popY = mi.rcWork.top;
        }
    }

    popTargetX_ = popX;
    popTargetY_ = popY;
    popOffsetY_ = ScaleDpi(6, dpi_);
    const bool animEnabled = AreSystemAnimationsEnabled();
    const int initialY = animEnabled ? (popTargetY_ - popOffsetY_) : popTargetY_;

    popupHover_ = selectedIndex_;
    popupPressed_ = -1;
    HWND owner = GetAncestor(hwnd_, GA_ROOT);
    if (!owner) {
        owner = hwnd_;
    }
    popup_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED,
        kDropdownPopupClass,
        L"",
        WS_POPUP | WS_CLIPSIBLINGS,
        popTargetX_, initialY, popW, popH,
        owner,
        nullptr,
        hInstance_,
        this);

    if (!popup_) {
        return;
    }

    ApplyWindowTheme(popup_, palette_.isDark);
    const DWORD cornerPref = kDwmwcpRound;
    DwmSetWindowAttribute(popup_, kDwmWindowCornerPreference, &cornerPref, sizeof(cornerPref));

    if (animEnabled) {
        SetLayeredWindowAttributes(popup_, 0, 0, LWA_ALPHA);
        popAnimStartMs_ = GetTickCount64();
        popAnimActive_ = true;
        SetTimer(popup_, kTimerPopupAnim, kAnimIntervalMs, nullptr);
    } else {
        SetLayeredWindowAttributes(popup_, 0, 255, LWA_ALPHA);
        popAnimActive_ = false;
    }

    ShowWindow(popup_, SW_SHOW);
    SetActiveWindow(popup_);
    SetFocus(popup_);
    UpdateButtonAnims();
}

void FluentDropdown::SelectAndClose(int index) {
    if (index < 0 || index >= static_cast<int>(items_.size())) {
        ClosePopup();
        return;
    }
    const bool changed = (index != selectedIndex_);
    selectedIndex_ = index;
    ClosePopup();
    if (hwnd_) {
        SetFocus(hwnd_);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    if (changed && onSelect_) {
        onSelect_(index);
    }
}

int FluentDropdown::PopupHitTest(int x, int y) const {
    if (!popup_ || items_.empty()) {
        return -1;
    }
    RECT rc{};
    GetClientRect(popup_, &rc);
    const int pad = ScaleDpi(4, dpi_);
    if (x < pad || x >= rc.right - pad || y < pad || y >= rc.bottom - pad) {
        return -1;
    }
    const int idx = (y - pad) / ScaleDpi(32, dpi_);
    if (idx < 0 || idx >= static_cast<int>(items_.size())) {
        return -1;
    }
    return idx;
}

void FluentDropdown::PaintButton(HDC hdc) {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) {
        return;
    }

    HDC memDc = CreateCompatibleDC(hdc);
    HBITMAP backBmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldBmp = SelectObject(memDc, backBmp);

    const bool enabled = IsWindowEnabled(hwnd_) != FALSE;
    const COLORREF restOrHover = MixColor(palette_.controlBg, palette_.controlHover, hoverAnim_.value);
    const COLORREF fill = !enabled
                              ? palette_.cardBg
                              : (pressed_ || popup_ ? palette_.controlPressed : restOrHover);
    const COLORREF border = !enabled ? palette_.divider : palette_.controlBorder;
    const COLORREF bevel = !enabled ? palette_.divider : palette_.controlBevel;

    DrawBeveledRectAA(
        memDc,
        rc,
        static_cast<double>(ScaleDpi(4, dpi_)),
        fill,
        border,
        bevel,
        !palette_.isDark, // Light: bottom bevel; Dark: top bevel
        palette_.cardBg);

    // Subtle chevron on right with smooth +1.5 px drop when open
    const int chevBox = ScaleDpi(12, dpi_);
    const int chevRight = w - ScaleDpi(10, dpi_);
    const int chevY = (h - chevBox) / 2;
    RECT chevRc{ chevRight - chevBox, chevY, chevRight, chevY + chevBox };
    const COLORREF chevCol = enabled ? palette_.textMuted : palette_.divider;
    const double chevOffset = openAnim_.value * 1.5 * (static_cast<double>(dpi_) / 96.0);
    DrawChevronDownAA(memDc, chevRc, chevCol, fill, dpi_, chevOffset);

    // Selected text on left
    if (selectedIndex_ >= 0 && selectedIndex_ < static_cast<int>(items_.size())) {
        RECT textRc{ ScaleDpi(10, dpi_), 0, chevRc.left - ScaleDpi(6, dpi_), h };
        SetBkMode(memDc, TRANSPARENT);
        SetTextColor(memDc, enabled ? palette_.text : palette_.textMuted);
        HFONT f = fonts_ ? fonts_->body : nullptr;
        HGDIOBJ oldF = f ? SelectObject(memDc, f) : nullptr;
        DrawTextW(
            memDc,
            items_[static_cast<size_t>(selectedIndex_)].c_str(),
            -1,
            &textRc,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        if (oldF) SelectObject(memDc, oldF);
    }

    if (focused_ && showFocusRing_ && !popup_) {
        RECT frc = rc;
        InflateRect(&frc, -ScaleDpi(1, dpi_), -ScaleDpi(1, dpi_));
        DrawFluentFocusRing(memDc, frc, ScaleDpi(4, dpi_), palette_.text, dpi_);
    }

    BitBlt(hdc, 0, 0, w, h, memDc, 0, 0, SRCCOPY);
    SelectObject(memDc, oldBmp);
    DeleteObject(backBmp);
    DeleteDC(memDc);
}

void FluentDropdown::PaintPopup(HDC hdc) {
    RECT rc{};
    GetClientRect(popup_, &rc);
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) {
        return;
    }

    HDC memDc = CreateCompatibleDC(hdc);
    HBITMAP backBmp = CreateCompatibleBitmap(hdc, w, h);
    HGDIOBJ oldBmp = SelectObject(memDc, backBmp);

    // Fill flyout surface with crisp 1 px border
    HBRUSH bgBr = CreateSolidBrush(palette_.flyoutBg);
    FillRect(memDc, &rc, bgBr);
    DeleteObject(bgBr);

    HPEN borderPen = CreatePen(PS_SOLID, 1, palette_.flyoutBorder);
    HGDIOBJ oldPen = SelectObject(memDc, borderPen);
    HGDIOBJ oldBr = SelectObject(memDc, GetStockObject(NULL_BRUSH));
    Rectangle(memDc, 0, 0, w, h);
    SelectObject(memDc, oldBr);
    SelectObject(memDc, oldPen);
    DeleteObject(borderPen);

    const int pad = ScaleDpi(4, dpi_);
    const int rowH = ScaleDpi(32, dpi_);
    const int rowRadius = ScaleDpi(4, dpi_);
    const int pillW = std::max(3, ScaleDpi(3, dpi_));
    const int pillH = ScaleDpi(16, dpi_);

    SetBkMode(memDc, TRANSPARENT);
    HFONT f = fonts_ ? fonts_->body : nullptr;
    HFONT fSel = fonts_ ? fonts_->bodySemi : f;

    for (size_t i = 0; i < items_.size(); ++i) {
        const int idx = static_cast<int>(i);
        const bool isSelected = (idx == selectedIndex_);
        const bool isHovered = (idx == popupHover_);

        RECT rowRc{ pad, pad + idx * rowH, w - pad, pad + (idx + 1) * rowH };
        COLORREF rowFill = palette_.flyoutBg;
        if (isHovered) {
            rowFill = palette_.flyoutHover;
        } else if (isSelected) {
            rowFill = palette_.flyoutSelected;
        }

        if (rowFill != palette_.flyoutBg) {
            DrawRoundedRectAA(
                memDc, rowRc, static_cast<double>(rowRadius), rowFill, rowFill, 0.0, palette_.flyoutBg);
        }

        // Signature Windows 11 WinUI 3 vertical accent pill indicator on selected row
        if (isSelected) {
            const int pillX = rowRc.left;
            const int pillY = rowRc.top + (rowH - pillH) / 2;
            RECT pillRc{ pillX, pillY, pillX + pillW, pillY + pillH };
            DrawRoundedRectAA(
                memDc,
                pillRc,
                pillW * 0.5,
                palette_.accent,
                palette_.accent,
                0.0,
                rowFill);
        }

        RECT textRc{ rowRc.left + ScaleDpi(10, dpi_), rowRc.top, rowRc.right - ScaleDpi(10, dpi_), rowRc.bottom };
        HGDIOBJ oldF = SelectObject(memDc, isSelected ? fSel : f);
        SetTextColor(memDc, palette_.text);
        DrawTextW(
            memDc,
            items_[i].c_str(),
            -1,
            &textRc,
            DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        SelectObject(memDc, oldF);
    }

    BitBlt(hdc, 0, 0, w, h, memDc, 0, 0, SRCCOPY);
    SelectObject(memDc, oldBmp);
    DeleteObject(backBmp);
    DeleteDC(memDc);
}

LRESULT CALLBACK FluentDropdown::ButtonStaticProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    FluentDropdown* self = nullptr;
    if (msg == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<FluentDropdown*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<FluentDropdown*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->ButtonProc(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK FluentDropdown::PopupStaticProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    FluentDropdown* self = nullptr;
    if (msg == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<FluentDropdown*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->popup_ = hwnd;
    } else {
        self = reinterpret_cast<FluentDropdown*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->PopupProc(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT FluentDropdown::ButtonProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd_, &ps);
            PaintButton(hdc);
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_SETCURSOR:
            SetCursor(LoadCursorW(nullptr, IsWindowEnabled(hwnd_) ? IDC_HAND : IDC_ARROW));
            return TRUE;

        case WM_TIMER:
            if (wParam == kTimerBtnAnim) {
                const uint64_t now = GetTickCount64();
                const bool a1 = hoverAnim_.Step(now);
                const bool a2 = openAnim_.Step(now);
                if (!a1 && !a2) {
                    StopButtonAnimTimer();
                }
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            break;

        case WM_DESTROY:
            StopButtonAnimTimer();
            break;

        case WM_MOUSEMOVE:
            if (!hovered_) {
                hovered_ = true;
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd_;
                TrackMouseEvent(&tme);
                UpdateButtonAnims();
            }
            return 0;

        case WM_MOUSELEAVE:
            if (hovered_) {
                hovered_ = false;
                pressed_ = false;
                UpdateButtonAnims();
            }
            return 0;

        case WM_LBUTTONDOWN: {
            if (!IsWindowEnabled(hwnd_)) {
                return 0;
            }
            showFocusRing_ = false;
            SetFocus(hwnd_);
            // Guard against immediate reopen when clicking the button closed the active popup via WA_INACTIVE
            if (GetTickCount64() - lastCloseTick_ < 180) {
                return 0;
            }
            pressed_ = true;
            SetCapture(hwnd_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_LBUTTONUP: {
            if (pressed_) {
                pressed_ = false;
                ReleaseCapture();
                RECT rc{};
                GetClientRect(hwnd_, &rc);
                POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                if (PtInRect(&rc, pt) && IsWindowEnabled(hwnd_)) {
                    if (popup_) {
                        ClosePopup();
                    } else {
                        OpenPopup();
                    }
                }
                if (hwnd_) {
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
            }
            return 0;
        }

        case WM_CAPTURECHANGED:
            if (pressed_) {
                pressed_ = false;
                if (hwnd_) {
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
            }
            return 0;

        case WM_SETFOCUS:
            focused_ = true;
            if (HWND root = GetAncestor(hwnd_, GA_ROOT)) {
                const LRESULT uiState = SendMessageW(root, WM_QUERYUISTATE, 0, 0);
                showFocusRing_ = ((uiState & UISF_HIDEFOCUS) == 0);
            } else {
                showFocusRing_ = false;
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;

        case WM_KILLFOCUS:
            focused_ = false;
            showFocusRing_ = false;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;

        case WM_GETDLGCODE:
            return DLGC_WANTARROWS;

        case WM_KEYDOWN: {
            if (!IsWindowEnabled(hwnd_) || items_.empty()) {
                break;
            }
            if (!showFocusRing_) {
                showFocusRing_ = true;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            if (wParam == VK_SPACE || wParam == VK_RETURN) {
                OpenPopup();
                return 0;
            }
            if (wParam == VK_DOWN) {
                const int next = std::min(static_cast<int>(items_.size()) - 1, selectedIndex_ + 1);
                if (next != selectedIndex_) {
                    selectedIndex_ = next;
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    if (onSelect_) onSelect_(next);
                }
                return 0;
            }
            if (wParam == VK_UP) {
                const int prev = std::max(0, selectedIndex_ - 1);
                if (prev != selectedIndex_) {
                    selectedIndex_ = prev;
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    if (onSelect_) onSelect_(prev);
                }
                return 0;
            }
            break;
        }

        case WM_MOUSEWHEEL: {
            if (!IsWindowEnabled(hwnd_) || items_.empty()) {
                return 0;
            }
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (delta != 0) {
                const int step = (delta > 0) ? -1 : 1;
                const int next = std::clamp(selectedIndex_ + step, 0, static_cast<int>(items_.size()) - 1);
                if (next != selectedIndex_) {
                    selectedIndex_ = next;
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    if (onSelect_) onSelect_(next);
                }
            }
            return 0;
        }

        default:
            break;
    }

    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

LRESULT FluentDropdown::PopupProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(popup_, &ps);
            PaintPopup(hdc);
            EndPaint(popup_, &ps);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_MOUSEMOVE: {
            const int hit = PopupHitTest(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            if (hit != popupHover_) {
                popupHover_ = hit;
                InvalidateRect(popup_, nullptr, FALSE);
            }
            TRACKMOUSEEVENT tme{};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = popup_;
            TrackMouseEvent(&tme);
            return 0;
        }

        case WM_MOUSELEAVE:
            if (popupHover_ != -1) {
                popupHover_ = -1;
                InvalidateRect(popup_, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONDOWN: {
            const int hit = PopupHitTest(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            if (hit < 0) {
                ClosePopup();
                return 0;
            }
            popupPressed_ = hit;
            return 0;
        }

        case WM_LBUTTONUP: {
            const int hit = PopupHitTest(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            const int downHit = popupPressed_;
            popupPressed_ = -1;
            if (hit >= 0 && hit == downHit) {
                SelectAndClose(hit);
            }
            return 0;
        }

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                ClosePopup();
                if (hwnd_) SetFocus(hwnd_);
                return 0;
            }
            if (wParam == VK_RETURN || wParam == VK_SPACE) {
                SelectAndClose(popupHover_ >= 0 ? popupHover_ : selectedIndex_);
                return 0;
            }
            if (wParam == VK_DOWN) {
                popupHover_ = (popupHover_ < 0)
                                  ? 0
                                  : std::min(static_cast<int>(items_.size()) - 1, popupHover_ + 1);
                InvalidateRect(popup_, nullptr, FALSE);
                return 0;
            }
            if (wParam == VK_UP) {
                popupHover_ = (popupHover_ < 0)
                                  ? static_cast<int>(items_.size()) - 1
                                  : std::max(0, popupHover_ - 1);
                InvalidateRect(popup_, nullptr, FALSE);
                return 0;
            }
            if (wParam == VK_HOME) {
                popupHover_ = 0;
                InvalidateRect(popup_, nullptr, FALSE);
                return 0;
            }
            if (wParam == VK_END) {
                popupHover_ = static_cast<int>(items_.size()) - 1;
                InvalidateRect(popup_, nullptr, FALSE);
                return 0;
            }
            break;

        case WM_TIMER:
            if (wParam == kTimerPopupAnim && popAnimActive_) {
                const uint64_t now = GetTickCount64();
                const uint64_t elapsed = (now >= popAnimStartMs_) ? (now - popAnimStartMs_) : 0;
                const double t = std::clamp(
                    static_cast<double>(elapsed) / static_cast<double>(kPopupAnimDurMs),
                    0.0, 1.0);
                const double eased = EaseOutCubic(t);
                const BYTE alpha = static_cast<BYTE>(std::clamp(std::lround(eased * 255.0), 0L, 255L));
                const int curY = popTargetY_ - static_cast<int>(std::lround(popOffsetY_ * (1.0 - eased)));
                SetLayeredWindowAttributes(popup_, 0, alpha, LWA_ALPHA);
                SetWindowPos(
                    popup_, nullptr, popTargetX_, curY, 0, 0,
                    SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                if (t >= 1.0) {
                    popAnimActive_ = false;
                    KillTimer(popup_, kTimerPopupAnim);
                    SetLayeredWindowAttributes(popup_, 0, 255, LWA_ALPHA);
                    SetWindowPos(
                        popup_, nullptr, popTargetX_, popTargetY_, 0, 0,
                        SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                }
                return 0;
            }
            break;

        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE) {
                ClosePopup();
                return 0;
            }
            break;

        case WM_DESTROY:
            if (popup_ == nullptr) {
                return 0;
            }
            popup_ = nullptr;
            break;

        default:
            break;
    }

    return DefWindowProcW(popup_, msg, wParam, lParam);
}

} // namespace ak::ui
