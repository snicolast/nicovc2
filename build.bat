@echo off
rem Builds Virtua Cop 2 Native: extracts the ROM, recompiles it and builds with MSVC.
rem Usage: build.bat [path to vcop2.zip]   (or set VC2_ROM_ZIP, or put it next to
rem this file; only needed the first time)
setlocal
cd /d "%~dp0"
rem Started with a double click (cmd /c): keep the window open at the end so the
rem message can be read
set "PAUSE_AT_END="
for %%a in (%cmdcmdline%) do if /i "%%~a"=="/c" set PAUSE_AT_END=1
rem install.bat runs it and pauses itself
if defined VC2_NO_PAUSE set "PAUSE_AT_END="
set ZIP=%~1
if "%ZIP%"=="" set ZIP=%VC2_ROM_ZIP%
if "%ZIP%"=="" set ZIP=%~dp0vcop2.zip

rem Python 3.10 or later, checked: "python" in PATH can be an older one
call tools\find_python.bat || goto no_python
rem SDL3, NicoEngine and the HD pack: downloaded once into third_party\downloads.
rem First: the ROM tool and the recompilers below are NicoEngine's (tools\nico_tools.py
rem reads them from its archive), and CMake builds from the same copies after them
call tools\get_deps.bat || goto fail
rem NICO_ENGINE_DIR (a NicoEngine checkout to build with) gives the tools too, unless
rem NICOENGINE_DIR names another one for them alone
if defined NICO_ENGINE_DIR if not defined NICOENGINE_DIR set "NICOENGINE_DIR=%NICO_ENGINE_DIR%"
if exist data\program.bin if exist data\sound_program.bin goto rom_ok
if not exist "%ZIP%" goto no_rom
echo [1/4] Extracting the ROM
%VC2_PY% tools\romtool.py "%ZIP%" data || goto fail
:rom_ok
echo [2/4] Recompiling the game's code
%VC2_PY% tools\recomp_tgp.py data\program.bin build\gen_tgp || goto fail
%VC2_PY% tools\recomp.py data\program.bin build\gen || goto fail

rem Visual Studio 2022 or later (Build Tools or any edition) with the C++ tools and
rem its CMake, and a Windows SDK
call tools\find_vs.bat
if errorlevel 2 goto no_sdk
if not exist "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" goto no_vs
echo [3/4] Setting up Visual Studio ^("%VSDIR%"^)
rem A double quote in a PATH entry (left by some installers) breaks vcvars64.bat:
rem take the quotes out, for this window only
set "PATH=%PATH:"=%"
rem Its output is hidden unless it fails (a missing Windows SDK, for example)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >"%TEMP%\vc2_vcvars.log" 2>&1 || (
    type "%TEMP%\vc2_vcvars.log"
    echo Visual Studio setup failed. Check that the "Windows 11 SDK" component is installed.
    goto fail
)
set "CMAKE=%VSDIR%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
set "CTEST=%VSDIR%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\ctest.exe"
if not exist "%CMAKE%" goto no_vs
echo [4/4] Building
"%CMAKE%" -S . -B build\cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -DPython3_EXECUTABLE="%VC2_PYEXE%" "-DNICO_ENGINE_DIR=%NICO_ENGINE_DIR%" || goto fail
"%CMAKE%" --build build\cmake --target VirtuaCop2 || goto fail
copy /y build\cmake\VirtuaCop2.exe VirtuaCop2.exe >nul
rem The tests after the game: one that does not build or pass is reported but
rem does not take VirtuaCop2.exe away
set "TESTS_OK=1"
"%CMAKE%" --build build\cmake || set "TESTS_OK="
if defined TESTS_OK "%CTEST%" --test-dir build\cmake --output-on-failure || set "TESTS_OK="
echo.
echo Done: VirtuaCop2.exe
if not defined TESTS_OK echo Warning: the tests did not build or did not pass ^(see above^). The game is built and can be played.
if defined PAUSE_AT_END pause
exit /b 0

:fail
echo.
echo Build failed: see the message above.
if defined PAUSE_AT_END pause
exit /b 1

:no_rom
echo ROM not found ^("%ZIP%"^): pass the path to vcop2.zip as an argument ^(build.bat D:\roms\vcop2.zip^),
echo in the VC2_ROM_ZIP environment variable, or put it next to build.bat. Only needed the first time: it is extracted into data\.
goto fail

:no_python
echo Python 3.10 or later not found ^(an older Python or the Microsoft Store alias does not count^).
echo Run install.bat instead: it installs Python and the C++ tools, then builds.
goto fail

:no_vs
echo Visual Studio 2022 with the x64 C++ tools and CMake not found.
echo Run install.bat instead: it installs them, then builds. Or install Build Tools for
echo Visual Studio 2022 with the "Desktop development with C++" workload yourself.
goto fail
:no_sdk
echo Visual Studio is in "%VSDIR%" but there is no Windows SDK. Run install.bat: it adds
echo it. Or add "Windows 11 SDK" in the Visual Studio Installer ^(Individual components^).
goto fail
