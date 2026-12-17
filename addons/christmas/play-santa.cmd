@echo off
setlocal
set "VC2_SANTA_TEST=1"
call "%~dp0play-file1.cmd" --invincible %*
exit /b %errorlevel%
