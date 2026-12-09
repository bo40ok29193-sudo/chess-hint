@echo off
setlocal

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
call "%VSPATH%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 >nul

cd /d "%~dp0.."
if not exist obj mkdir obj

cl /nologo /EHsc /std:c++17 /utf-8 /O2 /W3 /DNOMINMAX /DWIN32_LEAN_AND_MEAN /D_CRT_SECURE_NO_WARNINGS ^
  tests\test_pipeline.cpp src\chess.cpp src\recognizer.cpp src\image.cpp ^
  /Fo:obj\ /Fe:obj\tests.exe /link gdiplus.lib user32.lib gdi32.lib
if errorlevel 1 exit /b 1

obj\tests.exe
exit /b %errorlevel%
