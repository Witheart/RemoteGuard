#pragma once

#include "types.h"

#include <windows.h>

#include <string>
#include <vector>

namespace rg {

/// Manages per-monitor, click-through, capture-excluded top-right watermark windows.
class OverlayManager {
public:
    explicit OverlayManager(HINSTANCE hInstance);
    ~OverlayManager();

    OverlayManager(const OverlayManager&) = delete;
    OverlayManager& operator=(const OverlayManager&) = delete;

    bool Initialize();
    void Shutdown();

    /// Recreates per-monitor windows when display topology changes (WM_DISPLAYCHANGE).
    void RefreshMonitors();

    /// Updates watermark visibility, text, and style; only repaints when state changes.
    void Update(
        bool visible,
        const std::wstring& title,
        const std::wstring& subtitle,
        const AppConfig& config);

    /// Gently re-asserts HWND_TOPMOST while visible so fullscreen/topmost apps don't bury it.
    void EnsureTopmost();

    bool IsExcludeFromCaptureSupported() const { return affinitySupported_; }

private:
    struct MonitorWindow {
        HMONITOR hMonitor = nullptr;
        HWND hwnd = nullptr;
        RECT workArea{};
        UINT dpi = 96;
        bool affinityApplied = false;
    };

    bool RegisterWindowClass();
    void DestroyWindows();
    void CreateWindowsForMonitors();
    void RenderWindow(MonitorWindow& mw, const std::wstring& title, const std::wstring& subtitle, const AppConfig& config);
    void ApplyDisplayAffinity(MonitorWindow& mw, bool excludeFromCapture);

    static BOOL CALLBACK EnumMonitorsProc(HMONITOR hMonitor, HDC hdcMonitor, LPRECT lprcMonitor, LPARAM dwData);
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    HINSTANCE hInstance_ = nullptr;
    ATOM classAtom_ = 0;
    std::vector<MonitorWindow> windows_;

    bool lastVisible_ = false;
    std::wstring lastTitle_;
    std::wstring lastSubtitle_;
    int lastOpacity_ = -1;
    WatermarkSize lastSize_ = WatermarkSize::Large;
    bool lastExcludeFromCapture_ = true;
    bool affinitySupported_ = true;
};

}  // namespace rg
