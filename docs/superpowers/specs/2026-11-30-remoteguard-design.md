# RemoteGuard Design Specification

## Overview
RemoteGuard is a lightweight, single-file x64 native C++ (Win32 + GDI+) Windows utility that monitors incoming remote control sessions and displays a large, translucent, click-through watermark in the top-right corner of every connected display.

## Goals & Constraints
- **Minimal footprint**: Single static-CRT x64 `.exe`, ~2–8 MB RAM, ~0% idle CPU.
- **Zero interference**: Mouse click-through (`WS_EX_TRANSPARENT`), non-activating (`WS_EX_NOACTIVATE`), hidden from taskbar/Alt+Tab (`WS_EX_TOOLWINDOW`), and hidden from remote screen capture (`WDA_EXCLUDEFROMCAPTURE`) by default.
- **Non-admin default operation**: Runs under normal user privileges so HKCU startup works without UAC prompts; elevates via `runas` only on explicit user confirmation to restart remote control services.

## Architecture
- `src/types.h`: Shared config (`AppConfig`), watermark size presets, provider status (`ProviderDetection`), and aggregated `DetectionSnapshot`.
- `src/logic.h/.cpp`: Pure helpers (`DebounceState`, `SunloginLogParser`, path/log filename parsers, window title matcher) isolated for deterministic unit testing.
- `src/config.h/.cpp`: Registry persistence under `HKCU\Software\RemoteGuard` and startup toggle under `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`.
- `src/detector.h/.cpp`: Single-snapshot process/window enumeration + three detectors (ToDesk, 向日葵 AweSun/Sunlogin, Windows RDP) with diagnostic reporting.
- `src/overlay.h/.cpp`: Per-monitor layered top-most watermark windows rendered via `UpdateLayeredWindow` + GDI+ `PixelFormat32bppPARGB` DIBs and cached until state/layout/settings change.
- `src/disconnect.h/.cpp`: Safe session disconnect (direct `WTSDisconnectSession` for RDP; user-confirmed elevated `net stop ... /y & net start ...` for ToDesk / 向日葵 services).
- `src/tray.h/.cpp`: System tray icon, context menu (preview, opacity, size, capture-exclusion toggle, auto-start, disconnect, diagnostics, exit), `WM_DISPLAYCHANGE`, and `TaskbarCreated` recovery.
- `src/main.cpp`: Per-Monitor DPI v2 initialization, single-instance mutex, GDI+ lifetime, `--smoke-test` verification mode, and message loop.

## Multi-Signal Detection Rules
All detectors use `DebounceState(2)`: immediate activation on first positive signal, and 2 consecutive negative polls before clearing.

1. **ToDesk**:
   - Auto-discovers install directory via running `ToDesk.exe` path, `ToDesk_Service` registry `ImagePath`, or standard install paths.
   - Primary signal: checks `Logs\session*.xlog` (excluding `service*.xlog`) for exclusive file lock (`ERROR_SHARING_VIOLATION`) without leaving handles open.
   - Secondary signals: `ToDesk_Session.exe` / `ToDesk_Desktop.exe` process presence or matching controlled window title.
2. **向日葵 (AweSun & SunloginClient)**:
   - Auto-discovers root directory (normalizing trailing `\flutter` / `\agent`), and detects active service (`AweSunService` or `SunloginService`).
   - Primary signal: incrementally tails the newest `log\shell*.log` (64 KB initial lookback, shared read mode) parsing `currentlyControlled=true` / `currentlyControlled=false`.
   - Secondary signals: `SunloginClient_Desktop.exe` process or matching controlled window title. Resets parser if client processes are absent.
3. **Windows RDP**:
   - `GetSystemMetrics(SM_REMOTESESSION)` combined with `WTSQuerySessionInformationW(..., WTSClientProtocolType, ...)` checking `WTS_PROTOCOL_TYPE_RDP`.

## Verification Plan
- Unit tests (`tests/test_logic.cpp`) built and executed via `test.bat` (0 failures).
- Release x64 build via `build.bat` producing `dist\RemoteGuard.exe` with `/W4` clean compilation and `/MT` static CRT.
- `dumpbin /dependents dist\RemoteGuard.exe` confirming only standard Windows system DLLs.
- `--smoke-test` and brief live run checking RAM (`WorkingSet64`) and CPU before clean shutdown.
