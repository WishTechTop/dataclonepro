@echo off
REM DataClonePro Windows 安装包制作脚本
REM 需要: Qt 6.x, NSIS (可选), windeployqt

setlocal enabledelayedexpansion

REM 配置
set APP_NAME=DataClonePro
set APP_VERSION=1.0.0
set BUILD_DIR=build
set RELEASE_DIR=%BUILD_DIR%\Release
set PACKAGE_DIR=package\windows
REM Qt 安装路径：运行前可通过 set QT_DIR=... 覆盖
if not defined QT_DIR set QT_DIR=D:\Qt\6.10.1\msvc2022_64

echo ========================================
echo  %APP_NAME% Windows Package Builder
echo  Version: %APP_VERSION%
echo ========================================
echo.

REM 检查构建目录
if not exist "%RELEASE_DIR%\%APP_NAME%.exe" (
    echo [ERROR] Release build not found. Please build the project first.
    echo Run: cmake --build build --config Release
    exit /b 1
)

REM 创建打包目录
echo [1/5] Creating package directory...
if exist "%PACKAGE_DIR%" rmdir /s /q "%PACKAGE_DIR%"
mkdir "%PACKAGE_DIR%"
mkdir "%PACKAGE_DIR%\translations"

REM 复制主程序
echo [2/5] Copying application files...
copy "%RELEASE_DIR%\%APP_NAME%.exe" "%PACKAGE_DIR%\"

REM 复制翻译文件
copy "%RELEASE_DIR%\translations\*.qm" "%PACKAGE_DIR%\translations\" 2>nul
copy "%RELEASE_DIR%\*.qm" "%PACKAGE_DIR%\translations\" 2>nul

REM 运行 windeployqt
echo [3/5] Running windeployqt...
"%QT_DIR%\bin\windeployqt.exe" --release --no-translations --no-system-d3d-compiler --no-opengl-sw "%PACKAGE_DIR%\%APP_NAME%.exe"

if errorlevel 1 (
    echo [ERROR] windeployqt failed
    exit /b 1
)

REM 复制 Qt 翻译文件
echo [4/5] Copying Qt translations...
copy "%QT_DIR%\translations\qtbase_zh_CN.qm" "%PACKAGE_DIR%\translations\" 2>nul

REM 创建版本信息文件
echo [5/5] Creating version info...
echo %APP_NAME% v%APP_VERSION% > "%PACKAGE_DIR%\version.txt"
echo Build Date: %date% %time% >> "%PACKAGE_DIR%\version.txt"

echo.
echo ========================================
echo  Package created successfully!
echo  Location: %PACKAGE_DIR%
echo ========================================
echo.

REM 可选：创建 ZIP 包
echo Creating ZIP archive...
powershell -Command "Compress-Archive -Path '%PACKAGE_DIR%\*' -DestinationPath 'package\%APP_NAME%_%APP_VERSION%_Windows_x64.zip' -Force"

echo.
echo ZIP archive: package\%APP_NAME%_%APP_VERSION%_Windows_x64.zip
echo.

pause
