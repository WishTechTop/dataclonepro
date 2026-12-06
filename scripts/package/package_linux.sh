#!/bin/bash
# DataClonePro Linux 安装包制作脚本
# 支持: AppImage, DEB, RPM

set -e

# 配置
APP_NAME="DataClonePro"
APP_NAME_LOWER="dataclonepro"
APP_VERSION="1.0.0"
BUILD_DIR="build"
PACKAGE_DIR="package/linux"
APPDIR="${PACKAGE_DIR}/${APP_NAME}.AppDir"

# 自动检测 Qt 路径
if [ -z "$QT_DIR" ]; then
    # 尝试常见的 Qt 安装路径
    if [ -d "$HOME/Qt/6.8.0/gcc_64" ]; then
        QT_DIR="$HOME/Qt/6.8.0/gcc_64"
    elif [ -d "$HOME/Qt/6.7.0/gcc_64" ]; then
        QT_DIR="$HOME/Qt/6.7.0/gcc_64"
    elif [ -d "/usr/lib/qt6" ]; then
        QT_DIR="/usr/lib/qt6"
    else
        # 尝试使用 qmake 查找
        QMAKE_PATH=$(which qmake6 2>/dev/null || which qmake 2>/dev/null || echo "")
        if [ -n "$QMAKE_PATH" ]; then
            QT_DIR=$(dirname $(dirname "$QMAKE_PATH"))
        else
            echo "[WARNING] Qt directory not found. Using system Qt."
            QT_DIR="/usr"
        fi
    fi
fi

echo "========================================"
echo " ${APP_NAME} Linux Package Builder"
echo " Version: ${APP_VERSION}"
echo " Qt Path: ${QT_DIR}"
echo "========================================"
echo ""

# 检查构建目录
if [ ! -f "${BUILD_DIR}/${APP_NAME}" ]; then
    echo "[ERROR] Release build not found. Please build the project first."
    echo "Run: cmake -B build && cmake --build build --config Release"
    exit 1
fi

# 创建 AppDir 结构
echo "[1/6] Creating AppDir structure..."
rm -rf "${PACKAGE_DIR}"
mkdir -p "${APPDIR}/usr/bin"
mkdir -p "${APPDIR}/usr/lib"
mkdir -p "${APPDIR}/usr/share/applications"
mkdir -p "${APPDIR}/usr/share/icons/hicolor/256x256/apps"
mkdir -p "${APPDIR}/usr/share/translations"

# 复制可执行文件
echo "[2/6] Copying application files..."
cp "${BUILD_DIR}/${APP_NAME}" "${APPDIR}/usr/bin/"
chmod +x "${APPDIR}/usr/bin/${APP_NAME}"

# 复制翻译文件
echo "[3/6] Copying translations..."
if [ -f "${BUILD_DIR}/dataclonepro_zh.qm" ]; then
    cp "${BUILD_DIR}/dataclonepro_zh.qm" "${APPDIR}/usr/share/translations/"
fi
if [ -f "${QT_DIR}/translations/qtbase_zh_CN.qm" ]; then
    cp "${QT_DIR}/translations/qtbase_zh_CN.qm" "${APPDIR}/usr/share/translations/"
fi

# 创建 .desktop 文件
echo "[4/6] Creating desktop entry..."
cat > "${APPDIR}/usr/share/applications/${APP_NAME_LOWER}.desktop" << EOF
[Desktop Entry]
Type=Application
Name=${APP_NAME}
Comment=Cross-platform Data Backup and Verification Tool
Comment[zh_CN]=跨平台数据备份与校验工具
Exec=${APP_NAME}
Icon=${APP_NAME_LOWER}
Categories=Utility;FileTools;
Terminal=false
StartupNotify=true
EOF

# 复制到 AppDir 根目录
cp "${APPDIR}/usr/share/applications/${APP_NAME_LOWER}.desktop" "${APPDIR}/"

# 创建图标（如果存在）
echo "[5/6] Setting up icons..."
if [ -f "src/resources/icons/app.png" ]; then
    cp "src/resources/icons/app.png" "${APPDIR}/usr/share/icons/hicolor/256x256/apps/${APP_NAME_LOWER}.png"
    cp "src/resources/icons/app.png" "${APPDIR}/${APP_NAME_LOWER}.png"
else
    # 创建占位图标
    echo "[WARNING] App icon not found, creating placeholder"
    # 如果有 ImageMagick，创建简单图标
    if command -v convert &> /dev/null; then
        convert -size 256x256 xc:steelblue \
            -fill white -gravity center -pointsize 48 \
            -annotate 0 "DCP" \
            "${APPDIR}/usr/share/icons/hicolor/256x256/apps/${APP_NAME_LOWER}.png"
        cp "${APPDIR}/usr/share/icons/hicolor/256x256/apps/${APP_NAME_LOWER}.png" "${APPDIR}/"
    fi
