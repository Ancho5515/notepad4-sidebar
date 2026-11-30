@echo off
setlocal
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoLogo -NoProfile -ExecutionPolicy RemoteSigned -File "%~dp0scripts\build.ps1" -CleanOldBuilds
set "notepad4_build_exit=%errorlevel%"
if "%notepad4_build_exit%"=="0" echo Release: "%~dp0build\windows-x64\Release\Notepad4Sidebar.exe"
pause
exit /b %notepad4_build_exit%
