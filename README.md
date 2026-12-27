# LiteView（轻览）

轻量、快速、无广告的 Windows 图片 / 动图 / 视频（WebM、MP4）查看器，原生 C++20 + Win32 + Direct2D 实现。
单文件约 0.44 MB，无安装器、无网络请求、无插件商店、无后台常驻。

## 直接使用

- 运行 `dist\LiteView.exe`，不带参数会显示欢迎页。
- 支持三种打开方式：
  - 命令行：`LiteView.exe "D:\图片\photo.jpg"` 或 `LiteView.exe "D:\图片"`；
  - 拖放文件或文件夹到窗口；
  - 应用内 `Ctrl+O` 打开文件，`Ctrl+Shift+O` 打开文件夹。
- 打开文件后会加载同目录下所有支持的文件，用 `←` / `→` 或鼠标滚轮切换。
- 如需关联文件类型，可在资源管理器中右键 exe / 图片 →「打开方式」→ 选择其他应用并勾选始终使用。

## 支持格式

| 格式 | 说明 |
| --- | --- |
| JPG / JPEG / JFIF | 静态图；自动识别 EXIF 方向（1–8）并正确旋转显示 |
| PNG | 静态图；支持透明通道与 EXIF 方向 |
| GIF | 静态与动画；逐帧拼接、支持子矩形帧与 disposal 1/2/3 |
| WebP | 静态与动画；由 Windows 自带 WIC 解码 |
| WebM | VP8 / VP9 视频，系统有解码器时支持音频（Opus / Vorbis）；可暂停、拖动进度、循环 |
| MP4 | 常见 H.264/AVC 视频 + AAC 音频，由系统 Media Foundation 解码；可暂停、拖动进度、循环 |
| BMP / TIFF / ICO | 附带支持（由 WIC 解码，不保证所有变体） |

## 功能

- **查看**：适应窗口、100%、缩放（5%–3200%）、以光标为中心缩放、拖拽平移、旋转 90°、水平/垂直翻转。
- **动图与视频**：
  - GIF / 动态 WebP 自动循环播放；
  - WebM / MP4 自动播放、`空格` 暂停/继续、进度条点击或拖动跳转、循环播放开关（默认关）；
  - 视频工具栏显示当前时间与总时长。
- **导航**：上一张 / 下一张、第一张 / 最后一张、滚轮切换；打开时自动预解码相邻图片。
- **幻灯片**：仅播放图片（自动跳过 WebM / MP4），间隔可在右键菜单选择 2 / 3 / 5 / 10 秒。
- **全屏**：`F11` 或双击画面；全屏时工具栏自动隐藏，移动鼠标显示。支持窗口置顶（`T`）。
- **文件操作**：`Ctrl+C` 复制当前图像到剪贴板（`Ctrl+Shift+C` 复制路径）；`E` 在资源管理器中定位；`Delete` 移到回收站（不弹确认，可从回收站恢复）。
- **界面**：左侧信息胶囊显示格式、尺寸、文件大小及当前序号；`I` 或右键菜单可切换；`F1` 查看快捷键帮助。
- **状态记忆**：窗口位置/大小、置顶、信息栏开关、幻灯片间隔保存到 `HKCU\Software\LiteView`。

## 快捷键

| 快捷键 | 操作 |
| --- | --- |
| `←` / `→`、`PgUp` / `PgDn` | 上一张 / 下一张 |
| `Home` / `End` | 第一张 / 最后一张 |
| 鼠标滚轮 | 上一张 / 下一张 |
| `Ctrl` + 滚轮 | 以光标为中心缩放 |
| 鼠标拖动 | 放大后平移画面 |
| 双击画面 | 全屏 / 退出全屏 |
| `空格` / `S` | 图片：幻灯片开始 / 停止；视频：空格播放 / 暂停 |
| `F` / `F11` | 全屏 / 退出全屏 |
| `+` / `-` | 放大 / 缩小 |
| `0` / `1` | 适应窗口 / 实际大小 |
| `R` / `Shift+R` | 顺时针 / 逆时针旋转 90° |
| `H` / `Shift+H` | 水平 / 垂直翻转 |
| `I` / `L` / `T` | 信息显示 / 循环播放 / 窗口置顶 |
| `Ctrl+C` / `Ctrl+Shift+C` | 复制图片 / 复制文件路径 |
| `Ctrl+O` / `Ctrl+Shift+O` | 打开文件 / 打开文件夹 |
| `E` / `Delete` | 在资源管理器中显示 / 移到回收站 |
| `F1` / `?` | 快捷键帮助 |
| `Esc` | 关闭帮助 → 退出全屏 → 停止幻灯片 → 适应窗口 |
| `Alt+Enter` | 全屏 / 退出全屏 |
| 拖放 | 打开图片、视频或文件夹 |

