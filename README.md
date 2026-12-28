# DataClonePro

跨平台数据备份与校验工具 / Cross-platform Data Backup and Verification Tool

## 功能特性 / Features

- 多目标备份（支持同时备份到1-3个目标）
- 文件校验（MD5、xxHash64、文件大小）
- 跳过相同文件
- 任务历史记录与统计
- 邮件通知（SMTP）
- 磁盘测速
- 中英文界面

## 系统要求 / Requirements

- Qt 6.5+
- CMake 3.16+
- OpenSSL（Windows 版已附带在 third_party/openssl，无需另行安装）
- C++17 编译器

## 构建说明 / Build Instructions

### Windows (Visual Studio)

```bash
# 生成 Visual Studio 项目（CMAKE_PREFIX_PATH 改为你的 Qt 安装路径）
cmake -B build -G "Visual Studio 18 2026" -A x64 -DCMAKE_PREFIX_PATH=C:/Qt/6.10.1/msvc2022_64

# 构建
cmake --build build --config Release
```

### macOS (Xcode)

```bash
# 生成 Xcode 项目
cmake -B build -G Xcode

# 构建
cmake --build build --config Release

# 或使用脚本
./scripts/generate_xcode.sh
```

### Linux

```bash
cmake -B build
cmake --build build --config Release
```

## 测试与 CI / Testing & CI

Windows 自动化测试入口（需要 Qt 6.10.1 msvc2022_64、Visual Studio 18 2026 与支持 `--output-junit` 的 CMake/CTest）：

```powershell
# 构建 + 全量 CTest + JUnit + 对账自测 + CI 汇总
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\ci.ps1

# 仅构建并运行 CTest（默认输出 artifacts\ctest-Debug.xml）
powershell -NoProfile -ExecutionPolicy Bypass -File scripts\run_all_tests.ps1

# 独立数据对账脚本自测 / 实际对账
python scripts\verify_data_reconcile.py self-test
python scripts\verify_data_reconcile.py verify --source <源目录> --dest <目标目录>
```

脚本参数、JUnit 位置、GitHub Actions 自托管 Runner 接入和独立数据对账说明见 [自动化测试与 CI 使用说明](docs/DataClonePro_自动化测试与CI使用说明_20261229.md)。`stress_tests.ps1`、`volume_sim.ps1` 已参数化并支持 `-ListOnly` / 可选 JUnit；默认 CI 不运行耗时的长稳/容量压测。

## 打包发布 / Packaging

### Windows

```batch
# 确保已构建 Release 版本
cmake --build build --config Release

# 运行打包脚本
scripts\package\package_windows.bat
```

生成文件：
- `package/windows/` - 包含所有依赖的程序目录
- `package/DataClonePro_x.x.x_Windows_x64.zip` - ZIP 压缩包

### macOS

```bash
# 确保已构建 Release 版本
cmake --build build --config Release

# 运行打包脚本
chmod +x scripts/package/package_macos.sh
./scripts/package/package_macos.sh
```

生成文件：
- `package/macos/DataClonePro.app` - 应用程序包
- `package/DataClonePro_x.x.x_macOS.dmg` - DMG 安装镜像

可选：安装 `create-dmg` 获得更美观的 DMG 布局
```bash
brew install create-dmg
```

### Linux

```bash
# 确保已构建 Release 版本
cmake --build build --config Release

# 运行打包脚本
chmod +x scripts/package/package_linux.sh
./scripts/package/package_linux.sh
```

生成文件：
- `package/linux/DataClonePro.AppDir/` - AppDir 目录结构
- `package/DataClonePro_x.x.x_Linux.tar.gz` - 压缩包
- `package/DataClonePro_x.x.x_Linux_x86_64.AppImage` - AppImage（需要 appimagetool）

可选：安装 `appimagetool` 创建 AppImage
```bash
wget https://github.com/AppImage/AppImageKit/releases/download/continuous/appimagetool-x86_64.AppImage
chmod +x appimagetool-x86_64.AppImage
sudo mv appimagetool-x86_64.AppImage /usr/local/bin/appimagetool
```

## 目录结构 / Directory Structure

```
DataClonePro/
├── src/
│   ├── core/           # 核心业务逻辑
│   ├── models/         # 数据模型
│   ├── platform/       # 平台相关实现（Windows / macOS）
│   ├── ui/             # 用户界面
│   ├── utils/          # 工具类
│   ├── resources/      # 资源文件（图标）
│   ├── translations/   # 翻译对照文件（.ts）
│   └── main.cpp
├── third_party/
│   ├── blake3/         # BLAKE3 库
│   ├── sqlite3/        # SQLite3 库
│   └── xxhash/         # xxHash 库
├── scripts/
│   ├── package/        # 打包脚本
│   │   ├── package_windows.bat
│   │   ├── package_macos.sh
│   │   └── package_linux.sh
│   ├── generate_xcode.sh    # 生成 Xcode 工程
│   └── generate_vs2022.bat  # 生成 Visual Studio 工程
├── CMakeLists.txt
├── CMakePresets.json
└── LICENSE
```

## 许可证 / License

Copyright © 2026 DataClonePro

本项目采用 [MIT 许可证](LICENSE) 发布。
