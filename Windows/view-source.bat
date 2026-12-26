@echo off
if "%~1"=="" ( echo Usage: drag a .han file onto this bat. & pause & exit /b 1 )
start "" notepad "%~1"
