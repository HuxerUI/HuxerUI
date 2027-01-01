# Platform Support

HuxerUI application code and the shared Runtime support Windows, macOS, Linux, Web, Android, iOS, and HarmonyOS. Each backend maps lifecycle, input, text, accessibility, files, HTTP, and rendering to native platform services where available.

## Capability overview

| Platform | Rendering and text | HTTP and files | Accessibility | PlatformView | ExternalTexture | Permissions | Local notifications | System tray |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| Windows | Direct2D and DirectWrite | Yes | UI Automation | Yes | Yes | Camera, microphone, location, notifications | Registered Win32 toast identity | Yes |
| macOS | Core Graphics and Core Text | Yes | AppKit accessibility | Yes | Yes | Application permissions | User Notifications | Yes |
| Linux | GSK, Cairo, and Pango | Yes | GTK PlatformViews with GTK accessibility enabled | Yes | Yes | Unavailable | Unavailable | StatusNotifierItem host |
| Web | Canvas 2D and browser text metrics | Yes | Not supported | Yes | Yes | Browser permissions, limited requests | Unavailable | No |
| Android | Android Canvas and StaticLayout | Yes | AccessibilityNodeInfo | Yes | Yes | Application permissions | Configured NotificationManager | No |
| iOS | Core Graphics and Core Text | Yes | UIKit accessibility | Yes | Yes | Application permissions | User Notifications | No |
| HarmonyOS | Native Drawing and typography | Yes | ArkUI accessibility | Yes | Yes | Application permissions | Notification Kit and agent-powered reminders | No |

