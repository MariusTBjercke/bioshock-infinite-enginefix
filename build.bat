@echo off
rem Builds build\bioshock_infinite_enginefix.asi. "build.bat test" also builds and runs the stand-in test.
rem Needs Visual Studio with the "Desktop development with C++" x86 tools.
rem Set VCVARS to your vcvars32.bat if Visual Studio is not in the default location.
setlocal
if not defined VCVARS set "VCVARS=C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars32.bat"
if not exist "%VCVARS%" set "VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat"
if not exist "%VCVARS%" (
    echo vcvars32.bat not found. Set VCVARS to its full path.
    exit /b 1
)
call "%VCVARS%" >nul 2>nul || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build

rc /nologo /fo build\version.res src\version.rc || exit /b 1
cl /nologo /O2 /W4 /WX /MT /LD src\enginefix.c src\thread_stacks.c src\memory_log.c src\captions.c src\voxophones.c src\quicksave.c src\kept_save.c src\ui_images.c src\prompt_icon.c src\near_plane.c src\driver_leak.c src\texture_queue.c build\version.res /Fobuild\ /link user32.lib advapi32.lib /OUT:build\bioshock_infinite_enginefix.asi /IMPLIB:build\enginefix.lib || exit /b 1
echo Built build\bioshock_infinite_enginefix.asi
if /i not "%~1"=="test" exit /b 0

rem The plugin only works in a process with the game's name, so the stand-in has it too.
if not exist build\test mkdir build\test
cl /nologo /O2 /W4 /WX /MT /Isrc tests\standin.c src\captions.c src\kept_save.c /Fobuild\test\ /link advapi32.lib /LARGEADDRESSAWARE /STACK:5000000,5000000 /OUT:build\test\BioShockInfinite.exe || exit /b 1
copy /y build\bioshock_infinite_enginefix.asi build\test\ >nul
build\test\BioShockInfinite.exe || exit /b 1
