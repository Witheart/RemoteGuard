@echo off
setlocal
cd /d "%~dp0"

if not exist build mkdir build
if not exist dist mkdir dist

call "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
    echo [ERROR] Failed to initialize MSVC x64 environment.
    exit /b 1
)

cl /nologo /utf-8 /O2 /MT /W4 /EHsc /std:c++17 /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 ^
    /Fobuild\ /Fe:dist\RemoteGuard.exe ^
    src\main.cpp src\logic.cpp src\config.cpp src\detector.cpp src\overlay.cpp src\disconnect.cpp src\tray.cpp ^
    /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib gdiplus.lib shell32.lib advapi32.lib wtsapi32.lib shcore.lib

if errorlevel 1 (
    echo [ERROR] Build failed.
    exit /b 1
)

echo [OK] Built dist\RemoteGuard.exe
