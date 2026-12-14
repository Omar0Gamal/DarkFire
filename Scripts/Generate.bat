@echo off
setlocal enabledelayedexpansion

pushd "%~dp0.."
set ROOT_DIR=%CD%

set PREMAKE_EXE="%ROOT_DIR%\ThirdParty\Premake\Windows\premake5.exe"
if not exist %PREMAKE_EXE% (
    echo [ERROR] premake5.exe not found at %PREMAKE_EXE%!
    popd
    exit /b 1
)

set VSWHERE="%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist %VSWHERE% (
    echo [ERROR] vswhere.exe not found at %VSWHERE%
    popd
    exit /b 1
)

for /f "usebackq tokens=*" %%i in (`%VSWHERE% -all -property installationVersion`) do (
    set VS_VERSION=%%i
)

set PREMAKE_ACTION=vs2022
for /f "tokens=1 delims=." %%a in ("%VS_VERSION%") do (
    if %%a geq 18 (
        set PREMAKE_ACTION=vs2026
    ) else (
        set PREMAKE_ACTION=vs2022
    )
)

echo [DarkFire] Regenerating solution using %PREMAKE_ACTION%...
%PREMAKE_EXE% --file="%ROOT_DIR%\premake5.lua" %PREMAKE_ACTION%

set PREMAKE_RESULT=%ERRORLEVEL%
if %PREMAKE_RESULT% neq 0 (
    echo [ERROR] Premake generation failed with exit code %PREMAKE_RESULT%!
) else (
    echo [DarkFire] Solution generated successfully.
)

popd
exit /b %PREMAKE_RESULT%
