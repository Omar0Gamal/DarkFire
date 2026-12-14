@echo off
setlocal enabledelayedexpansion

pushd "%~dp0.."
set ROOT_DIR=%CD%

set NO_BUILD=0
set CLEAN_PACKAGE=0
set EXTRA_ARGS=
set ARG1=%~1

if "%ARG1%"=="" (
    set ARG1=Templates\Playground3D\Project.dfproj
) else if "%ARG1:~0,2%"=="--" (
    set ARG1=Templates\Playground3D\Project.dfproj
    goto :parse_all_flags
)
shift

:parse_all_flags
if "%~1"=="" goto :args_done
if /I "%~1"=="--no-build" (
    set NO_BUILD=1
) else if /I "%~1"=="--clean" (
    set CLEAN_PACKAGE=1
    set EXTRA_ARGS=!EXTRA_ARGS! --force
) else (
    set EXTRA_ARGS=!EXTRA_ARGS! %1
)
shift
goto :parse_all_flags
:args_done

if exist "%ARG1%\Project.dfproj" (
    set PROJECT_PATH=%ARG1%\Project.dfproj
) else if exist "Templates\%ARG1%\Project.dfproj" (
    set PROJECT_PATH=Templates\%ARG1%\Project.dfproj
) else if exist "%ARG1%" (
    set PROJECT_PATH=%ARG1%
) else (
    set PROJECT_PATH=Templates\%ARG1%\Project.dfproj
)

for %%F in ("%PROJECT_PATH%") do (
    set PROJECT_DIR=%%~dpF
    set PROJECT_NAME=%%~nF
)
if /I "%PROJECT_NAME%"=="Project" (
    for %%D in ("%PROJECT_DIR:~0,-1%") do set PROJECT_NAME=%%~nD
)

echo ========================================================
echo [DarkFire] Packaging Project: %PROJECT_NAME%
echo [DarkFire] Project File:     %PROJECT_PATH%
echo ========================================================

:: 1. Build Release runtime + cooker + game module targets unless --no-build
if "%NO_BUILD%"=="0" (
    if exist "%ROOT_DIR%\Templates\%PROJECT_NAME%\%PROJECT_NAME%.vcxproj" (
        call "%ROOT_DIR%\Scripts\Build.bat" Release "Runtime\Player" "Tools\dfcook" "Templates\%PROJECT_NAME%"
    ) else (
        call "%ROOT_DIR%\Scripts\Build.bat" Release
    )
    if !ERRORLEVEL! neq 0 (
        echo [ERROR] Release build failed!
        popd
        exit /b !ERRORLEVEL!
    )
) else (
    echo [DarkFire] Skipping MSBuild (--no-build^).
)

:: 2. Locate dfcook binary
set DFCOOK_EXE=%ROOT_DIR%\bin\Release-windows-x86_64\Tools\dfcook\dfcook.exe
if not exist "%DFCOOK_EXE%" set DFCOOK_EXE=%ROOT_DIR%\bin\Dist-windows-x86_64\Tools\dfcook\dfcook.exe
if not exist "%DFCOOK_EXE%" set DFCOOK_EXE=%ROOT_DIR%\bin\Debug-windows-x86_64\Tools\dfcook\dfcook.exe
if not exist "%DFCOOK_EXE%" (
    echo [ERROR] dfcook.exe not found!
    popd
    exit /b 1
)

:: 3. Optional full clean (--clean); otherwise preserve persistent cook cache & incremental outputs
set PACKAGE_DIR=%ROOT_DIR%\Build\%PROJECT_NAME%\Package
if "%CLEAN_PACKAGE%"=="1" (
    echo [DarkFire] Clean package requested (--clean^): resetting package and cook cache...
    if exist "%PACKAGE_DIR%" rmdir /S /Q "%PACKAGE_DIR%"
    if exist "%ROOT_DIR%\Build\%PROJECT_NAME%\Cooked" rmdir /S /Q "%ROOT_DIR%\Build\%PROJECT_NAME%\Cooked"
    if exist "%ROOT_DIR%\Build\%PROJECT_NAME%\Cache" rmdir /S /Q "%ROOT_DIR%\Build\%PROJECT_NAME%\Cache"
)
if not exist "%PACKAGE_DIR%" mkdir "%PACKAGE_DIR%"

:: 4. Incremental hash-driven cook, pak generation, and runtime staging
echo [DarkFire] Running incremental hash-driven cook and staging...
"%DFCOOK_EXE%" --project "%PROJECT_PATH%" --output "%PACKAGE_DIR%" --all --stage Release !EXTRA_ARGS!
if !ERRORLEVEL! neq 0 (
    echo [ERROR] Asset cooking or staging failed!
    popd
    exit /b !ERRORLEVEL!
)

echo ========================================================
echo [DarkFire] Package successfully created at:
echo           %PACKAGE_DIR%
echo ========================================================
popd
exit /b 0