## 系统要求与依赖

- Windows 10 1809 及以上 / Windows 11，x64。
- 不依赖 .NET、Visual C++ 运行库或其他第三方运行库（静态 CRT，单 exe）。
- **WebP**：使用系统内置的 WIC WebP 解码器；缺失时提示缺少解码器，可从 Microsoft Store 安装 “WebP Image Extensions” 或更新系统。
- **WebM**：使用系统 Media Foundation 的 VP8/VP9、Opus/Vorbis 解码组件；Windows 10/11 通常自带，N 版或精简系统可能需要安装 Media Feature Pack。
- **MP4**：常见的 H.264/AAC 使用系统 Media Foundation 解码组件（Windows 10/11 通常自带，N 版或精简系统可能需要 Media Feature Pack）；HEVC、AV1、AC-3 等编码取决于系统已安装的解码器 / 扩展。
- 音频输出使用系统默认播放设备，走 WASAPI 共享模式；无可用音频设备时静音播放视频。

## 限制与说明

- 当前不支持暂停 / 逐帧 GIF 和动态 WebP；它们自动循环播放。
- 旋转和翻转只作用于查看中的图像，不写回原文件。
- 视频音量跟随系统音量，应用内没有单独的静音按钮。
- 每次只开一个窗口；不提供图库、编辑、滤镜、标签、RAW / PSD 支持。
- 超大图片：解码上限为 4000 万像素、单边 12000 像素；超过时会缩小解码（动画图像限制更严格），避免内存暴涨。
- 删除操作直接进入回收站，不弹确认框。

## 构建

需要：

- Visual Studio 2022 Build Tools，安装 “使用 C++ 的桌面开发” 工作负载；
- CMake ≥ 3.20（可选 Ninja，缺少时回退到 NMake）。

在项目根目录运行：

```bat
scripts\build.bat
```

脚本生成 `dist\LiteView.exe`。也可以手动执行：

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
copy build\bin\LiteView.exe dist\LiteView.exe
```

源码结构：

- `src\main.cpp`：入口、COM（STA）/ Media Foundation 初始化与关闭；
- `src\app.cpp`：窗口、消息循环、加载调度、图片/视频状态；
- `src\actions.cpp`：文件操作、导航、缩放、旋转、全屏、右键菜单；
- `src\render.cpp`、`src\ui_draw.cpp`：Direct2D 渲染与界面绘制；
- `src\image_decoder.cpp`：WIC 静图、EXIF、GIF 合成、动画流；
- `src\video_player.cpp`：Media Foundation 视频解码（WebM / MP4）、WASAPI 音频、时钟同步。

## 已做的主要验证

- JPG / PNG / GIF / WebP / 动图 WebP / BMP / TIFF / ICO / WebM / MP4 打开与显示。
- 透明 GIF、子矩形帧 GIF（disposal 1/2）与 Pillow 参考帧逐像素核对。
- WebM 播放、暂停、进度跳转、播完停止、空格重播、循环开关；2026-12-27 用系统自带 VP9/Opus 测试文件在 1920×1080 下验证。
- MP4（1280×720，H.264 + AAC）：播放、暂停、进度跳转、播完停止、空格重播、循环；2026-12-27 用生成的测试片段验证。
- 缩放、平移、旋转、翻转、适应/实际大小、全屏、幻灯片、上下张切换、拖放、中文路径打开、文件夹打开。
- 复制图片/路径、删除到回收站、文件/文件夹打开对话框、错误文件提示、配置持久化。
- 本机冷启动（文件已缓存）窗口约 30 ms 可见，首张图约 0.25 s 解码完成。

更详细的产品范围与验收标准见 `PROJECT.md`，技术栈选择见 `docs\adr\0001-native-win32-stack.md`。

## 许可证

本项目采用 Apache License 2.0 授权，详见 `LICENSE`。
