#include "overlay.h"
#include "logic.h"

#include <shellscalingapi.h>
#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <cmath>
#include <vector>

#ifndef WDA_NONE
#define WDA_NONE 0x00000000
#endif
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011
#endif

namespace rg {

namespace {

constexpr wchar_t kOverlayClassName[] = L"RemoteGuardOverlayClass";

UINT QueryMonitorDpi(HMONITOR hMonitor) {
    UINT dpiX = 96;
    UINT dpiY = 96;
    if (SUCCEEDED(GetDpiForMonitor(hMonitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) && dpiX > 0) {
        return dpiX;
    }
    return 96;
}

void AddRoundedRectPath(Gdiplus::GraphicsPath& path, const Gdiplus::RectF& rect, float radius) {
    float d = radius * 2.0f;
    if (d > rect.Width) d = rect.Width;
    if (d > rect.Height) d = rect.Height;
    path.AddArc(rect.X, rect.Y, d, d, 180.0f, 90.0f);
    path.AddArc(rect.GetRight() - d, rect.Y, d, d, 270.0f, 90.0f);
    path.AddArc(rect.GetRight() - d, rect.GetBottom() - d, d, d, 0.0f, 90.0f);
    path.AddArc(rect.X, rect.GetBottom() - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void GetFontSizesForPreset(WatermarkSize size, float& titlePt, float& subtitlePt) {
    switch (size) {
        case WatermarkSize::Small:
            titlePt = 22.0f;
            subtitlePt = 12.0f;
            break;
        case WatermarkSize::Medium:
            titlePt = 28.0f;
            subtitlePt = 14.0f;
            break;
        case WatermarkSize::ExtraLarge:
            titlePt = 46.0f;
            subtitlePt = 20.0f;
            break;
        case WatermarkSize::Large:
        default:
            titlePt = 36.0f;
            subtitlePt = 16.0f;
            break;
    }
}

}  // namespace

OverlayManager::OverlayManager(HINSTANCE hInstance) : hInstance_(hInstance) {}

OverlayManager::~OverlayManager() {
    Shutdown();
}

bool OverlayManager::Initialize() {
    if (!RegisterWindowClass()) {
        return false;
    }
    CreateWindowsForMonitors();
    return !windows_.empty();
}

void OverlayManager::Shutdown() {
    DestroyWindows();
    if (classAtom_ != 0) {
        UnregisterClassW(kOverlayClassName, hInstance_);
        classAtom_ = 0;
    }
}

bool OverlayManager::RegisterWindowClass() {
    if (classAtom_ != 0) {
        return true;
    }
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = OverlayManager::WndProc;
    wc.hInstance = hInstance_;
    wc.lpszClassName = kOverlayClassName;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    classAtom_ = RegisterClassExW(&wc);
    return classAtom_ != 0;
}

void OverlayManager::DestroyWindows() {
    for (auto& mw : windows_) {
        if (mw.hwnd) {
            DestroyWindow(mw.hwnd);
            mw.hwnd = nullptr;
        }
    }
    windows_.clear();
}

BOOL CALLBACK OverlayManager::EnumMonitorsProc(HMONITOR hMonitor, HDC, LPRECT, LPARAM dwData) {
    auto* self = reinterpret_cast<OverlayManager*>(dwData);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hMonitor, &mi)) {
        return TRUE;
    }

    MonitorWindow mw;
    mw.hMonitor = hMonitor;
    mw.workArea = mi.rcWork;
    mw.dpi = QueryMonitorDpi(hMonitor);
    self->windows_.push_back(mw);
    return TRUE;
}

void OverlayManager::CreateWindowsForMonitors() {
    DestroyWindows();
    EnumDisplayMonitors(nullptr, nullptr, OverlayManager::EnumMonitorsProc, reinterpret_cast<LPARAM>(this));

    affinitySupported_ = true;
    for (auto& mw : windows_) {
        DWORD exStyle = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
        mw.hwnd = CreateWindowExW(
            exStyle,
            kOverlayClassName,
            L"RemoteGuard Watermark",
            WS_POPUP,
            mw.workArea.left,
            mw.workArea.top,
            100,
            60,
            nullptr,
            nullptr,
            hInstance_,
            nullptr);
        if (mw.hwnd) {
            ApplyDisplayAffinity(mw, lastExcludeFromCapture_);
            ShowWindow(mw.hwnd, SW_HIDE);
        }
    }
}

void OverlayManager::ApplyDisplayAffinity(MonitorWindow& mw, bool excludeFromCapture) {
    if (!mw.hwnd) return;
    DWORD desired = excludeFromCapture ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE;
    if (SetWindowDisplayAffinity(mw.hwnd, desired)) {
        mw.affinityApplied = true;
    } else {
        mw.affinityApplied = false;
        if (excludeFromCapture) {
            affinitySupported_ = false;
        }
    }
}

void OverlayManager::RefreshMonitors() {
    bool wasVisible = lastVisible_;
    AppConfig tempCfg;
    tempCfg.opacityPercent = (lastOpacity_ > 0) ? lastOpacity_ : 45;
    tempCfg.size = lastSize_;
    tempCfg.excludeFromCapture = lastExcludeFromCapture_;

    CreateWindowsForMonitors();
    lastOpacity_ = -1;  // Force re-render on new monitor surfaces.
    if (wasVisible) {
        Update(true, lastTitle_, lastSubtitle_, tempCfg);
    }
}

void OverlayManager::Update(
    bool visible,
    const std::wstring& title,
    const std::wstring& subtitle,
    const AppConfig& config) {
    int clampedOpacity = ClampOpacityPercent(config.opacityPercent);

    if (lastExcludeFromCapture_ != config.excludeFromCapture) {
        lastExcludeFromCapture_ = config.excludeFromCapture;
        affinitySupported_ = true;
        for (auto& mw : windows_) {
            ApplyDisplayAffinity(mw, config.excludeFromCapture);
        }
    }

    if (!visible) {
        if (lastVisible_) {
            for (auto& mw : windows_) {
                if (mw.hwnd) {
                    ShowWindow(mw.hwnd, SW_HIDE);
                }
            }
            lastVisible_ = false;
        }
        return;
    }

    bool contentChanged =
        !lastVisible_ ||
        lastTitle_ != title ||
        lastSubtitle_ != subtitle ||
        lastOpacity_ != clampedOpacity ||
        lastSize_ != config.size;

    if (!contentChanged) {
        return;
    }

    lastVisible_ = true;
    lastTitle_ = title;
    lastSubtitle_ = subtitle;
    lastOpacity_ = clampedOpacity;
    lastSize_ = config.size;

    AppConfig effectiveCfg = config;
    effectiveCfg.opacityPercent = clampedOpacity;

    for (auto& mw : windows_) {
        if (mw.hwnd) {
            RenderWindow(mw, title, subtitle, effectiveCfg);
        }
    }
}

void OverlayManager::RenderWindow(
    MonitorWindow& mw,
    const std::wstring& title,
    const std::wstring& subtitle,
    const AppConfig& config) {
    const float scale = static_cast<float>(mw.dpi) / 96.0f;
    float titlePt = 36.0f;
    float subtitlePt = 16.0f;
    GetFontSizesForPreset(config.size, titlePt, subtitlePt);

    const float titlePx = titlePt * scale * 1.15f;
    const float subtitlePx = subtitlePt * scale * 1.15f;
    const float padX = 24.0f * scale;
    const float padY = 18.0f * scale;
    const float iconSize = titlePx * 1.05f;
    const float iconGap = 16.0f * scale;
    const float lineGap = 6.0f * scale;
    const float shadowPad = 10.0f * scale;

    Gdiplus::FontFamily fontFamily(L"Microsoft YaHei UI");
    Gdiplus::Font titleFont(&fontFamily, titlePx, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
    Gdiplus::Font subtitleFont(&fontFamily, subtitlePx, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

    HDC screenDc = GetDC(nullptr);
    Gdiplus::Graphics measureG(screenDc);
    measureG.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

    Gdiplus::StringFormat fmt(Gdiplus::StringFormatFlagsNoWrap);
    Gdiplus::RectF titleBounds;
    Gdiplus::RectF subBounds;
    Gdiplus::PointF origin(0.0f, 0.0f);
    measureG.MeasureString(title.c_str(), -1, &titleFont, origin, &fmt, &titleBounds);
    measureG.MeasureString(subtitle.c_str(), -1, &subtitleFont, origin, &fmt, &subBounds);

    const float textWidth = (std::max)(titleBounds.Width, subBounds.Width);
    const float textHeight = titleBounds.Height + (subtitle.empty() ? 0.0f : (lineGap + subBounds.Height));
    const float contentHeight = (std::max)(textHeight, iconSize);

    const float cardWidth = padX * 2.0f + iconSize + iconGap + textWidth;
    const float cardHeight = padY * 2.0f + contentHeight;

    const int winW = static_cast<int>(std::ceil(cardWidth + shadowPad * 2.0f));
    const int winH = static_cast<int>(std::ceil(cardHeight + shadowPad * 2.0f));

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = winW;
    bmi.bmiHeader.biHeight = -winH;  // Top-down DIB
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC memDc = CreateCompatibleDC(screenDc);
    HBITMAP hBmp = CreateDIBSection(screenDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hBmp || !bits) {
        if (hBmp) DeleteObject(hBmp);
        DeleteDC(memDc);
        ReleaseDC(nullptr, screenDc);
        return;
    }

    HGDIOBJ oldBmp = SelectObject(memDc, hBmp);
    {
        Gdiplus::Bitmap canvas(winW, winH, winW * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits));
        Gdiplus::Graphics g(&canvas);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));

        const float cornerRadius = 16.0f * scale;
        Gdiplus::RectF cardRect(shadowPad, shadowPad, cardWidth, cardHeight);

        // Soft outer shadow layers for separation against bright wallpapers.
        for (int s = 3; s >= 1; --s) {
            float expand = static_cast<float>(s) * 2.2f * scale;
            Gdiplus::RectF sr(
                cardRect.X - expand * 0.4f,
                cardRect.Y + expand * 0.4f,
                cardRect.Width + expand * 0.8f,
                cardRect.Height + expand * 0.8f);
            Gdiplus::GraphicsPath sp;
            AddRoundedRectPath(sp, sr, cornerRadius + expand * 0.3f);
            Gdiplus::SolidBrush shadowBrush(Gdiplus::Color(static_cast<BYTE>(24 * (4 - s)), 0, 0, 0));
            g.FillPath(&shadowBrush, &sp);
        }

        // Translucent dark-crimson card background.
        Gdiplus::GraphicsPath cardPath;
        AddRoundedRectPath(cardPath, cardRect, cornerRadius);
        Gdiplus::LinearGradientBrush bgBrush(
            Gdiplus::PointF(cardRect.X, cardRect.Y),
            Gdiplus::PointF(cardRect.X, cardRect.GetBottom()),
            Gdiplus::Color(224, 152, 18, 30),
            Gdiplus::Color(235, 108, 12, 22));
        g.FillPath(&bgBrush, &cardPath);

        // Crisp luminous crimson border.
        Gdiplus::Pen borderPen(Gdiplus::Color(220, 255, 108, 108), 1.8f * scale);
        g.DrawPath(&borderPen, &cardPath);

        // Warning triangle icon on the left.
        const float iconLeft = cardRect.X + padX;
        const float iconTop = cardRect.Y + (cardHeight - iconSize) * 0.5f;
        const float cx = iconLeft + iconSize * 0.5f;
        Gdiplus::PointF tri[3] = {
            Gdiplus::PointF(cx, iconTop + iconSize * 0.08f),
            Gdiplus::PointF(iconLeft + iconSize * 0.94f, iconTop + iconSize * 0.90f),
            Gdiplus::PointF(iconLeft + iconSize * 0.06f, iconTop + iconSize * 0.90f),
        };
        Gdiplus::SolidBrush triBrush(Gdiplus::Color(245, 255, 206, 72));
        g.FillPolygon(&triBrush, tri, 3);
        Gdiplus::Pen triPen(Gdiplus::Color(235, 255, 240, 175), 1.5f * scale);
        triPen.SetLineJoin(Gdiplus::LineJoinRound);
        g.DrawPolygon(&triPen, tri, 3);

        // Exclamation mark inside triangle.
        Gdiplus::SolidBrush markBrush(Gdiplus::Color(255, 95, 12, 18));
        float barW = (std::max)(2.4f * scale, iconSize * 0.11f);
        float barH = iconSize * 0.34f;
        g.FillRectangle(&markBrush, cx - barW * 0.5f, iconTop + iconSize * 0.32f, barW, barH);
        float dotD = barW * 1.05f;
        g.FillEllipse(&markBrush, cx - dotD * 0.5f, iconTop + iconSize * 0.72f, dotD, dotD);

        // Text positioning.
        const float textLeft = iconLeft + iconSize + iconGap;
        const float textTop = cardRect.Y + (cardHeight - textHeight) * 0.5f;

        Gdiplus::SolidBrush textShadow(Gdiplus::Color(160, 20, 0, 0));
        Gdiplus::SolidBrush titleBrush(Gdiplus::Color(255, 255, 255, 255));
        Gdiplus::SolidBrush subBrush(Gdiplus::Color(245, 255, 224, 224));

        float shadowOffset = (std::max)(1.0f, 1.5f * scale);
        g.DrawString(
            title.c_str(),
            -1,
            &titleFont,
            Gdiplus::PointF(textLeft + shadowOffset, textTop + shadowOffset),
            &fmt,
            &textShadow);
        g.DrawString(
            title.c_str(),
            -1,
            &titleFont,
            Gdiplus::PointF(textLeft, textTop),
            &fmt,
            &titleBrush);

        if (!subtitle.empty()) {
            float subTop = textTop + titleBounds.Height + lineGap;
            g.DrawString(
                subtitle.c_str(),
                -1,
                &subtitleFont,
                Gdiplus::PointF(textLeft + shadowOffset, subTop + shadowOffset),
                &fmt,
                &textShadow);
            g.DrawString(
                subtitle.c_str(),
                -1,
                &subtitleFont,
                Gdiplus::PointF(textLeft, subTop),
                &fmt,
                &subBrush);
        }
    }

