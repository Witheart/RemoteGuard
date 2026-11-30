#include "detector.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <tlhelp32.h>
#include <wtsapi32.h>

#include <algorithm>
#include <cwctype>
#include <tuple>
#include <vector>

#ifndef WTS_PROTOCOL_TYPE_RDP
#define WTS_PROTOCOL_TYPE_RDP 2
#endif

namespace rg {

namespace {

std::wstring ToLowerCopy(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });
    return s;
}

bool DirectoryExists(const std::wstring& path) {
    if (path.empty()) return false;
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

std::wstring QueryProcessFullPath(uint32_t pid) {
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) {
        return L"";
    }
    std::wstring buf(MAX_PATH, L'\0');
    DWORD size = static_cast<DWORD>(buf.size());
    if (!QueryFullProcessImageNameW(hProc, 0, buf.data(), &size)) {
        if (GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
            buf.resize(4096);
            size = static_cast<DWORD>(buf.size());
            if (!QueryFullProcessImageNameW(hProc, 0, buf.data(), &size)) {
                CloseHandle(hProc);
                return L"";
            }
        } else {
            CloseHandle(hProc);
            return L"";
        }
    }
    CloseHandle(hProc);
    buf.resize(size);
    return buf;
}

std::wstring ReadServiceImagePath(const wchar_t* serviceName) {
    std::wstring subkey = L"SYSTEM\\CurrentControlSet\\Services\\";
    subkey += serviceName;
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, subkey.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return L"";
    }
    DWORD type = 0;
    DWORD bytes = 0;
    LONG rc = RegQueryValueExW(key, L"ImagePath", nullptr, &type, nullptr, &bytes);
    if (rc != ERROR_SUCCESS || bytes == 0 || (type != REG_SZ && type != REG_EXPAND_SZ)) {
        RegCloseKey(key);
        return L"";
    }
    std::wstring raw(bytes / sizeof(wchar_t), L'\0');
    rc = RegQueryValueExW(key, L"ImagePath", nullptr, &type, reinterpret_cast<LPBYTE>(raw.data()), &bytes);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS) {
        return L"";
    }
    while (!raw.empty() && raw.back() == L'\0') {
        raw.pop_back();
    }
    if (type == REG_EXPAND_SZ) {
        std::wstring expanded(4096, L'\0');
        DWORD n = ExpandEnvironmentStringsW(raw.c_str(), expanded.data(), static_cast<DWORD>(expanded.size()));
        if (n > 0 && n <= expanded.size()) {
            expanded.resize(n - 1);
            return expanded;
        }
    }
    return raw;
}

bool IsServiceRunning(const wchar_t* serviceName) {
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm) return false;
    SC_HANDLE svc = OpenServiceW(scm, serviceName, SERVICE_QUERY_STATUS);
    if (!svc) {
        CloseServiceHandle(scm);
        return false;
    }
    SERVICE_STATUS status{};
    bool running = QueryServiceStatus(svc, &status) && status.dwCurrentState == SERVICE_RUNNING;
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return running;
}

struct EnumWinContext {
    const std::vector<uint32_t>* targetPids = nullptr;
    std::vector<std::tuple<uint32_t, std::wstring, std::wstring>> results;
};

BOOL CALLBACK EnumVisibleWindowsProc(HWND hwnd, LPARAM lParam) {
    if (!IsWindowVisible(hwnd)) {
        return TRUE;
    }
    auto* ctx = reinterpret_cast<EnumWinContext*>(lParam);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (std::find(ctx->targetPids->begin(), ctx->targetPids->end(), static_cast<uint32_t>(pid)) ==
        ctx->targetPids->end()) {
        return TRUE;
    }

    wchar_t titleBuf[512]{};
    wchar_t classBuf[256]{};
    GetWindowTextW(hwnd, titleBuf, static_cast<int>(std::size(titleBuf)));
    GetClassNameW(hwnd, classBuf, static_cast<int>(std::size(classBuf)));
    ctx->results.emplace_back(static_cast<uint32_t>(pid), std::wstring(titleBuf), std::wstring(classBuf));
    return TRUE;
}

