@echo off
setlocal
set "ROOT=%~dp0"
set "PY_CMD="

call :find_python
if not defined PY_CMD (
    echo [ERROR] Python 3 is required. Install Python 3 from https://www.python.org/downloads/
    pause
    exit /b 1
)

if "%~1"=="" (
    %PY_CMD% "%ROOT%scripts\jar2pocketgo_gui.py"
    exit /b %errorlevel%
)

if /I "%~1"=="--gui" (
    %PY_CMD% "%ROOT%scripts\jar2pocketgo_gui.py"
    exit /b %errorlevel%
)

if /I "%~1"=="setup" (
    shift
    %PY_CMD% "%ROOT%scripts\setup_sdk.py" %1 %2 %3 %4 %5 %6 %7 %8 %9
    exit /b %errorlevel%
)

if /I "%~1"=="doctor" (
    %PY_CMD% "%ROOT%scripts\setup_sdk.py" --check
    exit /b %errorlevel%
)

%PY_CMD% "%ROOT%scripts\build_game.py" %*
set "RC=%errorlevel%"
if not "%RC%"=="0" (
    echo.
    echo [FAILED] Build exited with code %RC%.
)
exit /b %RC%

:find_python
call :try_py py -3
if defined PY_CMD exit /b 0
for /f "delims=" %%I in ('where python 2^>nul') do call :try_py "%%~I"
if defined PY_CMD exit /b 0
for /f "delims=" %%I in ('where python3 2^>nul') do call :try_py "%%~I"
if defined PY_CMD exit /b 0
for /d %%D in ("%LocalAppData%\Programs\Python\Python3*" "%ProgramFiles%\Python3*") do (
    if exist "%%~D\python.exe" call :try_py "%%~D\python.exe"
)
if defined PY_CMD exit /b 0
exit /b 1

:try_py
if defined PY_CMD exit /b 0
%* -c "import sys; raise SystemExit(0 if sys.version_info[0]>=3 else 1)" >nul 2>nul
if %errorlevel%==0 set "PY_CMD=%*"
exit /b 0
