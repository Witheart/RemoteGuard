#include "config.h"
#include "detector.h"
#include "overlay.h"
#include "tray.h"

#include <windows.h>
#include <shellapi.h>
#include <objidl.h>
#include <gdiplus.h>

#include <cstring>

namespace {

bool HasCommandLineFlag(const wchar_t* flag) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return false;
    bool found = false;
    for (int i = 1; i < argc; ++i) {
        if (_wcsicmp(argv[i], flag) == 0) {
            found = true;
            break;
        }
    }
    LocalFree(argv);
    return found;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    const bool smokeTest = HasCommandLineFlag(L"--smoke-test");

    HANDLE singleMutex = nullptr;
    if (!smokeTest) {
        singleMutex = CreateMutexW(nullptr, TRUE, L"Local\\RemoteGuard_SingleInstance_Mutex");
        if (!singleMutex || GetLastError() == ERROR_ALREADY_EXISTS) {
            if (singleMutex) {
                CloseHandle(singleMutex);
            }
            return 0;
        }
    }

    Gdiplus::GdiplusStartupInput gdiplusInput{};
    ULONG_PTR gdiplusToken = 0;
    if (Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusInput, nullptr) != Gdiplus::Ok) {
        if (singleMutex) CloseHandle(singleMutex);
        return 1;
    }

    {
        rg::AppConfig cfg = rg::LoadConfig();
        if (!smokeTest && cfg.autoStart) {
            rg::SyncAutoStartPathIfEnabled();
        }
        rg::RemoteDetector detector;
        rg::OverlayManager overlay(hInstance);

        if (!overlay.Initialize()) {
            Gdiplus::GdiplusShutdown(gdiplusToken);
            if (singleMutex) CloseHandle(singleMutex);
            return 2;
        }

        if (smokeTest) {
            rg::DetectionSnapshot snap = detector.Poll();
            overlay.Update(
                true,
                L"远控水印预览",
                L"来源：ToDesk / 向日葵（冒烟测试）",
                cfg);
            overlay.EnsureTopmost();
            Sleep(400);
            overlay.Update(false, L"", L"", cfg);
            bool ok = !snap.todesk.installDir.empty() && !snap.sunlogin.installDir.empty();
            overlay.Shutdown();
            Gdiplus::GdiplusShutdown(gdiplusToken);
            return ok ? 0 : 3;
        }

        rg::TrayController tray(hInstance, overlay, detector, cfg);
        if (!tray.Initialize()) {
            overlay.Shutdown();
            Gdiplus::GdiplusShutdown(gdiplusToken);
            if (singleMutex) CloseHandle(singleMutex);
            return 4;
        }

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        tray.Shutdown();
        overlay.Shutdown();
    }

    Gdiplus::GdiplusShutdown(gdiplusToken);
    if (singleMutex) {
        CloseHandle(singleMutex);
    }
    return 0;
}
