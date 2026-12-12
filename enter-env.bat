@echo off
REM Activates the 100% portable local environment for this CMD session ONLY.
REM Does NOT modify Windows system/user PATH, Registry, or %APPDATA%.
set "POPN_ROOT=%~dp0"
if "%POPN_ROOT:~-1%"=="\" set "POPN_ROOT=%POPN_ROOT:~0,-1%"
set "PIP_CACHE_DIR=%POPN_ROOT%\tools\pip-cache"
set "VIRTUAL_ENV=%POPN_ROOT%\.venv"
set "PATH=%POPN_ROOT%\.venv\Scripts;%POPN_ROOT%\tools\bin;%POPN_ROOT%\tools\llvm-mingw\bin;%POPN_ROOT%\tools\sdl2\x86_64-w64-mingw32\bin;%POPN_ROOT%\tools\ffmpeg\bin;%PATH%"
echo [popn-env] Activated isolated environment at: %POPN_ROOT%
