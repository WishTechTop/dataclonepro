# 应用图标

## 生成 Windows .ico 文件

要为 Windows 可执行文件添加图标，需要将 `app_icon.svg` 转换为 `app_icon.ico`。

### 方法 1：使用在线工具
1. 访问 https://convertio.co/svg-ico/ 或类似网站
2. 上传 `app_icon.svg`
3. 下载生成的 `.ico` 文件
4. 将其保存为 `app_icon.ico` 放在此目录

### 方法 2：使用 ImageMagick
```bash
magick convert app_icon.svg -define icon:auto-resize=256,128,64,48,32,16 app_icon.ico
```

### 方法 3：使用 Inkscape
```bash
inkscape app_icon.svg --export-filename=app_icon.png -w 256 -h 256
magick convert app_icon.png -define icon:auto-resize=256,128,64,48,32,16 app_icon.ico
```

## 当前图标说明
- `app_icon.svg` - 矢量图标源文件，用于 Qt 应用内显示
- `app_icon.ico` - Windows 可执行文件图标（需要手动生成）

如果没有 .ico 文件，程序仍可正常编译运行，只是 Windows 资源管理器中不会显示自定义图标。
