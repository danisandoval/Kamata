@echo off
rem Configure, build and test one preset from a Visual Studio build environment.
rem Usage: scripts\build.cmd [preset] [mode] [extra ctest arguments, quoted]   (default msvc-release, changed)
rem Presets: msvc-debug msvc-release clangcl-release msvc-asan msvc-release-v0 clangcl-release-v0
rem Modes (owner, 2026-11-13: the whole suite runs once, when everything is done; see tests/TestTiers.cmake):
rem   changed        (default) the quick tier plus the data tests of the areas the change can reach (git diff against origin/main
rem                  and the working tree), no gate tests
rem   quick          the quick tier only (unit tests and source checks): seconds, between edits
rem   area:a+b       (or "area:a,b", quoted: cmd splits at a comma) the quick tier plus the data tests of those areas (assets load sim sound ui render rhi host tools)
rem   pr             every test the preset runs but the gate tier (and, under ASan, asan-gate): once per pull request, on the final tree
rem   full           every test the preset runs: a gate's or release's check (release_check.ps1 -Gate)
rem   build          configure and build, no tests
rem Extra ctest arguments: a third argument or the variable KAMATA_CTEST_ARGS, for example "-LE gpu" while the GPU is in use.
rem The selection is made, and ctest started, by scripts\select_tests.py: no "|" of a label regex goes through this shell.
rem The local stand-in for CI: the owner does not want hosted CI (GitHub Actions) until much later.
setlocal
set "PRESET=%~1"
if "%PRESET%"=="" set "PRESET=msvc-release"
set "MODE=%~2"
if "%MODE%"=="" set "MODE=changed"
rem cl prints its /showIncludes lines in the language of Windows ("Nota: inclusión del archivo: ", VSLANG has no effect on this PC) and
rem encodes them in the console's code page. CMake records the prefix it saw at configure time and Ninja strips lines by it, so a
rem configure and a build under different code pages record no header dependencies: a change to a header alone rebuilds nothing and
rem stale objects of an old layout are linked (D1844; the owner's replays stopped at tick 4580, 2026-11-27). The code page is fixed
rem here for both steps and the tree is checked after the configure.
set "VSLANG=1033"
chcp 65001 >nul
set "VSROOT=%ProgramFiles(x86)%\Microsoft Visual Studio\2022\BuildTools"
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
rem clang-cl ships with the Build Tools; append it so cl stays the MSVC one.
set "PATH=%PATH%;%VSROOT%\VC\Tools\Llvm\x64\bin"
cd /d "%~dp0.." || exit /b 1
set "INPUTS="
if "%KAMATA_RELEASE_INPUTS%"=="1" set "INPUTS=-C scripts/release_inputs.cmake"
cmake --preset %PRESET% %INPUTS% || exit /b 1
py -I scripts\check_deps_prefix.py local\build\%PRESET% || exit /b 1
cmake --build --preset %PRESET% || exit /b 1
if /i "%MODE%"=="build" exit /b 0
rem ctest runs the tests in parallel, one per core; the CMake rules (tests/CMakeLists.txt) keep timing and GPU tests apart. A caller can set its own level.
if not defined CTEST_PARALLEL_LEVEL set "CTEST_PARALLEL_LEVEL=%NUMBER_OF_PROCESSORS%"
set "EXTRA=%~3"
if defined KAMATA_CTEST_ARGS set "EXTRA=%KAMATA_CTEST_ARGS% %EXTRA%"
echo build.cmd: %PRESET% tests in mode %MODE% (the whole suite: scripts\build.cmd %PRESET% full)
if defined EXTRA (
  py -I scripts\select_tests.py --run --preset %PRESET% --mode "%MODE%" -- "%EXTRA%" || exit /b 1
) else (
  py -I scripts\select_tests.py --run --preset %PRESET% --mode "%MODE%" || exit /b 1
)
