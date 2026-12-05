@echo off
setlocal
cd /d "%~dp0"
set "PORTRAIT_PYTHON="
for /f "delims=" %%P in ('where.exe python.exe 2^>nul') do if not defined PORTRAIT_PYTHON set "PORTRAIT_PYTHON=%%P"
if not defined PORTRAIT_PYTHON (
    for /d %%P in ("%LOCALAPPDATA%\Programs\Python\Python3*") do if exist "%%~fP\python.exe" set "PORTRAIT_PYTHON=%%~fP\python.exe"
)
if defined PORTRAIT_PYTHON (
    "%PORTRAIT_PYTHON%" -B scripts\portrait_menu_android.py %*
) else (
    py -3 -B scripts\portrait_menu_android.py %*
)
if errorlevel 1 pause
