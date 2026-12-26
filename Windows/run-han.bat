@echo off
setlocal
set "HY=%~dp0..\hanyan.py"
if not exist "%HY%" (
  echo [x] hanyan.py not found next to this bat.
  pause
  exit /b 1
)
if "%~1"=="" (
  echo Usage: drag a .han file onto this bat, or: run-han.bat path\to\file.han
  pause
  exit /b 1
)
set "PY="
where py >nul 2>nul
if not errorlevel 1 set "PY=py -3"
if not defined PY (
  where python >nul 2>nul
  if not errorlevel 1 set "PY=python"
)
if not defined PY (
  echo [x] Python 3 not found. Install from https://www.python.org/downloads/windows/
  pause
  exit /b 1
)
%PY% "%HY%" "%~1"
set "CODE=%errorlevel%"
echo.
echo [exit code %CODE%]
pause
exit /b %CODE%
