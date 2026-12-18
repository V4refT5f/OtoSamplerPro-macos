@echo off
setlocal EnableExtensions
cd /d "%~dp0"

rem Configures the project and opens the solution in Visual Studio (same build folder as build.bat).

set "OTOHASH="
for /f %%H in ('powershell -NoProfile -Command "[BitConverter]::ToString([Security.Cryptography.MD5]::Create().ComputeHash([Text.Encoding]::UTF8.GetBytes('%~dp0'.ToLower()))).Replace('-','').Substring(0,8)"') do set "OTOHASH=%%H"
if not defined OTOHASH set "OTOHASH=default"
set "BDIR=%SystemDrive%\oto_build\%OTOHASH%"

where cmake >nul 2>&1
if errorlevel 1 ( echo CMake was not found in PATH. & goto :fail )
where git >nul 2>&1
if errorlevel 1 ( echo Git was not found in PATH. & goto :fail )

set "GEN=Visual Studio 18 2026"
set "CFG_EXTRA="
set "VSINST="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" for /f "usebackq delims=" %%I in (`"%VSWHERE%" -prerelease -latest -products * -version "[18.0,19.0)" -property installationPath`) do set "VSINST=%%I"
if defined VSINST set CFG_EXTRA=-DCMAKE_GENERATOR_INSTANCE="%VSINST%"

cmake -S "%~dp0." -B "%BDIR%" -G "%GEN%" -A x64 -DCMAKE_POLICY_VERSION_MINIMUM=3.5 %CFG_EXTRA%
if errorlevel 1 goto :fail
cmake --open "%BDIR%"
if errorlevel 1 goto :fail
exit /b 0

:fail
echo Failed.
if not defined OTO_NO_PAUSE pause
exit /b 1
