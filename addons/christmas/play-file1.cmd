@echo off
setlocal
pushd "%~dp0..\.." || exit /b 1
set "game=build\xmas\VirtuaCop2-Christmas.exe"
if not exist "%game%" set "game=build\xmas\Release\VirtuaCop2-Christmas.exe"
if not exist "%game%" set "game=VirtuaCop2-Christmas.exe"
if not exist "%game%" set "game=build\xmas\VirtuaCop2.exe"
if not exist "%game%" set "game=build\xmas\Release\VirtuaCop2.exe"
if not exist "%game%" set "game=VirtuaCop2.exe"
if not exist "%game%" (
    echo Build the Christmas target first. See addons\christmas\README.md.
    pause
    exit /b 1
)
set "VC2_CHRISTMAS=1"
"%game%" --no-menu --debug-jump 1 1 1 --window 2 --aspect 16:9 --aa msaa --msaa 4 --sun on --sun-shadows on --hdr on --bloom low --textures filtered --hd-hud on --shot-flash off %*
set "result=%errorlevel%"
popd
exit /b %result%
