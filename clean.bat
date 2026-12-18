@echo off
cd /d "%~dp0"
rem Removes the dist folder, the build log and the build folder that build.bat uses.
if exist dist rmdir /s /q dist
if exist build_log.txt del build_log.txt
set "OTOHASH="
for /f %%H in ('powershell -NoProfile -Command "[BitConverter]::ToString([Security.Cryptography.MD5]::Create().ComputeHash([Text.Encoding]::UTF8.GetBytes('%~dp0'.ToLower()))).Replace('-','').Substring(0,8)"') do set "OTOHASH=%%H"
if defined OTOHASH if exist "%SystemDrive%\oto_build\%OTOHASH%" rmdir /s /q "%SystemDrive%\oto_build\%OTOHASH%"
echo Build files removed.
if not defined OTO_NO_PAUSE pause
