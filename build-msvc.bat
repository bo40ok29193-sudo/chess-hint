@echo off
setlocal

rem Прямая сборка через MSVC (без CMake).
rem Ищет Visual Studio через vswhere и вызывает компилятор из Developer Command Prompt.

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
  echo [x] vswhere.exe не найден. Установите Visual Studio 2022 с C++.
  pause
  exit /b 1
)

for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
if not defined VSPATH (
  echo [x] Не найдена установка Visual Studio с C++ tools.
  pause
  exit /b 1
)

call "%VSPATH%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 >nul
if errorlevel 1 (
  echo [x] Не удалось инициализировать окружение VS.
  pause
  exit /b 1
)

cd /d "%~dp0"
if not exist bin mkdir bin

cl /nologo /EHsc /std:c++17 /utf-8 /O2 /W4 /permissive- /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS src\*.cpp /Fo:bin\ /Fe:bin\chess_hint.exe /link gdiplus.lib user32.lib gdi32.lib
if errorlevel 1 (
  echo.
  echo [x] Сборка не удалась.
  pause
  exit /b 1
)

echo.
echo [ok] bin\chess_hint.exe
pause