Unlisted capabilities are not supported on that target. The local-notification API compiles on every platform, reporting unavailable capabilities on Linux and Web. See [Application Permissions](../design/permissions.md#capability-matrix) and [Local Notifications](../design/local-notifications.md) for platform mappings.

## Shared CPU buffer references

Include `<huxerui/data.h>` for `BufferReference`, a retained read-only view of address-stable CPU memory that passes through supported `PlatformPayload` bridges without copying. Use it for image analysis or other large in-process buffers, keeping metadata such as dimensions, format, row strides, and frame sequence in your own struct. See the [`buffer_reference` example](../../examples/buffer_reference/main.cpp).

```cpp
auto storage = std::make_shared<huxerui::Bytes>(4096);
huxerui::BufferReference frame(*storage, storage);
FillFrame(*storage);
Analyze(frame.AsBytes());
auto region = frame.Slice(128, 512);
```

Keep the underlying storage address valid without resizing or closing it while any `BufferReference` exists. Complete producer writes before reading and wait for all readers to finish before reusing the buffer; retaining a `BufferReference` across an async task prevents use-after-free, not data races, and borrowed spans must not outlive their owner. Equality compares backing identity and range, not contents, so publish a sequence number or event when mutating memory in place, and use owned `Bytes` values for durable data such as notifications.

On Android, wrap a direct `ByteBuffer` with `HuxerUIBufferReference.wrap(directBuffer)` (or `wrap(directBuffer, onRelease)` for custom final-release cleanup). Wrapping freezes the current position-to-limit range without moving the cursor, and `withBuffer(reader)` lends a read-only `ByteBuffer` for that synchronous call only. `PlatformPayload.bufferReference(reference)` retains its own share, `requireBufferReference()` returns a new wrapper to close, and closing the original wrapper leaves payloads, slices, and active readers valid. Because payload-owned Java shares may live until GC and `onRelease` runs on whichever thread drops the last share, use explicit reader completion for per-frame scheduling and coordinate independent `Image.close()` lifetimes yourself.

```java
ByteBuffer storage = ByteBuffer.allocateDirect(4096);
try (HuxerUIBufferReference reference = HuxerUIBufferReference.wrap(storage)) {
    fillFrame(storage);
    reference.withBuffer(bytes -> analyze(bytes));
}
```

On Apple platforms, import `BufferReference` from `HuxerUIPlatform` (`HUXBufferReference` in Objective-C). Pass a stable pointer, length, and owning object (never a temporary Swift `Data.withUnsafeBytes` pointer or a resizable `NSMutableData` you later resize); ARC keeps the owner alive through copies and payload round trips and may release it on the last reader's thread. Use `withUnsafeBytes` to borrow during a callback and `slice(offset:length:)` for subranges. Windows and Linux libraries use C++ `BufferReference` directly; Web's JavaScript bridge rejects `BufferReference` without copying.

```swift
let storage = NSMutableData(length: 4096)!
let reference = BufferReference(bytes: storage.bytes, length: UInt(storage.length), owner: storage)
let payload = PlatformPayload.bufferReference(reference)
payload.bufferReference().withUnsafeBytes { bytes, length in
  analyze(bytes, length)
}
```

## Windows

The default backend targets Windows 10 version 1607 or later with MSVC/Visual Studio using Win32, D3D11, Direct2D, DirectWrite, DXGI, and IMM32; packaged apps ship app-local Release VC++ runtimes (see [Desktop system requirements](packaging.md#desktop-system-requirements)). To build applications that run on Windows 7 SP1 with Platform Update, install the official [Windows 7 compatibility SDK](installation.md#windows-7-compatibility-sdk) (`huxerui-sdk-<version>-windows-win7-x86_64.zip` or `install.ps1 -Win7`), which provides static `/MT` (`/MTd` in Debug) libraries built with `HUXERUI_WINDOWS_7_COMPAT=ON` and bundles YY-Thunks automatically via `HuxerUI::huxerui` / `HuxerUI::huxerui_static` (`huxerui_add_app` and `huxerui_add_library` configure `/MT` automatically unless overridden). Windows 7 without Platform Update is unsupported; `PlatformView` requires DirectComposition, and `D3D11Texture` and local notifications are unavailable. When building from source with `HUXERUI_WINDOWS_7_COMPAT=ON`, HuxerUI avoids Windows 8+ Win32 APIs and `CopyFile2`/`GetSystemTimePreciseAsFileTime` STL entry points internally, but MSVC v14.40+ (Visual Studio 2022 17.10+ and Visual Studio 2026) CRT/STL itself statically imports Windows 8+ APIs (`CreateFile2`, `WaitOnAddress`/`WakeByAddressAll`, plus `CopyFile2` and `GetSystemTimePreciseAsFileTime` in `msvcp140.dll`) and changed `std::mutex` ABI against older `msvcp140.dll`; deploy source-built Windows 7 binaries either with MSVC v14.38 (Visual Studio 2022 17.8) or earlier and its matching redistributables, or with MSVC v14.40+ static CRT (`/MT`) paired with YY-Thunks (or pass `-DHUXERUI_WINDOWS_7_THUNKS_OBJECT=<path>` when packaging an SDK).

Custom chrome preserves Win32 window behavior, requests Windows 11 rounded corners, and supports Snap Layout through shared maximize-button geometry. The system tray uses the Windows notification area and restores its icon after Explorer restarts. Permissions use `AppCapability`, Windows location authorization, and the app's toast identity, with capability declarations owned by the app package. For custom URL schemes, call `windows::RegisterUrlScheme()` and `UnregisterUrlScheme()` from `<huxerui/system.h>` (supported on Win7 compat too; see [Windows URL scheme registration](packaging.md#windows-url-scheme-registration)). For toast notifications without MSIX or Windows App SDK, call `windows::RegisterLocalNotifications()` before `RunApplication()` with your App ID, display name, fixed CLSID, and optional `windows::LocalNotificationTemplateProvider` for ToastGeneric XML (see [Windows notification registration](packaging.md#windows-notification-registration)); clicks enter `OnActivation()` even on cold launch.

Include `<huxerui/windows/external_texture.h>` for `windows::PixelTexture` (copies straight-alpha RGBA8888/BGRA8888 rows into premultiplied CPU storage) and `windows::D3D11Texture` (accepts single-mip, single-slice, single-sampled `DXGI_FORMAT_B8G8R8A8_UNORM` `D3D11_USAGE_DEFAULT` textures without CPU access):

```cpp
auto texture = std::make_shared<huxerui::windows::D3D11Texture>(huxerui::Size{320.0F, 180.0F});
texture->Publish({producer_texture, huxerui::windows::D3D11Texture::Alpha::Opaque});
```

`Publish()` performs one synchronous GPU copy into an immutable shared snapshot, letting the producer reuse or release its texture immediately afterward. Submit producer writes before `Publish()`, serialize access to the source device's immediate context, treat pixel row zero as the top edge, and keep producer and renderer on the same graphics adapter. Renderers open the snapshot directly via its keyed mutex without extra copies or CPU readback, and reopen it after renderer-local recreation; on producer device removal, publish a replacement from a valid device.

## macOS

The macOS backend requires macOS 12 or later, Xcode 26 or later, and uses AppKit, Core Graphics, Core Text, and `NSTextInputClient`. Custom chrome extends app content into the title bar while preserving AppKit traffic lights; external files preserve security-scoped access; the system tray uses an AppKit status item; permissions require matching bundle usage descriptions. User Notifications supports `DefaultNotificationPresentation` (template requests return `Unavailable`), routing notification taps to `OnActivation()` even on cold launch. The SDK exposes `PlatformModule`, `PlatformView`, `PlatformPayload`, `FileReference` (with path-backed `fileURL`), `BufferReference`, and `ExternalTexture` to Objective-C and Swift via `HuxerUIPlatform`.

Include `<huxerui/macos/external_texture.h>` for `macos::PixelBufferTexture` (retains a completed `CVPixelBufferRef`; keep pixels immutable until all consumers release it) and `macos::MetalTexture` (synchronously snapshots level 0 of a completed, non-framebuffer-only 2D BGRA8 or RGBA8 texture so the producer can reuse its source after `Publish()`):

```objective-c++
auto texture = std::make_shared<huxerui::macos::MetalTexture>(huxerui::Size{320.0F, 180.0F});
texture->Publish({producer_texture, huxerui::macos::MetalTexture::Origin::TopLeft,
                  huxerui::macos::MetalTexture::Alpha::Premultiplied});
```

Complete producer command buffers before publishing, and use `Origin::BottomLeft`, `Alpha::Opaque`, or `Alpha::Straight` when your buffer differs from top-left premultiplied pixels. Metal publication snapshots on the GPU and renders through the standard Image/Core Graphics path so clipping, transforms, opacity, overlays, and multiple windows behave uniformly.

## Linux

The official Linux SDK supports `x86_64` and `aarch64` and requires glibc 2.38 or later and a compatible C++ runtime. The Linux backend requires GTK 4.14 or later.

| Distribution | Minimum reference version | Validation |
|---|---|---|
| Ubuntu | 24.04 LTS | Official SDK build and CI validation on both architectures |
| Debian | 13 | Lib-Office AppImage launch verified on `x86_64` |
| Fedora | 40 | Expected to work based on distribution packages |
| Linux Mint | 22 | Expected to work based on the Ubuntu 24.04 package base |
| Arch Linux | Rolling release | Expected to work with up-to-date packages |

These versions reflect the dependencies available from each distribution. Choose a release that still receives updates. Other glibc-based distributions may also work if they meet the same requirements. Packaged applications can have [additional runtime requirements](packaging.md#desktop-system-requirements).

GTK provides windows, the event loop, GSK presentation, and `GtkIMContext`. The backend also uses libepoxy (OpenGL), Pango (text), Fontconfig, Cairo (drawing), GIO, and libsoup 3 (HTTP). Install the distribution's [development packages](../development/building.md#requirements) before configuring CMake. The SDK does not bundle these system libraries.

Text scales with GTK's effective text DPI (`Font::Size() * DPI / 96`, defaulting to 96 if unavailable) before GTK applies window device scale, independent of `ResourceConfiguration::display_scale`. Desktop font changes live-refresh measurement, wrapping, selection, and TextField/IME geometry without resetting controlled text; padding, fixed frames, icons, and pointer coordinates do not apply text DPI.

Embed GTK widgets by registering a `linux::PlatformViewFactory` from `<huxerui/linux/platform_registry.h>` in an application hook (see `example_platform_view`). The factory returns an unparented widget (not a `GtkWindow` or other widget with its own `GdkSurface`) that participates in paint order, rectangular clipping, keyboard input, and IME. HuxerUI does not bridge its own semantics to GTK, though GTK exposes embedded widgets when GTK accessibility is enabled. System tray support requires an active StatusNotifierItem watcher/host; `IsAvailable()` tracks host availability and calling `SystemTrayHandle::Show()` again updates the icon or menu in place.

Include `<huxerui/linux/external_texture.h>` for `linux::PixelTexture` (CPU straight-alpha RGBA8888/BGRA8888), `linux::GlTexture`, and `linux::GdkTexture`. For OpenGL producers, make your `GdkGLContext` current and publish a `GL_TEXTURE_2D` with level-0 `GL_RGBA8` storage:

```cpp
#include <huxerui/linux/external_texture.h>

auto texture = std::make_shared<huxerui::linux::GlTexture>(huxerui::Size{320.0F, 180.0F});
texture->PublishCurrent({
    .texture_name = source_texture,
    .pixel_width = 320,
    .pixel_height = 180,
    .origin = huxerui::linux::GlTexture::Origin::BottomLeft,
    .alpha = huxerui::linux::GlTexture::Alpha::Opaque,
});
```

`PublishCurrent()` copies on the GPU into an immutable texture owned by a private HuxerUI context in the same GL share group, submits the consumer fence, and manages cleanup so you can update or delete `source_texture` immediately afterward. Serialize calls per `GlTexture`, keep contexts in the same share group, and use `Origin::BottomLeft` for standard OpenGL output (`Origin::TopLeft` if row zero is already at top). Use `linux::GdkTexture` for already-immutable `::GdkTexture` objects (such as `GdkDmabufTexture`), keeping DMA-BUF plane fds valid for the texture's lifetime, using formats supported by the `GdkDisplay`, importing sync files when needed, and handling release callbacks safely on the replacing thread. GSK composes texture nodes directly among Cairo nodes without CPU readback (`example_external_texture`).

## Web

The Web backend uses Emscripten (at least the installed SDK's packaged archive version, or 4.0.19 or later when building from a HuxerUI source checkout), WebAssembly, Canvas 2D, browser input/IME via hidden text controls, Fetch, and browser-managed file storage. Always serve builds over HTTP (`huxerui run web`), never `file:` URLs. On desktop hosts, [environment setup](getting-started.md#diagnose-the-environment) installs the SDK's matching Emscripten version (or 6.0.13 for source checkouts when no compatible toolchain is present); on Termux, put a compatible Emscripten toolchain, Python, and `termux-open` on `PATH` (`huxerui run web` serves locally via Python and opens the URL with `termux-open`).

Include `<huxerui/web/external_texture.h>` to publish WebCodecs `VideoFrame` objects through `web::VideoFrameTexture` on the browser main thread. `Publish()` clones the frame so you can close the original immediately, and `Finish()` freezes the last frame. Both Canvas2D and WebGL2 producers can create frames with `new VideoFrame(canvas, {timestamp})` (capture WebGL canvases inside the draw callback before the drawing buffer clears; raw `WebGLTexture`/`GPUTexture` objects must render to a canvas first). Browser import/conversion may still copy internally; see `example_external_texture`.

JavaScript libraries obtain a retained `HuxerUI.FileReference` via `PlatformPayload.requireFileReference()`, call `await reference.getFile()` when a browser API needs a `File`, and call `close()` when finished. `PlatformPayload.encode()` stays capability-free, while the bridge envelope carries `FileReference` companions and rejects `ExternalTexture` and `BufferReference`. Typed routed navigation can bind `NavigationPath` to browser URL/history state. Browser policies govern clipboard, file pickers, autoplay, CORS, storage, and Permissions API queries (notifications require a user gesture). Canvas content has no semantic DOM accessibility bridge, while DOM PlatformViews retain native browser accessibility.

## Android

The Android backend requires API 23 or later and uses an Android `HuxerUIView` host, Canvas, StaticLayout, `InputConnection`, JNI, and `AccessibilityNodeInfo`. Gradle compiles one app shared library per ABI linking static HuxerUI, paired with the SDK's Java-only AAR. On API 26+, `HuxerUIView` disables Android's default whole-host focus highlight so HuxerUI draws component focus while keeping keyboard, IME, and embedded native view focus intact. Building requires an Android SDK, NDK, JDK, and Gradle dependencies.

Camera and microphone requests use the Activity launcher and require manifest declarations. Local notifications use `NotificationManager`, an app-created channel on Android 8+, and `POST_NOTIFICATIONS` on Android 13+. Declare `org.huxerui.local_notification.channel_id`, `org.huxerui.local_notification.small_icon`, and (for durable inexact-alarm scheduling, which does not survive reboot) a non-exported `org.huxerui.HuxerUILocalNotificationReceiver` in the manifest, and create the channel before constructing `HuxerUIView`. Notification taps enter `StartupActivation()` on cold start or `OnActivation()` via `onNewIntent()`. On API 24+, your `Application` class can implement `HuxerUILocalNotificationLayoutProvider` to supply `RemoteViews` for stable template identifiers (`can_use_templates` is false on API 23 or without a provider; unknown IDs return `Unavailable`). See [Local Notifications](../design/local-notifications.md#android).

Generated apps preserve the Activity, `HuxerUIView`, and Runtime across orientation, window-size, and UI-mode changes. Custom Activities hosting `HuxerUIView` must declare the same `configChanges` (process death and unlisted changes like locale, font scale, layout direction, or density still recreate the Activity, and custom hosts must update any other Android Views/Fragments themselves):

```xml
<activity
    android:name=".MainActivity"
    android:configChanges="orientation|screenSize|smallestScreenSize|screenLayout|uiMode" />
```

Include `<huxerui/android/external_texture.h>` for `BitmapTexture` (retains immutable `android.graphics.Bitmap` on Canvas), `GlTexture`, and `SurfaceStreamTexture`, and pass any of them to `Image` as `std::shared_ptr<ExternalTexture>` (GPU textures require a hardware-accelerated host window and never fall back to CPU readback):

```cpp
auto gl_tex = std::make_shared<android::GlTexture>(Size{320.0F, 180.0F});
gl_tex->PublishCurrent({
    .texture_name = texture_name,
    .pixel_width = 1280,
    .pixel_height = 720,
    .acquire_fence_fd = fence_fd,
    .origin = android::GlTexture::Origin::BottomLeft,
    .alpha = android::GlTexture::Alpha::Opaque,
});

auto stream = android::SurfaceStreamTexture::Create(environment, Size{320.0F, 180.0F}, 1280, 720);
auto producer_surface = stream->Surface(environment);
camera->SetPreviewSurface(producer_surface.Get());
```

`GlTexture::PublishCurrent()` copies from the current EGL context (waiting on `acquire_fence_fd` or current GL work) so the source can be reused afterward. `SurfaceStreamTexture` owns an OES `SurfaceTexture` consumer for Camera/MediaCodec, keeps its logical intrinsic size while `SetDefaultBufferSize()` adjusts physical dimensions, assumes premultiplied alpha, and keeps the last latched frame after `Finish()`. Java/Kotlin libraries read `HuxerUIFileReference` from `PlatformPayload.requireFileReference()`, call `uri()`, and call `close()` when done.

On Termux, the Android `arm64-v8a` host SDK provides native Bionic `huxerui`, `hcg`, and `hrc` binaries targeting `arm64-v8a` with Termux's `aapt2` and a Gradle-compatible Android SDK/NDK (no `sdkmanager` or ADB required). Run `huxerui doctor android` to verify prerequisites; `huxerui run android` launches the APK through `termux-open` for system installation.

### Window-owned Java modules and Activity results

Register a Java module that needs window UI with `android::JavaWindowPlatformModuleFactory<Module, Options>` from `<huxerui/android/platform_registry.h>` (application-scoped `JavaPlatformModuleFactory` receives an application `Context` without requiring a window). The Java class must be `public`, have a public no-argument constructor, and implement `HuxerUIPlatformModule.WindowFactory`:

```cpp
context.RegisterPlatformModule<std::shared_ptr<MediaPicker>>("media/picker",
    android::JavaWindowPlatformModuleFactory<std::shared_ptr<MediaPicker>>{
        .class_name = "org.example.MediaPickerFactory",
        .create = [](PlatformChannel channel) {
          return std::make_shared<MediaPicker>(std::move(channel));
        },
    });
```

```java
public final class MediaPickerFactory implements HuxerUIPlatformModule.WindowFactory {
    @Override
    public HuxerUIPlatformModule create(HuxerUIView window, PlatformPayload options,
            HuxerUIPlatformChannel.Events events) {
        return new MediaPickerInstance(window.getActivityResultLauncher(), events);
    }
}
```

From the main thread, call `launcher.launch(intent, callback)` with a finished, immutable Intent that returns an Activity result. Callbacks (`onResult(int, Intent)` and `onFailure(RuntimeException)`) fire asynchronously on the main thread at most once, with `RESULT_CANCELED` treated as a normal result. Return a `Cancellation` from `invoke` that cancels both the launch and any retained `Result`, and settle any C++ `AwaitCallback` waits during cleanup because closing a channel discards pending callbacks.

FilePicker and module launches share one per-window FIFO presentation queue: paused hosts defer launches, canceling a queued item removes it, and canceling an active item suppresses delivery while holding the slot until the Activity result or host closure. Retained launchers never rebind to a replacement attachment. `HuxerUIActivity` wires this automatically; a custom Activity must install `HuxerUIView.ActivityResultHost` via `setActivityResultHost()` before native window initialization, reserve request codes `0x40000000`–`0x7ffffffe`, forward `onActivityResult` (`dispatchActivityResult`), resume/pause (`setActivityResultResumed`), and state save/restore (`saveActivityResultState`/`restoreActivityResultState`), and call `setActivityResultHost(null)` on destroy (replacing or removing a host fails pending requests and retires launchers).

## iOS

The iOS backend requires iOS 15 or later and builds on macOS with Xcode 26 or later using UIKit, Core Graphics, Core Text, `UITextInput`, and UIKit accessibility. See [Select an Android or iOS device](getting-started.md#select-an-android-or-ios-device) to run on a Simulator or paired device; physical devices use Xcode signing configured in the generated project.

Generated Xcode shells declare `UIApplicationSceneManifest` in `App/Info.plist` (required for the UIKit scene lifecycle even in single-window apps; see [Apple's migration guidance](https://developer.apple.com/documentation/uikit/transitioning-to-the-uikit-scene-based-life-cycle)). Set `UIApplicationSupportsMultipleScenes` to `true` to enable [multiple windows](core-concepts.md#multiple-windows):

```xml
<key>UIApplicationSceneManifest</key>
<dict>
  <key>UIApplicationSupportsMultipleScenes</key>
  <false/>
</dict>
```

External files preserve security-scoped access, permissions require bundle usage descriptions, and User Notifications routes taps to `OnActivation()` even on cold launch. Embedded Notification Content Extensions declaring `UNNotificationExtensionCategory` values enable template presentation via matching `categoryIdentifier` values. The iOS XCFramework exposes UIKit `PlatformModule`, `PlatformView`, `PlatformPayload`, `FileReference` (`fileURL`), `BufferReference`, and `ExternalTexture` contracts through `HuxerUIPlatform`. Include `<huxerui/ios/external_texture.h>` for `huxerui::ios::PixelBufferTexture` and `MetalTexture` (`HUXPixelBufferTexture`/`PixelBufferTexture` and `HUXMetalTexture`/`MetalTexture` in ObjC/Swift), which follow the same contract as their macOS counterparts.

## HarmonyOS

HarmonyOS 6.0.2 (API 22) and later use ArkUI, Native Drawing, and the system input method. The screen reader accesses HuxerUI controls and embedded PlatformViews through ArkUI.

Build with CMake and DevEco Command Line Tools. The desktop HuxerUI SDK includes the ArkTS HAR and static libraries for `arm64-v8a` and `x86_64`. See the [HarmonyOS guide](../../platform/ohos/README.md) for toolchain configuration, signing, and application packaging.

### HarmonyOS platform extensions

Return a `HuxerUIPlatformExtensions` object from `HuxerUIAbility.getPlatformExtensions()` in your ArkTS application. Its `module`, `windowModule`, and `view` methods resolve names from C++ registrations in an application hook. Import the ArkTS interfaces from `@huxerui/huxerui` and include `<huxerui/ohos/platform_registry.h>` on the C++ side.

- `ohos::ArkTsPlatformModuleFactory<Module, Options>` supplies a `UIAbilityContext` even before a window attaches. `ohos::ArkTsWindowPlatformModuleFactory<Module, Options>` supplies the originating `Window` and `UIContext`. Both open through `OpenPlatformModule`, and a detached window retires its own modules.
- `ohos::ArkTsPlatformViewFactory<Properties, Controller>` supplies the originating `UIContext`. Return new detached `ComponentContent` with an ArkUI root that fits the assigned bounds. Implement `update` for controlled properties and `invoke` when exposing Controller methods. Release the content in `dispose` after HuxerUI detaches it. Typed C++ event handlers may return a value synchronously after mounting.

ArkTS receives immutable `HuxerUIPlatformPayload` values with exact accessors, signed 64-bit `bigint` integers, and retained texture, file, and buffer references. Object fields are `HuxerUIPlatformPayloadField` name-value pairs. Use `fileFromUri` only with a URI the application can access. Buffer reference passing and slicing retain the same storage, and `readInto` and `copyBytes` explicitly copy into ArkTS-owned arrays. A method completes or fails through its result object and may return a cancellation function. The framework dispatches completions on the application thread and drops late results.

Use the [HarmonyOS example runner](../../platform/ohos/README.md) to run `platform_module` for a window-scoped ArkTS timer or `platform_view` for an editable `ComponentContent` view. Direct ArkUI C++ node factories remain available through `ohos::PlatformViewFactory`.

## Reading ExternalTexture frames

`ExternalTexture::SubscribeFrameAvailable()` observes new publications even when no `Image` displays the texture. Keep the returned `FrameSubscription` alive. Subscribing leaves `IsActive()` unchanged and does not start the producer. On Android this also works for a `SurfaceStreamTexture` receiving frames offscreen.

To include a frame that may already be available, register first and then check `Revision()`. Here `schedule` queues a read of the latest frame on the consumer's thread and coalesces duplicate requests.

```cpp
auto subscription = source->SubscribeFrameAvailable(schedule);
if (source->Revision() != 0) {
  schedule();
}
```

The handler runs synchronously on the publishing thread and may run concurrently, recursively, or before registration returns. Keep it short and nonblocking. Use weak captures when a consumer can go away during delivery. Calling `Cancel()` or destroying the subscription skips future delivery and lets in-flight calls finish. A notification does not reserve a specific frame. When coalescing work, recheck the revision after clearing the pending flag so a final publication during processing is not missed.

Call a concrete texture's `AcquireFrame()` to obtain the latest published frame (empty before first publication). Consumers acquire independently of `Image` and can hold an older frame across later publications, `Finish()`, or source destruction while the graphics device stays valid. Treat frame pixels as read-only and keep the frame or imported resource alive through GPU use:

- **HarmonyOS** `GlTexture` and `NativeBufferTexture` return the same `GlFrame` type. With a compatible OpenGL ES 3 context current, `ImportCurrent()` binds the retained buffer to a caller-owned `GL_TEXTURE_2D` with premultiplied pixels and top-left origin. Buffers published through `NativeBufferTexture` need GPU texture usage for EGL import. Delete the imported texture in a compatible context after GPU use.
- **Android** (`GlTexture`, `SurfaceStreamTexture`): returns `GlFrame`. Make a compatible OpenGL ES context current on the same `EGLDisplay` and call `ImportCurrent()` to get a caller-owned premultiplied, bottom-left `GL_TEXTURE_2D`; delete it from a compatible context when done.
- **Windows** (`D3D11Texture`): returns `D3D11Frame`. Call `TryCopyTo()` with a same-adapter device's immediate context (externally serialized) and a matching BGRA8 default-usage destination texture; returns `false` on transient contention and throws on invalid destinations or device failures.
- **Linux** (`GlTexture`, `GdkTexture`): returns `GdkFrame` with a borrowed `GdkTexture` and orientation. For `GlTexture` frames, call `GlTextureNameCurrent()` in a compatible current `GdkGLContext` to borrow a texture name for sampling without mutating its parameters.
- **macOS and iOS**: `PixelBufferTexture` returns a retained `CVPixelBufferRef` (caller releases; import planes via `CVMetalTextureCache`). `MetalTexture::AcquireFrame(origin)` returns a retained Metal texture (ARC-managed, or balanced with `release`) and writes its origin; sample on its owning device.
- **Web** (`VideoFrameTexture`): returns an independent `VideoFrame` clone on the browser main thread (`undefined` before publication, `null` if cloning fails); call `close()` after GPU use, including with WebGPU `importExternalTexture()`.

## Shared behavior

Composition, state, reconciliation, layout, navigation, scrolling, gestures, text editing, animation, resources, semantics, and render-scene generation live in shared C++; platform specifics stay behind capability boundaries. See the [Design Index](../design/README.md) for internal subsystem contracts.
