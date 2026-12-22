@echo off
rem Downloads nvngx_dlss.dll from NVIDIA; see install-dlss.ps1.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0install-dlss.ps1" %*
pause
