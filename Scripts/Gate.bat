@echo off
rem Refactor gate: every refactor step must pass this before it is merged.
rem   1. Debug + Release build (warnings are errors)
rem   2. Test suite (Release)
rem   3. Graphics validation suite (6 tests, must all pass)
rem   4. Sponza captures (lit, SSAO view, DDGI view)
rem   5. All captures compared with Tests\Baselines (near pixel-exact; see Scripts\image_diff.py)
rem Usage: Scripts\Gate.bat [--skip-build] [--skip-tests] [--rebaseline]
rem   --rebaseline copies this run's captures over Tests\Baselines (only after an intended visual change).
rem Requires Python 3 with Pillow and numpy.
setlocal enabledelayedexpansion
pushd "%~dp0.."

set SKIP_BUILD=0
set SKIP_TESTS=0
set REBASELINE=0
for %%A in (%*) do (
    if /I "%%A"=="--skip-build" set SKIP_BUILD=1
    if /I "%%A"=="--skip-tests" set SKIP_TESTS=1
    if /I "%%A"=="--rebaseline" set REBASELINE=1
)

set PLAYER=bin\Release-windows-x86_64\Player\Player.exe
set PROJECT=Templates\GraphicsTest3D\Project.dfproj
set SCENE=Scenes/SponzaAtrium.scene
set OUT=artifacts\gate
set BASE=Tests\Baselines

if "%SKIP_BUILD%"=="0" (
    echo [Gate] Building Debug...
    call Scripts\Build.bat Debug || (echo [Gate] FAIL: Debug build & popd & exit /b 1)
    echo [Gate] Building Release...
    call Scripts\Build.bat Release || (echo [Gate] FAIL: Release build & popd & exit /b 1)
)

if "%SKIP_TESTS%"=="0" (
    echo [Gate] Running tests...
    call Scripts\Test.bat Release || (echo [Gate] FAIL: tests & popd & exit /b 1)
)

if exist "%OUT%" rmdir /s /q "%OUT%"
mkdir "%OUT%\validation" "%OUT%\sponza"

echo [Gate] Graphics validation suite...
"%PLAYER%" --validate-gfx all --validate-out %OUT%\validation > %OUT%\validation_log.txt 2>&1
if errorlevel 1 (echo [Gate] FAIL: graphics validation, see %OUT%\validation_log.txt & popd & exit /b 1)
if exist validation_report.md del /q validation_report.md
if exist validation_pbr_matrix.png del /q validation_pbr_matrix.png

echo [Gate] Sponza captures...
"%PLAYER%" --project %PROJECT% --scene %SCENE% --frames 240 --screenshot %OUT%\sponza\lit.png > %OUT%\sponza_log_lit.txt 2>&1
if errorlevel 1 (echo [Gate] FAIL: Sponza lit capture & popd & exit /b 1)
rem 2 = raw SSAO, 3 = DDGI irradiance
for %%V in (2 3) do (
    "%PLAYER%" --project %PROJECT% --scene %SCENE% --frames 240 --debug-view %%V --screenshot %OUT%\sponza\view%%V.png > %OUT%\sponza_log_view%%V.txt 2>&1
    if errorlevel 1 (echo [Gate] FAIL: Sponza view %%V capture & popd & exit /b 1)
)

rem Temporal stability: 16 consecutive frames with a fixed camera. The flicker limits (mean absolute luma
rem change between frames, 0-255) only ever go down; see Docs\graphics\PROGRESS.md.
echo [Gate] Temporal stability...
call :stability lit "" 0.17 || (popd & exit /b 1)
call :stability view2 "--debug-view 2" 0.01 || (popd & exit /b 1)
call :stability view3 "--debug-view 3" 0.055 || (popd & exit /b 1)

if "%REBASELINE%"=="1" (
    echo [Gate] Rebaselining Tests\Baselines from this run...
    if exist "%BASE%" rmdir /s /q "%BASE%"
    mkdir "%BASE%\validation" "%BASE%\sponza"
    copy /y %OUT%\sponza\*.png "%BASE%\sponza\" > nul
    for %%F in (%OUT%\validation\test*.png %OUT%\validation\test4_*.jpg) do copy /y "%%F" "%BASE%\validation\" > nul
)

echo [Gate] Comparing captures with %BASE%...
python Scripts\image_diff.py "%BASE%" "%OUT%" || (echo [Gate] FAIL: captures differ from baselines & popd & exit /b 1)

echo [Gate] PASS
popd
exit /b 0

:stability
"%PLAYER%" --project %PROJECT% --scene %SCENE% %~2 --sequence-dir %OUT%\stability\%~1 --sequence-start 240 --sequence-count 16 > %OUT%\stability_log_%~1.txt 2>&1
if errorlevel 1 (echo [Gate] FAIL: %~1 sequence capture & exit /b 1)
python Scripts\temporal_metrics.py %OUT%\stability\%~1 --json %OUT%\stability\%~1.json --max-flicker %~3
if errorlevel 1 (echo [Gate] FAIL: %~1 flicker above limit & exit /b 1)
exit /b 0
