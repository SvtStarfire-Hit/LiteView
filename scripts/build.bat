@echo off
setlocal EnableExtensions

set "ROOT=%~dp0.."
pushd "%ROOT%" || exit /b 1
set "ROOT=%CD%"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
    echo [LiteView] vswhere.exe not found. Install Visual Studio 2022 Build Tools with the C++ workload.
    popd
    exit /b 1
)
set "VSROOT="
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
if not defined VSROOT (
    echo [LiteView] MSVC x64 toolchain not found. Install Visual Studio 2022 Build Tools with the C++ workload.
    popd
    exit /b 1
)
call "%VSROOT%\VC\Auxiliary\Build\vcvars64.bat" >nul
if not "%errorlevel%"=="0" (
    echo [LiteView] Failed to initialize the MSVC environment.
    popd
    exit /b 1
)

set "GEN=Ninja"
where ninja >nul 2>nul
if not "%errorlevel%"=="0" (
    set "GEN=NMake Makefiles"
)

cmake -S "%ROOT%" -B "%ROOT%\build" -G "%GEN%" -DCMAKE_BUILD_TYPE=Release
if not "%errorlevel%"=="0" (
    popd
    exit /b 1
)
cmake --build "%ROOT%\build" --config Release
if not "%errorlevel%"=="0" (
    popd
    exit /b 1
)

if not exist "%ROOT%\dist" mkdir "%ROOT%\dist"
copy /Y "%ROOT%\build\bin\LiteView.exe" "%ROOT%\dist\LiteView.exe" >nul
echo [LiteView] Built: %ROOT%\dist\LiteView.exe
popd
exit /b 0
