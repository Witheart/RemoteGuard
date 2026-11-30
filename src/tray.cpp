#include "tray.h"
#include "config.h"
#include "disconnect.h"

#include <shellapi.h>
#include <objidl.h>
#include <gdiplus.h>

#include <cwchar>
#include <string>

namespace rg {

namespace {

constexpr wchar_t kTrayClassName[] = L"RemoteGuardTrayClass";
constexpr UINT kTrayIconId = 1001;
constexpr UINT kPollTimerId = 1;
constexpr UINT kPollIntervalMs = 1500;
constexpr UINT WM_TRAYICON = WM_APP + 10;

enum MenuCommandId : UINT {
    IDM_STATUS = 40001,
    IDM_PREVIEW = 40002,
    IDM_OPACITY_25 = 40010,
    IDM_OPACITY_45 = 40011,
    IDM_OPACITY_65 = 40012,
    IDM_OPACITY_85 = 40013,
    IDM_SIZE_SMALL = 40020,
    IDM_SIZE_MEDIUM = 40021,
    IDM_SIZE_LARGE = 40022,
    IDM_SIZE_XLARGE = 40023,
    IDM_EXCLUDE_CAPTURE = 40030,
    IDM_AUTO_START = 40031,
    IDM_DISCONNECT = 40040,
    IDM_DIAGNOSTICS = 40041,
    IDM_EXIT = 40099,
};

}  // namespace

TrayController::TrayController(
    HINSTANCE hInstance,
    OverlayManager& overlay,
    RemoteDetector& detector,
    AppConfig config)
    : hInstance_(hInstance),
      overlay_(overlay),
      detector_(detector),
      config_(config) {}

TrayController::~TrayController() {
    Shutdown();
}

bool TrayController::Initialize() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = TrayController::WndProc;
    wc.hInstance = hInstance_;
    wc.lpszClassName = kTrayClassName;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");
    safeIcon_ = CreateShieldIcon(false);
    alertIcon_ = CreateShieldIcon(true);

    hwnd_ = CreateWindowExW(
        0,
        kTrayClassName,
        L"RemoteGuard",
        WS_OVERLAPPED,
        0,
        0,
        0,
        0,
        nullptr,
        nullptr,
        hInstance_,
        this);
    if (!hwnd_) {
        return false;
    }

    AddOrUpdateTrayIcon(false);
    SetTimer(hwnd_, kPollTimerId, kPollIntervalMs, nullptr);
    PollAndRefresh();
    return true;
}

void TrayController::Shutdown() {
    if (hwnd_) {
        KillTimer(hwnd_, kPollTimerId);
        RemoveTrayIcon();
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (safeIcon_) {
        DestroyIcon(safeIcon_);
        safeIcon_ = nullptr;
    }
    if (alertIcon_) {
        DestroyIcon(alertIcon_);
        alertIcon_ = nullptr;
    }
    UnregisterClassW(kTrayClassName, hInstance_);
}

HICON TrayController::CreateShieldIcon(bool alertMode) {
    Gdiplus::Bitmap bmp(32, 32, PixelFormat32bppPARGB);
    Gdiplus::Graphics g(&bmp);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.Clear(Gdiplus::Color(0, 0, 0, 0));

    Gdiplus::PointF shield[5] = {
        Gdiplus::PointF(16.0f, 2.5f),
        Gdiplus::PointF(28.0f, 6.8f),
        Gdiplus::PointF(25.8f, 20.8f),
        Gdiplus::PointF(16.0f, 29.5f),
        Gdiplus::PointF(6.2f, 20.8f),
    };

    Gdiplus::Color fillColor = alertMode
        ? Gdiplus::Color(255, 214, 38, 48)
        : Gdiplus::Color(255, 24, 152, 98);
    Gdiplus::Color borderColor = alertMode
        ? Gdiplus::Color(255, 255, 196, 196)
        : Gdiplus::Color(255, 195, 255, 224);

    Gdiplus::SolidBrush fillBrush(fillColor);
    Gdiplus::Pen borderPen(borderColor, 2.0f);
    borderPen.SetLineJoin(Gdiplus::LineJoinRound);

    g.FillPolygon(&fillBrush, shield, 5);
    g.DrawPolygon(&borderPen, shield, 5);

    if (alertMode) {
        Gdiplus::SolidBrush whiteBrush(Gdiplus::Color(255, 255, 255, 255));
        g.FillRectangle(&whiteBrush, 14.3f, 8.5f, 3.4f, 10.5f);
        g.FillEllipse(&whiteBrush, 14.1f, 21.0f, 3.8f, 3.8f);
    } else {
        Gdiplus::Pen checkPen(Gdiplus::Color(255, 255, 255, 255), 2.8f);
        checkPen.SetStartCap(Gdiplus::LineCapRound);
        checkPen.SetEndCap(Gdiplus::LineCapRound);
        checkPen.SetLineJoin(Gdiplus::LineJoinRound);
        Gdiplus::PointF check[3] = {
            Gdiplus::PointF(10.5f, 16.0f),
            Gdiplus::PointF(14.6f, 20.2f),
            Gdiplus::PointF(21.8f, 11.8f),
        };
        g.DrawLines(&checkPen, check, 3);
    }

    HICON hIcon = nullptr;
    bmp.GetHICON(&hIcon);
    return hIcon;
}

void TrayController::AddOrUpdateTrayIcon(bool alertMode) {
    if (!hwnd_) return;

    const DetectionSnapshot& snap = detector_.LastSnapshot();
    std::wstring tip;
    if (alertMode && snap.AnyActive()) {
        tip = L"RemoteGuard - ⚠ 正在被远程: " + snap.ActiveProvidersText();
    } else if (previewMode_) {
        tip = L"RemoteGuard - 预览水印中";
    } else {
        tip = L"RemoteGuard - 后台监控中（安全）";
    }
    if (tip.size() >= 127) {
        tip.resize(126);
    }

    if (trayAdded_ && alertMode == lastAlertIcon_ && tip == lastTooltip_) {
        return;
    }

    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_TRAYICON;
    nid.hIcon = alertMode ? alertIcon_ : safeIcon_;
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);

    DWORD msg = trayAdded_ ? NIM_MODIFY : NIM_ADD;
    if (Shell_NotifyIconW(msg, &nid)) {
        if (!trayAdded_) {
            nid.uVersion = NOTIFYICON_VERSION_4;
            Shell_NotifyIconW(NIM_SETVERSION, &nid);
        }
        trayAdded_ = true;
        lastAlertIcon_ = alertMode;
        lastTooltip_ = tip;
    }
}

