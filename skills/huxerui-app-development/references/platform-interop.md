# Platform Interop Utilities

Platform-specific public headers are **explicit includes** (not pulled in by `<huxerui/huxerui.h>`). Guard them with `#if defined(__ANDROID__)`, `#if defined(__OHOS__)`, `#if defined(_WIN32)`, `#if defined(__APPLE__)`, `#if defined(__linux__)`, or `#if defined(__EMSCRIPTEN__)` as needed, and keep platform code confined behind app-side facades or platform hooks.

- **HarmonyOS ArkTS extensions**: use `<huxerui/ohos/platform_registry.h>` and register `ohos::ArkTsPlatformModuleFactory`, `ohos::ArkTsWindowPlatformModuleFactory`, or `ohos::ArkTsPlatformViewFactory` in an application hook. Resolve the same names in the `HuxerUIPlatformExtensions` returned by `HuxerUIAbility.getPlatformExtensions()` from `@huxerui/huxerui`.

- **Windows `<windows.h>` macro hygiene**: `<huxerui/windows/platform_registry.h>` pulls in `<windows.h>`. Prefer isolating Windows interop in its own `.cpp` file; if you include it in the same translation unit as UI code, define `WIN32_LEAN_AND_MEAN` and `NOMINMAX` beforehand and `#undef DrawText`, `CreateDirectory`, and `small` afterward so Win32 macros do not collide with `PaintContext::DrawText`, `File::CreateDirectory`, or `theme.spacing.small` / `theme.shapes.small`.

## Native window and host handles

Use these when bridging a native SDK, dialog, capture API, or graphics surface that requires the underlying host window or view. All queries run on the original live application thread (throw `std::logic_error` off-thread) and return borrowed handles owned by HuxerUI—never destroy them or retain them past window lifetime.

| Platform | Header | API | Returned native handle |
| --- | --- | --- | --- |
| Windows | `<huxerui/windows/platform_registry.h>` | `windows::GetPlatformWindow(const WindowHandle&)` | `HWND` (`nullptr` if detached) |
| macOS | `<huxerui/macos/platform_registry.h>` | `macos::GetPlatformWindow(const WindowHandle&)` | `NSWindow*` (`nil` if detached) |
| iOS | `<huxerui/ios/platform_registry.h>` | `ios::GetPlatformWindow(const WindowHandle&)` | `UIWindow*` (`nil` if detached) |
| Linux | `<huxerui/linux/platform_registry.h>` | `linux::GetPlatformWindow(const WindowHandle&)` | `GtkWindow*` (borrowed, no GObject ref; `nullptr` if detached) |
| Android | `<huxerui/android/jni.h>` | `android::GetWindowView(const WindowHandle&)` | `android::LocalRef<jobject>` (`HuxerUIView`; empty if detached) |
| Android | `<huxerui/android/platform_registry.h>` | `android::GetPlatformEnv(Runtime&)` / `GetPlatformEnv(UiWindow&)` | `android::PlatformEnv` (`JNIEnv* jni`, borrowed `jobject context`) |
| Web | `<huxerui/web/platform_registry.h>` | `web::GetWindowRootElement(const WindowHandle&)` | `emscripten::val` (host root DOM element) |

## Android JNI and file-descriptor helpers (`<huxerui/android/jni.h>`)

Include `<huxerui/android/jni.h>` for Android C++/JNI bridges and direct native access to `content://` `FileReference`s:

- **RAII local refs**: `android::LocalRef<Reference>` (`Get()`, `Release()`, `Reset()`, `explicit operator bool()`) frees JNI local references on scope exit.
- **String, byte, and payload conversion**:
  - `android::Utf8ToJavaString(JNIEnv*, std::string_view)` → `LocalRef<jstring>`
  - `android::JavaStringToUtf8(JNIEnv*, jstring)` → `std::string`
  - `android::BytesToJavaByteArray(JNIEnv*, std::span<const std::byte>)` → `LocalRef<jbyteArray>`
  - `android::JavaByteArrayToBytes(JNIEnv*, jbyteArray)` → `Bytes`
  - `android::PlatformPayloadToJava(JNIEnv*, const PlatformPayload&)` → `LocalRef<jobject>`
  - `android::JavaPlatformPayloadToCpp(JNIEnv*, jobject)` → `PlatformPayload`
- **Window view**: `android::GetWindowView(window)` returns a local JNI ref to the hosting `HuxerUIView` on the Android main thread (use and destroy within the current JNI local frame).
- **Seekable native file descriptors for `content://` `FileReference`s**:
  - `android::OpenFileDescriptor(const FileReference& ref, FileAccessMode access = FileAccessMode::ReadOnly, FileOpenMode mode = FileOpenMode::OpenExisting)` → `IoResult<android::FileDescriptor>`.
  - Use when a native C/C++ library (FFmpeg, SQLite, PDFium, archive reader, mmap/pread parser) requires a seekable POSIX `int` fd behind an Android SAF document URI without copying the whole file to cache first.
  - `FileDescriptor` is move-only and retains the provider grant for its lifetime. Call `Get()` for the borrowed fd (`-1` after close/move—never pass to an API that closes the fd itself) and call `Close()` to flush/check provider close errors. Serialize all use, move, and close calls.
  - Supports `FileAccessMode::ReadOnly` and `ReadWrite` (`WriteOnly` returns `Unsupported`; `TruncateExisting` requires `ReadWrite`; `CreateNew` throws `std::invalid_argument`). Non-seekable providers or providers requiring Java close signaling return `Unsupported` (fall back to `FileReference::OpenRead()` / `OpenRandomAccess()` / `ImportToAsync()`). Run on a worker (`RunWorker()` / `WorkerSequence`) when provider open/read may block.

