#include "ui/device_list.h"
#include "win/utf8_util.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

namespace ak::ui {

namespace {

constexpr wchar_t kDeviceListClass[] = L"AudioKeeper_DeviceList";
constexpr UINT_PTR kTimerListAnim = 1;
constexpr UINT kAnimIntervalMs = 16;

} // namespace

DeviceListPanel::~DeviceListPanel() {
    Destroy();
}

bool DeviceListPanel::RegisterClassIfNeeded(HINSTANCE hInstance) {
    static bool registered = false;
    if (registered) {
        return true;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &DeviceListPanel::StaticWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kDeviceListClass;
    wc.style = CS_HREDRAW | CS_VREDRAW;

    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }
    registered = true;
    return true;
}

bool DeviceListPanel::Create(
    HWND parent, HINSTANCE hInstance, int id, ToggleCallback onToggle) {
    Destroy();
    if (!RegisterClassIfNeeded(hInstance)) {
        return false;
    }

    onToggle_ = std::move(onToggle);
    dpi_ = GetWindowDpiSafe(parent);
    palette_ = BuildPalette(IsSystemDarkTheme());

    hwnd_ = CreateWindowExW(
        0,
        kDeviceListClass,
        L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        0, 0, 10, 10,
        parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        hInstance,
        this);

    return hwnd_ != nullptr;
}

void DeviceListPanel::Destroy() {
    StopAnimTimer();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

void DeviceListPanel::StopAnimTimer() {
    if (animTimerActive_ && hwnd_) {
        KillTimer(hwnd_, kTimerListAnim);
    }
    animTimerActive_ = false;
}

void DeviceListPanel::StartAnimTimerIfNeeded() {
    bool anyActive = false;
    for (const auto& a : checkAnims_) {
        if (a.active) { anyActive = true; break; }
    }
    if (!anyActive) {
        for (const auto& a : hoverAnims_) {
            if (a.active) { anyActive = true; break; }
        }
    }
    if (anyActive) {
        if (!animTimerActive_ && hwnd_) {
            SetTimer(hwnd_, kTimerListAnim, kAnimIntervalMs, nullptr);
            animTimerActive_ = true;
        }
    } else {
        StopAnimTimer();
    }
}

void DeviceListPanel::UpdateHoverAnims(int newHover) {
    if (newHover == hoverIndex_) {
        return;
    }
    const int prevHover = hoverIndex_;
    hoverIndex_ = newHover;
    const uint64_t now = GetTickCount64();
    const bool animEnabled = AreSystemAnimationsEnabled();

    if (prevHover >= 0 && static_cast<size_t>(prevHover) < hoverAnims_.size()) {
        hoverAnims_[static_cast<size_t>(prevHover)].AnimateTo(0.0, 90, now, animEnabled);
    }
    if (newHover >= 0 && static_cast<size_t>(newHover) < hoverAnims_.size()) {
        hoverAnims_[static_cast<size_t>(newHover)].AnimateTo(1.0, 90, now, animEnabled);
    }
    StartAnimTimerIfNeeded();
    if (hwnd_) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void DeviceListPanel::SetBounds(int x, int y, int w, int h) {
    if (hwnd_) {
        MoveWindow(hwnd_, x, y, w, h, TRUE);
        ClampScroll();
    }
}

void DeviceListPanel::SetTheme(const ThemePalette& palette, const ThemeFonts* fonts, UINT dpi) {
    palette_ = palette;
    fonts_ = fonts;
    dpi_ = dpi > 0 ? dpi : 96;
    ClampScroll();
    if (hwnd_) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void DeviceListPanel::SetItems(std::vector<DeviceRow> items) {
    const uint64_t now = GetTickCount64();
    const bool animEnabled = AreSystemAnimationsEnabled();

    std::vector<AnimValue> nextCheckAnims(items.size());
    std::vector<AnimValue> nextHoverAnims(items.size());

    for (size_t i = 0; i < items.size(); ++i) {
        const auto& row = items[i];
        bool matched = false;
        for (size_t j = 0; j < items_.size(); ++j) {
            const auto& old = items_[j];
            const bool sameId = (!row.id.empty() && row.id == old.id);
            const bool sameNameFallback = (row.id.empty() && !row.name.empty() && row.name == old.name);
            if (sameId || sameNameFallback) {
                if (j < checkAnims_.size()) {
                    nextCheckAnims[i] = checkAnims_[j];
                    const double targetChk = row.checked ? 1.0 : 0.0;
                    if (std::abs(nextCheckAnims[i].target - targetChk) > 1e-6) {
                        nextCheckAnims[i].AnimateTo(targetChk, 120, now, animEnabled);
                    }
                } else {
                    nextCheckAnims[i].Snap(row.checked ? 1.0 : 0.0);
                }
                if (j < hoverAnims_.size()) {
                    nextHoverAnims[i] = hoverAnims_[j];
                } else {
                    nextHoverAnims[i].Snap(0.0);
                }
                matched = true;
                break;
            }
        }
        if (!matched) {
            nextCheckAnims[i].Snap(row.checked ? 1.0 : 0.0);
            nextHoverAnims[i].Snap(0.0);
        }
    }

    items_ = std::move(items);
    checkAnims_ = std::move(nextCheckAnims);
    hoverAnims_ = std::move(nextHoverAnims);

    if (focusIndex_ >= static_cast<int>(items_.size())) {
        focusIndex_ = items_.empty() ? -1 : static_cast<int>(items_.size()) - 1;
    }
    if (hoverIndex_ >= static_cast<int>(items_.size())) {
        hoverIndex_ = -1;
    }
    pressedIndex_ = -1;
    ClampScroll();
    StartAnimTimerIfNeeded();
    if (hwnd_) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

int DeviceListPanel::RowHeightPx() const {
    return ScaleDpi(34, dpi_);
}

int DeviceListPanel::MaxScrollPx(int viewH) const {
    const int contentH = static_cast<int>(items_.size()) * RowHeightPx();
    return std::max(0, contentH - viewH);
}

void DeviceListPanel::ClampScroll() {
    if (!hwnd_) {
        scrollY_ = 0;
        return;
    }
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int viewH = std::max(0, static_cast<int>(rc.bottom - rc.top));
    scrollY_ = std::clamp(scrollY_, 0, MaxScrollPx(viewH));
}

void DeviceListPanel::EnsureRowVisible(int index) {
    if (!hwnd_ || index < 0 || index >= static_cast<int>(items_.size())) {
        return;
    }
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int viewH = std::max(0, static_cast<int>(rc.bottom - rc.top));
    const int rowH = RowHeightPx();
    const int top = index * rowH;
    const int bottom = top + rowH;
    if (top < scrollY_) {
        scrollY_ = top;
    } else if (bottom > scrollY_ + viewH) {
        scrollY_ = bottom - viewH;
    }
    ClampScroll();
}

int DeviceListPanel::HitTestRow(int x, int y) const {
    if (!hwnd_ || items_.empty()) {
        return -1;
    }
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    if (x < 0 || x >= rc.right || y < 0 || y >= rc.bottom) {
        return -1;
    }
    const int idx = (y + scrollY_) / RowHeightPx();
    if (idx < 0 || idx >= static_cast<int>(items_.size())) {
        return -1;
    }
    return idx;
}

void DeviceListPanel::ToggleRow(int index) {
    if (index < 0 || index >= static_cast<int>(items_.size())) {
        return;
    }
    const size_t idx = static_cast<size_t>(index);
    items_[idx].checked = !items_[idx].checked;
    if (idx < checkAnims_.size()) {
        checkAnims_[idx].AnimateTo(
            items_[idx].checked ? 1.0 : 0.0,
            120,
            GetTickCount64(),
            AreSystemAnimationsEnabled());
    }
    StartAnimTimerIfNeeded();
    const DeviceRow copy = items_[idx];
    InvalidateRect(hwnd_, nullptr, FALSE);
    if (onToggle_) {
        onToggle_(copy, copy.checked);
    }
}

LRESULT CALLBACK DeviceListPanel::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    DeviceListPanel* self = nullptr;
    if (msg == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<DeviceListPanel*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<DeviceListPanel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->WndProc(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void DeviceListPanel::Paint(HDC hdc) {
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

    HBRUSH bgBr = CreateSolidBrush(palette_.cardBg);
    FillRect(memDc, &rc, bgBr);
    DeleteObject(bgBr);

    SetBkMode(memDc, TRANSPARENT);

    if (items_.empty()) {
        HFONT f = fonts_ ? fonts_->caption : nullptr;
        HGDIOBJ oldF = f ? SelectObject(memDc, f) : nullptr;
        SetTextColor(memDc, palette_.textMuted);
        DrawTextW(
            memDc,
            L"No audio output devices found.",
            -1,
            &rc,
            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (oldF) SelectObject(memDc, oldF);
    } else {
        const int rowH = RowHeightPx();
        const int maxScroll = MaxScrollPx(h);
        const bool showScroll = (maxScroll > 0);
        const int rightReserve = showScroll ? ScaleDpi(10, dpi_) : 0;
        const int padX = ScaleDpi(8, dpi_);
        const int chkSize = ScaleDpi(16, dpi_);
        const int gapAfterChk = ScaleDpi(10, dpi_);
        const int badgePadX = ScaleDpi(7, dpi_);
        const int badgeH = ScaleDpi(19, dpi_);

        for (size_t i = 0; i < items_.size(); ++i) {
            const int idx = static_cast<int>(i);
            const int rowTop = idx * rowH - scrollY_;
            const int rowBot = rowTop + rowH;
            if (rowBot <= 0 || rowTop >= h) {
                continue;
            }

            const auto& item = items_[i];
            const bool isHovered = (idx == hoverIndex_);
            const bool isPressed = (idx == pressedIndex_);
            const bool isFocused = (hasFocus_ && showFocusRing_ && idx == focusIndex_);
            const double hoverT = (i < hoverAnims_.size()) ? hoverAnims_[i].value : (isHovered ? 1.0 : 0.0);
            const double checkT = (i < checkAnims_.size()) ? checkAnims_[i].value : (item.checked ? 1.0 : 0.0);

            RECT rowRc{ 0, rowTop, w - rightReserve, rowBot };
            COLORREF rowBg = MixColor(palette_.cardBg, palette_.rowHover, hoverT);
            if (isPressed) {
                rowBg = MixColor(palette_.cardBg, palette_.text, 0.08);
            }

            if (rowBg != palette_.cardBg) {
                DrawRoundedRectAA(memDc, rowRc, ScaleDpi(6, dpi_), rowBg, rowBg, 0.0, palette_.cardBg);
            }

            if (isFocused) {
                RECT frc = rowRc;
                InflateRect(&frc, -ScaleDpi(1, dpi_), -ScaleDpi(1, dpi_));
                DrawFluentFocusRing(memDc, frc, ScaleDpi(5, dpi_), palette_.text, dpi_);
            }

            // Checkbox
            const int chkY = rowTop + (rowH - chkSize) / 2;
            RECT chkRc{ padX, chkY, padX + chkSize, chkY + chkSize };
            DrawCheckBoxAA(
                memDc, chkRc, checkT, isHovered, isPressed, palette_, dpi_, rowBg);

            // Optional right-aligned pill badge (Default / Offline)
            int nameRight = rowRc.right - padX;
            if (item.isDefault || item.isOffline) {
                const wchar_t* badgeText = item.isDefault ? L"Default" : L"Offline";
                const COLORREF badgeBg = item.isDefault ? palette_.badgeDefaultBg : palette_.badgeOfflineBg;
                const COLORREF badgeFg = item.isDefault ? palette_.badgeDefaultText : palette_.badgeOfflineText;

                HFONT bf = fonts_ ? fonts_->badge : nullptr;
                HGDIOBJ oldBf = bf ? SelectObject(memDc, bf) : nullptr;
                SIZE sz{};
                GetTextExtentPoint32W(memDc, badgeText, lstrlenW(badgeText), &sz);
                const int badgeW = sz.cx + badgePadX * 2;
                const int badgeY = rowTop + (rowH - badgeH) / 2;
                RECT bRc{ nameRight - badgeW, badgeY, nameRight, badgeY + badgeH };
                DrawRoundedRectAA(memDc, bRc, badgeH * 0.5, badgeBg, badgeBg, 0.0, rowBg);
                SetTextColor(memDc, badgeFg);
                DrawTextW(memDc, badgeText, -1, &bRc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                if (oldBf) SelectObject(memDc, oldBf);

                nameRight = bRc.left - ScaleDpi(8, dpi_);
            }

            // Device name
            const std::wstring nameW = ak::win::Utf8ToWide(item.name);
            RECT nameRc{ chkRc.right + gapAfterChk, rowTop, std::max(chkRc.right + gapAfterChk, static_cast<LONG>(nameRight)), rowBot };
            HFONT nf = fonts_ ? fonts_->body : nullptr;
            HGDIOBJ oldNf = nf ? SelectObject(memDc, nf) : nullptr;
            SetTextColor(memDc, item.isOffline ? palette_.textMuted : palette_.text);
            DrawTextW(
                memDc,
                nameW.c_str(),
                -1,
                &nameRc,
                DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            if (oldNf) SelectObject(memDc, oldNf);
        }

        // Sleek minimal scrollbar thumb only when content overflows
        if (showScroll) {
            const int contentH = static_cast<int>(items_.size()) * rowH;
            const int sbW = std::max(3, ScaleDpi(3, dpi_));
            const int sbMargin = ScaleDpi(2, dpi_);
            const int trackH = std::max(1, h - sbMargin * 2);
            const int thumbH = std::max(ScaleDpi(20, dpi_), MulDiv(trackH, h, contentH));
            const int maxThumbY = std::max(0, trackH - thumbH);
            const int thumbY = sbMargin + (maxScroll > 0 ? MulDiv(maxThumbY, scrollY_, maxScroll) : 0);
            RECT sbRc{ w - sbW - ScaleDpi(2, dpi_), thumbY, w - ScaleDpi(2, dpi_), thumbY + thumbH };
            const COLORREF sbCol = palette_.isDark ? RGB(98, 98, 98) : RGB(184, 184, 184);
            DrawRoundedRectAA(memDc, sbRc, sbW * 0.5, sbCol, sbCol, 0.0, palette_.cardBg);
        }
    }

    BitBlt(hdc, 0, 0, w, h, memDc, 0, 0, SRCCOPY);
    SelectObject(memDc, oldBmp);
    DeleteObject(backBmp);
    DeleteDC(memDc);
}

LRESULT DeviceListPanel::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd_, &ps);
            Paint(hdc);
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_SETCURSOR: {
            POINT pt{};
            GetCursorPos(&pt);
            ScreenToClient(hwnd_, &pt);
            if (HitTestRow(pt.x, pt.y) >= 0) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            return TRUE;
        }

        case WM_TIMER:
            if (wParam == kTimerListAnim) {
                const uint64_t now = GetTickCount64();
                bool anyActive = false;
                for (auto& a : checkAnims_) {
                    if (a.Step(now)) anyActive = true;
                }
                for (auto& a : hoverAnims_) {
                    if (a.Step(now)) anyActive = true;
                }
                if (!anyActive) {
                    StopAnimTimer();
                }
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            break;

        case WM_DESTROY:
            StopAnimTimer();
            break;

        case WM_MOUSEMOVE: {
            const int nextHover = HitTestRow(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            UpdateHoverAnims(nextHover);
            TRACKMOUSEEVENT tme{};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd_;
            TrackMouseEvent(&tme);
            return 0;
        }

        case WM_MOUSELEAVE:
            if (pressedIndex_ != -1) {
                pressedIndex_ = -1;
            }
            UpdateHoverAnims(-1);
            return 0;

        case WM_LBUTTONDOWN: {
            showFocusRing_ = false;
            SetFocus(hwnd_);
            const int idx = HitTestRow(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
            if (idx >= 0) {
                focusIndex_ = idx;
                pressedIndex_ = idx;
                SetCapture(hwnd_);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            if (pressedIndex_ >= 0) {
                const int downIdx = pressedIndex_;
                pressedIndex_ = -1;
                ReleaseCapture();
                const int upIdx = HitTestRow(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
                if (upIdx == downIdx) {
                    ToggleRow(downIdx);
                } else {
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
            }
            return 0;
        }

        case WM_CAPTURECHANGED:
            if (pressedIndex_ >= 0) {
                pressedIndex_ = -1;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;

        case WM_MOUSEWHEEL: {
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (delta != 0 && !items_.empty()) {
                RECT rc{};
                GetClientRect(hwnd_, &rc);
                const int maxScroll = MaxScrollPx(std::max(0, static_cast<int>(rc.bottom - rc.top)));
                if (maxScroll > 0) {
                    const int step = RowHeightPx();
                    const int prev = scrollY_;
                    scrollY_ = std::clamp(scrollY_ - (delta > 0 ? step : -step), 0, maxScroll);
                    if (scrollY_ != prev) {
                        InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                }
            }
            return 0;
        }

        case WM_SETFOCUS:
            hasFocus_ = true;
            if (HWND root = GetAncestor(hwnd_, GA_ROOT)) {
                const LRESULT uiState = SendMessageW(root, WM_QUERYUISTATE, 0, 0);
                showFocusRing_ = ((uiState & UISF_HIDEFOCUS) == 0);
            } else {
                showFocusRing_ = false;
            }
            if (focusIndex_ < 0 && !items_.empty()) {
                focusIndex_ = 0;
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;

        case WM_KILLFOCUS:
            hasFocus_ = false;
            showFocusRing_ = false;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;

        case WM_GETDLGCODE:
            return DLGC_WANTARROWS;

        case WM_KEYDOWN: {
            if (items_.empty()) {
                break;
            }
            if (!showFocusRing_) {
                showFocusRing_ = true;
            }
            if (wParam == VK_DOWN) {
                focusIndex_ = std::min(static_cast<int>(items_.size()) - 1, focusIndex_ + 1);
                EnsureRowVisible(focusIndex_);
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            if (wParam == VK_UP) {
                focusIndex_ = std::max(0, focusIndex_ - 1);
                EnsureRowVisible(focusIndex_);
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            if (wParam == VK_SPACE && focusIndex_ >= 0) {
                ToggleRow(focusIndex_);
                return 0;
            }
            break;
        }

        default:
            break;
    }

    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} // namespace ak::ui