std::wstring FindNewestSunloginLog(const std::wstring& logDir) {
    std::wstring pattern = logDir + L"\\shell*.log";
    WIN32_FIND_DATAW fd{};
    HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
    if (hFind == INVALID_HANDLE_VALUE) {
        return L"";
    }

    std::wstring bestPath;
    FILETIME bestWriteTime{};
    bool hasBest = false;

    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            continue;
        }
        uint64_t fileSize = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
        if (fileSize == 0) {
            continue;
        }
        if (!hasBest || CompareFileTime(&fd.ftLastWriteTime, &bestWriteTime) > 0) {
            hasBest = true;
            bestWriteTime = fd.ftLastWriteTime;
            bestPath = logDir + L"\\" + fd.cFileName;
        }
    } while (FindNextFileW(hFind, &fd));

    FindClose(hFind);
    return bestPath;
}

std::string ReadFileTailOrDelta(const std::wstring& path, uint64_t& offset, bool isNewFile) {
    HANDLE hFile = CreateFileW(
        path.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        return "";
    }

    LARGE_INTEGER liSize{};
    if (!GetFileSizeEx(hFile, &liSize) || liSize.QuadPart <= 0) {
        offset = 0;
        CloseHandle(hFile);
        return "";
    }

    uint64_t fileSize = static_cast<uint64_t>(liSize.QuadPart);
    constexpr uint64_t kMaxInitialLookback = 65536;
    if (isNewFile) {
        offset = (fileSize > kMaxInitialLookback) ? (fileSize - kMaxInitialLookback) : 0;
    } else if (fileSize < offset) {
        // Log file truncated or rotated in place.
        offset = 0;
    }

    if (fileSize == offset) {
        CloseHandle(hFile);
        return "";
    }

    LARGE_INTEGER seekPos{};
    seekPos.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(hFile, seekPos, nullptr, FILE_BEGIN)) {
        CloseHandle(hFile);
        return "";
    }

    uint64_t toRead64 = fileSize - offset;
    constexpr uint64_t kMaxChunkBytes = 262144;
    if (toRead64 > kMaxChunkBytes) {
        // Skip very old backlog if a huge burst occurred.
        seekPos.QuadPart = static_cast<LONGLONG>(fileSize - kMaxChunkBytes);
        SetFilePointerEx(hFile, seekPos, nullptr, FILE_BEGIN);
        toRead64 = kMaxChunkBytes;
    }

    std::string data(static_cast<size_t>(toRead64), '\0');
    DWORD bytesRead = 0;
    if (!ReadFile(hFile, data.data(), static_cast<DWORD>(toRead64), &bytesRead, nullptr)) {
        CloseHandle(hFile);
        return "";
    }
    CloseHandle(hFile);

    data.resize(bytesRead);
    offset = fileSize;
    return data;
}

}  // namespace

bool IsFileLockedByAnotherProcess(const std::wstring& path) {
    HANDLE hFile = CreateFileW(
        path.c_str(),
        GENERIC_READ,
        0,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL,
        nullptr);
    if (hFile != INVALID_HANDLE_VALUE) {
        CloseHandle(hFile);
        return false;
    }
    DWORD err = GetLastError();
    return err == ERROR_SHARING_VIOLATION;
}

RemoteDetector::RemoteDetector() {
    lastSnapshot_.todesk.name = L"ToDesk";
    lastSnapshot_.todesk.serviceName = L"ToDesk_Service";
    lastSnapshot_.sunlogin.name = L"向日葵";
    lastSnapshot_.sunlogin.serviceName = L"AweSunService";
    lastSnapshot_.rdp.name = L"Windows RDP";
}

