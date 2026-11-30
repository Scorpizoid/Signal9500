@echo off
rem Starts signal-cli (daemon) and the bridge, each in its own window.
rem Close both windows to stop them.
rem Your Signal number (+358...) goes in account.txt next to this file, or in the ACCOUNT variable.
if "%ACCOUNT%"=="" if exist "%~dp0account.txt" set /p ACCOUNT=<"%~dp0account.txt"
if "%ACCOUNT%"=="" (
    echo Put your Signal number, e.g. +358401234567, in account.txt first.
    pause
    exit /b 1
)
start "signal-cli" "%~dp0tools\signal-cli.bat" -a %ACCOUNT% daemon --tcp 127.0.0.1:7583
timeout /t 8 /nobreak >nul
start "Signal bridge" python "%~dp0bridge\signal_bridge.py" run --account %ACCOUNT%
