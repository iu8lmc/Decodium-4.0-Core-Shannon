@echo off
setlocal
set "DECODIUM_LENS6=1"
set "DECODIUM_COOLER2=1"
set "DECODIUM_PRIME_TRIPLE=1"
set "DECODIUM_PRIMESIC42=1"
set "DECODIUM_PRIME_RANK=1"
set "DECODIUM_PRIME_BOOST=1"
pushd "%~dp0" || exit /b 1
call "%~dp0Profilo-Advanced.cmd"
set "rc=%errorlevel%"
popd
exit /b %rc%
