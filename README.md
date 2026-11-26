<p align="center"><img src="docs/assets/HuxerUI-logo.svg" width="220" alt="HuxerUI logo"></p>

<h1 align="center">HuxerUI</h1>

<p align="center"><strong>Build human-centered user experiences.</strong></p>

<p align="center">
  <strong>English</strong> ·
  <a href="docs/i18n/README.zh-CN.md">简体中文</a> ·
  <a href="docs/i18n/README.zh-TW.md">繁體中文</a> ·
  <a href="docs/i18n/README.ja.md">日本語</a> ·
  <a href="docs/i18n/README.ko.md">한국어</a>
</p>

HuxerUI is a declarative, cross-platform UI framework for C++20. The name *Huxer* combines **H** for *Human*, **UX** for *User Experience*, and **-er** for the person who creates that experience.

## Quick Start

This quick start targets HuxerUI **0.9.7**. The installers select the latest published SDK.

### Install the SDK

**Windows PowerShell**

```powershell
irm https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.ps1 | iex
```

To build applications compatible with Windows 7 SP1 (with Platform Update), install the [Windows 7 compatibility SDK](docs/guide/installation.md#windows-7-compatibility-sdk) (`install.ps1 -Win7` or `huxerui-sdk-<version>-windows-win7-x86_64.zip`).

**macOS, Linux, or ARM64 Termux**

```bash
curl -fsSL https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.sh | sh
```

On desktop computers, `xlings install huxerui -y` installs the SDK through [xlings](https://github.com/d2learn/xlings).

For toolchain requirements and SDK version selection, see [Installation](docs/guide/installation.md).

### Run an application

Open a new terminal to create an application. Replace `windows` with a target you can build and run from your development machine.

```bash
huxerui create app hello_huxer
cd hello_huxer
huxerui doctor
huxerui run windows
```

The project above uses headers (`#include <huxerui/huxerui.h>`) and CMake. To create a C++ modules project built with mcpp (`import huxerui;`):

```bash
huxerui create app hello_modules --build-system mcpp
```

Libraries default to `--build-system cmake,mcpp`: maintain the headers, let mcpp generate the module interface, and consumers can either `#include` or `import` the library. See [C++ Modules and mcpp](docs/guide/cpp-modules.md).

## Example

Replace `src/app.cpp` in the generated CMake project with this counter. `UseState` retains the count and updates the view when the button changes it.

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

Repeat the run command to try the counter.

Explore more components in the [UI Gallery](examples/ui_gallery/).

## Platforms

| Platform | Platform integration | Renderer |
|---|---|---|
| Windows | Win32 | Direct2D and DirectWrite |
| macOS | AppKit | Core Graphics and Core Text |
| [Linux](docs/guide/platforms.md#linux) | GTK 4.14+, glibc 2.38+ | GSK, Cairo, and Pango |
| Web | Emscripten and browser APIs | Canvas 2D |
| Android | Android View and InputConnection | Android Canvas |
| iOS | UIKit and UITextInput | Core Graphics and Core Text |
| HarmonyOS | ArkUI and Input Method Kit | Native Drawing |

For build requirements and backend capabilities, see [Platform Support](docs/guide/platforms.md).

## IDE Support

Official plugins for Visual Studio Code, CLion, and Android Studio live in [IDE-Plugins](https://github.com/HuxerUI/IDE-Plugins), providing project creation, SDK management, multi-platform run and debug, `[[huxerui::composable]]` and resource completion, and live `View` previews.

| IDE | Version | Install |
|---|---|---|
| [Visual Studio Code](https://github.com/HuxerUI/IDE-Plugins/blob/main/VSCode/README.md) | 1.96+ | [Visual Studio Marketplace](https://marketplace.visualstudio.com/items?itemName=huxerui.huxerui) |
| [CLion](https://github.com/HuxerUI/IDE-Plugins/blob/main/JetBrains/README.md) | 2024.3+ | Search **HuxerUI** in **Settings → Plugins → Marketplace** |
| [Android Studio](https://github.com/HuxerUI/IDE-Plugins/blob/main/JetBrains/README.md) | 2024.3.1+ (Meerkat) | Search **HuxerUI** in **Settings → Plugins → Marketplace** |

## Official Libraries

### UI, Editors, and Documents

| Library | Purpose |
|---|---|
| [Lib-Charts](https://github.com/HuxerUI/Lib-Charts) | Displays interactive charts with tooltips, selection, and animated data updates. |
| [Lib-CodeEditor](https://github.com/HuxerUI/Lib-CodeEditor) | Provides a code editor with syntax highlighting, diff views, and optional LSP integration. |
| [Lib-ColorPicker](https://github.com/HuxerUI/Lib-ColorPicker) | Provides color-space conversions, WCAG contrast utilities, and controlled color picker and palette components. |
| [Lib-CSS](https://github.com/HuxerUI/Lib-CSS) | Styles HuxerUI views with CSS stylesheets, class names, and inline declarations. |
| [Lib-DataTable](https://github.com/HuxerUI/Lib-DataTable) | Displays virtualized tables with resizable columns and application-controlled sorting, selection, and editing. |
| [Lib-Diagram](https://github.com/HuxerUI/Lib-Diagram) | Renders Mermaid and PlantUML diagrams natively and exports them as SVG, PNG, or JPEG. |
| [Lib-Formula](https://github.com/HuxerUI/Lib-Formula) | Parses TeX/LaTeX mathematical expressions and renders native vector formulas with OpenType MATH metrics. |
| [Lib-Icons](https://github.com/HuxerUI/Lib-Icons) | Provides out-of-the-box Lucide vector icons with link-time dead-stripping and theme integration. |
| [Lib-IDE](https://github.com/HuxerUI/Lib-IDE) | Provides an extensible cross-platform IDE workbench with docking panels, virtual files, language and project services, DAP debugging, and plugin hosting. |
| [Lib-Markdown](https://github.com/HuxerUI/Lib-Markdown) | Parses CommonMark with GFM extensions and renders themed Markdown views. |
| [Lib-MVC](https://github.com/HuxerUI/Lib-MVC) | Offers an imperative, object-oriented UI model with view controllers, navigation, and two-way integration with declarative UI. |
| [Lib-NodeEditor](https://github.com/HuxerUI/Lib-NodeEditor) | Provides an infinite-canvas controlled node graph editor with routed edges, ports, selection, and minimap. |
| [Lib-Office](https://github.com/HuxerUI/Lib-Office) | Reads, edits, renders, and exports DOCX, XLSX, and PPTX documents. |
| [Lib-PDF](https://github.com/HuxerUI/Lib-PDF) | Displays PDF pages and supports asynchronous rendering, text extraction, and search. |
| [Lib-RichEditor](https://github.com/HuxerUI/Lib-RichEditor) | Edits structured rich-text documents with Markdown and JSON import and export. |
| [Lib-Skeleton](https://github.com/HuxerUI/Lib-Skeleton) | Displays skeleton placeholders with synchronized shimmer and fades in content as it loads. |
| [Lib-Terminal](https://github.com/HuxerUI/Lib-Terminal) | Embeds a cross-platform terminal with desktop shell sessions, app-defined commands, and custom I/O transports. |
| [Lib-Tour](https://github.com/HuxerUI/Lib-Tour) | Provides interactive tours that highlight specific areas and introduce new features. |
| [Lib-WebView](https://github.com/HuxerUI/Lib-WebView) | Embeds web content with navigation, JavaScript evaluation, and messaging between pages and the app. |

### Graphics, Media, and Capture

| Library | Purpose |
|---|---|
| [Lib-AlphaVideo](https://github.com/HuxerUI/Lib-AlphaVideo) | Plays transparent video overlays from split RGB and alpha MP4 files, including VAP and AlphaPlayer assets. |
| [Lib-AudioCapture](https://github.com/HuxerUI/Lib-AudioCapture) | Captures timestamped microphone audio as PCM and exports recordings. |
| [Lib-Camera](https://github.com/HuxerUI/Lib-Camera) | Provides camera previews, photo capture, frame processing, and video recording with optional microphone audio. |
| [Lib-GoogleMap](https://github.com/HuxerUI/Lib-GoogleMap) | Embeds Google Maps on Android and iOS. |
| [Lib-LiquidGlass](https://github.com/HuxerUI/Lib-LiquidGlass) | Renders real-time liquid glass backdrop effects with refraction and blur. |
| [Lib-Live2D](https://github.com/HuxerUI/Lib-Live2D) | Displays interactive Live2D Cubism characters with motion and expression controls. |
| [Lib-Lottie](https://github.com/HuxerUI/Lib-Lottie) | Plays Lottie animations with playback and seeking controls. |
| [Lib-Media](https://github.com/HuxerUI/Lib-Media) | Plays audio and video and provides encoding, decoding, and container I/O. |
| [Lib-QRCode](https://github.com/HuxerUI/Lib-QRCode) | Generates and decodes QR codes and barcodes with declarative views and SVG export. |
| [Lib-ScreenCapture](https://github.com/HuxerUI/Lib-ScreenCapture) | Captures screens and windows on desktop and records the screen on desktop and mobile devices. |
| [Lib-Speech](https://github.com/HuxerUI/Lib-Speech) | Provides native speech recognition (STT) and text-to-speech (TTS) across platforms. |
| [Lib-VideoFeed](https://github.com/HuxerUI/Lib-VideoFeed) | Plays vertical swipe video feeds with player pooling, preloading, seamless transitions, and customizable overlays. |

### AI, Plugins, and Runtime

| Library | Purpose |
|---|---|
| [Lib-A2UI](https://github.com/HuxerUI/Lib-A2UI) | Renders A2UI 1.0 interfaces with incremental updates, data binding, form validation, and two-way function calls. |
| [Lib-AgentKit](https://github.com/HuxerUI/Lib-AgentKit) | Builds AI agent apps with streaming chat, interactive UI components, multi-agent orchestration, custom tools, MCP, and Agent Skills. |
| [Lib-PluginKit](https://github.com/HuxerUI/Lib-PluginKit) | Provides a C++20 plugin toolkit with typed interfaces, package management, isolated execution, and remote extension views. |
| [Lib-RemoteRender](https://github.com/HuxerUI/Lib-RemoteRender) | Streams interactive remote UI frames across processes and devices with pointer, keyboard, and IME input forwarding. |

### Data, Storage, and Workflow

| Library | Purpose |
|---|---|
| [Lib-Archive](https://github.com/HuxerUI/Lib-Archive) | Reads and writes ZIP, TAR, tar.gz, and tar.zst archives with streaming gzip and Zstandard compression. |
| [Lib-Git](https://github.com/HuxerUI/Lib-Git) | Supports asynchronous Git operations for browsing history, viewing diffs, staging changes, and syncing with remotes. |
| [Lib-InAppPurchase](https://github.com/HuxerUI/Lib-InAppPurchase) | Manages store in-app purchases and subscriptions with pluggable store providers (see [Lib-InAppPurchase-Providers](https://github.com/HuxerUI/Lib-InAppPurchase-Providers) for additional Android stores). |
| [Lib-Print](https://github.com/HuxerUI/Lib-Print) | Prints PDFs, images, and application-generated documents across platforms. |
| [Lib-SecureStorage](https://github.com/HuxerUI/Lib-SecureStorage) | Stores credentials securely with platform keychains and biometric authentication. |
| [Lib-SQLite](https://github.com/HuxerUI/Lib-SQLite) | Maps C++ records to SQLite with typed queries, transactions, and schema migrations. |
| [Lib-WebAuth](https://github.com/HuxerUI/Lib-WebAuth) | Runs system-trusted browser OAuth 2.0 (RFC 8252) and PKCE (RFC 7636) authentication flows across platforms. |

### System, Connectivity, and Hardware

| Library | Purpose |
|---|---|
| [Lib-Bluetooth](https://github.com/HuxerUI/Lib-Bluetooth) | Supports device discovery, BLE GATT, and Bluetooth Classic RFCOMM/SPP. |
| [Lib-DesktopUpdater](https://github.com/HuxerUI/Lib-DesktopUpdater) | Provides automatic application updates for Windows, macOS, and Linux desktops. |
| [Lib-DeviceIO](https://github.com/HuxerUI/Lib-DeviceIO) | Provides USB host access and serial port communication. |
| [Lib-Haptics](https://github.com/HuxerUI/Lib-Haptics) | Provides cross-platform haptic feedback and vibration APIs. |
| [Lib-LiveActivities](https://github.com/HuxerUI/Lib-LiveActivities) | Displays ongoing task progress with iOS Live Activities and Android Live Updates. |
| [Lib-LocalNetwork](https://github.com/HuxerUI/Lib-LocalNetwork) | Provides LAN connectivity with bidirectional streams, service discovery, Wi-Fi hotspot access, and secure device pairing. |
| [Lib-Location](https://github.com/HuxerUI/Lib-Location) | Provides location services with capability queries, one-shot fixes, and lifecycle-aware continuous updates. |
| [Lib-NFC](https://github.com/HuxerUI/Lib-NFC) | Reads and writes NFC tags and supports APDU exchange and host card emulation. |
| [Lib-Push](https://github.com/HuxerUI/Lib-Push) | Manages remote push notification registration, message delivery, and notification tap routing across platforms. |
| [Lib-Sensors](https://github.com/HuxerUI/Lib-Sensors) | Provides sensor data for motion, orientation, environmental conditions, device state, and activity. |
| [Lib-SystemCalendar](https://github.com/HuxerUI/Lib-SystemCalendar) | Accesses native system calendars through Apple EventKit and Android CalendarContract. |
| [Lib-SystemContacts](https://github.com/HuxerUI/Lib-SystemContacts) | Accesses native OS contacts and provides a privacy-friendly contact picker. |
| [Lib-SystemShare](https://github.com/HuxerUI/Lib-SystemShare) | Presents native system share sheets across platforms. |
| [Lib-SystemStatus](https://github.com/HuxerUI/Lib-SystemStatus) | Monitors OS network connectivity and battery/power state, and manages RAII keep-awake locks. |
| [Lib-WebSocket](https://github.com/HuxerUI/Lib-WebSocket) | Provides a cross-platform WebSocket client for real-time bidirectional messaging. |

## Documentation

- [Documentation index](docs/README.md)
- [Getting Started](docs/guide/getting-started.md)
- [Building HuxerUI](docs/development/building.md)

## Community

Join the HuxerUI community on Discord or QQ.

| Discord | QQ group `1090609035` |
|:---:|:---:|
| <img src="docs/assets/community-discord.png" width="280" alt="Discord invitation QR code"> | <img src="docs/assets/community-qq.jpg" width="280" alt="QQ group invitation QR code"> |

## License

HuxerUI is available under the terms in [LICENSE](LICENSE).
