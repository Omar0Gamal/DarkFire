@echo off
setlocal enabledelayedexpansion

pushd "%~dp0.."
set ROOT_DIR=%CD%

set PREMAKE_EXE="%ROOT_DIR%\ThirdParty\Premake\Windows\premake5.exe"
if not exist %PREMAKE_EXE% (
    echo [ERROR] Premake binary not found at %PREMAKE_EXE%!
    popd
    exit /b 1
)

where git >nul 2>nul
if %ERRORLEVEL% equ 0 (
    echo [DarkFire] Verifying and updating git submodules...
    git submodule update --init --recursive
)

set VSWHERE="%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist %VSWHERE% (
    echo [ERROR] vswhere.exe not found at %VSWHERE%
    popd
    exit /b 1
)

for /f "usebackq tokens=*" %%i in (`%VSWHERE% -latest -property installationVersion`) do (
    set VS_VERSION=%%i
)

echo [DarkFire] Detected Visual Studio Version: %VS_VERSION%

set PREMAKE_ACTION=vs2022
for /f "tokens=1 delims=." %%a in ("%VS_VERSION%") do (
    if %%a geq 18 (
        set PREMAKE_ACTION=vs2026
    ) else (
        set PREMAKE_ACTION=vs2022
    )
)

rem DirectXTK/DirectXTex CompileShaders.cmd needs fxc.exe. Outside a VS Developer prompt the
rem Windows SDK is not on PATH, so point it at the newest installed Windows 10/11 SDK.
if not defined WindowsSdkVerBinPath (
    set "KITS_BIN=%ProgramFiles(x86)%\Windows Kits\10\bin"
    for /f "delims=" %%v in ('dir /b /ad /on "!KITS_BIN!\10.*" 2^>nul') do (
        if exist "!KITS_BIN!\%%v\x64\fxc.exe" set "WindowsSdkVerBinPath=!KITS_BIN!\%%v\"
    )
)

if not exist "%ROOT_DIR%\ThirdParty\DirectXTex\DirectXTex\Shaders\Compiled\BC7Encode_EncodeBlockCS.inc" (
    echo [DarkFire] Compiling DirectXTex shaders...
    pushd "%ROOT_DIR%\ThirdParty\DirectXTex\DirectXTex\Shaders"
    set CompileShadersOutput=%ROOT_DIR%\ThirdParty\DirectXTex\DirectXTex\Shaders\Compiled
    call .\CompileShaders.cmd
    popd
)
if not exist "%ROOT_DIR%\ThirdParty\DirectXTex\DirectXTex\Shaders\Compiled\BC7Encode_EncodeBlockCS.inc" (
    echo [ERROR] DirectXTex shader compilation failed. Install the Windows 10/11 SDK ^(fxc.exe^) or run from a VS Developer Command Prompt.
    popd
    exit /b 1
)

if not exist "%ROOT_DIR%\ThirdParty\DirectXTK\Src\Shaders\Compiled\SpriteEffect_SpriteVertexShader.inc" (
    echo [DarkFire] Compiling DirectXTK shaders...
    pushd "%ROOT_DIR%\ThirdParty\DirectXTK\Src\Shaders"
    set CompileShadersOutput=%ROOT_DIR%\ThirdParty\DirectXTK\Src\Shaders\Compiled
    call .\CompileShaders.cmd
    popd
)
if not exist "%ROOT_DIR%\ThirdParty\DirectXTK\Src\Shaders\Compiled\SpriteEffect_SpriteVertexShader.inc" (
    echo [ERROR] DirectXTK shader compilation failed. Install the Windows 10/11 SDK ^(fxc.exe^) or run from a VS Developer Command Prompt.
    popd
    exit /b 1
)

echo [DarkFire] Running Premake with action: %PREMAKE_ACTION%
%PREMAKE_EXE% --file="%ROOT_DIR%\premake5.lua" %PREMAKE_ACTION%

if %ERRORLEVEL% neq 0 (
    echo [ERROR] Premake generation failed!
    popd
    exit /b %ERRORLEVEL%
)

echo [DarkFire] Setup completed successfully!
popd
exit /b 0