void TrayController::RemoveTrayIcon() {
    if (!trayAdded_ || !hwnd_) return;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd_;
    nid.uID = kTrayIconId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    trayAdded_ = false;
}

void TrayController::PollAndRefresh() {
    detector_.Poll();
    RefreshOverlay();
}

void TrayController::RefreshOverlay() {
    const DetectionSnapshot& snap = detector_.LastSnapshot();
    bool remoteActive = snap.AnyActive();
    bool shouldShow = remoteActive || previewMode_;

    std::wstring title;
    std::wstring subtitle;
    if (remoteActive) {
        title = L"正在被远程控制";
        subtitle = L"来源：" + snap.ActiveProvidersText() + L"  ·  请注意屏幕隐私";
    } else if (previewMode_) {
        title = L"远控水印预览";
        subtitle = L"来源：ToDesk / 向日葵（示例） · 右键托盘可调整或关闭";
    }

    overlay_.Update(shouldShow, title, subtitle, config_);
    if (shouldShow) {
        overlay_.EnsureTopmost();
    }
    AddOrUpdateTrayIcon(remoteActive);
}

void TrayController::ShowContextMenu() {
    const DetectionSnapshot& snap = detector_.LastSnapshot();
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    std::wstring statusText = snap.AnyActive()
        ? (L"⚠ 正在被远程：" + snap.ActiveProvidersText())
        : L"状态：监控中（未检测到远控）";
    AppendMenuW(menu, MF_STRING | MF_GRAYED, IDM_STATUS, statusText.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    AppendMenuW(menu, MF_STRING | (previewMode_ ? MF_CHECKED : 0), IDM_PREVIEW, L"预览水印效果");

    HMENU opacityMenu = CreatePopupMenu();
    AppendMenuW(opacityMenu, MF_STRING | (config_.opacityPercent == 25 ? MF_CHECKED : 0), IDM_OPACITY_25, L"很淡 (25%)");
    AppendMenuW(opacityMenu, MF_STRING | (config_.opacityPercent == 45 ? MF_CHECKED : 0), IDM_OPACITY_45, L"适中 (45%)");
    AppendMenuW(opacityMenu, MF_STRING | (config_.opacityPercent == 65 ? MF_CHECKED : 0), IDM_OPACITY_65, L"醒目 (65%)");
    AppendMenuW(opacityMenu, MF_STRING | (config_.opacityPercent == 85 ? MF_CHECKED : 0), IDM_OPACITY_85, L"强烈 (85%)");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(opacityMenu), L"水印透明度");

    HMENU sizeMenu = CreatePopupMenu();
    AppendMenuW(sizeMenu, MF_STRING | (config_.size == WatermarkSize::Small ? MF_CHECKED : 0), IDM_SIZE_SMALL, L"小");
    AppendMenuW(sizeMenu, MF_STRING | (config_.size == WatermarkSize::Medium ? MF_CHECKED : 0), IDM_SIZE_MEDIUM, L"中");
    AppendMenuW(sizeMenu, MF_STRING | (config_.size == WatermarkSize::Large ? MF_CHECKED : 0), IDM_SIZE_LARGE, L"大");
    AppendMenuW(sizeMenu, MF_STRING | (config_.size == WatermarkSize::ExtraLarge ? MF_CHECKED : 0), IDM_SIZE_XLARGE, L"特大");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sizeMenu), L"水印大小");

    AppendMenuW(
        menu,
        MF_STRING | (config_.excludeFromCapture ? MF_CHECKED : 0),
        IDM_EXCLUDE_CAPTURE,
        L"仅本机可见（防远控截屏）");
    AppendMenuW(
        menu,
        MF_STRING | (config_.autoStart ? MF_CHECKED : 0),
        IDM_AUTO_START,
        L"开机自动启动");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(
        menu,
        MF_STRING | (snap.AnyActive() ? 0 : MF_GRAYED),
        IDM_DISCONNECT,
        L"一键断开当前远控...");
    AppendMenuW(menu, MF_STRING, IDM_DIAGNOSTICS, L"查看检测诊断");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"退出");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    UINT cmd = TrackPopupMenu(
        menu,
        TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
        pt.x,
        pt.y,
        0,
        hwnd_,
        nullptr);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    DestroyMenu(menu);

    if (cmd != 0) {
        HandleCommand(cmd);
    }
}

