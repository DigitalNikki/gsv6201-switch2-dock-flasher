@echo off
setlocal
if not defined CC set "CC=gcc"
"%CC%" -O2 -Wall probe.c -o probe.exe || exit /b 1
"%CC%" -O2 -Wall flash.c -o flash.exe || exit /b 1
echo Built probe.exe and flash.exe
endlocal