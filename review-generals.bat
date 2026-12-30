@echo off
setlocal
cd /d "%~dp0"
python -B tools\general-review\build.py --open %*
if errorlevel 1 (
  echo Failed to build the review desk. See details above.
  pause
  exit /b 1
)