```cpp
#if defined(__ANDROID__)
#include <huxerui/android/jni.h>

Task<IoResult<Bytes>> ReadHeaderFromDocument(FileReference reference) {
  co_return co_await RunWorker([reference = std::move(reference)]() -> IoResult<Bytes> {
    auto opened = android::OpenFileDescriptor(reference, FileAccessMode::ReadOnly);
    if (!opened.Succeeded()) {
      return IoResult<Bytes>::Failure(opened.Error());
    }
    // Access FileDescriptor members directly via operator->(); `opened` retains descriptor ownership.
    Bytes header = ReadWithPread(opened->Get());
    auto closed = opened->Close();
    if (!closed.Succeeded()) {
      return IoResult<Bytes>::Failure(closed.Error());
    }
    return IoResult<Bytes>::Success(std::move(header));
  });
}
#endif
```

- **Android direct factories (`<huxerui/android/platform_registry.h>`)**: alongside `android::JavaPlatformModuleFactory` (app-scoped), use `android::JavaWindowPlatformModuleFactory<Module, Options>` for window-bound Java modules (`HuxerUIPlatformModule.WindowFactory`), `android::PlatformModuleFactory<Module, Options>` for direct C++/JNI window modules, and `android::PlatformViewFactory<Properties, Instance, Controller>` for direct C++/JNI views. Never retain `JNIEnv*`; retain `jobject context` only via an explicit JNI global reference.

## Zero-copy binary buffers across language boundaries

- `BufferReference` (`<huxerui/data.h>`) carries a retained read-only view of address-stable storage (`AsBytes()`, `Slice(offset, size)`) across `PlatformPayload` (`PlatformPayloadKind::BufferReference`) without copying into a `Bytes` array; the owner must keep storage alive and unresized and synchronize writes while any reference survives.
- On Apple platforms (`HuxerUIPlatform` Clang module, `<huxerui/ios/platform_registry.h>` / `<huxerui/macos/platform_registry.h>`), use `HUXBufferReference` (Swift `BufferReference`: `init(bytes:length:owner:)`, `withUnsafeBytes(_:)`, `slice(offset:length:)`) alongside `HUXFileReference`, `HUXPlatformPayload`, `HUXPlatformEventEmitter`, `HUXPlatformResult`, `HUXPlatformCancellation`, `HUXPlatformModule`, `HUXPresentationCoordinator`, `HUXUIKitPlatformView`, and `HUXAppKitPlatformView`.

## ExternalTexture frames and snapshots

Keep the move-only `ExternalTexture::FrameSubscription` returned by `texture->SubscribeFrameAvailable(schedule)`. Notifications work offscreen, including on Android `SurfaceStreamTexture`. Subscribing leaves `IsActive()` unchanged and does not start the producer.

- Subscriptions do not replay existing frames. After subscribing, call `schedule()` if `texture->Revision() != 0`. Coalesce duplicate requests and recheck the revision after clearing the pending flag to catch a final frame published during processing.
- The no-argument handler runs synchronously on the publishing thread. Calls may overlap, reenter or begin before registration returns. Keep the handler nonblocking and use weak captures. Serialize operations on the same subscription. `Cancel()` and destruction allow in-flight calls to finish.
- A notification does not reserve a frame. On a compatible thread, use the concrete texture's `AcquireFrame()` where supported and keep the latest read-only frame alive through GPU use.
- For bitmap readback, call `ExternalTexture::SnapshotAsync()` on the owning UI thread. It selects the frame at call time and returns `Task<std::optional<Bitmap>>`. Awaiting yields `std::nullopt` before the first frame and throws `std::runtime_error` if readback is unsupported.

Include `<huxerui/<platform>/external_texture.h>` for platform frame types and accessors.

- **Windows (`<huxerui/windows/external_texture.h>`)**: `windows::D3D11Frame` (`PixelWidth()`, `PixelHeight()`, `Alpha()`, `TryCopyTo(...)`), `windows::D3D11Texture::Alpha`, `windows::PixelFormat`.
- **Linux (`<huxerui/linux/external_texture.h>`)**: `linux::GdkFrame` (`Texture()`, `TextureOrigin()`, `GlTextureNameCurrent()`), `linux::PixelFormat`.
- **Android (`<huxerui/android/external_texture.h>`)**: `android::GlFrame` (`PixelWidth()`, `PixelHeight()`, `ImportCurrent()`), `android::GlTexture::Frame` (optional `acquire_fence_fd`).
- **Apple (`<huxerui/ios/external_texture.h>`, `<huxerui/macos/external_texture.h>`)**: `MetalTexture::AcquireFrame(Origin&)` and ObjC/Swift bridge classes `HUXExternalTexture`, `HUXPixelBufferTexture`, `HUXMetalTexture`.

## Windows custom installer UI (`<huxerui/windows/installer.h>`)

For custom Burn bootstrapper UIs under `platform/windows/package` (never link into the main app executable):

- In mcpp projects, `huxerui package windows` uses `platform/windows/package/mcpp.toml.in` to enable `windows-installer` for the installer alone. Module consumers can `import huxerui.windows.installer;`. Projects without the template use the standard WiX UI.
- Run the installer entry with `windows::RunInstallerApplication()` and install the session via `windows::InstallInstallerSession(WindowContext&)`.
- Acquire `windows::InstallerHandle` during composition via `windows::UseInstaller()` to observe `Status()` (`InstallerStatus`: `InstallerPhase`, `InstallerProductState`, `InstallerAction`, `InstallerRestart`, optional `InstallerPrompt` / `InstallerFailure`) and drive `Install(InstallerInstallOptions)`, `Repair()`, `Uninstall()`, `Cancel()`, `Respond(InstallerPromptChoice)`, and `ChooseDestinationAsync()` (from a `TaskScope`).
