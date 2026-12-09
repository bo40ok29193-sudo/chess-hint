@echo off
setlocal

rem Сборка chess_hint.exe (MSVC или MinGW через CMake).

where cmake >nul 2>nul
if errorlevel 1 (
  echo [x] CMake не найден в PATH.
  echo     Установите CMake: https://cmake.org/download/
  echo     Либо соберите вручную:
  echo       g++ -std=c++17 -O2 -static src\*.cpp -o chess_hint.exe -lgdiplus -luser32 -lgdi32
  pause
  exit /b 1
)

cmake -S "%~dp0." -B "%~dp0build" -DCMAKE_BUILD_TYPE=Release
if errorlevel 1 (
  echo [x] Ошибка конфигурации CMake.
  pause
  exit /b 1
)

cmake --build "%~dp0build" --config Release
if errorlevel 1 (
  echo [x] Ошибка сборки.
  pause
  exit /b 1
)

echo.
echo [ok] Готово. Ищите exe в:
echo      %~dp0build\Release\chess_hint.exe
echo      %~dp0build\chess_hint.exe
echo.
pause
