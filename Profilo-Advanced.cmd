@echo off
setlocal
set "DECODIUM_PRIMESIC41=1"
set "DECODIUM_COOLER_AUTO=1"
set "DECODIUM_PRIMESIC357_V3=1"
set "DECODIUM_PRIMESIC357_CSV=%LOCALAPPDATA%\Decodium\PrimeSIC42-Advanced.csv"
set "DECODIUM_PRIMELENS79=5"
set "DECODIUM_PRIMELENS79_CSV=%LOCALAPPDATA%\Decodium\PrimeLens79-V6-SIC42-Advanced.csv"
if not exist "%LOCALAPPDATA%\Decodium" mkdir "%LOCALAPPDATA%\Decodium"
call "%~dp0Avvia-Prime-V11.cmd"
