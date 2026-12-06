@echo off
REM Generate Visual Studio 2026 Solution for Data Copy Tool
REM Run this script from the project root directory

echo ========================================
echo Data Copy Tool - VS2026 Project Generator
echo ========================================

REM Check if CMake is available
where cmake >nul 2>nul
if %ERRORLEVEL% neq 0 (
    echo ERROR: CMake not found in PATH
    echo Please install CMake and add it to your PATH
    pause
    exit /b 1
)

REM Check if Qt6 is configured
if not defined Qt6_DIR (
    echo WARNING: Qt6_DIR environment variable not set
    echo Please set Qt6_DIR to your Qt6 installation path
    echo Example: set Qt6_DIR=D:\Qt\6.10.1\msvc2022_64\lib\cmake\Qt6
)

REM Create build directory
if not exist "build\vs2026" mkdir "build\vs2026"

REM Generate VS2026 solution
echo.
echo Generating Visual Studio 2026 solution...
cmake -G "Visual Studio 18 2026" -A x64 -B build/vs2026 -S ..\

if %ERRORLEVEL% neq 0 (
    echo.
    echo ERROR: CMake configuration failed
    pause
    exit /b 1
)

echo.
echo ========================================
echo Solution generated successfully!
echo.
echo Solution file: build\vs2026\DataCopyTool.sln
echo.
echo To open in Visual Studio:
echo   1. Open build\vs2026\DataCopyTool.sln
echo   2. Set DataCopyTool as startup project
echo   3. Build and run
echo ========================================

pause
