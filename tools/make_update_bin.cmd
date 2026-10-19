@echo off
setlocal

rem Drag Project.bin onto this file, or run:
rem   make_update_bin.cmd C:\path\Project.bin
rem Output is always: <this folder>\UPDATE.BIN

powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0make_update_bin.ps1" %*
set "RC=%ERRORLEVEL%"

if not "%RC%"=="0" (
    echo.
    echo UPDATE.BIN generation failed.
    pause
    exit /b %RC%
)

rem Keep the window open when launched by double-click (no argument).
if "%~1"=="" pause
exit /b 0
