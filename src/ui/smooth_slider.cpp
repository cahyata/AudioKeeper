#include "ui/smooth_slider.h"

#include <commctrl.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ak::ui {

namespace {

constexpr wchar_t kSmoothSliderClass[] = L"AudioKeeper_SmoothSlider";
constexpr UINT_PTR kTimerSliderAnim = 1;
constexpr UINT kAnimIntervalMs = 16;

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

double SdRoundedBox(double px, double py, double cx, double cy, double hx, double hy, double rad) {
    const double dx = std::abs(px - cx) - (hx - rad);
    const double dy = std::abs(py - cy) - (hy - rad);
    const double ox = std::max(dx, 0.0);
    const double oy = std::max(dy, 0.0);
    return std::hypot(ox, oy) + std::min(std::max(dx, dy), 0.0) - rad;
}

uint32_t PackBgra(const RgbF& c) {
    const auto r = static_cast<uint32_t>(std::clamp(std::lround(c.r), 0L, 255L));
    const auto g = static_cast<uint32_t>(std::clamp(std::lround(c.g), 0L, 255L));
    const auto b = static_cast<uint32_t>(std::clamp(std::lround(c.b), 0L, 255L));
    return (0xFFu << 24) | (r << 16) | (g << 8) | b;
}

RgbF Blend(const RgbF& dst, const RgbF& src, double alpha) {
    const double a = std::clamp(alpha, 0.0, 1.0);
    return {
        dst.r * (1.0 - a) + src.r * a,
        dst.g * (1.0 - a) + src.g * a,
        dst.b * (1.0 - a) + src.b * a
    };
}

} // namespace

SmoothSlider::~SmoothSlider() {
    Destroy();
}

bool SmoothSlider::RegisterClassIfNeeded(HINSTANCE hInstance) {
    static bool registered = false;
    if (registered) {
        return true;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &SmoothSlider::StaticWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kSmoothSliderClass;
    wc.style = CS_HREDRAW | CS_VREDRAW;

    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }
    registered = true;
    return true;
}

bool SmoothSlider::Create(
    HWND parent,
    HINSTANCE hInstance,
    int id,
    int minVal,
    int maxVal,
    int wheelStep,
    int pageStep) {
    Destroy();
    if (!RegisterClassIfNeeded(hInstance)) {
        return false;
    }

    parent_ = parent;
    id_ = id;
    minVal_ = minVal;
    maxVal_ = std::max(minVal, maxVal);
    pos_ = minVal_;
    wheelStep_ = std::max(1, wheelStep);
    pageStep_ = std::max(1, pageStep);
    dpi_ = GetWindowDpiSafe(parent);
    palette_ = BuildPalette(IsSystemDarkTheme());

    hwnd_ = CreateWindowExW(
        0,
        kSmoothSliderClass,
        L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP,
        0, 0, 10, 10,
        parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        hInstance,
        this);

    return hwnd_ != nullptr;
}

void SmoothSlider::Destroy() {
    StopAnimTimer();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
}

void SmoothSlider::StopAnimTimer() {
    if (animTimerActive_ && hwnd_) {
        KillTimer(hwnd_, kTimerSliderAnim);
    }
    animTimerActive_ = false;
}

