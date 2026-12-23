@echo off
setlocal
cd /d "%~dp0" || exit /b 1
if not exist "nvidia-demo.mp4" exit /b 1
start "" "wiliwili.exe" --nvidia-demo -o nvidia-demo.log
