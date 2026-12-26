@echo off
setlocal
set "BAT=%~dp0run-han.bat"
if not exist "%BAT%" (
  echo [x] run-han.bat not found.
  pause
  exit /b 1
)
reg add "HKCU\Software\Classes\.han" /ve /d "HanYan.Script" /f >nul
reg add "HKCU\Software\Classes\HanYan.Script" /ve /d "HanYan script" /f >nul
reg add "HKCU\Software\Classes\HanYan.Script\shell\open\command" /ve /d "\"%BAT%\" \"%%1\"" /f >nul
if errorlevel 1 (
  echo [x] Failed to write registry. Try right-click - Run as administrator.
  pause
  exit /b 1
)
echo [ok] .han associated with: %BAT%
echo Double-click any .han file to run it. Undo with assoc-remove.bat
pause
