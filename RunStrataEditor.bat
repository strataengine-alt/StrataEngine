@echo off
setlocal
set ROOT=%~dp0

if exist "%ROOT%Bin\StrataEditor.exe" (
    start "" "%ROOT%Bin\StrataEditor.exe" %*
    exit /b 0
)
if exist "%ROOT%build\Editor\Release\StrataEditor.exe" (
    start "" "%ROOT%build\Editor\Release\StrataEditor.exe" %*
    exit /b 0
)
if exist "%ROOT%build\Editor\Debug\StrataEditor.exe" (
    start "" "%ROOT%build\Editor\Debug\StrataEditor.exe" %*
    exit /b 0
)

echo [StrataEngine] StrataEditor.exe not found. Run: powershell -ExecutionPolicy Bypass -File build_strata.ps1 -Config Release
pause
exit /b 1