    const int marginX = static_cast<int>(std::round(28.0f * scale));
    const int marginY = static_cast<int>(std::round(24.0f * scale));
    const int posX = mw.workArea.right - winW - marginX + static_cast<int>(std::round(shadowPad));
    const int posY = mw.workArea.top + marginY - static_cast<int>(std::round(shadowPad));

    POINT ptDst{posX, posY};
    SIZE szWnd{winW, winH};
    POINT ptSrc{0, 0};
    BLENDFUNCTION blend{};
    blend.BlendOp = AC_SRC_OVER;
    blend.BlendFlags = 0;
    blend.SourceConstantAlpha = static_cast<BYTE>(std::round(config.opacityPercent * 2.55));
    blend.AlphaFormat = AC_SRC_ALPHA;

    UpdateLayeredWindow(mw.hwnd, screenDc, &ptDst, &szWnd, memDc, &ptSrc, 0, &blend, ULW_ALPHA);
    SetWindowPos(
        mw.hwnd,
        HWND_TOPMOST,
        posX,
        posY,
        winW,
        winH,
        SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);

    SelectObject(memDc, oldBmp);
    DeleteObject(hBmp);
    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);
}

void OverlayManager::EnsureTopmost() {
    if (!lastVisible_) {
        return;
    }
    for (const auto& mw : windows_) {
        if (mw.hwnd && IsWindowVisible(mw.hwnd)) {
            SetWindowPos(
                mw.hwnd,
                HWND_TOPMOST,
                0,
                0,
                0,
                0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }
    }
}

LRESULT CALLBACK OverlayManager::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCHITTEST) {
        return HTTRANSPARENT;
    }
    if (msg == WM_MOUSEACTIVATE) {
        return MA_NOACTIVATE;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

}  // namespace rg
