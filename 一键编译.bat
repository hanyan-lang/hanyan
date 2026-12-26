@echo off
chcp 936 >nul
setlocal enabledelayedexpansion
if "%~1"=="" (
  echo 用法：把 .han 文件拖到本 bat 上；或  一键编译.bat  程序.han
  pause
  exit /b 1
)
set "源=%~1"
set "根=%~dp0"
set "GCC="
for %%D in ("C:\msys64\mingw64\bin" "D:\msys64\mingw64\bin" "C:\msys64\ucrt64\bin" "C:\msys64\mingw32\bin" "C:\TDM-GCC-64\bin" "D:\TDM-GCC-64\bin" "C:\Program Files\Dev-Cpp\MinGW64\bin" "C:\Program Files (x86)\Dev-Cpp\MinGW64\bin" "D:\Program Files (x86)\Dev-Cpp\MinGW64\bin") do (
  if exist "%%~D\gcc.exe" if not defined GCC set "GCC=%%~D\gcc.exe"
)
if not defined GCC for /f "delims=" %%G in ('where gcc 2^>nul') do if not defined GCC set "GCC=%%G"
if not defined GCC (
  echo [x] 没找到 gcc.exe。请装 MSYS2 或 WinLibs 的新版 MinGW-w64（GCC 10 以上）。
  pause
  exit /b 1
)
for %%P in ("%GCC%") do set "GCCDIR=%%~dpP"
set "PATH=%GCCDIR%;%PATH%"
echo [.] C 编译器：%GCC%
for /f "tokens=1 delims=." %%V in ('"%GCC%" -dumpversion') do set "GCCVER=%%V"
if %GCCVER% LSS 10 echo [!] 警告：GCC %GCCVER% 太旧，汉言头文件带中文标识符，需要 GCC 10 以上。
set "种子=%根%Windows\示例exe\种子.exe"
if not exist "%种子%" set "种子=%根%种子.exe"
if not exist "%种子%" (
  echo [x] 缺少 种子.exe（应在 Windows\示例exe\ 下）
  pause
  exit /b 1
)
echo [.] 汉言 → C
"%种子%" -- "%源%" -o "%源%.c"
if errorlevel 1 (
  echo [x] 汉言编译失败
  pause
  exit /b 1
)
echo [.] C → exe
"%GCC%" -std=gnu11 -finput-charset=UTF-8 -fexec-charset=UTF-8 -O2 -static -I"%根%原生版" "%源%.c" -o "%~dpn1.exe" -lm
if errorlevel 1 (
  echo [x] C 编译失败
  pause
  exit /b 1
)
echo [OK] 已生成 %~dpn1.exe
echo.
"%~dpn1.exe"
pause
