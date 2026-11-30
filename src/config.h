#pragma once

#include "types.h"

namespace rg {

/// Loads saved user preferences from HKCU\Software\RemoteGuard and current startup state.
AppConfig LoadConfig();

/// Persists display and privacy settings to HKCU\Software\RemoteGuard.
bool SaveConfig(const AppConfig& cfg);

/// Returns true if HKCU\...\Run contains RemoteGuard pointing to an executable.
bool GetAutoStartEnabled();

/// Enables or disables automatic launch at Windows user logon via HKCU\...\Run.
bool SetAutoStartEnabled(bool enabled);

/// If auto-start is already enabled, updates HKCU\...\Run when the executable path changed.
bool SyncAutoStartPathIfEnabled();

}  // namespace rg
