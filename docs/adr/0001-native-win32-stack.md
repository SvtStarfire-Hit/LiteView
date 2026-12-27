# ADR-0001：使用 Win32 + Direct2D + 系统编解码器，不做 Web 壳

- 状态：已接受（2026-12-27）
- 范围：LiteView 核心架构

## 背景
目标是做一个轻量、秒开的 Windows 图片 / 动图 / 短 WebM 查看器，替代越来越重的同类工具。交付物是单个可执行文件，不能带浏览器内核、.NET 运行时或安装器。

## 选项与取舍
1. Electron / Tauri / WebView2：开发快、WebM 与 GIF 由 Chromium 解码；但 Electron 体积与内存不可接受，Tauri/WebView2 仍依赖 WebView2 运行时且窗口/文件集成复杂。
2. .NET / WPF / WinUI：实现较快；但本机只有 .NET 6 运行时没有 SDK，自包含发布 70 MB+，不满足“轻便”。
3. 原生 C++ Win32 + Direct2D/DirectWrite + WIC + Media Foundation + WASAPI：无第三方运行时；启动快、可预测；单文件约 1 MB 级。代价是 Win32 自绘 UI、动图和音频播放需要自己写状态机，开发量较大。

## 决定
采用选项 3。图像解码用 WIC（JPEG / PNG / GIF / WebP / BMP / TIFF / ICO），WebM 用 Media Foundation Source Reader + WASAPI。超大图解码上限 4000 万像素、单边 12000。以 `/MT` 静态链接 CRT，产出便携单 exe。

## 理由
- 体积与启动速度是产品第一约束，原生栈最优。
- 本机 Windows 11 自带 Microsoft WebP WIC Decoder 与 WebM VP9 MF Source，满足格式要求；无需打包解码库。
- Direct2D 的 GPU 渲染、双线性/三次插值与 DirectWrite 足够支撑高质量看图；WIC 的 EXIF 方向与动图帧元数据让旋转、GIF 合成可控。

## 后果与适用边界
- 依赖系统 WIC WebP 与 Media Foundation WebM 组件；缺失时需给出明确错误提示。
- 需要自己处理 Win32 窗口、D2D 设备丢失、GIF disposal、动画时序、WASAPI 音频与视频同步。
- 如果未来要覆盖 WebP/WebM 组件缺失的旧系统，可在不改变渲染层的前提下引入静态 libwebp 或内置 VP9 解码（见后续 ADR）。
