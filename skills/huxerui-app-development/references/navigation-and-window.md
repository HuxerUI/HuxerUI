# Navigation and Window

## Navigation surfaces and stack

- `NavigationBar` and `NavigationPane` are controlled destination selectors, not routers. `DrawerLayout` pairs non-empty content with `StartDrawer`/`EndDrawer` (controlled `.Open` and `.OnOpenChanged`; passing `View{}` or default `StartDrawer{}`/`EndDrawer{}` omits that panel).
- `NavigationStack(root_factory)` provides factory-based navigation. Routed navigation uses copyable, equality-comparable `Route` values, `State<NavigationPath<Route>>`, a root factory, a `Route → View` resolver, `UseNavigation<Route>()` (nearest stack), and `UseRootNavigation<Route>()` (root stack). Controller methods: `Push`, `Replace`, `Pop`, `SetPath`, `CanPop`, `Depth`. Keep route parameters in `Route`.

```cpp
auto path = UseState(NavigationPath<int>{});
return NavigationStack(
    [] { return CatalogPage(); },
    path,
    [](const int& id) { return ProductPage(id); }
);
```
- Web: include `<huxerui/web/navigation.h>` and use `BrowserNavigationStack` with a URL codec (`Decode(location)` → optional path, `Encode(path)` → same-document location; one per document).

## Window content, chrome, and lifecycle

