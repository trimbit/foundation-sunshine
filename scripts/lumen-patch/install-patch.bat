@echo off
chcp 65001 >nul
setlocal
set "TARGET=%~1"
if "%TARGET%"=="" (
  powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0lumen-patch.ps1" -Action Install
) else (
  powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0lumen-patch.ps1" -Action Install -InstallDir "%TARGET%"
)
