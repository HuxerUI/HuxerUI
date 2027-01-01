<p align="center"><img src="../assets/HuxerUI-logo.svg" width="220" alt="HuxerUI logo"></p>

<h1 align="center">HuxerUI</h1>

<p align="center"><strong>打造以人為本的使用者體驗</strong></p>

<p align="center">
  <a href="../../README.md">English</a> ·
  <a href="README.zh-CN.md">简体中文</a> ·
  <strong>繁體中文</strong> ·
  <a href="README.ja.md">日本語</a> ·
  <a href="README.ko.md">한국어</a>
</p>

HuxerUI 是一個基於 C++20 的宣告式跨平台 UI 框架。*Huxer* 這個名稱結合了 **H**（*Human*，以人為本）、**UX**（*User Experience*，使用者體驗）以及 **-er**（創造這份體驗的開發者）。

## 快速開始

本快速開始指南對應 HuxerUI **0.9.7**，安裝指令碼預設會安裝最新發佈的 SDK。

### 安裝 SDK

**Windows PowerShell**

```powershell
irm https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.ps1 | iex
```

如需建置相容 Windows 7 SP1（含 Platform Update）的應用程式，請安裝 [Windows 7 相容 SDK](../guide/installation.md#windows-7-compatibility-sdk)（`install.ps1 -Win7` 或下載 `huxerui-sdk-<version>-windows-win7-x86_64.zip`）。

**macOS、Linux 或 ARM64 Termux**

```bash
curl -fsSL https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.sh | sh
```

在桌面端，也可以透過 [xlings](https://github.com/d2learn/xlings) 執行 `xlings install huxerui -y` 安裝 SDK。

關於工具鏈需求與 SDK 版本選擇，請參閱 [安裝指南（英文）](../guide/installation.md)。

### 執行應用程式

開啟新的終端機視窗建立應用程式，將指令中的 `windows` 替換為目前開發環境可建置並執行的目標平台。

```bash
huxerui create app hello_huxer
cd hello_huxer
huxerui doctor
huxerui run windows
```

上述專案使用標頭檔（`#include <huxerui/huxerui.h>`）與 CMake。若要建立以 mcpp 建置的 C++ Modules 專案（`import huxerui;`）：

```bash
huxerui create app hello_modules --build-system mcpp
```

函式庫專案預設採用 `--build-system cmake,mcpp`：只需維護標頭檔，由 mcpp 自動產生模組介面，使用端即可自由選擇 `#include` 或 `import`。詳見 [C++ Modules 與 mcpp（英文）](../guide/cpp-modules.md)。

## 範例

將產生的 CMake 專案中的 `src/app.cpp` 替換為以下計數器範例。`UseState` 會保存計數值，並在按鈕更新狀態時自動重繪畫面。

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

重新執行啟動指令即可體驗計數器。

更多元件請瀏覽 [UI Gallery](../../examples/ui_gallery/)。

## 支援平台

| 平台 | 平台整合 | 算繪後端 |
|---|---|---|
| Windows | Win32 | Direct2D 與 DirectWrite |
| macOS | AppKit | Core Graphics 與 Core Text |
| [Linux](../guide/platforms.md#linux) | GTK 4.14+, glibc 2.38+ | GSK、Cairo 與 Pango |
| Web | Emscripten 與瀏覽器 API | Canvas 2D |
| Android | Android View 與 InputConnection | Android Canvas |
| iOS | UIKit 與 UITextInput | Core Graphics 與 Core Text |
| HarmonyOS | ArkUI 與 Input Method Kit | Native Drawing |

建置需求與後端能力詳情請參閱 [平台支援（英文）](../guide/platforms.md)。

## IDE 支援

Visual Studio Code、CLion 與 Android Studio 的官方外掛維護於 [IDE-Plugins](https://github.com/HuxerUI/IDE-Plugins)，提供專案建立、SDK 管理、多平台執行與除錯、`[[huxerui::composable]]` 與資源自動補全，以及即時 `View` 預覽功能。

| IDE | 最低版本 | 安裝方式 |
|---|---|---|
| [Visual Studio Code](https://github.com/HuxerUI/IDE-Plugins/blob/main/VSCode/README.md) | 1.96+ | [Visual Studio Marketplace](https://marketplace.visualstudio.com/items?itemName=huxerui.huxerui) |
| [CLion](https://github.com/HuxerUI/IDE-Plugins/blob/main/JetBrains/README.md) | 2024.3+ | 在 **Settings → Plugins → Marketplace** 搜尋 **HuxerUI** |
| [Android Studio](https://github.com/HuxerUI/IDE-Plugins/blob/main/JetBrains/README.md) | 2024.3.1+ (Meerkat) | 在 **Settings → Plugins → Marketplace** 搜尋 **HuxerUI** |

## 官方生態函式庫

### UI、編輯器與文件

| 函式庫 | 用途 |
|---|---|
| [Lib-Charts](https://github.com/HuxerUI/Lib-Charts) | 顯示互動式圖表，支援工具提示、選取與資料動畫更新 |
| [Lib-CodeEditor](https://github.com/HuxerUI/Lib-CodeEditor) | 提供程式碼編輯器，支援語法高亮、差異比對與選用的 LSP 整合 |
| [Lib-ColorPicker](https://github.com/HuxerUI/Lib-ColorPicker) | 提供色彩空間轉換、WCAG 對比度工具與受控色彩選擇器及調色盤元件 |
| [Lib-CSS](https://github.com/HuxerUI/Lib-CSS) | 支援透過 CSS 樣式表、類別名稱與行內宣告設定檢視樣式 |
| [Lib-DataTable](https://github.com/HuxerUI/Lib-DataTable) | 提供虛擬化資料表格，支援欄寬調整與受控排序、選取及編輯 |
| [Lib-Diagram](https://github.com/HuxerUI/Lib-Diagram) | 原生算繪 Mermaid 與 PlantUML 圖表，支援匯出為 SVG、PNG 或 JPEG |
| [Lib-Formula](https://github.com/HuxerUI/Lib-Formula) | 解析 TeX/LaTeX 數學運算式並以 OpenType MATH 度量進行原生向量公式排版與算繪 |
| [Lib-Icons](https://github.com/HuxerUI/Lib-Icons) | 開箱即用的 Lucide 向量圖示庫，支援連結期死碼移除與佈景主題整合 |
| [Lib-IDE](https://github.com/HuxerUI/Lib-IDE) | 提供可擴充的跨平台 IDE 工作台，支援停靠面板、虛擬檔案系統、語言與專案擴充點、DAP 偵錯及外掛宿主 |
| [Lib-Markdown](https://github.com/HuxerUI/Lib-Markdown) | 解析 CommonMark 與 GFM 擴充語法並算繪主題化 Markdown 檢視 |
| [Lib-MVC](https://github.com/HuxerUI/Lib-MVC) | 提供物件導向的命令式檢視、檢視控制器與導覽，支援與宣告式 UI 雙向互通 |
| [Lib-NodeEditor](https://github.com/HuxerUI/Lib-NodeEditor) | 提供無限畫布受控節點圖編輯器，支援連線路由、連接埠錨點、框選與小地圖 |
| [Lib-Office](https://github.com/HuxerUI/Lib-Office) | 支援 DOCX、XLSX 與 PPTX 文件的讀取、編輯、算繪與匯出 |
| [Lib-PDF](https://github.com/HuxerUI/Lib-PDF) | 顯示 PDF 頁面，支援非同步算繪、文字擷取與搜尋 |
| [Lib-RichEditor](https://github.com/HuxerUI/Lib-RichEditor) | 編輯結構化富文字文件，支援 Markdown 與 JSON 匯入匯出 |
| [Lib-Skeleton](https://github.com/HuxerUI/Lib-Skeleton) | 提供骨架畫面、同步掃光動畫與內容載入轉場 |
| [Lib-Terminal](https://github.com/HuxerUI/Lib-Terminal) | 內嵌跨平台終端機，支援桌面 Shell 工作階段、自訂指令與自訂 I/O 傳輸 |
| [Lib-Tour](https://github.com/HuxerUI/Lib-Tour) | 提供互動式逐步導覽、區域醒目提示與新功能介紹 |
| [Lib-WebView](https://github.com/HuxerUI/Lib-WebView) | 內嵌原生 WebView，支援頁面導覽、JavaScript 執行與雙向訊息傳遞 |

### 圖形、媒體與擷取

| 函式庫 | 用途 |
|---|---|
| [Lib-AlphaVideo](https://github.com/HuxerUI/Lib-AlphaVideo) | 將 MP4 中分區儲存的 RGB 與 Alpha 畫面合成為透明影片並疊加播放，支援 VAP 與 AlphaPlayer 素材 |
| [Lib-AMap](https://github.com/HuxerUI/Lib-AMap) | 在 Android 與 iOS 上整合高德地圖 |
| [Lib-AudioCapture](https://github.com/HuxerUI/Lib-AudioCapture) | 擷取附時間戳記的麥克風 PCM 音訊並匯出錄音檔 |
| [Lib-BaiduMap](https://github.com/HuxerUI/Lib-BaiduMap) | 在 Android 與 iOS 上整合百度地圖 |
| [Lib-Camera](https://github.com/HuxerUI/Lib-Camera) | 支援相機預覽、拍照、影格處理與錄影，可在錄影時同步收錄麥克風音訊 |
| [Lib-GoogleMap](https://github.com/HuxerUI/Lib-GoogleMap) | 在 Android 與 iOS 上整合 Google Maps |
| [Lib-LiquidGlass](https://github.com/HuxerUI/Lib-LiquidGlass) | 算繪具折射與模糊效果的即時液態玻璃背景 |
| [Lib-Live2D](https://github.com/HuxerUI/Lib-Live2D) | 顯示互動式 Live2D Cubism 角色，支援動作與表情控制 |
| [Lib-Lottie](https://github.com/HuxerUI/Lib-Lottie) | 播放 Lottie 動畫並提供播放與進度跳轉控制 |
| [Lib-Media](https://github.com/HuxerUI/Lib-Media) | 提供影音播放、編解碼與容器讀寫能力 |
| [Lib-QRCode](https://github.com/HuxerUI/Lib-QRCode) | 產生與解碼 QR Code 與條碼，提供宣告式檢視與 SVG 匯出 |
| [Lib-ScreenCapture](https://github.com/HuxerUI/Lib-ScreenCapture) | 支援桌面裝置的螢幕與視窗擷取，以及桌面和行動裝置的螢幕錄影 |
| [Lib-Speech](https://github.com/HuxerUI/Lib-Speech) | 提供跨平台原生語音辨識（STT）與文字轉語音（TTS）能力 |
| [Lib-VideoFeed](https://github.com/HuxerUI/Lib-VideoFeed) | 播放直向滑動短影音串流，支援播放器池複用、預載、無縫切換與自訂浮層 |

### AI、外掛與執行階段

| 函式庫 | 用途 |
|---|---|
| [Lib-A2UI](https://github.com/HuxerUI/Lib-A2UI) | 算繪 A2UI 1.0 介面，支援增量更新、資料繫結、表單驗證與雙向函式呼叫 |
| [Lib-AgentKit](https://github.com/HuxerUI/Lib-AgentKit) | 建置 AI Agent 應用程式，支援串流對話、互動式元件、多代理協作、自訂工具、MCP 與 Agent Skills |
| [Lib-PluginKit](https://github.com/HuxerUI/Lib-PluginKit) | 提供 C++20 外掛工具組，支援強型別介面、套件管理、隔離執行與遠端擴充檢視 |
| [Lib-RemoteRender](https://github.com/HuxerUI/Lib-RemoteRender) | 跨程序與跨裝置串流互動式遠端 UI 畫面，並轉發指標、鍵盤與 IME 輸入 |

### 資料、儲存與工作流程

| 函式庫 | 用途 |
|---|---|
| [Lib-Archive](https://github.com/HuxerUI/Lib-Archive) | 讀寫 ZIP、TAR、tar.gz 與 tar.zst 壓縮檔，並支援串流 gzip 與 Zstandard 壓縮 |
| [Lib-Git](https://github.com/HuxerUI/Lib-Git) | 提供非同步 Git 操作，支援查詢歷史紀錄、檢視差異、暫存變更與遠端同步 |
| [Lib-InAppPurchase](https://github.com/HuxerUI/Lib-InAppPurchase) | 管理應用程式內購買與訂閱並支援可插拔商店提供者（更多 Android 商店配接器見 [Lib-InAppPurchase-Providers](https://github.com/HuxerUI/Lib-InAppPurchase-Providers)） |
| [Lib-Print](https://github.com/HuxerUI/Lib-Print) | 跨平台列印 PDF、圖片與應用程式產生的文件 |
| [Lib-SecureStorage](https://github.com/HuxerUI/Lib-SecureStorage) | 透過平台鑰匙圈與生物辨識驗證安全儲存憑證 |
| [Lib-SQLite](https://github.com/HuxerUI/Lib-SQLite) | 將 C++ 記錄對應至 SQLite，支援強型別查詢、交易與結構描述遷移 |
| [Lib-WebAuth](https://github.com/HuxerUI/Lib-WebAuth) | 提供跨平台系統瀏覽器 OAuth 2.0（RFC 8252）與 PKCE（RFC 7636）驗證流程 |

### 系統、連線與硬體

| 函式庫 | 用途 |
|---|---|
| [Lib-Bluetooth](https://github.com/HuxerUI/Lib-Bluetooth) | 支援裝置探索、BLE GATT 與經典藍牙 RFCOMM/SPP |
| [Lib-DesktopUpdater](https://github.com/HuxerUI/Lib-DesktopUpdater) | 為 Windows、macOS 與 Linux 桌面應用程式提供自動更新能力 |
| [Lib-DeviceIO](https://github.com/HuxerUI/Lib-DeviceIO) | 提供 USB 主機存取與序列埠通訊功能 |
| [Lib-Haptics](https://github.com/HuxerUI/Lib-Haptics) | 提供跨平台觸覺回饋與震動 API |
| [Lib-LiveActivities](https://github.com/HuxerUI/Lib-LiveActivities) | 透過 iOS Live Activities 與 Android Live Updates 顯示進行中的任務進度 |
| [Lib-LocalNetwork](https://github.com/HuxerUI/Lib-LocalNetwork) | 提供區域網路雙向串流、服務探索、Wi-Fi 熱點存取與安全裝置配對 |
| [Lib-Location](https://github.com/HuxerUI/Lib-Location) | 提供跨平台定位服務，支援能力查詢、單次定位與生命週期感知的持續定位 |
| [Lib-NFC](https://github.com/HuxerUI/Lib-NFC) | 支援 NFC 標籤讀寫、APDU 通訊與主機卡模擬 |
| [Lib-Push](https://github.com/HuxerUI/Lib-Push) | 管理跨平台遠端推播權杖註冊、訊息傳遞與通知點擊路由 |
| [Lib-Sensors](https://github.com/HuxerUI/Lib-Sensors) | 提供運動、方向、環境、裝置狀態與活動感測器資料 |
| [Lib-SystemCalendar](https://github.com/HuxerUI/Lib-SystemCalendar) | 透過 Apple EventKit 與 Android CalendarContract 存取系統行事曆 |
| [Lib-SystemContacts](https://github.com/HuxerUI/Lib-SystemContacts) | 存取作業系統聯絡人並提供兼顧隱私的聯絡人選擇器 |
| [Lib-SystemShare](https://github.com/HuxerUI/Lib-SystemShare) | 呼叫各平台原生的系統分享面板 |
| [Lib-SystemStatus](https://github.com/HuxerUI/Lib-SystemStatus) | 監控系統網路連線與電池/省電狀態，並管理 RAII 防休眠鎖定 |
| [Lib-WebSocket](https://github.com/HuxerUI/Lib-WebSocket) | 提供跨平台 WebSocket 用戶端，支援即時雙向訊息傳遞 |

## 文件

- [文件索引（英文）](../README.md)
- [入門指南（英文）](../guide/getting-started.md)
- [從原始碼建置 HuxerUI（英文）](../development/building.md)

## 社群

歡迎透過 Discord 或 QQ 群加入 HuxerUI 社群。

| Discord | QQ 群 `1090609035` |
|:---:|:---:|
| <img src="../assets/community-discord.png" width="280" alt="Discord invitation QR code"> | <img src="../assets/community-qq.jpg" width="280" alt="QQ group invitation QR code"> |

## 授權條款

HuxerUI 依據 [LICENSE](../../LICENSE) 條款開源發佈。
