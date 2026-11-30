@echo off
setlocal
cd /d "%~dp0"

if not exist build mkdir build

call "C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
    echo [ERROR] Failed to initialize MSVC x64 environment.
    exit /b 1
)

cl /nologo /utf-8 /EHsc /W4 /std:c++17 /DUNICODE /D_UNICODE /D_WIN32_WINNT=0x0A00 ^
    /Fobuild\ /Fe:build\test_remoteguard.exe ^
    tests\test_logic.cpp src\logic.cpp src\detector.cpp ^
    user32.lib advapi32.lib wtsapi32.lib

if errorlevel 1 (
    echo [ERROR] Test compilation failed.
    exit /b 1
)

build\test_remoteguard.exe
if errorlevel 1 (
    echo [ERROR] Unit tests failed.
    exit /b 1
)
