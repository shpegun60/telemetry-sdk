@echo off
rem Double-click: builds MyDevice.hpp, asks, writes it to a NUCLEO-H7S3L8. README.md explains.
rem A file saved from the board earlier, dropped on this one, is written back.
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0FlashMyDevice.ps1" %*
set RESULT=%ERRORLEVEL%
echo.
pause
exit /b %RESULT%
