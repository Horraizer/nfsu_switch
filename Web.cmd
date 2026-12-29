@echo off
setlocal DisableDelayedExpansion
py -3.12 -B "%~dp0builder\web_builder.py" %*
if errorlevel 1 (
  echo Check Python 3.12 with Tcl/Tk and the contents of the local kit.
  if "%~1"=="" pause
  exit /b 1
)
