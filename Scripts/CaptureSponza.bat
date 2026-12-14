@echo off
rem Captures Sponza at the reference camera and measures it against the Unity reference.
rem Usage: Scripts\CaptureSponza.bat [Release|Debug] [--gate]
rem Output: artifacts\sponza\ (lit + debug views 1/2/3/9, sponza_lit.metrics.json)
setlocal enabledelayedexpansion

pushd "%~dp0.."

set CONFIG=%~1
if "%CONFIG%"=="" set CONFIG=Release
set GATE=
if /I "%~2"=="--gate" set GATE=--gate

set PLAYER=bin\%CONFIG%-windows-x86_64\Player\Player.exe
set PROJECT=Templates\GraphicsTest3D\Project.dfproj
set SCENE=Scenes/SponzaAtrium.scene
set REF=Docs\images\sponza_unity_match.png
set OUT=artifacts\sponza
set FRAMES=240

if not exist "%PLAYER%" (
    echo [ERROR] %PLAYER% not found. Build first: Scripts\Build.bat %CONFIG%
    popd & exit /b 1
)
if not exist "%OUT%" mkdir "%OUT%"

echo [Sponza] Lit capture + reference comparison...
"%PLAYER%" --project %PROJECT% --scene %SCENE% --frames %FRAMES% --screenshot %OUT%\sponza_lit.png --compare-ref %REF% --metrics-out %OUT%\sponza_lit.metrics.json %GATE% > %OUT%\log_lit.txt 2>&1
set RESULT=%ERRORLEVEL%

rem 1 = clay, 2 = SSAO, 3 = DDGI irradiance, 9 = albedo
for %%V in (1 2 3 9) do (
    echo [Sponza] Debug view %%V...
    "%PLAYER%" --project %PROJECT% --scene %SCENE% --frames %FRAMES% --debug-view %%V --screenshot %OUT%\sponza_view%%V.png > %OUT%\log_view%%V.txt 2>&1
)

echo.
findstr /C:"ratio" /C:"near-black" /C:"[PASS]" /C:"[FAIL]" /C:"RESULT" %OUT%\log_lit.txt
echo.
echo [Sponza] Results in %OUT%\  (exit code %RESULT%)

popd
exit /b %RESULT%
