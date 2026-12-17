@echo off
setlocal
set "PSModulePath="
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0install.ps1" %*
set "HUXERUI_EXIT_CODE=%ERRORLEVEL%"
if "%~1"=="" if not "%HUXERUI_NO_PAUSE%"=="1" (
  setlocal enabledelayedexpansion
  set "HUXERUI_CMD=!cmdcmdline:"=!"
  if /i not "!HUXERUI_CMD!"=="!HUXERUI_CMD:/c=!" (
    echo.
    pause
  )
  endlocal
)
exit /b %HUXERUI_EXIT_CODE%
