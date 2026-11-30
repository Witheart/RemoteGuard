#include "disconnect.h"

#include <windows.h>
#include <shellapi.h>
#include <wtsapi32.h>

#include <string>
#include <vector>

namespace rg {

bool DisconnectActiveRemoteSessions(HWND ownerHwnd, const DetectionSnapshot& snapshot) {
    if (!snapshot.AnyActive()) {
        MessageBoxW(
            ownerHwnd,
            L"当前未检测到正在进行的远程控制会话。",
            L"RemoteGuard",
            MB_OK | MB_ICONINFORMATION);
        return false;
    }

    std::wstring providers = snapshot.ActiveProvidersText();
    std::wstring prompt =
        L"检测到当前正在被以下远程工具控制：\n  " + providers +
        L"\n\n确定要立即断开吗？\n";

    if (snapshot.todesk.active || snapshot.sunlogin.active) {
        prompt += L"（将通过管理员权限重启对应远控服务：立刻踢掉当前连接，同时保留后台待机，不影响下次正常远程。）";
    } else {
        prompt += L"（将立即断开当前 Windows 远程桌面会话。）";
    }

    int choice = MessageBoxW(
        ownerHwnd,
        prompt.c_str(),
        L"确认断开远程控制",
        MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
    if (choice != IDYES) {
        return false;
    }

    bool acted = false;

    if (snapshot.rdp.active) {
        if (WTSDisconnectSession(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION, FALSE)) {
            acted = true;
        }
    }

    std::vector<std::wstring> services;
    if (snapshot.todesk.active && !snapshot.todesk.serviceName.empty()) {
        services.push_back(snapshot.todesk.serviceName);
    }
    if (snapshot.sunlogin.active && !snapshot.sunlogin.serviceName.empty()) {
        services.push_back(snapshot.sunlogin.serviceName);
    }

    if (!services.empty()) {
        std::wstring cmdArgs = L"/c ";
        for (size_t i = 0; i < services.size(); ++i) {
            if (i > 0) {
                cmdArgs += L" & ";
            }
            const std::wstring& svc = services[i];
            cmdArgs += L"(net stop \"" + svc + L"\" /y & net start \"" + svc + L"\")";
        }

        SHELLEXECUTEINFOW sei{};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOCLOSEPROCESS;
        sei.hwnd = ownerHwnd;
        sei.lpVerb = L"runas";
        sei.lpFile = L"cmd.exe";
        sei.lpParameters = cmdArgs.c_str();
        sei.nShow = SW_HIDE;

        if (ShellExecuteExW(&sei)) {
            if (sei.hProcess) {
                WaitForSingleObject(sei.hProcess, 15000);
                CloseHandle(sei.hProcess);
            }
            acted = true;
        } else {
            DWORD err = GetLastError();
            if (err != ERROR_CANCELLED) {
                MessageBoxW(
                    ownerHwnd,
                    L"提权重启远控服务失败，请尝试手动断开。",
                    L"RemoteGuard",
                    MB_OK | MB_ICONERROR);
            }
        }
    }

    return acted;
}

}  // namespace rg
