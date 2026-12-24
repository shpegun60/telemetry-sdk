@echo off
rem Double-click: opens the window that makes client code for a device.
rem
rem It needs Python 3.10 or newer. When this computer has none it asks, and only
rem Y installs one: until then nothing is downloaded and nothing is changed.
rem With --python-only it sees to Python and ends without opening the window.
setlocal DisableDelayedExpansion
title Create client code

rem The one file ever downloaded. It is started only when its SHA-256 is this one.
set "PYTHON_URL=https://www.python.org/ftp/python/3.13.17/python-3.13.17-amd64.exe"
set "PYTHON_SHA256=5da012101ba2e17113a9a1cd901e9ce1441086f2b7ecb5de06ec94163899a190"

rem Windows' own `py` and `python` can install a Python when they are only asked for one.
set "PYTHON_MANAGER_AUTOMATIC_INSTALL=false"
set "PYLAUNCHER_ALLOW_INSTALL="
set "PYLAUNCHER_ALWAYS_INSTALL="

rem By its variable the path reaches Python whole, whatever letters are in it.
set "CLIENT_CODE_PROGRAM=%~dp0tools\create_client_code\main.py"
set "TOOLS=%SystemRoot%\System32"
if not exist "%CLIENT_CODE_PROGRAM%" goto not_unpacked

call :look
if defined FOUND goto open
if defined WITHOUT_TK goto without_tk

mode con: cols=78 lines=17 >nul 2>&1
echo.
if defined TOO_OLD goto ask_beside
echo This program needs Python 3.10 or newer, and this computer has none.
echo.
echo Install Python 3.13 now?
goto ask
:ask_beside
echo This computer has Python %TOO_OLD%; this program needs 3.10 or newer.
echo.
echo Install Python 3.13 beside it? Nothing that uses %TOO_OLD% changes.
:ask
echo.
echo   It comes from www.python.org, about 30 MB.
echo   It is installed for your user only: no administrator is asked,
echo   and no other program on this computer is changed.
echo.
echo   Y   Install it, then open the program
echo   N   Close. You can also install Python yourself and start this
echo       file again.
echo.
"%TOOLS%\choice.exe" /c YN /n /m "Your answer, Y or N: "
rem 1 is Y. Anything else - N, the end of the input, Ctrl+C - is not.
if not "%errorlevel%"=="1" exit /b 1

set "PLACE=%TEMP%\telemetry-python-%RANDOM%%RANDOM%"
mkdir "%PLACE%" || goto stay
pushd "%PLACE%"
echo.
echo Downloading Python 3.13 from www.python.org...
"%TOOLS%\curl.exe" --fail --location --connect-timeout 20 --progress-bar --output python-installer.exe "%PYTHON_URL%"
if errorlevel 1 goto no_network
"%TOOLS%\certutil.exe" -hashfile python-installer.exe SHA256 >sum.txt
"%TOOLS%\findstr.exe" /i /x /c:"%PYTHON_SHA256%" sum.txt >nul
if errorlevel 1 goto wrong_file
echo Installing it...
start "" /wait python-installer.exe /passive InstallAllUsers=0 PrependPath=0 Include_launcher=0 AssociateFiles=0 Include_test=0 Shortcuts=0
set "INSTALLED=%errorlevel%"
call :tidy
call :look
if not defined FOUND goto not_installed
echo.
echo Python is installed. Opening the program...

:open
if /i "%~1"=="--python-only" exit /b 0
call %FOUND% -I -c "import os, runpy; runpy.run_path(os.environ['CLIENT_CODE_PROGRAM'], run_name='open')"
if errorlevel 1 pause
exit /b

:look
rem Each Python is run and asked: Windows has a python.exe that only opens the Store.
set "FOUND="
set "TOO_OLD="
set "WITHOUT_TK="
call :try py -3
call :try python
call :try python3
for /d %%P in ("%LocalAppData%\Programs\Python\Python3*" "%ProgramFiles%\Python3*") do call :try "%%~P\python.exe"
exit /b

:try
rem 0: good. 31xx: Python 3.xx is too old. 32xx: it has no Tk. Anything else: there is none.
if defined FOUND exit /b
call %* -I -c "import sys, importlib.util as u; m = sys.version_info[1]; sys.exit(3100 + m if m < 10 else 0 if u.find_spec('_tkinter') else 3200 + m)" >nul 2>&1 <nul
set "SAID=%errorlevel%"
if "%SAID%"=="0" set FOUND=%*
if %SAID% geq 3100 if %SAID% leq 3109 if not defined TOO_OLD set "TOO_OLD=3.%SAID:~-1%"
if "%SAID%"=="3213" set "WITHOUT_TK=1"
exit /b

:tidy
popd
rmdir /s /q "%PLACE%" 2>nul
exit /b

:no_network
call :tidy
echo.
echo Python could not be downloaded: www.python.org does not answer.
echo Connect to the internet and start this file again, or install Python
echo from a USB stick: any version from 3.10.
goto stay

:wrong_file
call :tidy
echo.
echo The downloaded file is not the one expected, so it was not started.
echo Start this file again.
goto stay

:not_installed
echo.
echo Python was not installed: its installer ended with %INSTALLED%.
echo Start this file again, or install Python yourself: any version from 3.10.
goto stay

:without_tk
rem Installing 3.13 once more would change the one that is there, and that is not ours to do.
echo.
echo This computer has Python 3.13, but without Tk, which draws the window.
echo Open Python 3.13 in Windows' list of installed apps, choose Modify and
echo tick "tcl/tk and IDLE". Then start this file again.
goto stay

:not_unpacked
echo.
echo The rest of the program is not beside this file. Unpack the whole zip
echo file into a folder first, then start CreateClientCode.bat there.

:stay
echo.
pause
exit /b 1
