# Platform Views

`PlatformView` embeds a platform-owned interactive leaf control in HuxerUI layout (not a modifier, layout, Canvas command, or non-visual `PlatformModule`).

## Typed component and events

Wrap `PlatformView(type, properties)` (or `PlatformView(type)`) in a feature-owned component using one nonempty case-sensitive UTF-8 type constant, an immutable equality-comparable `Properties` snapshot, and an optional typed `Controller` attached internally via `.Controller(controller)`:

```cpp
struct WebViewProperties {
  std::string url;
  bool operator==(const WebViewProperties&) const = default;
};
struct WebViewEvents {
  struct NavigationChanged : Event<void(const NavigationState&)> {
    static constexpr std::string_view Name = "navigationChanged";
  };
};
inline constexpr char web_view_type[] = "web/WebView";

View WebView(WebViewProperties properties) {
  return PlatformView(web_view_type, std::move(properties));
}
```

- Register exact `Properties` and optional `Controller` types once via `ApplicationContext::RegisterPlatformView()` in an application hook (`InstallWebView(ApplicationContext&)` for reusable/multi-platform features). Page code uses only the typed component, events, and Controller.
- Events need no registration list: attach `.On<Key>(...)` on the component and emit via `PlatformEventEmitter::Emit<Key>(value)`. Cross-language event types own `Decode(const PlatformPayload&)`.
- Synchronous decision events (`Event<Result(Arg)>`) return `std::optional<Result>` in C++ and an optional result payload in Java/Kotlin, Objective-C/Swift, and JS. Emit synchronously on the mounted UI thread only; pick a fallback when empty; never use for async work or Module RPC.
- Controllers need no framework base class; the factory connects the retained instance on mount/replacement and disconnects before disposal.

## Platform factories

Use `<huxerui/<platform>/platform_registry.h>`:

- **Windows**: return a same-process, same-thread child `HWND` of the supplied parent.
- **Android**: return a Java `View` via direct JNI or `android::JavaPlatformViewFactory` (`.class_name`, plus `.connect`/`.disconnect` for `PlatformChannel` when using a Controller).
- **iOS / macOS**: return a detached stable `UIView*` / `NSView*` (never self-attach; factory receives `UIViewController` / `NSWindow`) via direct `ios::PlatformViewFactory` / `macos::PlatformViewFactory` or `ios::ObjectiveCPlatformViewFactory` / `macos::ObjectiveCPlatformViewFactory` (`.factory` = actual ObjC/Swift object implementing `UIKitPlatformViewFactory`/`AppKitPlatformViewFactory` in `HuxerUIPlatform`, plus `.connect`/`.disconnect`).
- **Web**: return a detached DOM element via direct Emscripten C++ or `web::JavaScriptPlatformViewFactory` (`.factory` = actual `emscripten::val` object; `Module.HuxerUI.PlatformPayload`; no `ExternalTexture` over JS bridge).
- **Linux**: return an unparented `GtkWidget*` (owned by strong GObject ref in `Instance`; widgets with their own `GdkSurface` such as `GtkWindow` are disallowed) via `linux::PlatformViewFactory<Properties, Instance, Controller>` (`<huxerui/linux/platform_registry.h>`).

For platform host-window lookup (`GetPlatformWindow`, `GetWindowView`, `GetWindowRootElement`) and Android JNI utilities, see [platform-interop.md](platform-interop.md).

`PlatformValue` is a low-level in-process carrier for RenderScene/factory adaptation; never send it across language boundaries or construct it in ordinary app code.

## Lifecycle, geometry, and input

- Maintain create/update/connect/disconnect/dispose symmetry. Failed creation emits no events and releases any created platform object. Create-time, off-thread, disabled, detached, malformed, or throwing emissions produce no result and never escape across language boundaries.
- Assign bounded geometry (no portable intrinsic size). Shared support covers layout, rectangular clipping, composition order, focus/input, update, events, and lifecycle per backend.
- Owns native keyboard handling while focused; exhausted Tab traversal re-enters `UiWindow`'s normal key route on supported hosts.
- Do not assume arbitrary rotation, path clipping, group opacity, or backdrop filters; use `ExternalTexture` when HuxerUI should own effects and interaction over native frames.
