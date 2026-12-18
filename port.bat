@echo off
rem For running from source. Most people should use port.exe from the Releases page.
cd /d "%~dp0"
set PY=
where py >nul 2>nul && set PY=py -3
if not defined PY where python >nul 2>nul && set PY=python
if not defined PY (
  echo Python 3 was not found. Install it from python.org ^(tick "Add to PATH"^), or use port.exe from the Releases page.
  pause & exit /b 1
)
%PY% -c "import capstone" >nul 2>nul || (
  echo Installing the "capstone" disassembler package with pip ...
  %PY% -m pip install capstone || (echo pip failed & pause & exit /b 1)
)
set SMB_PAUSE=1
if "%~1"=="" (%PY% port.py) else (%PY% port.py --game "%~1")
