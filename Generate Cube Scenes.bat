@echo off
setlocal
pushd "%~dp0" || exit /b 1

if not "%~2"=="" goto :usage
if "%~1"=="" goto :build
if "%~1"=="4000" goto :build
if "%~1"=="10000" goto :build
goto :usage

:build
set "BUILD_DIR=build\SceneGenerator"

cmake -S "Tools\SceneGenerator" -B "%BUILD_DIR%" -G "Visual Studio 18 2026" -A x64
if errorlevel 1 goto :failed

cmake --build "%BUILD_DIR%" --config Release
if errorlevel 1 goto :failed

if "%~1"=="" (
    "%BUILD_DIR%\Release\SceneGenerator.exe" "Sandbox\src\Assets\Scenes"
) else (
    "%BUILD_DIR%\Release\SceneGenerator.exe" "Sandbox\src\Assets\Scenes" "%~1"
)
if errorlevel 1 goto :failed

popd
exit /b 0

:usage
echo Usage: "%~nx0" [4000^|10000]
:failed
popd
exit /b 1
