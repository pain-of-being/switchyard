@echo off
setlocal
rem Runs the Cinematic Canyon benchmark from the project's Scripts folder or from an extracted build's Scripts folder.
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File "%~dp0Benchmark-Canyon.ps1" %*
set "BenchmarkExit=%errorlevel%"
echo.
pause
exit /b %BenchmarkExit%