DetectionSnapshot RemoteDetector::Poll() {
    std::vector<ProcessEntry> procs;
    std::vector<uint32_t> remotePids;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe{};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) {
            do {
                std::wstring lowerName = ToLowerCopy(pe.szExeFile);
                if (lowerName.find(L"todesk") != std::wstring::npos ||
                    lowerName.find(L"awesun") != std::wstring::npos ||
                    lowerName.find(L"sunlogin") != std::wstring::npos) {
                    ProcessEntry entry;
                    entry.pid = pe.th32ProcessID;
                    entry.exeNameLower = lowerName;
                    entry.fullPath = QueryProcessFullPath(entry.pid);
                    procs.push_back(entry);
                    remotePids.push_back(entry.pid);
                }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }

    std::vector<WindowEntry> windows;
    std::vector<std::wstring> diagWindows;
    if (!remotePids.empty()) {
        EnumWinContext ctx{&remotePids, {}};
        EnumWindows(EnumVisibleWindowsProc, reinterpret_cast<LPARAM>(&ctx));
        for (const auto& item : ctx.results) {
            WindowEntry we;
            we.pid = std::get<0>(item);
            we.title = std::get<1>(item);
            we.className = std::get<2>(item);
            windows.push_back(we);
            if (!we.title.empty() || !we.className.empty()) {
                diagWindows.push_back(
                    L"PID=" + std::to_wstring(we.pid) +
                    L" [" + we.className + L"] \"" + we.title + L"\"");
            }
        }
    }

    DetectionSnapshot snapshot;
    snapshot.visibleRemoteWindows = std::move(diagWindows);
    PollToDesk(procs, windows, snapshot.todesk);
    PollSunlogin(procs, windows, snapshot.sunlogin);
    PollRdp(snapshot.rdp);

    lastSnapshot_ = snapshot;
    return snapshot;
}

void RemoteDetector::PollToDesk(
    const std::vector<ProcessEntry>& procs,
    const std::vector<WindowEntry>& windows,
    ProviderDetection& out) {
    out.name = L"ToDesk";
    out.serviceName = L"ToDesk_Service";

    std::vector<uint32_t> todeskPids;
    bool hasSessionProc = false;
    std::wstring discoveredDir;

    for (const auto& p : procs) {
        if (p.exeNameLower.find(L"todesk") == std::wstring::npos) {
            continue;
        }
        todeskPids.push_back(p.pid);
        if (p.exeNameLower == L"todesk_session.exe" || p.exeNameLower == L"todesk_desktop.exe") {
            hasSessionProc = true;
        }
        if (discoveredDir.empty() && !p.fullPath.empty()) {
            std::wstring candidate = ExtractExeDirectoryFromImagePath(p.fullPath);
            if (DirectoryExists(candidate + L"\\Logs")) {
                discoveredDir = candidate;
            }
        }
    }

    if (discoveredDir.empty()) {
        std::wstring regPath = ReadServiceImagePath(L"ToDesk_Service");
        std::wstring candidate = ExtractExeDirectoryFromImagePath(regPath);
        if (DirectoryExists(candidate)) {
            discoveredDir = candidate;
        }
    }

    if (discoveredDir.empty()) {
        const wchar_t* fallbacks[] = {
            L"C:\\software\\todesk",
            L"C:\\Program Files\\ToDesk",
            L"C:\\Program Files (x86)\\ToDesk",
        };
        for (const wchar_t* fb : fallbacks) {
            if (DirectoryExists(fb)) {
                discoveredDir = fb;
                break;
            }
        }
    }

    out.installDir = discoveredDir;

    bool rawActive = false;
    std::wstring detail;

    if (todeskPids.empty()) {
        detail = L"未运行 ToDesk 进程";
    } else if (hasSessionProc) {
        rawActive = true;
        detail = L"检测到 ToDesk 会话子进程";
    }

    if (!rawActive && !todeskPids.empty() && !discoveredDir.empty()) {
        std::wstring logsDir = discoveredDir + L"\\Logs";
        std::wstring pattern = logsDir + L"\\session*.xlog";
        WIN32_FIND_DATAW fd{};
        HANDLE hFind = FindFirstFileW(pattern.c_str(), &fd);
        if (hFind != INVALID_HANDLE_VALUE) {
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                    continue;
                }
                if (!IsToDeskSessionLogFilename(fd.cFileName)) {
                    continue;
                }
                std::wstring fullLogPath = logsDir + L"\\" + fd.cFileName;
                if (IsFileLockedByAnotherProcess(fullLogPath)) {
                    rawActive = true;
                    detail = std::wstring(L"会话日志已锁定 (") + fd.cFileName + L")";
                    break;
                }
            } while (FindNextFileW(hFind, &fd));
            FindClose(hFind);
        }
        if (detail.empty()) {
            detail = L"Logs\\session*.xlog 均未锁定（待机）";
        }
    }

    if (!rawActive && !todeskPids.empty()) {
        for (const auto& w : windows) {
            if (std::find(todeskPids.begin(), todeskPids.end(), w.pid) != todeskPids.end() &&
                IsRemoteControlWindowTitle(w.title)) {
                rawActive = true;
                detail = L"检测到 ToDesk 被控提示窗口: " + w.title;
                break;
            }
        }
    }

    out.rawActive = rawActive;
    out.active = todeskDebounce_.Update(rawActive);
    out.signalDetail = detail.empty() ? L"未检测到 ToDesk 安装目录" : detail;
}

