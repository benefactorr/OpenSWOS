@echo off
setlocal
pushd "%~dp0" || exit /b 1
set "PORTRAIT_PYTHON="
for /f "delims=" %%P in ('where.exe python.exe 2^>nul') do if not defined PORTRAIT_PYTHON set "PORTRAIT_PYTHON=%%P"
if not defined PORTRAIT_PYTHON (
    for /d %%P in ("%LOCALAPPDATA%\Programs\Python\Python3*") do if exist "%%~fP\python.exe" set "PORTRAIT_PYTHON=%%~fP\python.exe"
)
if defined PORTRAIT_PYTHON (
    "%PORTRAIT_PYTHON%" -B scripts\portrait_menu_editor.py %*
) else (
    py -3 -B scripts\portrait_menu_editor.py %*
)
set "EDITOR_EXIT=%ERRORLEVEL%"
popd
if not "%EDITOR_EXIT%"=="0" pause
exit /b %EDITOR_EXIT%
