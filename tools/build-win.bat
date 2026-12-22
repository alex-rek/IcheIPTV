@echo off
rem Usage: tools\build-win.bat [Release|RelWithDebInfo]
rem QT_DIR and MPV_ROOT may be set beforehand; the defaults are this computer's folders.
setlocal
if "%QT_DIR%"=="" set QT_DIR=C:/Projects/IcheOS-TV/tools/Qt/6.8.3/msvc2022_64
if "%MPV_ROOT%"=="" set MPV_ROOT=C:/Glaude/SmartIche/vendor-win/mpv
set CONFIG=%1
if "%CONFIG%"=="" set CONFIG=Release
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0.."
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=%CONFIG% -DCMAKE_PREFIX_PATH=%QT_DIR% -DMPV_ROOT=%MPV_ROOT% || exit /b 1
cmake --build build-win || exit /b 1
set PATH=%QT_DIR:/=\%\bin;%PATH%
ctest --test-dir build-win --output-on-failure || exit /b 1
if not exist dist-win mkdir dist-win
copy /y build-win\icheiptv.exe dist-win\ >nul || exit /b 1
copy /y "%MPV_ROOT:/=\%\libmpv-2.dll" dist-win\ >nul
copy /y LICENSE dist-win\ >nul
windeployqt --release --qmldir qml --no-translations --no-system-d3d-compiler --no-opengl-sw dist-win\icheiptv.exe >nul || exit /b 1
echo Ready: dist-win\icheiptv.exe