fi

# 创建 AppRun 脚本
cat > "${APPDIR}/AppRun" << 'EOF'
#!/bin/bash
SELF=$(readlink -f "$0")
HERE=${SELF%/*}
export PATH="${HERE}/usr/bin:${PATH}"
export LD_LIBRARY_PATH="${HERE}/usr/lib:${LD_LIBRARY_PATH}"
export QT_PLUGIN_PATH="${HERE}/usr/plugins"
export QT_QPA_PLATFORM_PLUGIN_PATH="${HERE}/usr/plugins/platforms"
exec "${HERE}/usr/bin/DataClonePro" "$@"
EOF
chmod +x "${APPDIR}/AppRun"

# 复制 Qt 库和插件
echo "[6/6] Copying Qt dependencies..."

# 复制必要的 Qt 库
QT_LIBS="libQt6Core libQt6Gui libQt6Widgets libQt6Network libQt6Concurrent libQt6Sql libQt6DBus libQt6XcbQpa"
for lib in $QT_LIBS; do
    if [ -f "${QT_DIR}/lib/${lib}.so.6" ]; then
        cp -L "${QT_DIR}/lib/${lib}.so.6" "${APPDIR}/usr/lib/"
    fi
done

# 复制 Qt 插件
mkdir -p "${APPDIR}/usr/plugins/platforms"
mkdir -p "${APPDIR}/usr/plugins/sqldrivers"
mkdir -p "${APPDIR}/usr/plugins/imageformats"
mkdir -p "${APPDIR}/usr/plugins/xcbglintegrations"

if [ -d "${QT_DIR}/plugins" ]; then
    cp -L "${QT_DIR}/plugins/platforms/libqxcb.so" "${APPDIR}/usr/plugins/platforms/" 2>/dev/null || true
    cp -L "${QT_DIR}/plugins/sqldrivers/libqsqlite.so" "${APPDIR}/usr/plugins/sqldrivers/" 2>/dev/null || true
    cp -L "${QT_DIR}/plugins/imageformats/"*.so "${APPDIR}/usr/plugins/imageformats/" 2>/dev/null || true
    cp -L "${QT_DIR}/plugins/xcbglintegrations/"*.so "${APPDIR}/usr/plugins/xcbglintegrations/" 2>/dev/null || true
fi

# 创建版本信息
cat > "${APPDIR}/usr/share/version.txt" << EOF
${APP_NAME} v${APP_VERSION}
Build Date: $(date)
Platform: Linux
EOF

echo ""
echo "========================================"
echo " AppDir created: ${APPDIR}"
echo "========================================"
echo ""

# 尝试创建 AppImage
if command -v appimagetool &> /dev/null; then
    echo "Creating AppImage..."
    ARCH=$(uname -m)
    appimagetool "${APPDIR}" "package/${APP_NAME}_${APP_VERSION}_Linux_${ARCH}.AppImage"
    echo ""
    echo "AppImage created: package/${APP_NAME}_${APP_VERSION}_Linux_${ARCH}.AppImage"
elif [ -f "linuxdeploy-x86_64.AppImage" ] || command -v linuxdeploy &> /dev/null; then
    echo "Creating AppImage with linuxdeploy..."
    LINUXDEPLOY=$(command -v linuxdeploy || echo "./linuxdeploy-x86_64.AppImage")
    $LINUXDEPLOY --appdir="${APPDIR}" --output=appimage
else
    echo ""
    echo "[INFO] To create AppImage, install appimagetool or linuxdeploy:"
    echo "  wget https://github.com/AppImage/AppImageKit/releases/download/continuous/appimagetool-x86_64.AppImage"
    echo "  chmod +x appimagetool-x86_64.AppImage"
    echo "  sudo mv appimagetool-x86_64.AppImage /usr/local/bin/appimagetool"
    echo ""
    echo "Or create a tarball:"
    echo "  tar -czvf package/${APP_NAME}_${APP_VERSION}_Linux.tar.gz -C ${PACKAGE_DIR} ${APP_NAME}.AppDir"
fi

# 创建 tar.gz 包
echo ""
echo "Creating tarball..."
tar -czvf "package/${APP_NAME}_${APP_VERSION}_Linux.tar.gz" -C "${PACKAGE_DIR}" "${APP_NAME}.AppDir"
echo "Tarball created: package/${APP_NAME}_${APP_VERSION}_Linux.tar.gz"

echo ""
echo "========================================"
echo " Package build complete!"
echo "========================================"
