#pragma once

#include "types.h"

#include <windows.h>

namespace rg {

/// Prompts the user for confirmation and disconnects active remote control sessions safely.
bool DisconnectActiveRemoteSessions(HWND ownerHwnd, const DetectionSnapshot& snapshot);

}  // namespace rg
