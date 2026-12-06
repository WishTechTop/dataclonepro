#!/bin/bash
# DataClonePro macOS 安装包制作脚本
# 需要: Qt 6.x, macdeployqt, create-dmg (可选)
# 支持: Universal Binary (Intel + Apple Silicon) 和代码签名

set -e

# 配置
APP_NAME="DataClonePro"
APP_VERSION="1.0.0"
BUILD_DIR="build"
RELEASE_DIR="${BUILD_DIR}/Release"
PACKAGE_DIR="package/macos"
BUNDLE_NAME="${APP_NAME}.app"

# 代码签名配置（可选）
# 设置环境变量 CODESIGN_IDENTITY 来启用代码签名
# 例如: export CODESIGN_IDENTITY="Developer ID Application: Your Name (TEAM_ID)"
CODESIGN_IDENTITY=${CODESIGN_IDENTITY:-""}

# 自动检测 Qt 路径
if [ -z "$QT_DIR" ]; then
    # 尝试常见的 Qt 安装路径
    if [ -d "$HOME/Qt/6.8.0/macos" ]; then
        QT_DIR="$HOME/Qt/6.8.0/macos"
    elif [ -d "$HOME/Qt/6.7.0/macos" ]; then
        QT_DIR="$HOME/Qt/6.7.0/macos"
    elif [ -d "/usr/local/opt/qt@6" ]; then
        QT_DIR="/usr/local/opt/qt@6"
    elif [ -d "/opt/homebrew/opt/qt@6" ]; then
        QT_DIR="/opt/homebrew/opt/qt@6"
    else
        echo "[ERROR] Qt directory not found. Please set QT_DIR environment variable."
        exit 1
    fi
fi

echo "========================================"
echo " ${APP_NAME} macOS Package Builder"
echo " Version: ${APP_VERSION}"
echo " Qt Path: ${QT_DIR}"
echo " Universal Binary: Yes (x86_64 + arm64)"
if [ -n "$CODESIGN_IDENTITY" ]; then
    echo " Code Signing: Enabled"
    echo " Identity: ${CODESIGN_IDENTITY}"
else
    echo " Code Signing: Disabled (set CODESIGN_IDENTITY to enable)"
fi
echo "========================================"
echo ""

# 检查构建目录
if [ ! -d "${RELEASE_DIR}/${BUNDLE_NAME}" ]; then
    echo "[ERROR] Release build not found. Please build the project first."
    echo "Run: cmake --build build --config Release"
    exit 1
fi

# 创建打包目录
echo "[1/6] Creating package directory..."
rm -rf "${PACKAGE_DIR}"
mkdir -p "${PACKAGE_DIR}"

# 复制 App Bundle
echo "[2/6] Copying application bundle..."
cp -R "${RELEASE_DIR}/${BUNDLE_NAME}" "${PACKAGE_DIR}/"

# 创建翻译目录并复制翻译文件
echo "[3/6] Copying translations..."
RESOURCES_DIR="${PACKAGE_DIR}/${BUNDLE_NAME}/Contents/Resources"
mkdir -p "${RESOURCES_DIR}/translations"

# 复制应用翻译文件
if [ -f "${RELEASE_DIR}/dataclonepro_zh.qm" ]; then
    cp "${RELEASE_DIR}/dataclonepro_zh.qm" "${RESOURCES_DIR}/translations/"
fi

# 复制 Qt 翻译文件
if [ -f "${QT_DIR}/translations/qtbase_zh_CN.qm" ]; then
    cp "${QT_DIR}/translations/qtbase_zh_CN.qm" "${RESOURCES_DIR}/translations/"
fi

# 运行 macdeployqt
echo "[4/6] Running macdeployqt..."
"${QT_DIR}/bin/macdeployqt" "${PACKAGE_DIR}/${BUNDLE_NAME}" -verbose=1

if [ $? -ne 0 ]; then
    echo "[ERROR] macdeployqt failed"
    exit 1
fi

# 代码签名（如果配置了签名身份）
if [ -n "$CODESIGN_IDENTITY" ]; then
    echo "[4.5/6] Code signing application..."
    codesign --force --options runtime --sign "$CODESIGN_IDENTITY" \
        --entitlements "${PACKAGE_DIR}/${BUNDLE_NAME}/Contents/Info.plist" \
        "${PACKAGE_DIR}/${BUNDLE_NAME}"
    
    # 验证签名
    codesign --verify --deep --strict "${PACKAGE_DIR}/${BUNDLE_NAME}"
    echo "Code signing completed and verified"
fi

# 创建版本信息文件
echo "[5/6] Creating version info..."
cat > "${RESOURCES_DIR}/version.txt" << EOF
${APP_NAME} v${APP_VERSION}
Build Date: $(date)
Platform: macOS
EOF

# 创建 DMG
echo "[6/6] Creating DMG installer..."
DMG_NAME="${APP_NAME}_${APP_VERSION}_macOS.dmg"

# 检查是否安装了 create-dmg
if command -v create-dmg &> /dev/null; then
    # 使用 create-dmg 创建美观的 DMG
    create-dmg \
        --volname "${APP_NAME}" \
        --volicon "${PACKAGE_DIR}/${BUNDLE_NAME}/Contents/Resources/AppIcon.icns" \
        --window-pos 200 120 \
        --window-size 600 400 \
        --icon-size 100 \
        --icon "${BUNDLE_NAME}" 150 190 \
        --hide-extension "${BUNDLE_NAME}" \
        --app-drop-link 450 190 \
        "package/${DMG_NAME}" \
        "${PACKAGE_DIR}/${BUNDLE_NAME}"
else
    # 使用 hdiutil 创建简单的 DMG
    echo "Note: Install 'create-dmg' for a better DMG layout"
    echo "  brew install create-dmg"
    
    # 创建临时目录
    DMG_TEMP="package/dmg_temp"
    rm -rf "${DMG_TEMP}"
    mkdir -p "${DMG_TEMP}"
    
    # 复制应用
    cp -R "${PACKAGE_DIR}/${BUNDLE_NAME}" "${DMG_TEMP}/"
    
    # 创建 Applications 链接
    ln -s /Applications "${DMG_TEMP}/Applications"
    
    # 创建 DMG
    hdiutil create -volname "${APP_NAME}" \
        -srcfolder "${DMG_TEMP}" \
        -ov -format UDZO \
        "package/${DMG_NAME}"
    
    # 清理临时目录
    rm -rf "${DMG_TEMP}"
fi

echo ""
echo "========================================"
echo " Package created successfully!"
echo " App Bundle: ${PACKAGE_DIR}/${BUNDLE_NAME}"
echo " DMG: package/${DMG_NAME}"
echo "========================================"
