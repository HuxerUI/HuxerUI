# Platform Modules

Check built-in services first (clipboard, files, pickers, HTTP, permissions, windows, presentation). Use `PlatformModule` only for a missing non-visual platform-specific capability—not portable C++, embedded controls (`PlatformView`), or frame streams (`ExternalTexture`).

## Facade, registration, and ownership

Keep the nonempty case-sensitive UTF-8 name and `ApplicationHook` registration inside the owning feature (`InstallXxx(ApplicationContext&)` for reusable or multi-platform libraries). App UI sees only the typed domain facade—never raw names, `PlatformPayload`, or `PlatformChannel`.

```cpp
inline constexpr char audio_player_type[] = "audio/Player";

void RegisterAudioPlayer(ApplicationContext& context) {
  context.RegisterPlatformModule<std::shared_ptr<AudioPlayer>>(audio_player_type, CreateAudioPlayer);
}
void InstallAudioPlayerWindow(WindowContext& context) {
  context.Provide(OpenPlatformModule<std::shared_ptr<AudioPlayer>>(audio_player_type));
}
```

- Direct C++ factories take `Runtime&` (app-scoped) or `UiWindow&` (window-bound), optionally followed by `const Options&`, and return the exact `Module` type. Never retain the host reference past host lifetime; never encode `PlatformPayload` on direct C++ paths.
- Open with `OpenPlatformModule<Module>(name)` outside composition (`UiWindow&` factories require a live window context; `Runtime&` factories work windowless). Share via `ApplicationContext::Provide()` or `WindowContext::Provide()`, or open in committed `Lifecycle` setup and release in cleanup.

## Cross-language boundaries

Confine `PlatformPayload` and `PlatformChannel` behind the typed facade. Structured boundary types own static `Encode(const T&)` / `Decode(const PlatformPayload&)`. `PlatformPayload` directly transports retained `FileReference`s (preserving OS grants; see [resources-files-network.md](resources-files-network.md#native-file-references)) and zero-copy `BufferReference`s ([platform-interop.md](platform-interop.md#zero-copy-binary-buffers-across-language-boundaries)).

- **Android (`<huxerui/android/platform_registry.h>`, `<huxerui/android/jni.h>`)**: use `android::JavaPlatformModuleFactory<Module, Options>` for app-scoped Java modules, `android::JavaWindowPlatformModuleFactory<Module, Options>` for window-bound Java modules (`HuxerUIPlatformModule.WindowFactory`), or `android::PlatformModuleFactory<Module, Options>` / `android::GetPlatformEnv(Runtime&|UiWindow&)` for direct C++/JNI factories (see [platform-interop.md](platform-interop.md#android-jni-and-file-descriptor-helpers-huxeruiandroidjnih)). Java receives `HuxerUIPlatformChannel.Events` and `PlatformPayload`; `requireFileReference()` returns a retained `HuxerUIFileReference` (`uri()`, close after native consumer finishes).
- **Web (`web::JavaScriptPlatformModuleFactory<Module, Options>`)**: set `.factory` to the actual `emscripten::val` factory object (not a string name) and `.create(PlatformChannel)`. JS receives `Module.HuxerUI.PlatformPayload` and one events endpoint; `requireFileReference()` returns `HuxerUI.FileReference` (`await getFile()`, close). JS `PlatformPayload` does not transport `ExternalTexture` (use direct Emscripten C++).
- **Apple (`HuxerUIPlatform` Clang module)**: iOS implements `PlatformModuleFactory` (app) or `UIKitWindowPlatformModuleFactory` (window); macOS implements `AppKitPlatformModuleFactory` (return a fresh instance per open). Register from Objective-C++ with `ios::ObjectiveCPlatformModuleFactory`, `ios::ObjectiveCWindowPlatformModuleFactory`, or `macos::ObjectiveCPlatformModuleFactory` (`.factory` = actual ObjC/Swift object, `.create` = channel adapter); direct Objective-C++ uses `ios::WindowPlatformModuleFactory`, `macos::PlatformModuleFactory`, or a `Runtime&` factory.
  - Retain the ARC `FileReference` returned by `fileReference()` (not just `fileURL`) throughout async playback/reads/writes to keep security-scoped access open.
  - iOS window modules share `FilePicker`'s FIFO presentation queue via `presentationCoordinator(for: viewController)` and `enqueue(start:failure:)` on the main thread: install native UI synchronously in `start`, return its cancel handle (if no UI is shown, call `finished` synchronously and return `nil`), and call `finished` on programmatic dismissal completion or `presentationControllerDidDismiss`.

## PlatformChannel contract

- `Invoke` returns a request ID and runs on the owning UI thread (`Invoke<Result>(method, completion)` gives `PlatformResult<std::monostate>` when Null). Keep RPC on `Invoke`; channel events are void notifications.
- `Cancel` and `Close` invalidate C++ delivery immediately (queued calls skipped, in-flight cancel runs before disposal, pending callbacks dropped without delivering a result). When bridging `Invoke` with [AwaitCallback](fundamentals.md#callback-integration), complete or fail live Tasks on facade/channel closure so they do not suspend forever (there is no `InvokeAsync()`).
- Apple factory creation, invocation, cancellation, and disposal run on the main thread; results/events may originate on any queue and resume through the owning dispatcher.
