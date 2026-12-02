@echo off
setlocal
rem Always open the current published build, including when an old shortcut passes an executable path.
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File "%~dp0Scripts\Launch-Playtest.ps1" -Latest %*
if not errorlevel 1 exit /b 0
pause
exit /b 1
