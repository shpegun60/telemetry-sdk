@echo off
rem Double-click: builds the MyDevice.hpp of this folder, asks, writes it to a NUCLEO-H7S3L8.
rem README.md explains. The work is done by the script of the simple example.
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0..\my_device\FlashMyDevice.ps1" -Device showcase %*
set RESULT=%ERRORLEVEL%
echo.
pause
exit /b %RESULT%
