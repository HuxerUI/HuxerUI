<p align="center"><img src="../assets/HuxerUI-logo.svg" width="220" alt="HuxerUI logo"></p>

<h1 align="center">HuxerUI</h1>

<p align="center"><strong>人を中心としたユーザー体験を構築する</strong></p>

<p align="center">
  <a href="../../README.md">English</a> ·
  <a href="README.zh-CN.md">简体中文</a> ·
  <a href="README.zh-TW.md">繁體中文</a> ·
  <strong>日本語</strong> ·
  <a href="README.ko.md">한국어</a>
</p>

HuxerUI は、C++20 向けの宣言的クロスプラットフォーム UI フレームワークです。*Huxer* という名称は、**H**（*Human*）、**UX**（*User Experience*）、そしてその体験を創り出す人を意味する **-er** を組み合わせたものです。

## クイックスタート

このクイックスタートは HuxerUI **0.7.1** を対象としています。インストーラーは最新の公開 SDK を自動的に選択します。

### SDK のインストール

**Windows PowerShell**

```powershell
irm https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.ps1 | iex
```

Windows 7 SP1（Platform Update 適用済み）対応のアプリケーションをビルドする場合は、[Windows 7 互換 SDK](../guide/installation.md#windows-7-compatibility-sdk)（`install.ps1 -Win7` または `huxerui-sdk-<version>-windows-win7-x86_64.zip`）をインストールしてください。

**macOS、Linux、または ARM64 Termux**

```bash
curl -fsSL https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.sh | sh
```

デスクトップ環境では、[xlings](https://github.com/d2learn/xlings) を使って `xlings install huxerui -y` で SDK をインストールすることもできます。

ツールチェーンの要件や SDK バージョンの選択については、[インストールガイド（英語）](../guide/installation.md) を参照してください。

### アプリケーションの実行

新しいターミナルを開いてアプリケーションを作成します。`windows` は開発マシンでビルド・実行可能なターゲットに置き換えてください。

```bash
huxerui create app hello_huxer
cd hello_huxer
huxerui doctor
huxerui run windows
```

上記のプロジェクトはヘッダー（`#include <huxerui/huxerui.h>`）と CMake を使用します。mcpp でビルドする C++ モジュールプロジェクト（`import huxerui;`）を作成するには次を実行します。

```bash
huxerui create app hello_modules --build-system mcpp
```

ライブラリプロジェクトは既定で `--build-system cmake,mcpp` を使用します。ヘッダーを保守するだけで mcpp がモジュールインターフェースを生成するため、利用側は `#include` と `import` のどちらでも利用できます。詳細は [C++ Modules と mcpp（英語）](../guide/cpp-modules.md) を参照してください。

## サンプル

生成された CMake プロジェクトの `src/app.cpp` を以下のカウンターコードに置き換えてください。`UseState` がカウント値を保持し、ボタンによる更新時にビューを再描画します。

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

再度実行コマンドを走らせるとカウンターを試せます。

その他のコンポーネントは [UI Gallery](../../examples/ui_gallery/)、実用的なアプリケーション例は [HuxerUI-Demos](https://github.com/HuxerUI/HuxerUI-Demos) で確認できます。

## 対応プラットフォーム

| プラットフォーム | プラットフォーム統合 | レンダラー |
|---|---|---|
| Windows | Win32 | Direct2D および DirectWrite |
| macOS | AppKit | Core Graphics および Core Text |
| [Linux](../guide/platforms.md#linux) | GTK 4.14+, glibc 2.38+ | GSK、Cairo および Pango |
| Web | Emscripten およびブラウザ API | Canvas 2D |
| Android | Android View および InputConnection | Android Canvas |
| iOS | UIKit および UITextInput | Core Graphics および Core Text |

ビルド要件とバックエンド機能の詳細は [プラットフォームサポート（英語）](../guide/platforms.md) を参照してください。

## IDE サポート

Visual Studio Code、CLion、Android Studio 向けの公式プラグインは [IDE-Plugins](https://github.com/HuxerUI/IDE-Plugins) で提供されており、プロジェクト作成、SDK 管理、マルチプラットフォーム実行・デバッグ、`[[huxerui::composable]]` およびリソース補完、ライブ `View` プレビューに対応しています。

| IDE | 対応バージョン | インストール |
|---|---|---|
| [Visual Studio Code](https://github.com/HuxerUI/IDE-Plugins/blob/main/VSCode/README.md) | 1.96+ | [Visual Studio Marketplace](https://marketplace.visualstudio.com/items?itemName=huxerui.huxerui) |
| [CLion](https://github.com/HuxerUI/IDE-Plugins/blob/main/JetBrains/README.md) | 2024.3+ | **Settings → Plugins → Marketplace** で **HuxerUI** を検索 |
| [Android Studio](https://github.com/HuxerUI/IDE-Plugins/blob/main/JetBrains/README.md) | 2024.3.1+ (Meerkat) | **Settings → Plugins → Marketplace** で **HuxerUI** を検索 |

## 公式ライブラリ

### UI・エディター・ドキュメント

| ライブラリ | 用途 |
|---|---|
| [Lib-Charts](https://github.com/HuxerUI/Lib-Charts) | ツールチップ、選択、アニメーション付きデータ更新を備えたインタラクティブなチャートを表示します |
| [Lib-CodeEditor](https://github.com/HuxerUI/Lib-CodeEditor) | シンタックスハイライト、補完、検索を備えたコードエディターを提供します |
| [Lib-ColorPicker](https://github.com/HuxerUI/Lib-ColorPicker) | 色空間変換、WCAG コントラスト計算、制御型カラーピッカーおよびパレットコンポーネントを提供します |
| [Lib-CSS](https://github.com/HuxerUI/Lib-CSS) | `.With(Css("..."))` で HuxerUI ビューに CSS 宣言を適用します |
| [Lib-DataTable](https://github.com/HuxerUI/Lib-DataTable) | 列幅調整やアプリケーション制御のソート・選択・編集を備えた仮想化テーブルを表示します |
| [Lib-Formula](https://github.com/HuxerUI/Lib-Formula) | TeX/LaTeX 数式を解析し、OpenType MATH メトリクスを用いてネイティブベクター数式を描画します |
| [Lib-Icons](https://github.com/HuxerUI/Lib-Icons) | リンク時デッドストリッピングとテーマ統合を備えた Lucide ベクターアイコン集を提供します |
| [Lib-Interaction](https://github.com/HuxerUI/Lib-Interaction) | 押下エフェクト、ホバーリフト、パルス、リップルなどのインタラクションウィジェットを提供します |
| [Lib-Markdown](https://github.com/HuxerUI/Lib-Markdown) | GFM 拡張を含む CommonMark を解析し、テーマ対応の Markdown ビューを描画します |
| [Lib-NodeEditor](https://github.com/HuxerUI/Lib-NodeEditor) | ルーティングエッジ、ポート、範囲選択、ミニマップを備えた無限キャンバス型ノードグラフエディターを提供します |
| [Lib-Office](https://github.com/HuxerUI/Lib-Office) | OOXML ドキュメント（DOCX、XLSX、PPTX）の解析、ストリーミング、構造化出力、対話的表示を行います |
| [Lib-PDF](https://github.com/HuxerUI/Lib-PDF) | PDF ページ表示に加え、非同期レンダリング、テキスト抽出、検索をサポートします |
| [Lib-RichEditor](https://github.com/HuxerUI/Lib-RichEditor) | Markdown / JSON のインポート・エクスポートに対応した構造化リッチテキストエディターです |
| [Lib-Terminal](https://github.com/HuxerUI/Lib-Terminal) | デスクトップシェル、アプリ定義コマンド、カスタム I/O に対応した組み込み端末を提供します |
| [Lib-WebView](https://github.com/HuxerUI/Lib-WebView) | ナビゲーション、JavaScript 評価、アプリとの双方向メッセージングを備えた WebView を組み込みます |

### グラフィックス・メディア・キャプチャ

| ライブラリ | 用途 |
|---|---|
| [Lib-AudioCapture](https://github.com/HuxerUI/Lib-AudioCapture) | タイムスタンプ付きマイク音声を PCM としてキャプチャし、録音を書き出します |
| [Lib-Camera](https://github.com/HuxerUI/Lib-Camera) | カメラプレビュー、写真撮影、無音動画録画を提供します |
| [Lib-LiquidGlass](https://github.com/HuxerUI/Lib-LiquidGlass) | 屈折とブラーを伴うリアルタイムのリキッドグラス背景効果を描画します |
| [Lib-Live2D](https://github.com/HuxerUI/Lib-Live2D) | モーション・表情制御を備えたインタラクティブな Live2D Cubism キャラクターを表示します |
| [Lib-Lottie](https://github.com/HuxerUI/Lib-Lottie) | 再生・シーク制御を備えた Lottie アニメーションを再生します |
| [Lib-Map](https://github.com/HuxerUI/Lib-Map) | Android および iOS で AMap と Baidu Map ビューを組み込みます |
| [Lib-Media](https://github.com/HuxerUI/Lib-Media) | 音声・動画の再生に加え、エンコード、デコード、コンテナ I/O を提供します |
| [Lib-QRCode](https://github.com/HuxerUI/Lib-QRCode) | 宣言的ビューと SVG 出力を備えた QR コード・バーコードの生成およびデコードを行います |
| [Lib-ScreenCapture](https://github.com/HuxerUI/Lib-ScreenCapture) | スクリーンショットや画面録画のために画面・ウィンドウをキャプチャします |
| [Lib-Speech](https://github.com/HuxerUI/Lib-Speech) | クロスプラットフォームのネイティブ音声認識（STT）および音声合成（TTS）を提供します |
| [Lib-VideoFeed](https://github.com/HuxerUI/Lib-VideoFeed) | プレイヤープール、先読み、シームレス遷移、カスタムオーバーレイを備えた縦スワイプ動画フィードを再生します |

### AI・プラグイン・ランタイム

| ライブラリ | 用途 |
|---|---|
| [Lib-A2UI](https://github.com/HuxerUI/Lib-A2UI) | A2UI 1.0 エージェント生成 UI 記述を差分更新・データバインディング・双方向 RPC 付きで描画します |
| [Lib-AgentKit](https://github.com/HuxerUI/Lib-AgentKit) | ストリーミングチャット、対話 UI、マルチエージェント、カスタムツール、MCP、Agent Skills で AI アプリを構築します |
| [Lib-JSRuntime](https://github.com/HuxerUI/Lib-JSRuntime) | 組み込み QuickJS と固定版 esbuild によりクロスプラットフォーム TSX/JSX UI を実行します |
| [Lib-PluginKit](https://github.com/HuxerUI/Lib-PluginKit) | 型付きインターフェース、パッケージ管理、分離実行、リモート拡張ビューを備えた C++20 プラグイン基盤です |
| [Lib-RemoteRender](https://github.com/HuxerUI/Lib-RemoteRender) | プロセス・デバイス間で UI フレームをストリーミングし、ポインター・キーボード・IME 入力を転送します |

### データ・ストレージ・ワークフロー

| ライブラリ | 用途 |
|---|---|
| [Lib-Archive](https://github.com/HuxerUI/Lib-Archive) | ZIP、TAR、tar.gz、tar.zst の読み書きと、ストリーミング gzip / Zstandard 圧縮を行います |
| [Lib-Git](https://github.com/HuxerUI/Lib-Git) | HuxerUI アプリケーション向けのコルーチン対応 Git ライブラリを提供します |
| [Lib-InAppPurchase](https://github.com/HuxerUI/Lib-InAppPurchase) | アプリ内課金とサブスクリプションを拡張可能なストアプロバイダーで管理します（追加 Android ストア向けは [Lib-InAppPurchase-Providers](https://github.com/HuxerUI/Lib-InAppPurchase-Providers)） |
| [Lib-Print](https://github.com/HuxerUI/Lib-Print) | PDF、画像、アプリ生成ドキュメントのクロスプラットフォーム印刷を行います |
| [Lib-SecureStorage](https://github.com/HuxerUI/Lib-SecureStorage) | プラットフォームのキーチェーンと生体認証を用いて認証情報を安全に保存します |
| [Lib-SQLite](https://github.com/HuxerUI/Lib-SQLite) | 型安全なクエリ、トランザクション、スキーママイグレーションを備えた SQLite マッピングを提供します |
| [Lib-WebAuth](https://github.com/HuxerUI/Lib-WebAuth) | クロスプラットフォームのシステムブラウザー OAuth 2.0（RFC 8252）および PKCE（RFC 7636）認証フローを実行します |

### システム・接続・ハードウェア

| ライブラリ | 用途 |
|---|---|
| [Lib-Bluetooth](https://github.com/HuxerUI/Lib-Bluetooth) | デバイス探索、BLE GATT、Bluetooth Classic RFCOMM/SPP に対応します |
| [Lib-DesktopUpdater](https://github.com/HuxerUI/Lib-DesktopUpdater) | Windows、macOS、Linux デスクトップ向けの自動アップデート機能を提供します |
| [Lib-DeviceIO](https://github.com/HuxerUI/Lib-DeviceIO) | USB ホストアクセスおよびシリアルポート通信を提供します |
| [Lib-Haptics](https://github.com/HuxerUI/Lib-Haptics) | クロスプラットフォームの触覚フィードバックおよびバイブレーション API を提供します |
| [Lib-LiveActivities](https://github.com/HuxerUI/Lib-LiveActivities) | iOS Live Activities と Android Live Updates で進行中のタスク状態を表示します |
| [Lib-LocalNetwork](https://github.com/HuxerUI/Lib-LocalNetwork) | 双方向ストリーム、サービス探索、Wi-Fi ホットスポット、安全なペアリングを備えた LAN 接続を提供します |
| [Lib-Location](https://github.com/HuxerUI/Lib-Location) | 機能照会、単発測位、ライフサイクル連動の継続測位を備えた位置情報サービスを提供します |
| [Lib-NFC](https://github.com/HuxerUI/Lib-NFC) | HuxerUI アプリケーション向けのクロスプラットフォーム NFC 機能を提供します |
| [Lib-Push](https://github.com/HuxerUI/Lib-Push) | クロスプラットフォームのリモートプッシュ通知登録、メッセージ受信、通知タップルーティングを管理します |
| [Lib-Sensors](https://github.com/HuxerUI/Lib-Sensors) | クロスプラットフォームの加速度センサーおよびジャイロセンサーデータを提供します |
| [Lib-SystemCalendar](https://github.com/HuxerUI/Lib-SystemCalendar) | Apple EventKit および Android CalendarContract を通じてシステムカレンダーにアクセスします |
| [Lib-SystemContacts](https://github.com/HuxerUI/Lib-SystemContacts) | OS の連絡先アクセスとプライバシーに配慮した連絡先ピッカーを提供します |
| [Lib-SystemShare](https://github.com/HuxerUI/Lib-SystemShare) | 各プラットフォームのネイティブ共有シートを表示します |
| [Lib-SystemStatus](https://github.com/HuxerUI/Lib-SystemStatus) | OS のネットワーク接続・バッテリー/省電力状態を監視し、RAII スリープ抑止ロックを管理します |
| [Lib-WebSocket](https://github.com/HuxerUI/Lib-WebSocket) | リアルタイム双方向通信のためのクロスプラットフォーム WebSocket クライアントを提供します |

## ドキュメント

- [ドキュメント目次（英語）](../README.md)
- [はじめに（英語）](../guide/getting-started.md)
- [HuxerUI のビルド方法（英語）](../development/building.md)

## コミュニティ

Discord または QQ グループから HuxerUI コミュニティに参加できます。

| Discord | QQ グループ `1090609035` |
|:---:|:---:|
| <img src="../assets/community-discord.png" width="280" alt="Discord invitation QR code"> | <img src="../assets/community-qq.jpg" width="280" alt="QQ group invitation QR code"> |

## ライセンス

HuxerUI は [LICENSE](../../LICENSE) の条件の下で公開されています。