void RemoteDetector::PollSunlogin(
    const std::vector<ProcessEntry>& procs,
    const std::vector<WindowEntry>& windows,
    ProviderDetection& out) {
    out.name = L"向日葵";

    if (IsServiceRunning(L"SunloginService")) {
        out.serviceName = L"SunloginService";
    } else {
        out.serviceName = L"AweSunService";
    }

    std::vector<uint32_t> sunloginPids;
    bool hasDesktopProc = false;
    std::wstring discoveredDir;

    for (const auto& p : procs) {
        if (p.exeNameLower.find(L"awesun") == std::wstring::npos &&
            p.exeNameLower.find(L"sunlogin") == std::wstring::npos) {
            continue;
        }
        sunloginPids.push_back(p.pid);
        if (p.exeNameLower == L"sunloginclient_desktop.exe") {
            hasDesktopProc = true;
        }
        if (discoveredDir.empty() && !p.fullPath.empty()) {
            std::wstring exeDir = ExtractExeDirectoryFromImagePath(p.fullPath);
            std::wstring rootDir = NormalizeSunloginRootDir(exeDir);
            if (DirectoryExists(rootDir + L"\\log")) {
                discoveredDir = rootDir;
            }
        }
    }

    if (discoveredDir.empty()) {
        const wchar_t* services[] = {L"AweSunService", L"SunloginService"};
        for (const wchar_t* svc : services) {
            std::wstring regPath = ReadServiceImagePath(svc);
            std::wstring rootDir = NormalizeSunloginRootDir(ExtractExeDirectoryFromImagePath(regPath));
            if (DirectoryExists(rootDir)) {
                discoveredDir = rootDir;
                break;
            }
        }
    }

    if (discoveredDir.empty()) {
        const wchar_t* fallbacks[] = {
            L"C:\\software\\Oray\\AweSun",
            L"C:\\Program Files\\Oray\\SunLogin\\SunloginClient",
            L"C:\\Program Files (x86)\\Oray\\SunLogin\\SunloginClient",
        };
        for (const wchar_t* fb : fallbacks) {
            if (DirectoryExists(fb)) {
                discoveredDir = fb;
                break;
            }
        }
    }

    out.installDir = discoveredDir;

    bool rawActive = false;
    std::wstring detail;

    if (sunloginPids.empty()) {
        trackedSunloginLogPath_.clear();
        trackedSunloginOffset_ = 0;
        sunloginParser_.Reset();
        detail = L"未运行向日葵进程";
    } else {
        if (!discoveredDir.empty()) {
            std::wstring logDir = discoveredDir + L"\\log";
            std::wstring newestLog = FindNewestSunloginLog(logDir);
            if (!newestLog.empty()) {
                bool isNewFile = (newestLog != trackedSunloginLogPath_);
                if (isNewFile) {
                    trackedSunloginLogPath_ = newestLog;
                    trackedSunloginOffset_ = 0;
                    sunloginParser_.Reset();
                }
                std::string chunk = ReadFileTailOrDelta(trackedSunloginLogPath_, trackedSunloginOffset_, isNewFile);
                if (!chunk.empty()) {
                    sunloginParser_.FeedChunk(chunk);
                }
            }
        }

        if (sunloginParser_.IsControlled()) {
            rawActive = true;
            detail = L"shell 日志标记 currentlyControlled=true";
        } else if (hasDesktopProc) {
            rawActive = true;
            detail = L"检测到 SunloginClient_Desktop.exe 会话进程";
        } else {
            for (const auto& w : windows) {
                if (std::find(sunloginPids.begin(), sunloginPids.end(), w.pid) != sunloginPids.end() &&
                    IsRemoteControlWindowTitle(w.title)) {
                    rawActive = true;
                    detail = L"检测到向日葵被控提示窗口: " + w.title;
                    break;
                }
            }
        }

        if (detail.empty()) {
            detail = trackedSunloginLogPath_.empty()
                         ? L"未找到向日葵 shell*.log（待机）"
                         : L"shell 日志状态为未控（待机）";
        }
    }

    out.rawActive = rawActive;
    out.active = sunloginDebounce_.Update(rawActive);
    out.signalDetail = detail;
}

