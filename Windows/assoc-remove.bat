@echo off
reg delete "HKCU\Software\Classes\.han" /f >nul 2>nul
reg delete "HKCU\Software\Classes\HanYan.Script" /f >nul 2>nul
echo [ok] .han association removed.
pause
