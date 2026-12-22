@echo off
rem Usage: tools\build-win.bat [Release|RelWithDebInfo]
rem The first run also builds the subtitle translator, which takes several minutes.
rem QT_DIR and MPV_ROOT may be set beforehand. Without MPV_ROOT libmpv is downloaded into vendor\mpv.
setlocal
cd /d "%~dp0.."
if "%QT_DIR%"=="" set QT_DIR=C:/Projects/IcheOS-TV/tools/Qt/6.8.3/msvc2022_64
if "%MPV_ROOT%"=="" set MPV_ROOT=%CD%\vendor\mpv
set QT_DIR=%QT_DIR:\=/%
set MPV_ROOT=%MPV_ROOT:\=/%
set CONFIG=%1
if "%CONFIG%"=="" set CONFIG=Release

set VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe
set VSDIR=
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set VSDIR=%%i
if "%VSDIR%"=="" echo Visual Studio C++ tools not found& exit /b 1
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

if not exist "%MPV_ROOT%/mpv.lib" powershell -NoProfile -ExecutionPolicy Bypass -File tools\get-mpv.ps1 "%MPV_ROOT%" || exit /b 1
if not exist vendor\translator\icheiptv-translate.exe cmake -P translator\build.cmake || exit /b 1
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=%CONFIG% "-DCMAKE_PREFIX_PATH=%QT_DIR%" "-DMPV_ROOT=%MPV_ROOT%" || exit /b 1
cmake --build build-win || exit /b 1
set PATH=%QT_DIR:/=\%\bin;%PATH%
ctest --test-dir build-win --output-on-failure || exit /b 1
if not exist dist-win mkdir dist-win
copy /y build-win\icheiptv.exe dist-win\ >nul || exit /b 1
copy /y "%MPV_ROOT:/=\%\libmpv-2.dll" dist-win\ >nul || exit /b 1
copy /y LICENSE dist-win\ >nul
copy /y vendor\translator\icheiptv-translate.exe dist-win\ >nul || exit /b 1
copy /y translator\NOTICE.txt dist-win\translator-notice.txt >nul
windeployqt --release --qmldir qml --no-translations --no-system-d3d-compiler --no-opengl-sw dist-win\icheiptv.exe >nul || exit /b 1
echo Ready: dist-win\icheiptv.exe
