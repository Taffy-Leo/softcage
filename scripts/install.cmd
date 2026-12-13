@echo off
chcp 65001 >nul
cd /d "%~dp0"
echo Installing SoftCage driver (admin required)...
powershell -NoProfile -ExecutionPolicy Bypass -Command "Start-Process powershell -Verb RunAs -ArgumentList '-NoProfile -ExecutionPolicy Bypass -File \"%~dp0install_driver.ps1\"'"
echo.
echo If a UAC prompt appeared, click Yes and follow the new window.
echo If it says a reboot is required, reboot and run this file again.
pause
