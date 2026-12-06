# DataClonePro - macOS 构建指南

## 系统要求

- macOS 10.15 (Catalina) 或更高版本
- Xcode 12.0 或更高版本
- CMake 3.16 或更高版本
- Qt 6.x
- OpenSSL 3.5.x（推荐 3.5.9 LTS）

## 安装依赖

### 使用 Homebrew 安装

```bash
# 安装 Homebrew（如果尚未安装）
/bin/bash -c "$(curl -fsSL https://raw.githubusercontent.com/Homebrew/install/HEAD/install.sh)"

# 安装 CMake
brew install cmake

# 安装 Qt6
brew install qt@6

# 安装 OpenSSL
brew install openssl@3

# 将 Qt6 添加到 PATH（可选，添加到 ~/.zshrc 或 ~/.bash_profile）
echo 'export PATH="/usr/local/opt/qt@6/bin:$PATH"' >> ~/.zshrc
source ~/.zshrc
```

## 生成 Xcode 工程

### 方法 1：使用自动化脚本（推荐）

```bash
# 给脚本添加执行权限
chmod +x scripts/generate_xcode.sh

# 运行脚本
./scripts/generate_xcode.sh
```

脚本会自动：
1. 检查系统和依赖
2. 创建构建目录
3. 生成 Xcode 工程
4. 询问是否打开 Xcode

### 方法 2：手动生成

```bash
# 创建构建目录
mkdir -p build_xcode
cd build_xcode

# 生成 Xcode 工程
cmake -G "Xcode" \
    -DCMAKE_BUILD_TYPE=Debug \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=10.15 \
    -DCMAKE_OSX_ARCHITECTURES="x86_64;arm64" \
    ..

# 打开 Xcode 工程
open DataClonePro.xcodeproj
```

## 在 Xcode 中编译

1. 打开 `build_xcode/DataClonePro.xcodeproj`
2. 选择目标设备（My Mac）
3. 选择构建配置（Debug 或 Release）
4. 点击 Run 按钮（⌘R）或 Build 按钮（⌘B）

## 命令行编译

```bash
cd build_xcode

# Debug 构建
xcodebuild -configuration Debug

# Release 构建
xcodebuild -configuration Release

# 运行程序
./Debug/DataClonePro.app/Contents/MacOS/DataClonePro
```

## 新功能：macOS 设备热插拔检测

本版本新增了 macOS 平台的实时设备热插拔检测功能：

### 功能特性
- ✅ 实时检测 USB 设备、外接硬盘、SD 卡的插入和移除
- ✅ 自动刷新目录树，无需手动刷新
- ✅ 使用 macOS 原生 NSWorkspace 通知机制
- ✅ 零 CPU 占用，不影响电池续航
- ✅ 即时响应（< 100ms 延迟）

### 使用方法
1. 启动应用程序
2. 插入 USB 设备或外接硬盘
3. 目录树会自动刷新并显示新设备
4. 拔出设备时，目录树会自动更新

### 技术实现
- 使用 Objective-C++ 封装 NSWorkspace API
- 监听 `NSWorkspaceDidMountNotification` 和 `NSWorkspaceDidUnmountNotification`
- 通过 Qt 信号槽机制传递通知到 C++ 代码

## 安全移除驱动器

右键点击可移动设备（USB 驱动器、外接硬盘等），选择"安全移除驱动器"：

- 使用 `diskutil unmount` 命令安全卸载设备
- 成功时显示提示信息并自动刷新目录树
- 失败时显示详细错误信息

## 故障排除

### Qt6 未找到

如果 CMake 无法找到 Qt6，请设置环境变量：

```bash
export Qt6_DIR="/usr/local/opt/qt@6/lib/cmake/Qt6"
export CMAKE_PREFIX_PATH="/usr/local/opt/qt@6"
```

或在 CMake 命令中指定：

```bash
cmake -G "Xcode" \
    -DQt6_DIR="/usr/local/opt/qt@6/lib/cmake/Qt6" \
    ..
```

### OpenSSL 未找到

如果 CMake 无法找到 OpenSSL，请设置环境变量：

```bash
export OPENSSL_ROOT_DIR="/usr/local/opt/openssl@3"
```

或在 CMake 命令中指定：

```bash
cmake -G "Xcode" \
    -DOPENSSL_ROOT_DIR="/usr/local/opt/openssl@3" \
    ..
```

### 代码签名问题

如果遇到代码签名问题，可以在 Xcode 中：

1. 选择项目 -> Signing & Capabilities
2. 选择 "Automatically manage signing"
3. 选择你的开发团队

或者在 CMake 中设置：

```bash
cmake -G "Xcode" \
    -DAPPLE_DEVELOPER_ID="Developer ID Application: Your Name (TEAM_ID)" \
    ..
```

### 编译错误

如果遇到编译错误，请确保：

1. Xcode 命令行工具已安装：
   ```bash
   xcode-select --install
   ```

2. 所有依赖都已正确安装：
   ```bash
   brew list cmake qt@6 openssl@3
   ```

3. 清理构建目录并重新生成：
   ```bash
   rm -rf build_xcode
   ./scripts/generate_xcode.sh
   ```

## 调试

### 查看设备挂载/卸载日志

在 Xcode 中运行时，可以在控制台看到设备挂载/卸载的日志：

```
Device mounted: /Volumes/MY_USB
Device unmounted: /Volumes/MY_USB
```

### 断点调试

在以下位置设置断点：
- `MacOSDeviceMonitor::startMonitoring()` - 检查监控是否启动
- `DeviceObserver::deviceMounted:` - 检查通知是否收到
- `TaskConfigPanel::onDeviceMountedMac()` - 检查信号是否传递

## 打包发布

### 创建 .app 包

```bash
cd build_xcode
xcodebuild -configuration Release
```

生成的应用程序位于：`build_xcode/Release/DataClonePro.app`

### 创建 .dmg 安装包

```bash
# 安装 create-dmg 工具
brew install create-dmg

# 创建 DMG
create-dmg \
  --volname "DataClonePro" \
  --window-pos 200 120 \
  --window-size 800 400 \
  --icon-size 100 \
  --icon "DataClonePro.app" 200 190 \
  --hide-extension "DataClonePro.app" \
  --app-drop-link 600 185 \
  "DataClonePro.dmg" \
  "build_xcode/Release/DataClonePro.app"
```

## 支持的架构

本项目支持 Universal Binary，可在以下架构上运行：
- Intel x86_64（Intel Mac）
- Apple Silicon arm64（M1/M2/M3 Mac）

## 许可证

Copyright (C) 2026 DataClonePro
