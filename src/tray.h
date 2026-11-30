#pragma once

#include "detector.h"
#include "overlay.h"
#include "types.h"

#include <windows.h>

namespace rg {

/// Hidden message window, system tray icon, context menu, and polling timer controller.
class TrayController {
public:
    TrayController(HINSTANCE hInstance, OverlayManager& overlay, RemoteDetector& detector, AppConfig config);
    ~TrayController();

    TrayController(const TrayController&) = delete;
    TrayController& operator=(const TrayController&) = delete;

    bool Initialize();
    void Shutdown();

    /// Triggers one poll + overlay refresh immediately.
    void PollAndRefresh();

    HWND WindowHandle() const { return hwnd_; }

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam);

    void AddOrUpdateTrayIcon(bool alertMode);
    void RemoveTrayIcon();
    void ShowContextMenu();
    void HandleCommand(UINT cmdId);
    void RefreshOverlay();

    HICON CreateShieldIcon(bool alertMode);

    HINSTANCE hInstance_ = nullptr;
    OverlayManager& overlay_;
    RemoteDetector& detector_;
    AppConfig config_;

    HWND hwnd_ = nullptr;
    UINT taskbarCreatedMsg_ = 0;
    bool trayAdded_ = false;
    bool previewMode_ = false;
    bool lastAlertIcon_ = false;
    std::wstring lastTooltip_;

    HICON safeIcon_ = nullptr;
    HICON alertIcon_ = nullptr;
};

}  // namespace rg
