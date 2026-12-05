@echo off
setlocal
set "SWOS=%~dp0build\portrait-windows-check\SWOS.exe"
if not exist "%SWOS%" set "SWOS=%~dp0bin\SWOS.exe"
"%SWOS%" "--portrait-editor=%~dp0portrait-layout.json" %*
exit /b %ERRORLEVEL%