void SmoothSlider::UpdateKnobTarget() {
    const bool enabled = hwnd_ && (IsWindowEnabled(hwnd_) != FALSE);
    const double target = (!enabled) ? 8.0 : (dragging_ ? 6.0 : (hovered_ ? 10.5 : 8.0));
    innerDiam_.AnimateTo(target, 110, GetTickCount64(), AreSystemAnimationsEnabled());
    if (innerDiam_.active) {
        if (!animTimerActive_ && hwnd_) {
            SetTimer(hwnd_, kTimerSliderAnim, kAnimIntervalMs, nullptr);
            animTimerActive_ = true;
        }
    } else {
        StopAnimTimer();
    }
    if (hwnd_) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void SmoothSlider::SetRange(int minVal, int maxVal) {
    minVal_ = minVal;
    maxVal_ = std::max(minVal, maxVal);
    pos_ = std::clamp(pos_, minVal_, maxVal_);
    if (hwnd_) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void SmoothSlider::SetPos(int pos, bool redraw) {
    const int clamped = std::clamp(pos, minVal_, maxVal_);
    if (clamped == pos_ && !redraw) {
        return;
    }
    pos_ = clamped;
    if (redraw && hwnd_) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void SmoothSlider::SetBounds(int x, int y, int w, int h) {
    if (hwnd_) {
        MoveWindow(hwnd_, x, y, w, h, TRUE);
    }
}

void SmoothSlider::SetTheme(const ThemePalette& palette, UINT dpi) {
    palette_ = palette;
    dpi_ = dpi > 0 ? dpi : 96;
    if (hwnd_) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

int SmoothSlider::ValueToCenterX(int width, int value) const {
    const int pad = ScaleDpi(9, dpi_);
    const int left = pad;
    const int right = std::max(left + 1, width - pad);
    if (maxVal_ <= minVal_) {
        return left;
    }
    const double t = std::clamp(
        static_cast<double>(value - minVal_) / static_cast<double>(maxVal_ - minVal_),
        0.0, 1.0);
    return static_cast<int>(std::lround(left + t * static_cast<double>(right - left)));
}

int SmoothSlider::PointToValue(int width, int x) const {
    const int pad = ScaleDpi(9, dpi_);
    const int left = pad;
    const int right = std::max(left + 1, width - pad);
    const double t = std::clamp(
        static_cast<double>(x - left) / static_cast<double>(right - left),
        0.0, 1.0);
    return minVal_ + static_cast<int>(std::lround(t * static_cast<double>(maxVal_ - minVal_)));
}

void SmoothSlider::NotifyParent(UINT code) {
    if (parent_ && hwnd_) {
        SendMessageW(
            parent_,
            WM_HSCROLL,
            MAKEWPARAM(code, static_cast<WORD>(std::clamp(pos_, 0, 0xFFFF))),
            reinterpret_cast<LPARAM>(hwnd_));
    }
}

void SmoothSlider::SetPosInternal(int newPos, bool notify, UINT code) {
    const int clamped = std::clamp(newPos, minVal_, maxVal_);
    const bool changed = (clamped != pos_);
    pos_ = clamped;
    if (hwnd_ && (changed || code == TB_ENDTRACK)) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    if (notify && (changed || code == TB_ENDTRACK)) {
        NotifyParent(code);
    }
}

LRESULT CALLBACK SmoothSlider::StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SmoothSlider* self = nullptr;
    if (msg == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<SmoothSlider*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<SmoothSlider*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self) {
        return self->WndProc(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void SmoothSlider::Paint(HDC hdc) {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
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

    const bool enabled = IsWindowEnabled(hwnd_) != FALSE;
    const double scale = static_cast<double>(dpi_) / 96.0;

    const double pad = 9.0 * scale;
    const double trackLeft = pad;
    const double trackRight = std::max(trackLeft + 1.0, static_cast<double>(w) - pad);
    const double midY = (static_cast<double>(h) - 1.0) * 0.5;
    const double trackHalfH = std::max(1.5, 2.0 * scale);
    const double trackCx = (trackLeft + trackRight) * 0.5;
    const double trackHx = (trackRight - trackLeft) * 0.5 + trackHalfH;

    double t = 0.0;
    if (maxVal_ > minVal_) {
        t = std::clamp(
            static_cast<double>(pos_ - minVal_) / static_cast<double>(maxVal_ - minVal_),
            0.0, 1.0);
    }
    const double thumbCx = trackLeft + t * (trackRight - trackLeft);
    const double thumbOuterR = 8.0 * scale;
    const double thumbBorderW = std::max(1.0, 1.0 * scale);
    const double thumbInnerR = (innerDiam_.value * 0.5) * scale;

    const RgbF bg = ToRgbF(palette_.cardBg);
    const RgbF trackNeutral = ToRgbF(
        palette_.isDark ? RGB(74, 74, 74) : RGB(208, 208, 208));
    const RgbF accentCol = ToRgbF(
        enabled ? palette_.accent
                : (palette_.isDark ? RGB(92, 92, 92) : RGB(180, 180, 180)));
    const RgbF knobFill = ToRgbF(
        enabled ? palette_.knobBg
                : (palette_.isDark ? RGB(54, 54, 54) : RGB(240, 240, 240)));
    const RgbF knobBorder = ToRgbF(
        enabled ? (showFocusRing_ ? palette_.accent : palette_.knobBorder)
                : (palette_.isDark ? RGB(72, 72, 72) : RGB(212, 212, 212)));

    auto samplePixel = [&](double px, double py) -> RgbF {
        RgbF col = bg;

        // Track pill
        const double dTrack = SdRoundedBox(px, py, trackCx, midY, trackHx, trackHalfH, trackHalfH);
        const double trackCov = std::clamp(0.5 - dTrack, 0.0, 1.0);
        if (trackCov > 0.0) {
            RgbF tCol = trackNeutral;
            if (px <= thumbCx + 0.5) {
                const double fillCov = std::clamp(thumbCx + 0.5 - px, 0.0, 1.0);
                tCol = Blend(trackNeutral, accentCol, fillCov);
            }
            col = Blend(col, tCol, trackCov);
        }

        // Thumb circle (subtle shadow + border + knob fill + inner accent dot)
        const double dThumb = std::hypot(px - thumbCx, py - midY);
        if (dThumb <= thumbOuterR + 2.5) {
            if (enabled && !palette_.isDark) {
                // Soft subtle downward drop halo for light mode Fluent lift
                const double dShadow = std::hypot(px - thumbCx, py - (midY + 0.9 * scale)) - thumbOuterR;
                const double shadowCov = std::clamp((1.8 - dShadow) / 2.2, 0.0, 1.0) * 0.10;
                col = Blend(col, { 0.0, 0.0, 0.0 }, shadowCov);
            }

            const double outerCov = std::clamp(thumbOuterR + 0.5 - dThumb, 0.0, 1.0);
            if (outerCov > 0.0) {
                const double bodyR = thumbOuterR - thumbBorderW;
                const double bodyCov = std::clamp(bodyR + 0.5 - dThumb, 0.0, 1.0);
                RgbF kCol = Blend(knobBorder, knobFill, bodyCov);

                const double innerCov = std::clamp(thumbInnerR + 0.5 - dThumb, 0.0, 1.0);
                kCol = Blend(kCol, accentCol, innerCov);
                col = Blend(col, kCol, outerCov);
            }
        }

        return col;
    };

    auto* pixels = static_cast<uint32_t*>(bits);
    const uint32_t packedBg = PackBgra(bg);
    const double trackTopEdge = midY - trackHalfH - 2.0;
    const double trackBotEdge = midY + trackHalfH + 2.0;
    const double thumbTopEdge = midY - thumbOuterR - 3.0;
    const double thumbBotEdge = midY + thumbOuterR + 3.0;
    const double thumbLeftEdge = thumbCx - thumbOuterR - 3.0;
    const double thumbRightEdge = thumbCx + thumbOuterR + 3.0;

    // 4x supersampled anti-aliasing around track edges and thumb; fast copy elsewhere
    constexpr int kSuper = 4;
    constexpr double kInvSuper = 1.0 / static_cast<double>(kSuper);
    constexpr double kInvSuperSq = 1.0 / static_cast<double>(kSuper * kSuper);

    for (int y = 0; y < h; ++y) {
        const double py = static_cast<double>(y);
        const bool inTrackY = (py >= trackTopEdge && py <= trackBotEdge);
        const bool inThumbY = (py >= thumbTopEdge && py <= thumbBotEdge);
        if (!inTrackY && !inThumbY) {
            for (int x = 0; x < w; ++x) {
                pixels[y * w + x] = packedBg;
            }
            continue;
        }

        for (int x = 0; x < w; ++x) {
            const double px = static_cast<double>(x);
            const bool inThumb = inThumbY && (px >= thumbLeftEdge && px <= thumbRightEdge);
            const bool nearTrackCap = inTrackY && (px <= trackLeft + 2.0 || px >= trackRight - 2.0);
            const bool nearTrackEdge = inTrackY && (std::abs(py - (midY - trackHalfH)) <= 1.5 ||
                                                    std::abs(py - (midY + trackHalfH)) <= 1.5);

            if (!inThumb && !nearTrackCap && !nearTrackEdge) {
                if (inTrackY && py > midY - trackHalfH + 1.0 && py < midY + trackHalfH - 1.0 &&
                    px > trackLeft + 2.0 && px < trackRight - 2.0) {
                    pixels[y * w + x] = PackBgra((px <= thumbCx) ? accentCol : trackNeutral);
                } else {
                    pixels[y * w + x] = packedBg;
                }
                continue;
            }

            double sumR = 0.0;
            double sumG = 0.0;
            double sumB = 0.0;
            for (int sy = 0; sy < kSuper; ++sy) {
                const double subY = py + (static_cast<double>(sy) + 0.5) * kInvSuper - 0.5;
                for (int sx = 0; sx < kSuper; ++sx) {
                    const double subX = px + (static_cast<double>(sx) + 0.5) * kInvSuper - 0.5;
                    const RgbF s = samplePixel(subX, subY);
                    sumR += s.r;
                    sumG += s.g;
                    sumB += s.b;
                }
            }
            pixels[y * w + x] = PackBgra({
                sumR * kInvSuperSq,
                sumG * kInvSuperSq,
                sumB * kInvSuperSq
            });
        }
    }

    HDC memDc = CreateCompatibleDC(hdc);
    HGDIOBJ oldBmp = SelectObject(memDc, dib);
    BitBlt(hdc, 0, 0, w, h, memDc, 0, 0, SRCCOPY);
    SelectObject(memDc, oldBmp);
    DeleteDC(memDc);
    DeleteObject(dib);
}

LRESULT SmoothSlider::WndProc(UINT msg, WPARAM wParam, LPARAM lParam) {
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

        case WM_SETCURSOR:
            if (IsWindowEnabled(hwnd_)) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            return TRUE;

        case WM_ENABLE:
            if (!wParam && dragging_) {
                dragging_ = false;
                ReleaseCapture();
            }
            UpdateKnobTarget();
            return 0;

        case WM_TIMER:
            if (wParam == kTimerSliderAnim) {
                const bool stillActive = innerDiam_.Step(GetTickCount64());
                if (!stillActive || std::abs(innerDiam_.value - innerDiam_.target) < 0.03) {
                    innerDiam_.Snap(innerDiam_.target);
                    StopAnimTimer();
                }
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            break;

        case WM_DESTROY:
            StopAnimTimer();
            break;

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

        case WM_MOUSEMOVE: {
            if (!hovered_) {
                hovered_ = true;
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd_;
                TrackMouseEvent(&tme);
                UpdateKnobTarget();
            }
            if (dragging_) {
                RECT rc{};
                GetClientRect(hwnd_, &rc);
                const int nextPos = PointToValue(rc.right - rc.left, GET_X_LPARAM(lParam));
                SetPosInternal(nextPos, true, TB_THUMBTRACK);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            if (hovered_) {
                hovered_ = false;
                UpdateKnobTarget();
            }
            return 0;

        case WM_LBUTTONDOWN: {
            if (!IsWindowEnabled(hwnd_)) {
                return 0;
            }
            showFocusRing_ = false;
            SetFocus(hwnd_);
            dragging_ = true;
            SetCapture(hwnd_);
            RECT rc{};
            GetClientRect(hwnd_, &rc);
            const int nextPos = PointToValue(rc.right - rc.left, GET_X_LPARAM(lParam));
            UpdateKnobTarget();
            SetPosInternal(nextPos, true, TB_THUMBTRACK);
            return 0;
        }

        case WM_LBUTTONUP: {
            if (dragging_) {
                RECT rc{};
                GetClientRect(hwnd_, &rc);
                const int nextPos = PointToValue(rc.right - rc.left, GET_X_LPARAM(lParam));
                dragging_ = false;
                ReleaseCapture();
                pos_ = std::clamp(nextPos, minVal_, maxVal_);
                UpdateKnobTarget();
                NotifyParent(TB_ENDTRACK);
            }
            return 0;
        }

        case WM_CAPTURECHANGED:
            if (dragging_) {
                dragging_ = false;
                UpdateKnobTarget();
                NotifyParent(TB_ENDTRACK);
            }
            return 0;

        case WM_MOUSEWHEEL: {
            if (!IsWindowEnabled(hwnd_)) {
                return 0;
            }
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (delta != 0) {
                const int dir = (delta > 0) ? 1 : -1;
                SetPosInternal(pos_ + dir * wheelStep_, true, TB_THUMBPOSITION);
            }
            return 0;
        }

        case WM_KEYDOWN: {
            if (!IsWindowEnabled(hwnd_)) {
                return 0;
            }
            if (!showFocusRing_) {
                showFocusRing_ = true;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            switch (wParam) {
                case VK_LEFT:
                case VK_DOWN:
                    SetPosInternal(pos_ - 1, true, TB_LINEUP);
                    return 0;
                case VK_RIGHT:
                case VK_UP:
                    SetPosInternal(pos_ + 1, true, TB_LINEDOWN);
                    return 0;
                case VK_PRIOR:
                    SetPosInternal(pos_ + pageStep_, true, TB_PAGEUP);
                    return 0;
                case VK_NEXT:
                    SetPosInternal(pos_ - pageStep_, true, TB_PAGEDOWN);
                    return 0;
                case VK_HOME:
                    SetPosInternal(minVal_, true, TB_TOP);
                    return 0;
                case VK_END:
                    SetPosInternal(maxVal_, true, TB_BOTTOM);
                    return 0;
                default:
                    break;
            }
            break;
        }

        default:
            break;
    }

    return DefWindowProcW(hwnd_, msg, wParam, lParam);
}

} // namespace ak::ui