void RemoteDetector::PollRdp(ProviderDetection& out) {
    out.name = L"Windows RDP";
    out.serviceName.clear();
    out.installDir = L"Windows 系统原生";

    bool isRemoteSession = GetSystemMetrics(SM_REMOTESESSION) != 0;
    bool isRdpProtocol = false;

    USHORT* protoPtr = nullptr;
    DWORD bytes = 0;
    if (WTSQuerySessionInformationW(
            WTS_CURRENT_SERVER_HANDLE,
            WTS_CURRENT_SESSION,
            WTSClientProtocolType,
            reinterpret_cast<LPWSTR*>(&protoPtr),
            &bytes)) {
        if (protoPtr && bytes >= sizeof(USHORT)) {
            isRdpProtocol = (*protoPtr == WTS_PROTOCOL_TYPE_RDP);
        }
        if (protoPtr) {
            WTSFreeMemory(protoPtr);
        }
    }

    bool rawActive = isRemoteSession && isRdpProtocol;
    out.rawActive = rawActive;
    out.active = rdpDebounce_.Update(rawActive);
    out.signalDetail = rawActive ? L"当前会话为 RDP 远程桌面连接" : L"本地控制台会话（非 RDP）";
}

std::wstring RemoteDetector::BuildDiagnosticsReport(bool excludeFromCaptureSupported) const {
    std::wstring report;
    auto appendProvider = [&](const ProviderDetection& p) {
        report += L"[" + p.name + L"] 状态: " + (p.active ? L"★ 被控中" : L"安全/待机") + L"\n";
        if (!p.installDir.empty()) {
            report += L"  目录: " + p.installDir + L"\n";
        }
        report += L"  信号: " + p.signalDetail + L"\n";
        if (!p.serviceName.empty()) {
            report += L"  服务: " + p.serviceName + L"\n";
        }
        report += L"\n";
    };

    appendProvider(lastSnapshot_.todesk);
    appendProvider(lastSnapshot_.sunlogin);
    appendProvider(lastSnapshot_.rdp);

    report += L"[防远控截屏隐藏 (WDA_EXCLUDEFROMCAPTURE)]\n  ";
    report += excludeFromCaptureSupported ? L"已启用并受系统支持\n\n" : L"当前关闭或系统不支持\n\n";

    report += L"[可见的远控相关窗口]\n";
    if (lastSnapshot_.visibleRemoteWindows.empty()) {
        report += L"  （无可见顶层窗口）";
    } else {
        for (const auto& line : lastSnapshot_.visibleRemoteWindows) {
            report += L"  " + line + L"\n";
        }
    }
    return report;
}

}  // namespace rg
