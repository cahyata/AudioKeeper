@echo off
setlocal enabledelayedexpansion

set "CONFIG=Release"
if /I "%~1"=="debug" set "CONFIG=Debug"

set "VSWHERE_DIR=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
if not exist "%VSWHERE_DIR%\vswhere.exe" (
    echo [ERROR] vswhere.exe not found. Please install Visual Studio Build Tools with C++ workload.
    exit /b 1
)
set "PATH=%VSWHERE_DIR%;%PATH%"

set "VS_PATH="
for /f "usebackq tokens=*" %%i in (`vswhere.exe -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
    set "VS_PATH=%%i"
)

if "%VS_PATH%"=="" (
    echo [ERROR] Visual Studio C++ Build Tools not found.
    exit /b 1
)

call "%VS_PATH%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
    echo [ERROR] Failed to initialize MSVC x64 environment.
    exit /b 1
)

set "CMAKE_EXE="
where cmake >nul 2>&1
if not errorlevel 1 (
    set "CMAKE_EXE=cmake"
) else (
    for /f "usebackq tokens=*" %%i in (`vswhere.exe -products * -property installationPath`) do (
        if exist "%%i\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" (
            set "CMAKE_EXE=%%i\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
        )
    )
)

if "%CMAKE_EXE%"=="" (
    echo [ERROR] cmake.exe not found on PATH or inside Visual Studio installation.
    exit /b 1
)

set "GENERATOR=NMake Makefiles"
set "NINJA_EXE="
where ninja >nul 2>&1
if not errorlevel 1 (
    set "GENERATOR=Ninja"
) else (
    for %%D in ("%CMAKE_EXE%") do (
        set "CMAKE_DIR=%%~dpD"
    )
    if exist "!CMAKE_DIR!..\Ninja\ninja.exe" (
        set "PATH=!CMAKE_DIR!..\Ninja;!PATH!"
        set "GENERATOR=Ninja"
    )
)

set "BUILD_DIR=%~dp0build\%CONFIG%"
echo [AudioKeeper] Configuring (%CONFIG%, %GENERATOR%)...
"%CMAKE_EXE%" -S "%~dp0." -B "%BUILD_DIR%" -G "%GENERATOR%" -DCMAKE_BUILD_TYPE=%CONFIG%
if !errorlevel! neq 0 exit /b !errorlevel!

echo [AudioKeeper] Building...
"%CMAKE_EXE%" --build "%BUILD_DIR%"
if !errorlevel! neq 0 exit /b !errorlevel!

echo [AudioKeeper] Running unit tests...
for %%D in ("%CMAKE_EXE%") do set "CTEST_EXE=%%~dpDctest.exe"
if not exist "%CTEST_EXE%" set "CTEST_EXE=ctest"
"%CTEST_EXE%" --test-dir "%BUILD_DIR%" --output-on-failure
if !errorlevel! neq 0 exit /b !errorlevel!

if exist "%BUILD_DIR%\AudioKeeper.exe" (
    for %%F in ("%BUILD_DIR%\AudioKeeper.exe") do (
        echo [AudioKeeper] Success: %%~fF ^(%%~zF bytes^)
    )
)

endlocal
exit /b 0
