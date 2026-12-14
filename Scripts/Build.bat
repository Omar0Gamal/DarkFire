@echo off
setlocal enabledelayedexpansion

pushd "%~dp0.."
set ROOT_DIR=%CD%

set CONFIG=%~1
if "%CONFIG%"=="" set CONFIG=Debug

set "TARGET_LIST="
if not "%~1"=="" shift
:collect_targets
if "%~1"=="" goto :targets_done
set "T=%~1"
if /I "%T%"=="dfcook" set "T=Tools\dfcook"
if /I "%T%"=="dfnew" set "T=Tools\dfnew"
if /I "%T%"=="Player" set "T=Runtime\Player"
if /I "%T%"=="DarkFire" set "T=Engine\DarkFire"
if /I "%T%"=="GraphicsTest3D" set "T=Templates\GraphicsTest3D"
if /I "%T%"=="Playground3D" set "T=Templates\Playground3D"
if /I "%T%"=="Empty3D" set "T=Templates\Empty3D"
if "!TARGET_LIST!"=="" (
    set "TARGET_LIST=!T!"
) else (
    set "TARGET_LIST=!TARGET_LIST!;!T!"
)
shift
goto :collect_targets
:targets_done

set TARGET_ARG=
if not "!TARGET_LIST!"=="" set TARGET_ARG="/t:!TARGET_LIST!"

set NR_ARG=/nr:true
if /I "%DF_MSBUILD_NR%"=="false" set NR_ARG=/nr:false

set VSWHERE="%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist %VSWHERE% (
    echo [ERROR] vswhere.exe not found at %VSWHERE%
    popd
    exit /b 1
)

for /f "usebackq tokens=*" %%i in (`%VSWHERE% -all -find MSBuild\**\Bin\MSBuild.exe`) do (
    set MSBUILD=%%i
)

if not exist "!MSBUILD!" (
    echo [ERROR] MSBuild.exe not found!
    popd
    exit /b 1
)

set SLN_FILE="%ROOT_DIR%\DarkFire.slnx"
if not exist %SLN_FILE% set SLN_FILE="%ROOT_DIR%\DarkFire.sln"

echo [DarkFire] Building !SLN_FILE! (%CONFIG% ^| x64)...
if not "!TARGET_LIST!"=="" echo [DarkFire] Target Project(s): !TARGET_LIST!
"!MSBUILD!" !SLN_FILE! /p:Configuration=%CONFIG% /p:Platform=x64 /m %NR_ARG% /v:m %TARGET_ARG%

set BUILD_RESULT=%ERRORLEVEL%
if %BUILD_RESULT% neq 0 (
    echo [ERROR] Build failed with exit code %BUILD_RESULT%
) else (
    echo [DarkFire] Build succeeded!
)

popd
exit /b %BUILD_RESULT%
