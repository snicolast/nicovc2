@echo off
setlocal
set "VC2_DANCE_TEST="
set "VC2_SANTA_TEST="
if /i "%~1"=="--last-gift" (
    set "VC2_DANCE_TEST=1"
    set "VC2_SANTA_TEST=1"
    call "%~dp0play-file1.cmd" --invincible
) else (
    call "%~dp0play-file1.cmd" --invincible %*
)
exit /b %errorlevel%
