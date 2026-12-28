@echo off
setlocal
where py >nul 2>nul
if errorlevel 1 (
  echo Install Python 3.12 for Windows with the Python launcher and Tcl/Tk.
  pause
  exit /b 1
)
py -3.12 -B "%~dp0builder\gui.py" %*
if errorlevel 1 (
  echo Check the Python 3.12 installation.
  pause
  exit /b 1
)
