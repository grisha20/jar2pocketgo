@echo off
setlocal
set "ROOT=%~dp0"
set "GUI_CMD="
set "GUI_WINDOWED=0"

call :find_gui_python
if not defined GUI_CMD (
    echo [ERROR] Python 3 is required. Install Python 3 from https://www.python.org/downloads/
    pause
    exit /b 1
)

if "%GUI_WINDOWED%"=="1" (
    start "" %GUI_CMD% "%ROOT%scripts\jar2pocketgo_gui.py" %*
    exit /b 0
)

%GUI_CMD% "%ROOT%scripts\jar2pocketgo_gui.py" %*
set "RC=%errorlevel%"
if not "%RC%"=="0" (
    echo.
    echo [ERROR] GUI exited with code %RC%.
    pause
)
exit /b %RC%

:find_gui_python
py -3 -c "import sys; raise SystemExit(0 if sys.version_info[0]>=3 else 1)" >nul 2>nul
if %errorlevel%==0 goto :use_py3

for /f "delims=" %%I in ('where python 2^>nul') do call :try_gui_exe "%%~I"
if defined GUI_CMD exit /b 0
for /f "delims=" %%I in ('where python3 2^>nul') do call :try_gui_exe "%%~I"
if defined GUI_CMD exit /b 0
for /d %%D in ("%LocalAppData%\Programs\Python\Python3*" "%ProgramFiles%\Python3*") do (
    if exist "%%~D\python.exe" call :try_gui_exe "%%~D\python.exe"
)
if defined GUI_CMD exit /b 0
exit /b 1

:use_py3
where pyw >nul 2>nul
if %errorlevel%==0 (
    set "GUI_CMD=pyw -3"
    set "GUI_WINDOWED=1"
    exit /b 0
)
set "GUI_CMD=py -3"
exit /b 0

:try_gui_exe
if defined GUI_CMD exit /b 0
"%~1" -c "import sys; raise SystemExit(0 if sys.version_info[0]>=3 else 1)" >nul 2>nul
if not %errorlevel%==0 exit /b 0
set "PY_DIR=%~dp1"
if exist "%PY_DIR%pythonw.exe" (
    set "GUI_CMD="%PY_DIR%pythonw.exe""
    set "GUI_WINDOWED=1"
) else (
    set "GUI_CMD="%~1""
)
exit /b 0
