@echo off
rem Launches the Sponza fly-through demo (P = pause/resume, right mouse = flycam, R = reference shot).
rem Usage: Scripts\RunDemo.bat [Release^|Debug]
setlocal
set CONFIG=%~1
if "%CONFIG%"=="" set CONFIG=Release
pushd "%~dp0.."
"bin\%CONFIG%-windows-x86_64\Player\Player.exe" --project Templates/GraphicsTest3D/Project.dfproj --scene Scenes/SponzaAtrium.scene --demo
set EXITCODE=%ERRORLEVEL%
popd
exit /b %EXITCODE%