- `WindowOptions` configures `title`, `initial_size`, optional `minimum_size` and `maximum_size` (finite positive `Size{w, h}` for framework-owned desktop windows; `minimum_size <= maximum_size`; mobile/Web viewports are host-owned), optional `initial_position` or `center_on_open` (mutually exclusive), `resizable`, `WindowContentMode` (`SafeArea` vs `EdgeToEdge`), `WindowChromeMode` (`System` vs `Custom` vs `None`), custom title-bar height, `WindowCaptionLabels`, desktop overlay flags (`transparent_background`, `always_on_top`, `activatable`, `pointer_pass_through`), and mobile `keyboard_avoidance` (`KeyboardAvoidance::Resize` vs `Overlay`).
- `SafeAreaPadding` consumes selected safe-area edges (ancestor consumption updates what descendants see). On mobile windows using `KeyboardAvoidance::Overlay`, attach `.With(AvoidKeyboard{gap})` to bottom bars or floating inputs to shift them above the keyboard without re-laying out the page; use `WindowHandle::KeyboardBounds()` (subscribes in composition) and `WindowHandle::HideKeyboard()` (dismisses keyboard without dropping focus) when custom geometry or manual dismissal is needed.
- `WindowTitleBar` consumes platform caption insets and makes non-interactive regions draggable while keeping buttons/tabs/inputs interactive; do not duplicate platform caption buttons. Use `WindowDragRegion` for extra draggable areas.
- `UseWindow()` exposes `Show`, `Hide`, `Activate` (restores minimized + requests foreground), `Minimize`, `Maximize`, `Restore`, `ToggleMaximize`, `IsFullscreen()`, `SetFullscreen(bool)` (on Web call inside a user interaction callback), `Close`, `IsOpen()` (subscribes in composition), `LifecycleState()` (subscribes), `OnLifecycleChanged()`, snapshot/rasterization (`SnapshotAsync()`, `SnapshotAsync(Rect)`, `SnapshotAsync(ViewHandle)`, `RenderViewBitmap(ViewHandle, scale)`), and runtime properties/geometry: observable `Title()`, `IsMaximized()`, `IsMinimized()`, `ClientSize()`, `Position()`, `CurrentDisplay()`, plus `SetTitle()`, `SetClientSize()`, `SetMinimumSize()`, `SetMaximumSize()`, `SetResizable()`, `SetPosition()`, `Center()`, `SetAlwaysOnTop(bool)`, and `SetPointerPassThrough(bool)`. On desktop (Windows, macOS, Linux), `UseApplication().Displays()` and `CurrentDisplay()` observe connected displays (`DisplayInfo` in top-left-origin logical coordinates); mobile and Web report empty displays / `std::nullopt`. Check `UseApplication().WindowSupport()` (`WindowCapabilities`: `resize_control`, `position_control`, `transparent_background`, `always_on_top`, `non_activating`, `pointer_pass_through`) before relying on desktop window policies (Linux GTK 4 reports `position_control = false` and returns `false` from `SetMaximumSize`/`SetPosition`/`Center`; Web supports `SetTitle()`; `SetClientSize`/`SetPosition`/`Center` return `false` when maximized, fullscreen, closed, or unsupported). Hidden and minimized windows stay open; stale handles never retarget.
- Register `UseWindow().OnShortcut(Key::S, KeyModifiers::Primary(), save)` during composition. Pass changing captures as dependencies after the handler. Return `true` to consume the key. Duplicate bindings in a window throw. Unmounting the scope removes the binding. `Primary()` selects Command on Apple hosts and Ctrl elsewhere. Web uses the reported browser platform and falls back to Ctrl. Matching requires the exact modifiers (`shift`, `control`, `alt`, `meta`).
- `OnMinimizeRequest` / `OnCloseRequest` install lifecycle-bound sync handlers (pass deps when captured values change). Return `true` to consume; `false` allows the platform action while open. Recursive same-command calls are consumed. For async close confirmation, consume now and call `Close()` after updating decision state.
- `SystemBarsAppearance` (both a Theme value and View modifier) controls system bar background and `Light`/`Dark` icon/text foreground (distinct from `ThemeBrightness`; see [theme-animation-presentation.md](theme-animation-presentation.md#system-appearance)).

## Menu bar

Declare at most one `MenuBar(menus)` per window. Top-level `MenuItem`s must be submenus; separate groups with `MenuSection{}`. Place below the system title bar or inside `WindowTitleBar` on Windows/Linux.

On macOS, `MenuBar(menus)` publishes to the system menu bar and returns an empty `View` (apply `Theme` to a non-empty container such as `WindowTitleBar`). Put app menus in macOS-only `AppOptions::menu_bar` (`MenuRole::Application` stays visible; other groups show when no window menu is active). `MenuItem::Shortcut()` runs after focused controls; duplicate bindings with active menu items or `OnShortcut()` are errors; macOS system menus require an AppKit key equivalent.

## Multiple windows

On HarmonyOS and iOS/iPadOS, check `ApplicationHandle::CanOpenWindow()` before calling `co_await application.OpenWindowAsync(factory, options)` for a child window or an additional scene. Android and Web remain single-attachment host-owned.

On desktop, check `ApplicationHandle::SupportsMultipleWindows()` before opening a window synchronously.

```cpp
auto application = UseApplication();
return Button("New window")
    .With(Enabled(application.SupportsMultipleWindows()))
    .OnClick([application] {
      application.OpenWindow([] { return MaterialTheme { Text("New window") }; },
                             {.title = "New window", .initial_size = {640.0F, 480.0F}});
    });
```

- Call `OpenWindow(ViewFactory, WindowOptions)` on the app thread outside composition and hooks. Windows share app services and `State`, but get fresh root `Environment`s, independent composition lifetimes, and their own window hooks (local Theme/Locale do not transfer). Discarding the returned handle leaves the window open.
- Throws `std::invalid_argument` (bad options), `std::logic_error` (wrong thread/lifetime), or `std::runtime_error` (unsupported/native failure).
- `AppOptions::quit_on_last_window_closed` defaults to `true` for framework-owned desktop windows (hidden windows still count). Set `false` and call `ApplicationHandle::Quit()` when the app must stay alive windowless. Closing a window cancels its composition tasks and presentation services; app tasks continue until shutdown.

## Activation

- Read optional `UseApplication().StartupActivation()` once for cold-start input (`LaunchActivation`, `UrlActivation` with validated `Uri`, `FileActivation` with `FileReference`s, `NotificationActivation` with ID + data). Register the single subsequent handler via `ApplicationContext::OnActivation()` in `AppOptions::application_hooks` (FIFO on app thread, survives UI retirement, does not replay startup, has no implicit window). Validate external routes and authorization before acting. For notification details see [local-notifications.md](local-notifications.md).
- Single-instance desktop apps: set `AppOptions::single_instance = true` (`false` by default). Secondary launches on Windows, Linux, and macOS forward validated `LaunchActivation`, `UrlActivation`, or `FileActivation` to the primary's `ApplicationContext::OnActivation()` and exit `0`; call `WindowHandle::Activate()` (or reopen a window) in `OnActivation()` because the framework never forces window focus. On macOS, Dock reopen with no visible windows also delivers `LaunchActivation`. Android, iOS, and Web ignore `single_instance`.
- Windows custom URL schemes: call `windows::RegisterUrlScheme(scheme, display_name)` (`<huxerui/system.h>`) before `RunApplication()` (bare ASCII scheme: letter followed by `[A-Za-z0-9+-.]`, 2–255 chars, no `:`; HKCU current exe, works on Win7 compat, persists after exit). Call `windows::UnregisterUrlScheme(scheme)` only on uninstall/relocation. Conflicts with another exe or machine-wide registration are rejected.

## System tray

`UseApplication().SystemTray()` provides the app-level tray handle. Check `IsAvailable()` before hiding the last visible window (false on unsupported hosts or unavailable Linux tray hosts).

- Install once in an `ApplicationHook`: `Show(icon, options)` (`SystemTrayOptions` reuses `MenuEntry`, `MenuItem`, `MenuSection`; icons must resolve to raster `ImageAsset`), `Hide()`, and `OnActivate(handler)` (single nonempty handler, rejects duplicates, survives window close, no implicit `UseWindow()`—capture a `WindowHandle` or controller).
- For minimize-to-tray, combine tray + `OnMinimizeRequest`/`OnCloseRequest` and return `false` when `!IsAvailable()`.

## Global shortcuts

`UseApplication().GlobalShortcuts()` provides app-level OS-sanctioned desktop global shortcuts (`<huxerui/system.h>`, `<huxerui/event.h>`), independent of window focus or mounted `UiWindow` lifetimes.

- Check `Capabilities()` (`available`, `system_managed_bindings`). Android, iOS, and Web report `{false, false}` and resolve `SetShortcutsAsync()` with `GlobalShortcutStatus::Unavailable` without throwing.
- Register the single non-repeating activation handler once via `OnActivated(handler)` (normally in an `ApplicationHook`; rejects empty or duplicate handlers; capture services or `WindowHandle` instead of calling `UseWindow()`).
- Declare the full shortcut set via `co_await SetShortcutsAsync(std::vector<GlobalShortcut>)` (unique UTF-8 `identifier`, non-empty `description`, optional `KeyCombination preferred_trigger` with a valid non-modifier `Key`) and inspect per-item `GlobalShortcutBinding` status (`Bound`, `Unbound`, `Conflict`, `Unsupported`, `Denied`, `Unavailable`, `Failed`). Call `co_await ClearAsync()` to unregister all bindings; `Runtime` retirement unregisters automatically.
- Read `Bindings()` during composition to subscribe to binding updates from `SetShortcutsAsync()`, `ClearAsync()`, and external system-managed changes (such as Linux Wayland XDG `GlobalShortcuts` portal). Use `WindowHandle::OnShortcut()` for in-window focused shortcuts instead.
