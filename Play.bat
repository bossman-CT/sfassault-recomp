@echo off
rem Double-click to play SF Assault Recomp (see README.md, "Quick start").
rem The first time, it downloads the build tools, asks for your disc image and builds the
rem game. After that, it starts the game in a few seconds.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\play.ps1" %*
set code=%errorlevel%
rem Opened by double-clicking and something failed: keep the window open to read why.
if not "%code%"=="0" echo %cmdcmdline% | find /i "/c" >nul && pause
exit /b %code%
