@echo off
setlocal
cd /d "%~dp0"
"%~dp0decodium.exe" %*
exit /b %errorlevel%
