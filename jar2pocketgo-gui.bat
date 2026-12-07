@echo off
setlocal
set "ROOT=%~dp0"

where pyw >nul 2>nul
if %errorlevel%==0 (
    start "" pyw -3 "%ROOT%scripts\jar2pocketgo_gui.py"
    exit /b 0
)

where py >nul 2>nul
if %errorlevel%==0 (
    py -3 "%ROOT%scripts\jar2pocketgo_gui.py"
    exit /b %errorlevel%
)

where pythonw >nul 2>nul
if %errorlevel%==0 (
    start "" pythonw "%ROOT%scripts\jar2pocketgo_gui.py"
    exit /b 0
)

where python >nul 2>nul
if %errorlevel%==0 (
    python "%ROOT%scripts\jar2pocketgo_gui.py"
    exit /b %errorlevel%
)

echo [ERROR] Python 3 is required. Install Python 3 from https://www.python.org/downloads/
pause
exit /b 1
