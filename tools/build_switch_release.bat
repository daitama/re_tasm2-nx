@echo off
rem (port 81: setlocal, so GUARD_FORMS and IN_PLACE set here do not stay in the console for the next build)
setlocal
rem tasm2-nx (2026-12-23): this folder was tasm2-nx-rb766 when the PGO profile was trained, and GCC finds a function in a
rem profile by its source's path (port 753): built at the new name, surfaces.cpp lost 174 of its functions' profiles
rem (4 before; -fprofile-prefix-map does not help). So the build runs through a link with the old name, made here and
rem taken away after. To do without: train at the new path (docs/building.md, section 4) and take these lines out.
for %%I in ("%~dp0..") do set "HERE=%%~nxI"
for %%I in ("%~dp0..\..\tasm2-nx-rb766") do set "TRAINED=%%~fI"
if /i "%HERE%"=="tasm2-nx-rb766" goto build
if not exist "%TRAINED%\tools\build_switch_release.bat" mklink /J "%TRAINED%" "%~dp0.." >nul || exit /b 1
call "%TRAINED%\tools\build_switch_release.bat" %*
set "RESULT=%ERRORLEVEL%"
rmdir "%TRAINED%"
exit /b %RESULT%
:build
rem tasm2-nx: the released NRO, in a build folder of its own (docs/building.md): LTO, the PGO profile, the translated
rem shaders inside (2026-12-22, the user: "Ya, seperti TASM1"). RELEASE_SHADERS=ON: none inside; it then reads
rem deko3d_glsl.bin beside itself (tools\renut_release_shaders.py makes the files that form builds with).
rem Output: app\out\switch-pgo-use\renut.nro
set "BUILD_DIR=%~dp0..\app\out\switch-pgo-use"
if "%RELEASE_SHADERS%"=="" set "RELEASE_SHADERS=OFF"
set "CMAKE_EXTRA=-DBANJO_PGO=use -DBANJO_SWITCH_LTO=ON -DBANJO_RENUT_RELEASE_SHADERS=%RELEASE_SHADERS% -DTASM_PLAYER_LOGS=ON"
rem renut-ultimate (2026-11-11, port 78; sasrt-nx's idea 27, its -Final): the released NRO has no guard forms
rem (SASRT_HOT_GUARD_FORMS OFF, held so in the folder's cache), unless GUARD_FORMS=ON is set (sasrt-nx's -GuardForms).
if "%GUARD_FORMS%"=="" set "GUARD_FORMS=OFF"
rem renut-ultimate (2026-11-11, port 81; sasrt-nx's machine copies in place): the released NRO has the copies in place
rem (SASRT_HOT_IN_PLACE ON, held so) and reads that form's profile, pgo-inplace\ (CMake BANJO_PGO_DIR_IN_PLACE; the
rem configure stops while it has none). IN_PLACE=OFF, or GUARD_FORMS=ON, builds the hooked form with pgo\.
if "%IN_PLACE%"=="" if /i not "%GUARD_FORMS%"=="ON" set "IN_PLACE=ON"
if "%JOBS%"=="" set "JOBS=10"
call "%~dp0build_switch.bat" %*
