@echo off
setlocal
set "VC2_CHRISTMAS=1"
set "VC2_XMAS_ARCADE=1"
set "VC2_SANTA_TEST="
set "VC2_DANCE_TEST="
call "%~dp0play-file1.cmd" --invincible %*
exit /b %errorlevel%
