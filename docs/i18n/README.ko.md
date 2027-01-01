<p align="center"><img src="../assets/HuxerUI-logo.svg" width="220" alt="HuxerUI logo"></p>

<h1 align="center">HuxerUI</h1>

<p align="center"><strong>사람 중심의 사용자 경험을 만듭니다</strong></p>

<p align="center">
  <a href="../../README.md">English</a> ·
  <a href="README.zh-CN.md">简体中文</a> ·
  <a href="README.zh-TW.md">繁體中文</a> ·
  <a href="README.ja.md">日本語</a> ·
  <strong>한국어</strong>
</p>

HuxerUI는 C++20용 선언형 크로스 플랫폼 UI 프레임워크입니다. *Huxer*라는 이름은 **H**(*Human*), **UX**(*User Experience*), 그리고 그 경험을 만드는 사람을 뜻하는 **-er**를 결합한 것입니다.

## 빠른 시작

이 빠른 시작 가이드는 HuxerUI **0.9.7**을 기준으로 하며, 설치 스크립트는 최신 공개 SDK를 자동으로 선택합니다.

### SDK 설치

**Windows PowerShell**

```powershell
irm https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.ps1 | iex
```

Windows 7 SP1(Platform Update 포함) 호환 애플리케이션을 빌드하려면 [Windows 7 호환 SDK](../guide/installation.md#windows-7-compatibility-sdk)(`install.ps1 -Win7` 또는 `huxerui-sdk-<version>-windows-win7-x86_64.zip`)를 설치하세요.

**macOS, Linux 또는 ARM64 Termux**

```bash
curl -fsSL https://github.com/HuxerUI/HuxerUI/releases/latest/download/install.sh | sh
```

데스크톱 환경에서는 [xlings](https://github.com/d2learn/xlings)를 통해 `xlings install huxerui -y` 명령으로도 SDK를 설치할 수 있습니다.

툴체인 요구 사항과 SDK 버전 선택은 [설치 가이드(영문)](../guide/installation.md)를 참고하세요.

### 애플리케이션 실행

새 터미널을 열어 애플리케이션을 생성합니다. `windows`는 현재 개발 환경에서 빌드하고 실행할 수 있는 타깃으로 바꾸세요.

```bash
huxerui create app hello_huxer
cd hello_huxer
huxerui doctor
huxerui run windows
```

위 프로젝트는 헤더(`#include <huxerui/huxerui.h>`)와 CMake를 사용합니다. mcpp로 빌드하는 C++ 모듈 프로젝트(`import huxerui;`)를 만들려면 다음을 실행하세요.

```bash
huxerui create app hello_modules --build-system mcpp
```

라이브러리 프로젝트는 기본적으로 `--build-system cmake,mcpp`를 사용합니다. 헤더만 유지하면 mcpp가 모듈 인터페이스를 생성하므로 사용자는 `#include` 또는 `import` 중 원하는 방식으로 사용할 수 있습니다. 자세한 내용은 [C++ Modules 및 mcpp(영문)](../guide/cpp-modules.md)를 참고하세요.

## 예제

생성된 CMake 프로젝트의 `src/app.cpp`를 아래 카운터 코드로 교체하세요. `UseState`가 카운트 값을 유지하고 버튼 클릭 시 뷰를 자동으로 업데이트합니다.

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

실행 명령을 다시 실행하면 카운터를 바로 확인할 수 있습니다.

더 많은 컴포넌트는 [UI Gallery](../../examples/ui_gallery/)에서 살펴볼 수 있습니다.

## 지원 플랫폼

| 플랫폼 | 플랫폼 통합 | 렌더러 |
|---|---|---|
| Windows | Win32 | Direct2D 및 DirectWrite |
| macOS | AppKit | Core Graphics 및 Core Text |
| [Linux](../guide/platforms.md#linux) | GTK 4.14+, glibc 2.38+ | GSK, Cairo 및 Pango |
| Web | Emscripten 및 브라우저 API | Canvas 2D |
| Android | Android View 및 InputConnection | Android Canvas |
| iOS | UIKit 및 UITextInput | Core Graphics 및 Core Text |
| HarmonyOS | ArkUI 및 Input Method Kit | Native Drawing |

빌드 요구 사항과 백엔드 기능에 대한 자세한 내용은 [플랫폼 지원(영문)](../guide/platforms.md)을 참고하세요.

## IDE 지원

Visual Studio Code, CLion, Android Studio용 공식 플러그인은 [IDE-Plugins](https://github.com/HuxerUI/IDE-Plugins)에서 제공되며, 프로젝트 생성, SDK 관리, 멀티 플랫폼 실행 및 디버깅, `[[huxerui::composable]]` 및 리소스 자동 완성, 실시간 `View` 미리보기를 지원합니다.

| IDE | 최소 버전 | 설치 |
|---|---|---|
| [Visual Studio Code](https://github.com/HuxerUI/IDE-Plugins/blob/main/VSCode/README.md) | 1.96+ | [Visual Studio Marketplace](https://marketplace.visualstudio.com/items?itemName=huxerui.huxerui) |
| [CLion](https://github.com/HuxerUI/IDE-Plugins/blob/main/JetBrains/README.md) | 2024.3+ | **Settings → Plugins → Marketplace**에서 **HuxerUI** 검색 |
| [Android Studio](https://github.com/HuxerUI/IDE-Plugins/blob/main/JetBrains/README.md) | 2024.3.1+ (Meerkat) | **Settings → Plugins → Marketplace**에서 **HuxerUI** 검색 |

## 공식 라이브러리

### UI, 에디터 및 문서

| 라이브러리 | 용도 |
|---|---|
| [Lib-Charts](https://github.com/HuxerUI/Lib-Charts) | 툴팁, 선택, 애니메이션 데이터 업데이트를 지원하는 대화형 차트를 표시합니다 |
| [Lib-CodeEditor](https://github.com/HuxerUI/Lib-CodeEditor) | 구문 강조와 변경 사항 비교를 지원하고 필요에 따라 LSP를 연동할 수 있는 코드 에디터를 제공합니다 |
| [Lib-ColorPicker](https://github.com/HuxerUI/Lib-ColorPicker) | 색 공간 변환, WCAG 대비 유틸리티 및 제어형 컬러 피커·팔레트 컴포넌트를 제공합니다 |
| [Lib-CSS](https://github.com/HuxerUI/Lib-CSS) | CSS 스타일 시트, 클래스 이름, 인라인 선언으로 뷰 스타일을 설정합니다 |
| [Lib-DataTable](https://github.com/HuxerUI/Lib-DataTable) | 열 크기 조절과 애플리케이션 제어 정렬·선택·편집을 지원하는 가상화 테이블을 표시합니다 |
| [Lib-Diagram](https://github.com/HuxerUI/Lib-Diagram) | Mermaid와 PlantUML 다이어그램을 네이티브로 렌더링하고 SVG, PNG, JPEG 형식으로 내보냅니다 |
| [Lib-Formula](https://github.com/HuxerUI/Lib-Formula) | TeX/LaTeX 수식을 파싱하고 OpenType MATH 메트릭으로 네이티브 벡터 수식을 렌더링합니다 |
| [Lib-Icons](https://github.com/HuxerUI/Lib-Icons) | 링크 타임 데드 스트리핑과 테마 통합을 지원하는 Lucide 벡터 아이콘 라이브러리를 제공합니다 |
| [Lib-IDE](https://github.com/HuxerUI/Lib-IDE) | 도킹 패널, 가상 파일 시스템, 언어·프로젝트 확장 포인트, DAP 디버깅 및 플러그인 호스팅을 갖춘 크로스 플랫폼 IDE 워크벤치를 제공합니다 |
| [Lib-Markdown](https://github.com/HuxerUI/Lib-Markdown) | GFM 확장을 포함한 CommonMark를 파싱하고 테마가 적용된 Markdown 뷰를 렌더링합니다 |
| [Lib-MVC](https://github.com/HuxerUI/Lib-MVC) | 객체 지향 방식의 명령형 뷰, 뷰 컨트롤러, 내비게이션을 제공하며 선언형 UI와 양방향으로 연동됩니다 |
| [Lib-NodeEditor](https://github.com/HuxerUI/Lib-NodeEditor) | 라우팅 에지, 포트, 영역 선택, 미니맵을 지원하는 무한 캔버스 제어형 노드 그래프 에디터를 제공합니다 |
| [Lib-Office](https://github.com/HuxerUI/Lib-Office) | DOCX, XLSX, PPTX 문서의 읽기, 편집, 렌더링, 내보내기를 지원합니다 |
| [Lib-PDF](https://github.com/HuxerUI/Lib-PDF) | PDF 페이지 표시와 비동기 렌더링, 텍스트 추출, 검색을 지원합니다 |
| [Lib-RichEditor](https://github.com/HuxerUI/Lib-RichEditor) | Markdown 및 JSON 가져오기/내보내기를 지원하는 구조화 리치 텍스트 문서를 편집합니다 |
| [Lib-Skeleton](https://github.com/HuxerUI/Lib-Skeleton) | 동기화된 시머 애니메이션으로 스켈레톤 화면을 표시하고 로딩이 끝나면 콘텐츠를 서서히 보여 줍니다 |
| [Lib-Terminal](https://github.com/HuxerUI/Lib-Terminal) | 데스크톱 셸 세션, 앱 정의 명령, 사용자 지정 I/O 전송을 지원하는 크로스 플랫폼 터미널을 임베드합니다 |
| [Lib-Tour](https://github.com/HuxerUI/Lib-Tour) | 대화형 단계별 안내, 특정 영역 강조 표시, 새 기능 소개를 제공합니다 |
| [Lib-WebView](https://github.com/HuxerUI/Lib-WebView) | 내비게이션, JavaScript 실행, 앱과의 양방향 메시징을 지원하는 네이티브 WebView를 임베드합니다 |

### 그래픽, 미디어 및 캡처

| 라이브러리 | 용도 |
|---|---|
| [Lib-AlphaVideo](https://github.com/HuxerUI/Lib-AlphaVideo) | MP4의 서로 다른 영역에 저장된 RGB와 알파 채널을 합성해 투명 동영상을 겹쳐 재생합니다. VAP와 AlphaPlayer 형식을 지원합니다 |
| [Lib-AudioCapture](https://github.com/HuxerUI/Lib-AudioCapture) | 타임스탬프가 포함된 마이크 오디오를 PCM으로 캡처하고 녹음 파일로 내보냅니다 |
| [Lib-Camera](https://github.com/HuxerUI/Lib-Camera) | 카메라 미리보기, 사진 촬영, 프레임 처리, 동영상 녹화를 지원하며 녹화 시 마이크 음성을 함께 담을 수 있습니다 |
| [Lib-GoogleMap](https://github.com/HuxerUI/Lib-GoogleMap) | Android와 iOS에서 Google 지도를 삽입합니다 |
| [Lib-LiquidGlass](https://github.com/HuxerUI/Lib-LiquidGlass) | 굴절과 블러 효과가 적용된 실시간 리퀴드 글래스 배경을 렌더링합니다 |
| [Lib-Live2D](https://github.com/HuxerUI/Lib-Live2D) | 모션 및 표정 제어가 가능한 대화형 Live2D Cubism 캐릭터를 표시합니다 |
| [Lib-Lottie](https://github.com/HuxerUI/Lib-Lottie) | 재생 및 탐색 제어를 갖춘 Lottie 애니메이션을 재생합니다 |
| [Lib-Media](https://github.com/HuxerUI/Lib-Media) | 오디오/비디오 재생과 인코딩, 디코딩, 컨테이너 I/O 기능을 제공합니다 |
| [Lib-QRCode](https://github.com/HuxerUI/Lib-QRCode) | 선언형 뷰와 SVG 내보내기를 지원하는 QR 코드 및 바코드 생성·디코딩 라이브러리입니다 |
| [Lib-ScreenCapture](https://github.com/HuxerUI/Lib-ScreenCapture) | 데스크톱에서 화면과 창을 캡처하고 데스크톱과 모바일에서 화면을 녹화합니다 |
| [Lib-Speech](https://github.com/HuxerUI/Lib-Speech) | 크로스 플랫폼 네이티브 음성 인식(STT) 및 음성 합성(TTS) 기능을 제공합니다 |
| [Lib-VideoFeed](https://github.com/HuxerUI/Lib-VideoFeed) | 플레이어 풀링, 프리로딩, 매끄러운 전환 및 사용자 지정 오버레이를 지원하는 세로 스와이프 비디오 피드를 재생합니다 |

### AI, 플러그인 및 런타임

| 라이브러리 | 용도 |
|---|---|
| [Lib-A2UI](https://github.com/HuxerUI/Lib-A2UI) | A2UI 1.0 인터페이스를 렌더링하고 증분 업데이트, 데이터 바인딩, 폼 유효성 검사, 양방향 함수 호출을 지원합니다 |
| [Lib-AgentKit](https://github.com/HuxerUI/Lib-AgentKit) | 스트리밍 채팅, 대화형 UI, 멀티 에이전트 오케스트레이션, 사용자 도구, MCP, Agent Skills로 AI 에이전트 앱을 구축합니다 |
| [Lib-PluginKit](https://github.com/HuxerUI/Lib-PluginKit) | 타입 안전 인터페이스, 패키지 관리, 격리 실행, 원격 확장 뷰를 갖춘 C++20 플러그인 툴킷입니다 |
| [Lib-RemoteRender](https://github.com/HuxerUI/Lib-RemoteRender) | 프로세스 및 기기 간에 대화형 원격 UI 프레임을 스트리밍하고 포인터·키보드·IME 입력을 전달합니다 |

### 데이터, 스토리지 및 워크플로

| 라이브러리 | 용도 |
|---|---|
| [Lib-Archive](https://github.com/HuxerUI/Lib-Archive) | ZIP, TAR, tar.gz, tar.zst 아카이브 읽기/쓰기와 스트리밍 gzip 및 Zstandard 압축을 지원합니다 |
| [Lib-Git](https://github.com/HuxerUI/Lib-Git) | 커밋 기록 조회, 변경 사항 비교, 스테이징, 원격 저장소 동기화 등 비동기 Git 작업을 지원합니다 |
| [Lib-InAppPurchase](https://github.com/HuxerUI/Lib-InAppPurchase) | 확장 가능한 스토어 프로바이더로 인앱 결제와 구독을 관리합니다(추가 Android 스토어는 [Lib-InAppPurchase-Providers](https://github.com/HuxerUI/Lib-InAppPurchase-Providers) 참고) |
| [Lib-Print](https://github.com/HuxerUI/Lib-Print) | PDF, 이미지 및 앱 생성 문서를 크로스 플랫폼으로 인쇄합니다 |
| [Lib-SecureStorage](https://github.com/HuxerUI/Lib-SecureStorage) | 플랫폼 키체인과 생체 인증을 이용해 자격 증명을 안전하게 저장합니다 |
| [Lib-SQLite](https://github.com/HuxerUI/Lib-SQLite) | 타입 안전 쿼리, 트랜잭션, 스키마 마이그레이션과 함께 C++ 레코드를 SQLite에 매핑합니다 |
| [Lib-WebAuth](https://github.com/HuxerUI/Lib-WebAuth) | 크로스 플랫폼 시스템 브라우저 기반 OAuth 2.0(RFC 8252) 및 PKCE(RFC 7636) 인증 흐름을 실행합니다 |

### 시스템, 연결 및 하드웨어

| 라이브러리 | 용도 |
|---|---|
| [Lib-Bluetooth](https://github.com/HuxerUI/Lib-Bluetooth) | 장치 검색, BLE GATT 및 Bluetooth Classic RFCOMM/SPP를 지원합니다 |
| [Lib-DesktopUpdater](https://github.com/HuxerUI/Lib-DesktopUpdater) | Windows, macOS, Linux 데스크톱 앱용 자동 업데이트 기능을 제공합니다 |
| [Lib-DeviceIO](https://github.com/HuxerUI/Lib-DeviceIO) | USB 호스트 접근과 시리얼 포트 통신을 제공합니다 |
| [Lib-Haptics](https://github.com/HuxerUI/Lib-Haptics) | 크로스 플랫폼 햅틱 피드백 및 진동 API를 제공합니다 |
| [Lib-LiveActivities](https://github.com/HuxerUI/Lib-LiveActivities) | iOS Live Activities와 Android Live Updates로 진행 중인 작업 상태를 표시합니다 |
| [Lib-LocalNetwork](https://github.com/HuxerUI/Lib-LocalNetwork) | 양방향 스트림, 서비스 검색, Wi-Fi 핫스팟 접근 및 보안 기기 페어링을 갖춘 LAN 연결을 제공합니다 |
| [Lib-Location](https://github.com/HuxerUI/Lib-Location) | 기능 조회, 단발 위치 측정, 수명 주기 연동 연속 위치 업데이트를 지원하는 위치 서비스를 제공합니다 |
| [Lib-NFC](https://github.com/HuxerUI/Lib-NFC) | NFC 태그 읽기 및 쓰기, APDU 통신, 호스트 카드 에뮬레이션을 지원합니다 |
| [Lib-Push](https://github.com/HuxerUI/Lib-Push) | 크로스 플랫폼 원격 푸시 알림 등록, 메시지 수신 및 알림 탭 라우팅을 관리합니다 |
| [Lib-Sensors](https://github.com/HuxerUI/Lib-Sensors) | 움직임, 방향, 주변 환경, 기기 상태, 사용자 활동에 관한 센서 데이터를 제공합니다 |
| [Lib-SystemCalendar](https://github.com/HuxerUI/Lib-SystemCalendar) | Apple EventKit과 Android CalendarContract를 통해 네이티브 시스템 캘린더에 접근합니다 |
| [Lib-SystemContacts](https://github.com/HuxerUI/Lib-SystemContacts) | OS 연락처 접근과 개인정보 친화적 연락처 선택기를 제공합니다 |
| [Lib-SystemShare](https://github.com/HuxerUI/Lib-SystemShare) | 각 플랫폼의 네이티브 시스템 공유 시트를 표시합니다 |
| [Lib-SystemStatus](https://github.com/HuxerUI/Lib-SystemStatus) | OS 네트워크 연결과 배터리·절전 상태를 모니터링하고 RAII 절전 방지 잠금을 관리합니다 |
| [Lib-WebSocket](https://github.com/HuxerUI/Lib-WebSocket) | 실시간 양방향 메시징을 위한 크로스 플랫폼 WebSocket 클라이언트를 제공합니다 |

## 문서

- [문서 색인(영문)](../README.md)
- [시작하기(영문)](../guide/getting-started.md)
- [HuxerUI 빌드 가이드(영문)](../development/building.md)

## 커뮤니티

Discord 또는 QQ 그룹에서 HuxerUI 커뮤니티에 참여하세요.

| Discord | QQ 그룹 `1090609035` |
|:---:|:---:|
| <img src="../assets/community-discord.png" width="280" alt="Discord invitation QR code"> | <img src="../assets/community-qq.jpg" width="280" alt="QQ group invitation QR code"> |

## 라이선스

HuxerUI는 [LICENSE](../../LICENSE)의 조건에 따라 제공됩니다.
