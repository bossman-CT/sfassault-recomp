@echo off
rem Double-click to play SF Assault Recomp (see README.md, "Quick start").
rem The first time, it downloads the build tools, asks for your disc image and builds the
rem game. After that, it starts the game in a few seconds. It also offers to install a
rem newer release when there is one.
rem
rem Everything below is one block in parentheses. cmd reads a whole block before it runs it,
rem so an update can replace this file while it runs. Do not add lines after the block.
rem "call set" reads the error level when that line runs, not when the block is read.
rem When you double-click Play.bat and something fails, "pause" keeps the window open.
rem The block uses delayed expansion for the command line, because that text can hold a
rem closing parenthesis.
(
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\play.ps1" %*
    call set code=%%errorlevel%%
    setlocal EnableDelayedExpansion
    if not "!code!"=="0" echo !cmdcmdline! | find /i "/c" >nul && pause
    exit /b !code!
)
