#include "config.h"
#include "logic.h"

#include <windows.h>
#include <string>

namespace rg {

namespace {

constexpr wchar_t kConfigRegPath[] = L"Software\\RemoteGuard";
constexpr wchar_t kRunRegPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValueName[] = L"RemoteGuard";

DWORD ReadRegDword(HKEY key, const wchar_t* name, DWORD defaultValue) {
    DWORD val = 0;
    DWORD type = 0;
    DWORD size = sizeof(val);
    if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<LPBYTE>(&val), &size) == ERROR_SUCCESS &&
        type == REG_DWORD) {
        return val;
    }
    return defaultValue;
}

void WriteRegDword(HKEY key, const wchar_t* name, DWORD value) {
    RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
}

std::wstring GetCurrentExePath() {
    std::wstring buf(MAX_PATH, L'\0');
    DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    while (len == buf.size() && GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
        buf.resize(buf.size() * 2);
        len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    }
    buf.resize(len);
    return buf;
}

}  // namespace

AppConfig LoadConfig() {
    AppConfig cfg;
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kConfigRegPath, 0, KEY_READ, &key) == ERROR_SUCCESS) {
        cfg.opacityPercent = ClampOpacityPercent(static_cast<int>(ReadRegDword(key, L"OpacityPercent", 45)));
        DWORD rawSize = ReadRegDword(key, L"WatermarkSize", static_cast<DWORD>(WatermarkSize::Large));
        if (rawSize <= static_cast<DWORD>(WatermarkSize::ExtraLarge)) {
            cfg.size = static_cast<WatermarkSize>(rawSize);
        }
        cfg.excludeFromCapture = ReadRegDword(key, L"ExcludeFromCapture", 1) != 0;
        RegCloseKey(key);
    }
    cfg.autoStart = GetAutoStartEnabled();
    return cfg;
}

bool SaveConfig(const AppConfig& cfg) {
    HKEY key = nullptr;
    DWORD disp = 0;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kConfigRegPath, 0, nullptr, 0, KEY_WRITE, nullptr, &key, &disp) !=
        ERROR_SUCCESS) {
        return false;
    }
    WriteRegDword(key, L"OpacityPercent", static_cast<DWORD>(ClampOpacityPercent(cfg.opacityPercent)));
    WriteRegDword(key, L"WatermarkSize", static_cast<DWORD>(cfg.size));
    WriteRegDword(key, L"ExcludeFromCapture", cfg.excludeFromCapture ? 1u : 0u);
    RegCloseKey(key);
    return true;
}

bool GetAutoStartEnabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = 0;
    LONG rc = RegQueryValueExW(key, kRunValueName, nullptr, &type, nullptr, &size);
    RegCloseKey(key);
    return rc == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ) && size > sizeof(wchar_t);
}

bool SetAutoStartEnabled(bool enabled) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) !=
        ERROR_SUCCESS) {
        return false;
    }

    LONG rc = ERROR_SUCCESS;
    if (enabled) {
        std::wstring exe = GetCurrentExePath();
        if (exe.empty()) {
            RegCloseKey(key);
            return false;
        }
        std::wstring cmd = L"\"" + exe + L"\"";
        DWORD bytes = static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t));
        rc = RegSetValueExW(key, kRunValueName, 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()), bytes);
    } else {
        rc = RegDeleteValueW(key, kRunValueName);
        if (rc == ERROR_FILE_NOT_FOUND) {
            rc = ERROR_SUCCESS;
        }
    }

    RegCloseKey(key);
    return rc == ERROR_SUCCESS;
}

bool SyncAutoStartPathIfEnabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunRegPath, 0, KEY_READ, &key) != ERROR_SUCCESS) {
        return false;
    }

    DWORD type = 0;
    DWORD bytes = 0;
    LONG rc = RegQueryValueExW(key, kRunValueName, nullptr, &type, nullptr, &bytes);
    if (rc != ERROR_SUCCESS || bytes <= sizeof(wchar_t) || (type != REG_SZ && type != REG_EXPAND_SZ)) {
        RegCloseKey(key);
        return false;
    }

    std::wstring registeredValue(bytes / sizeof(wchar_t), L'\0');
    rc = RegQueryValueExW(
        key,
        kRunValueName,
        nullptr,
        &type,
        reinterpret_cast<LPBYTE>(registeredValue.data()),
        &bytes);
    RegCloseKey(key);
    if (rc != ERROR_SUCCESS) {
        return false;
    }

    while (!registeredValue.empty() && registeredValue.back() == L'\0') {
        registeredValue.pop_back();
    }

    if (!NeedsAutoStartPathUpdate(registeredValue, GetCurrentExePath())) {
        return false;
    }
    return SetAutoStartEnabled(true);
}

}  // namespace rg
