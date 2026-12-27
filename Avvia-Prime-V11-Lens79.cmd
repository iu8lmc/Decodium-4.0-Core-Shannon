@echo off
setlocal
set "DECODIUM_PRIMELENS79=4"
set "DECODIUM_PRIMELENS79_CSV=%LOCALAPPDATA%\Decodium\PrimeLens79.csv"
if not exist "%LOCALAPPDATA%\Decodium" mkdir "%LOCALAPPDATA%\Decodium"
call "%~dp0Avvia-Prime-V11.cmd"
