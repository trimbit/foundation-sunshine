@echo off
chcp 65001 >nul
setlocal
set "TARGET=%~1"
if "%TARGET%"=="" (
  powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0lumen-patch.ps1" -Action Uninstall
) else (
  powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0lumen-patch.ps1" -Action Uninstall -InstallDir "%TARGET%"
)
