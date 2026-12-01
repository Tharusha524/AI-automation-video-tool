@echo off
rem MotionForge build script. Usage:  scripts\build.bat [test] [run] [clean]
rem Everything (build output, temp files) stays on D:.
setlocal
set ROOT=%~dp0..
set BUILD=%ROOT%\build
set TEMP=D:\tmp
set TMP=D:\tmp
if not exist D:\tmp mkdir D:\tmp

call "D:\devtools\VSBuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set PATH=D:\devtools\VSBuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin;D:\devtools\VSBuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja;%PATH%

if /I "%1"=="clean" ( rmdir /s /q "%BUILD%" & shift )

cmake -S "%ROOT%" -B "%BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo ^
  -DCMAKE_PREFIX_PATH=D:/devtools/Qt/6.8.3/msvc2022_64 ^
  -DFETCHCONTENT_BASE_DIR="%BUILD%/_deps" || exit /b 1
cmake --build "%BUILD%" || exit /b 1

if /I "%1"=="test" (
  ctest --test-dir "%BUILD%" --output-on-failure || exit /b 1
)
if /I "%1"=="run" (
  start "" "%BUILD%\bin\MotionForge.exe"
)
endlocal
