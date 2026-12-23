@echo off
setlocal
cd /d "%~dp0" || exit /b 1
if not defined MSYS2_ROOT for %%D in (G C D E F) do if not defined MSYS2_ROOT if exist "%%D:\msys64\mingw64\bin\g++.exe" set "MSYS2_ROOT=%%D:\msys64"
if not exist "%MSYS2_ROOT%\usr\bin\bash.exe" (
    echo Cannot find MSYS2 MINGW64. Set MSYS2_ROOT to your msys64 directory.
    if not defined WILI_NO_PAUSE pause
    exit /b 1
)
set "CHERE_INVOKING=1"
for %%F in (ffmpeg.exe) do set "WILI_FFMPEG=%%~$PATH:F"
set "MSYSTEM=MINGW64"
set "WILI_TEST_ONLY="
if /i "%~1"=="--test-only" set "WILI_TEST_ONLY=1"
"%MSYS2_ROOT%\usr\bin\bash.exe" -l ./scripts/build_windows_nvidia.sh
set "rc=%ERRORLEVEL%"
if "%rc%"=="2" if defined WILI_TEST_ONLY goto finish
if not "%rc%"=="0" echo Failed. See build-nvidia\build.log
:finish
if not defined WILI_NO_PAUSE pause
exit /b %rc%
