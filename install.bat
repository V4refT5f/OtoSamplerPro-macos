@echo off
setlocal EnableExtensions
cd /d "%~dp0"

rem Usage:  install.bat    copy dist\Oto Sampler Pro.vst3 to %CommonProgramFiles%\VST3  (run as Administrator)
rem Run build.bat first. To uninstall, delete the folder "Oto Sampler Pro.vst3" from the VST3 folder.

set "SRC=%~dp0dist\Oto Sampler Pro.vst3"
set "DST=%CommonProgramFiles%\VST3"

if not exist "%SRC%\" (
    echo "%SRC%" was not found. Run build.bat first.
    goto :fail
)

net session >nul 2>&1
if errorlevel 1 (
    echo This script needs Administrator rights. Right-click install.bat and choose "Run as administrator".
    goto :fail
)

if not exist "%DST%\" mkdir "%DST%"
if exist "%DST%\Oto Sampler Pro.vst3" rmdir /s /q "%DST%\Oto Sampler Pro.vst3"
xcopy "%SRC%" "%DST%\Oto Sampler Pro.vst3\" /E /I /Y /Q >nul
if errorlevel 1 (
    echo Copy failed.
    goto :fail
)

echo.
echo Installed: %DST%\Oto Sampler Pro.vst3
echo Rescan the plugins in your DAW.
if not defined OTO_NO_PAUSE pause
exit /b 0

:fail
echo.
if not defined OTO_NO_PAUSE pause
exit /b 1
