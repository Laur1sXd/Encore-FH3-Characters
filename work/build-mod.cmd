@echo off
setlocal
where cl.exe >nul 2>nul
if errorlevel 1 (
  for /f "usebackq delims=" %%V in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
    call "%%V\VC\Auxiliary\Build\vcvars64.bat"
  )
  if errorlevel 1 exit /b 1
)
if not defined FH3_MOD_SDK (
  echo Set FH3_MOD_SDK to the directory containing fh3mod.h.
  exit /b 2
)
set "LINEUP_COUNT_TO_BUILD=100"
if "%~1"=="smoke" set "LINEUP_COUNT_TO_BUILD=5"
cl /nologo /std:c++17 /EHsc /O2 /W4 /WX /MT /LD /DLINEUP_COUNT=%LINEUP_COUNT_TO_BUILD% /I"%FH3_MOD_SDK%" /Fo"%~dp0lineup_mod.obj" "%~dp0lineup_mod.cpp" /link /OUT:"%~dp0EncoreFH3Characters.dll"