void TrayController::HandleCommand(UINT cmdId) {
    switch (cmdId) {
        case IDM_PREVIEW:
            previewMode_ = !previewMode_;
            RefreshOverlay();
            break;
        case IDM_OPACITY_25:
            config_.opacityPercent = 25;
            SaveConfig(config_);
            RefreshOverlay();
            break;
        case IDM_OPACITY_45:
            config_.opacityPercent = 45;
            SaveConfig(config_);
            RefreshOverlay();
            break;
        case IDM_OPACITY_65:
            config_.opacityPercent = 65;
            SaveConfig(config_);
            RefreshOverlay();
            break;
        case IDM_OPACITY_85:
            config_.opacityPercent = 85;
            SaveConfig(config_);
            RefreshOverlay();
            break;
        case IDM_SIZE_SMALL:
            config_.size = WatermarkSize::Small;
            SaveConfig(config_);
            RefreshOverlay();
            break;
        case IDM_SIZE_MEDIUM:
            config_.size = WatermarkSize::Medium;
            SaveConfig(config_);
            RefreshOverlay();
            break;
        case IDM_SIZE_LARGE:
            config_.size = WatermarkSize::Large;
            SaveConfig(config_);
            RefreshOverlay();
            break;
        case IDM_SIZE_XLARGE:
            config_.size = WatermarkSize::ExtraLarge;
            SaveConfig(config_);
            RefreshOverlay();
            break;
        case IDM_EXCLUDE_CAPTURE:
            config_.excludeFromCapture = !config_.excludeFromCapture;
            SaveConfig(config_);
            RefreshOverlay();
            break;
        case IDM_AUTO_START: {
            bool target = !config_.autoStart;
            if (SetAutoStartEnabled(target)) {
                config_.autoStart = target;
            } else {
                MessageBoxW(hwnd_, L"修改开机自启设置失败。", L"RemoteGuard", MB_OK | MB_ICONERROR);
            }
            break;
        }
        case IDM_DISCONNECT:
            if (DisconnectActiveRemoteSessions(hwnd_, detector_.LastSnapshot())) {
                PollAndRefresh();
            }
            break;
        case IDM_DIAGNOSTICS: {
            detector_.Poll();
            std::wstring report = detector_.BuildDiagnosticsReport(
                config_.excludeFromCapture && overlay_.IsExcludeFromCaptureSupported());
            MessageBoxW(hwnd_, report.c_str(), L"RemoteGuard 检测诊断", MB_OK | MB_ICONINFORMATION);
            break;
        }
        case IDM_EXIT:
            PostQuitMessage(0);
            break;
        default:
            break;
    }
}

LRESULT CALLBACK TrayController::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    TrayController* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<TrayController*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<TrayController*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->HandleMessage(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT TrayController::HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    if (taskbarCreatedMsg_ != 0 && msg == taskbarCreatedMsg_) {
        trayAdded_ = false;
        AddOrUpdateTrayIcon(detector_.LastSnapshot().AnyActive());
        return 0;
    }

    switch (msg) {
        case WM_TIMER:
            if (wParam == kPollTimerId) {
                PollAndRefresh();
            }
            return 0;
        case WM_DISPLAYCHANGE:
            overlay_.RefreshMonitors();
            RefreshOverlay();
            return 0;
        case WM_TRAYICON: {
            UINT notifyEvent = LOWORD(lParam);
            if (notifyEvent == WM_RBUTTONUP || notifyEvent == WM_CONTEXTMENU) {
                ShowContextMenu();
            } else if (notifyEvent == WM_LBUTTONDBLCLK) {
                previewMode_ = !previewMode_;
                RefreshOverlay();
            }
            return 0;
        }
        case WM_DESTROY:
            RemoveTrayIcon();
            return 0;
        default:
            return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

}  // namespace rg
