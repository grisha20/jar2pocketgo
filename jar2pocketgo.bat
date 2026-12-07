@echo off
setlocal
set "ROOT=%~dp0"

where py >nul 2>nul
if %errorlevel%==0 (
    set "PY=py -3"
) else (
    where python >nul 2>nul
    if %errorlevel%==0 (
        set "PY=python"
    ) else (
        echo [ERROR] Python 3 is required. Install Python 3 from https://www.python.org/downloads/
        pause
        exit /b 1
    )
)

if "%~1"=="" (
    %PY% "%ROOT%scripts\jar2pocketgo_gui.py"
    exit /b %errorlevel%
)

if /I "%~1"=="--gui" (
    %PY% "%ROOT%scripts\jar2pocketgo_gui.py"
    exit /b %errorlevel%
)

if /I "%~1"=="setup" (
    shift
    %PY% "%ROOT%scripts\setup_sdk.py" %1 %2 %3 %4 %5 %6 %7 %8 %9
    exit /b %errorlevel%
)

if /I "%~1"=="doctor" (
    %PY% "%ROOT%scripts\setup_sdk.py" --check
    exit /b %errorlevel%
)

%PY% "%ROOT%scripts\build_game.py" %*
set "RC=%errorlevel%"
if not "%RC%"=="0" (
    echo.
    echo [FAILED] Build exited with code %RC%.
)
exit /b %RC%
