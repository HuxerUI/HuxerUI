<p align="center"><img src="../assets/HuxerUI-logo.svg" width="220" alt="HuxerUI logo"></p>

<h1 align="center">HuxerUI</h1>

<p align="center"><strong>构建以人为本的用户体验</strong></p>

<p align="center">
  <a href="../../README.md">English</a> ·
  <strong>简体中文</strong> ·
  <a href="README.zh-TW.md">繁體中文</a> ·
  <a href="README.ja.md">日本語</a> ·
  <a href="README.ko.md">한국어</a>
</p>

HuxerUI 是一个基于 C++20 的声明式跨平台 UI 框架。*Huxer* 这个名字由 **H**（*Human*，以人为本）、**UX**（*User Experience*，用户体验）以及 **-er**（创造这一体验的开发者）组合而成。

## 快速开始

本快速开始指南对应 HuxerUI **0.9.7**，安装脚本默认获取最新发布的 SDK。

### 安装 SDK

**Windows PowerShell**

```powershell
irm https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.ps1 | iex
```

如需构建兼容 Windows 7 SP1（带 Platform Update）的应用，请安装 [Windows 7 兼容 SDK](../guide/installation.md#windows-7-compatibility-sdk)（`install.ps1 -Win7` 或下载 `huxerui-sdk-<version>-windows-win7-x86_64.zip`）。

**macOS、Linux 或 ARM64 Termux**

```bash
curl -fsSL https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.sh | sh
```

在桌面端，也可以通过 [xlings](https://github.com/d2learn/xlings) 执行 `xlings install huxerui -y` 安装 SDK。

关于工具链要求和 SDK 版本选择，请参阅 [安装指南（英文）](../guide/installation.md)。

### 运行应用

打开一个新的终端窗口创建应用，将命令中的 `windows` 替换为当前开发机可构建并运行的目标平台。

```bash
huxerui create app hello_huxer
cd hello_huxer
huxerui doctor
huxerui run windows
```

上述项目使用头文件（`#include <huxerui/huxerui.h>`）与 CMake。如需创建基于 mcpp 构建的 C++ Modules 项目（`import huxerui;`）：

```bash
huxerui create app hello_modules --build-system mcpp
```

库项目默认使用 `--build-system cmake,mcpp`：只需维护头文件，由 mcpp 自动生成模块接口，使用方既可以 `#include` 也可以 `import` 该库。详见 [C++ Modules 与 mcpp（英文）](../guide/cpp-modules.md)。

## 示例

将生成的 CMake 项目中的 `src/app.cpp` 替换为下面的计数器示例。`UseState` 会保留计数值，并在按钮更新状态时自动刷新视图。

```cpp
#include <huxerui/huxerui.h>

using namespace huxerui;

[[huxerui::composable]]
View Counter() {
  auto count = UseState(0);

  return Column {
    Text::Format("Count: {}", count),
    Button("Increment").OnClick([count] { count += 1; }),
  }.With(Padding(24.0F), Spacing(12.0F));
}

View App() {
  return MaterialTheme {
    Counter(),
  };
}

const Application application{App, {.window = {.title = "Counter"}}};
```

重新执行运行命令即可体验计数器。

更多组件请查看 [UI Gallery](../../examples/ui_gallery/)。

## 支持平台

| 平台 | 平台集成 | 渲染后端 |
|---|---|---|
| Windows | Win32 | Direct2D 与 DirectWrite |
| macOS | AppKit | Core Graphics 与 Core Text |
| [Linux](../guide/platforms.md#linux) | GTK 4.14+, glibc 2.38+ | GSK、Cairo 与 Pango |
| Web | Emscripten 与浏览器 API | Canvas 2D |
| Android | Android View 与 InputConnection | Android Canvas |
| iOS | UIKit 与 UITextInput | Core Graphics 与 Core Text |
| HarmonyOS | ArkUI 与 Input Method Kit | Native Drawing |

构建环境要求与后端能力详情请参阅 [平台支持（英文）](../guide/platforms.md)。

## IDE 支持

Visual Studio Code、CLion 与 Android Studio 的官方插件维护在 [IDE-Plugins](https://github.com/HuxerUI/IDE-Plugins)，提供项目创建、SDK 管理、多平台运行与调试、`[[huxerui::composable]]` 与资源代码补全以及实时 `View` 预览能力。

| IDE | 最低版本 | 安装方式 |
|---|---|---|
| [Visual Studio Code](https://github.com/HuxerUI/IDE-Plugins/blob/main/VSCode/README.md) | 1.96+ | [Visual Studio Marketplace](https://marketplace.visualstudio.com/items?itemName=huxerui.huxerui) |
| [CLion](https://github.com/HuxerUI/IDE-Plugins/blob/main/JetBrains/README.md) | 2024.3+ | 在 **Settings → Plugins → Marketplace** 中搜索 **HuxerUI** |
| [Android Studio](https://github.com/HuxerUI/IDE-Plugins/blob/main/JetBrains/README.md) | 2024.3.1+ (Meerkat) | 在 **Settings → Plugins → Marketplace** 中搜索 **HuxerUI** |

## 官方生态库

### UI、编辑器与文档

| 库 | 用途 |
|---|---|
| [Lib-Charts](https://github.com/HuxerUI/Lib-Charts) | 展示交互式图表，支持提示框、选中状态与数据动画更新 |
| [Lib-CodeEditor](https://github.com/HuxerUI/Lib-CodeEditor) | 提供代码编辑器，支持语法高亮、差异对比与可选的 LSP 集成 |
| [Lib-ColorPicker](https://github.com/HuxerUI/Lib-ColorPicker) | 提供色彩空间转换、WCAG 对比度工具以及受控取色器与调色板组件 |
| [Lib-CSS](https://github.com/HuxerUI/Lib-CSS) | 支持通过 CSS 样式表、类名与内联声明设置视图样式 |
| [Lib-DataTable](https://github.com/HuxerUI/Lib-DataTable) | 提供虚拟化数据表格，支持列宽调整以及受控排序、选择与编辑 |
| [Lib-Diagram](https://github.com/HuxerUI/Lib-Diagram) | 原生渲染 Mermaid 与 PlantUML 图表，支持导出为 SVG、PNG 或 JPEG |
| [Lib-Formula](https://github.com/HuxerUI/Lib-Formula) | 解析 TeX/LaTeX 数学表达式并基于 OpenType MATH 度量进行原生矢量公式排版与渲染 |
| [Lib-Icons](https://github.com/HuxerUI/Lib-Icons) | 开箱即用的 Lucide 矢量图标库，支持链接期按需裁剪与主题集成 |
| [Lib-IDE](https://github.com/HuxerUI/Lib-IDE) | 提供可扩展的跨平台 IDE 工作台，支持停靠面板、虚拟文件系统、语言与工程扩展点、DAP 调试及插件宿主 |
| [Lib-Markdown](https://github.com/HuxerUI/Lib-Markdown) | 解析 CommonMark 与 GFM 扩展语法并渲染主题化 Markdown 视图 |
| [Lib-MVC](https://github.com/HuxerUI/Lib-MVC) | 提供面向对象的命令式视图、视图控制器与导航，支持与声明式 UI 双向互操作 |
| [Lib-NodeEditor](https://github.com/HuxerUI/Lib-NodeEditor) | 提供无限画布受控节点图编辑器，支持连线路由、端口锚点、框选与小地图 |
| [Lib-Office](https://github.com/HuxerUI/Lib-Office) | 支持 DOCX、XLSX 与 PPTX 文档的读取、编辑、渲染与导出 |
| [Lib-PDF](https://github.com/HuxerUI/Lib-PDF) | 展示 PDF 页面，支持异步渲染、文本提取与全文搜索 |
| [Lib-RichEditor](https://github.com/HuxerUI/Lib-RichEditor) | 编辑结构化富文本文档，支持 Markdown 与 JSON 导入导出 |
| [Lib-Skeleton](https://github.com/HuxerUI/Lib-Skeleton) | 提供骨架屏、同步扫光动画与内容加载过渡 |
| [Lib-Terminal](https://github.com/HuxerUI/Lib-Terminal) | 嵌入跨平台终端，支持桌面 Shell 会话、自定义命令与自定义 I/O 传输 |
| [Lib-Tour](https://github.com/HuxerUI/Lib-Tour) | 提供交互式分步引导、区域高亮与新功能提示 |
| [Lib-WebView](https://github.com/HuxerUI/Lib-WebView) | 嵌入原生 WebView，支持页面导航、JavaScript 执行与应用双向通信 |

### 图形、媒体与采集

| 库 | 用途 |
|---|---|
| [Lib-AlphaVideo](https://github.com/HuxerUI/Lib-AlphaVideo) | 将 MP4 中分区存储的 RGB 和 Alpha 画面合成为透明视频并叠加播放，支持 VAP 和 AlphaPlayer 素材 |
| [Lib-AMap](https://github.com/HuxerUI/Lib-AMap) | 在 Android 和 iOS 上集成高德地图 |
| [Lib-AudioCapture](https://github.com/HuxerUI/Lib-AudioCapture) | 采集带时间戳的麦克风 PCM 音频并导出录音文件 |
| [Lib-BaiduMap](https://github.com/HuxerUI/Lib-BaiduMap) | 在 Android 和 iOS 上集成百度地图 |
| [Lib-Camera](https://github.com/HuxerUI/Lib-Camera) | 支持相机预览、拍照、帧处理与录像，可在录像时同步录制麦克风音频 |
| [Lib-GoogleMap](https://github.com/HuxerUI/Lib-GoogleMap) | 在 Android 和 iOS 上集成 Google Maps |
| [Lib-LiquidGlass](https://github.com/HuxerUI/Lib-LiquidGlass) | 渲染带折射与模糊效果的实时液态玻璃背景 |
| [Lib-Live2D](https://github.com/HuxerUI/Lib-Live2D) | 展示可交互的 Live2D Cubism 角色，支持动作与表情控制 |
| [Lib-Lottie](https://github.com/HuxerUI/Lib-Lottie) | 播放 Lottie 动画并提供播放与进度跳转控制 |
| [Lib-Media](https://github.com/HuxerUI/Lib-Media) | 提供音视频播放、编解码与容器读写能力 |
| [Lib-QRCode](https://github.com/HuxerUI/Lib-QRCode) | 生成与解码二维码和条形码，提供声明式组件与 SVG 导出 |
| [Lib-ScreenCapture](https://github.com/HuxerUI/Lib-ScreenCapture) | 支持桌面端屏幕与窗口捕获，以及桌面端和移动端录屏 |
| [Lib-Speech](https://github.com/HuxerUI/Lib-Speech) | 提供跨平台原生语音识别（STT）与语音合成（TTS）能力 |
| [Lib-VideoFeed](https://github.com/HuxerUI/Lib-VideoFeed) | 播放竖屏滑动短视频流，支持播放器池复用、预加载、无缝切换与自定义浮层 |

### AI、插件与运行时

| 库 | 用途 |
|---|---|
| [Lib-A2UI](https://github.com/HuxerUI/Lib-A2UI) | 渲染 A2UI 1.0 界面，支持增量更新、数据绑定、表单验证与双向函数调用 |
| [Lib-AgentKit](https://github.com/HuxerUI/Lib-AgentKit) | 构建 AI Agent 应用，支持流式对话、交互式组件、多智能体编排、自定义工具、MCP 与 Agent Skills |
| [Lib-PluginKit](https://github.com/HuxerUI/Lib-PluginKit) | 提供 C++20 插件工具集，支持强类型接口、包管理、隔离执行与远程扩展视图 |
| [Lib-RemoteRender](https://github.com/HuxerUI/Lib-RemoteRender) | 跨进程与跨设备流式传输交互式远程 UI 帧，并转发指针、键盘与 IME 输入 |

### 数据、存储与工作流

| 库 | 用途 |
|---|---|
| [Lib-Archive](https://github.com/HuxerUI/Lib-Archive) | 读写 ZIP、TAR、tar.gz 与 tar.zst 归档，并支持流式 gzip 与 Zstandard 压缩 |
| [Lib-Git](https://github.com/HuxerUI/Lib-Git) | 提供异步 Git 操作，支持历史查询、差异查看、暂存与远程同步 |
| [Lib-InAppPurchase](https://github.com/HuxerUI/Lib-InAppPurchase) | 管理应用内购买与订阅并支持可扩展商店提供方（更多 Android 商店适配器见 [Lib-InAppPurchase-Providers](https://github.com/HuxerUI/Lib-InAppPurchase-Providers)） |
| [Lib-Print](https://github.com/HuxerUI/Lib-Print) | 跨平台打印 PDF、图片与应用生成的文档 |
| [Lib-SecureStorage](https://github.com/HuxerUI/Lib-SecureStorage) | 基于平台钥匙串与生物识别认证实现凭据安全存储 |
| [Lib-SQLite](https://github.com/HuxerUI/Lib-SQLite) | 将 C++ 记录映射到 SQLite，支持强类型查询、事务与数据库迁移 |
| [Lib-WebAuth](https://github.com/HuxerUI/Lib-WebAuth) | 提供跨平台系统浏览器 OAuth 2.0（RFC 8252）与 PKCE（RFC 7636）认证流程 |

### 系统、连接与硬件

| 库 | 用途 |
|---|---|
| [Lib-Bluetooth](https://github.com/HuxerUI/Lib-Bluetooth) | 支持设备发现、BLE GATT 与经典蓝牙 RFCOMM/SPP 通信 |
| [Lib-DesktopUpdater](https://github.com/HuxerUI/Lib-DesktopUpdater) | 为 Windows、macOS 与 Linux 桌面应用提供自动更新能力 |
| [Lib-DeviceIO](https://github.com/HuxerUI/Lib-DeviceIO) | 提供 USB 主机访问与串口通信能力 |
| [Lib-Haptics](https://github.com/HuxerUI/Lib-Haptics) | 提供跨平台触觉反馈与震动控制 API |
| [Lib-LiveActivities](https://github.com/HuxerUI/Lib-LiveActivities) | 通过 iOS Live Activities 与 Android Live Updates 展示进行中的任务进度 |
| [Lib-LocalNetwork](https://github.com/HuxerUI/Lib-LocalNetwork) | 提供局域网双向流通信、服务发现、Wi-Fi 热点接入与安全设备配对能力 |
| [Lib-Location](https://github.com/HuxerUI/Lib-Location) | 提供跨平台定位服务，支持能力查询、单次定位与感知生命周期的持续定位 |
| [Lib-NFC](https://github.com/HuxerUI/Lib-NFC) | 支持 NFC 标签读写、APDU 通信与主机卡模拟 |
| [Lib-Push](https://github.com/HuxerUI/Lib-Push) | 管理跨平台远程推送令牌注册、消息送达与通知点击路由 |
| [Lib-Sensors](https://github.com/HuxerUI/Lib-Sensors) | 提供运动、方向、环境、设备状态与活动传感器数据 |
| [Lib-SystemCalendar](https://github.com/HuxerUI/Lib-SystemCalendar) | 通过 Apple EventKit 与 Android CalendarContract 访问原生系统日历 |
| [Lib-SystemContacts](https://github.com/HuxerUI/Lib-SystemContacts) | 访问系统通讯录并提供隐私友好的联系人选择器 |
| [Lib-SystemShare](https://github.com/HuxerUI/Lib-SystemShare) | 调用各平台原生的系统分享面板 |
| [Lib-SystemStatus](https://github.com/HuxerUI/Lib-SystemStatus) | 监听系统网络连接与电池/省电状态，并管理 RAII 常亮防休眠锁 |
| [Lib-WebSocket](https://github.com/HuxerUI/Lib-WebSocket) | 提供跨平台 WebSocket 客户端，支持实时双向消息通信 |

## 文档

- [文档索引（英文）](../README.md)
- [入门指南（英文）](../guide/getting-started.md)
- [从源码构建 HuxerUI（英文）](../development/building.md)

## 社区

欢迎通过 Discord 或 QQ 群加入 HuxerUI 社区。

| Discord | QQ 群 `1090609035` |
|:---:|:---:|
| <img src="../assets/community-discord.png" width="280" alt="Discord invitation QR code"> | <img src="../assets/community-qq.jpg" width="280" alt="QQ group invitation QR code"> |

## 许可证

HuxerUI 基于 [LICENSE](../../LICENSE) 中的条款开源。
