@echo off
setlocal
rem Start the Vela editor server and open it in the default browser.
cd /d "%~dp0.."
set "PY=python"
where py >nul 2>nul
if %errorlevel%==0 set "PY=py -3"
%PY% "%~dp0server.py" --open
if errorlevel 1 pause
