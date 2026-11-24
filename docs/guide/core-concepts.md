# Core Concepts

## Views and components

A component is an ordinary C++ function returning `View`. `View` is a lightweight copy-on-write description of the desired UI—persistent state lives in the mounted runtime tree—so pass and return `View` by value without extra moves.

```cpp
View AccountActions() {
  return Row {
    Button("Cancel"),
    Button("Save"),
  }.With(Spacing(8.0F));
}
```

Containers declare children in braces, and fluent methods attach generic modifiers (`.With(...)`), typed events (`.On<EventKey>(...)`), parent-child layout metadata (`.LayoutValue<Key>(...)`), and stable identity (`.Key(...)`). These methods are rvalue-qualified, which matches newly constructed temporaries automatically; use `std::move` only when calling them on a named `View` variable.

## Composition and state

The application root owns an implicit composition scope. Mark any reusable function `[[huxerui::composable]]` when it directly calls composition-bound `UseXxx()` hooks; place the attribute only on the function definition in a codegen-processed source (or module) unit, keeping header and forward declarations plain (`View Counter();`):

```cpp
[[huxerui::composable]]
View Counter() {
  auto count = UseState(0);

  return Column {
    Text::Format("Count: {}", count),
    Button("Increment").OnClick([count] {
      count += 1;
    }),
  };
}
```

`UseState` returns a copyable `State<T>` handle. Both `UseState(index)` and `UseState<std::size_t>(index)` can copy an initial value from a variable. Pass an rvalue to transfer a move-only value. Reading it during composition subscribes the current scope, and writing updates the value and schedules recomposition for subscribed scopes on a later frame. Update `State` directly inside UI event callbacks (wrapping plain assignments in `TaskScope::Launch()`, `TaskScope::Post()`, or `Delay(0)` adds unnecessary dispatch overhead). State identity is keyed by current scope, source location, and call occurrence, so dynamic stateful content needs stable scopes or keys.

If an exception escapes composition of the root, a component, a layer, or a virtual item, built-in hosts replace only the affected window with an error page while other windows continue running (reopening the window starts fresh). `AppOptions::show_composition_error_details` controls whether exception details appear in the UI (on in debug, off in release; diagnostics are always logged, and state-slot type mismatches include file, line, column, and occurrence).

## Identity and keys

Unkeyed siblings reconcile by position. Attach a stable key (unique among siblings under the same parent, never a mutable index) to dynamic or reorderable items:

```cpp
return Column {
  ForEach(records, [](const Record& record) {
    return RecordRow(record).Key(record.id);
  }),
};
```

For a `std::vector<Record> initial_records`, initialize the list with `auto records = UseStateList(initial_records)`. Calling `records.Move(records.Size() - 1, 0)` on a nonempty list brings the last record to the front. A keyed composable row keeps its local `UseState` values with the record through the move. Removing the row ends that lifetime.

## Controlled values

Application-owned values—text, selection, checked state, progress, and declarative visibility—are controlled: components emit requested changes and your state supplies the next value, while mounted framework state owns transient hover, press, animation, momentum, caret, and IME bookkeeping.

```cpp
[[huxerui::composable]]
View ToggleSetting() {
  auto enabled = UseState(false);

  return Switch(enabled).OnChanged([enabled](bool value) {
    enabled = value;
  });
}
```

## Events

Built-in controls provide typed convenience methods (`OnClick`, `OnChanged`, `OnSubmitted`) backed by typed event keys. Define custom events by inheriting from `Event<Signature>` and emitting them through `UseEvents()`:

```cpp
struct Submitted : Event<void(std::string)> {};

[[huxerui::composable]]
View SearchButton() {
  auto events = UseEvents();
  return Button("Search").OnClick([events] {
    events.Emit<Submitted>("query");
  });
}
```

Parents attach handlers with `.On<Submitted>(...)`. Non-void events return `std::optional<ReturnType>` for synchronous decisions (empty when no handler returns a decision, letting the emitter apply its fallback):

```cpp
enum class NavigationDecision {
  Allow,
  Cancel,
};

struct NavigationRequested : Event<NavigationDecision(const NavigationRequest&)> {};
```

## Modifiers and component configuration

Property modifiers apply left to right without creating wrapper nodes. Pass required data to constructors, use typed fluent methods for component-specific options, and use `.With(...)` for reusable node modifiers:

```cpp
return Text("Profile").With(
    Padding(12.0F),
    Background(Color::White()),
    CornerRadius(8.0F)
);
```

## Environment and Theme

`ProvideEnvironment` propagates typed values down the mounted tree, and `UseEnvironment<T>()` reads the closest ancestor value while subscribing the current scope:

```cpp
struct ContentScale {
  float value = 1.0F;

  static ContentScale Default() { return {}; }
  bool operator==(const ContentScale&) const = default;
};

View Content() {
  return ProvideEnvironment(ContentScale{2.0F}, ScaledContent());
}
```

`Theme` is the visual specialization of `Environment`; nested themes override only their subtree and invalidate only scopes and presentation that read changed values.

## Lifecycle and tasks

`Lifecycle(setup, deps...)` binds setup and cleanup to a mounted scope, running cleanup before reinstalling whenever dependencies change:

```cpp
[[huxerui::composable]]
View UserSession(UserId user_id) {
  Lifecycle([user_id] {
    StartSubscription(user_id);
    return [user_id] {
      StopSubscription(user_id);
    };
  }, user_id);

  return UserContent();
}
```

`Task<T>` models async coroutines, and `UseTaskScope()` owns tasks tied to the current scope: tasks cancel when the scope unmounts or is replaced, and continuations resume on the Runtime thread. Keep in mind that retained inactive pages keep their scopes and tasks alive, so pause nonessential polling when hidden.

- `RunWorker(fn, args...)` runs blocking work on HuxerUI's bounded worker pool and resumes on the Runtime thread (never touch `State`, composition, `View`, or UI-affine objects on workers). For dedicated pools or external schedulers, use `WorkerExecutor::ThreadPool(n)` or `WorkerExecutor::FromSubmitter()`; use `WorkerSequence::Run()` for serialized worker operations with `std::stop_token`.
- `AwaitCallback<T>(start)` bridges a callback API to a lazy `Task<T>` without a worker thread. `start` runs once on the Task's thread, receives a thread-safe `CallbackCompletion<T>` (`Complete(...)` / `Fail(...)`, first call wins), and returns a non-throwing cancellation callback; adapters must settle live waits if their host closes. See [Structured concurrency primitives](../design/tasks.md#structured-concurrency-primitives).
- `TaskScope::Post()` safely enqueues a `void` callback onto the Runtime thread from an external thread, discarding pending posts when the scope closes.

None of these primitives request OS background execution. For background scheduling or platform continuation, declare tasks in `AppOptions::system_tasks`; see [System Tasks](system-tasks.md).

## Application state

`Application` configures process-wide startup with `AppOptions::application_hooks` and per-window setup with `AppOptions::window_hooks`:

```cpp
const Application application{
    App,
    {
        .application_hooks = {InstallApplicationServices, RegisterPlatformFactories},
        .window_hooks = {InstallWindowServices, InstallLayers},
    },
};
```

`ApplicationHook` callbacks receive a borrowed `ApplicationContext` on the application thread in declaration order; after all succeed, services and factories freeze before queued work or windows start. `WindowHook` callbacks receive a borrowed `WindowContext` once per `UiWindow` before its first composition. Empty hook entries throw `std::invalid_argument`, hook failures roll back already installed services for that scope, and neither context may be retained past its callback.

`UseApplication()` exposes lifecycle state, cold-start and runtime activations (`LaunchActivation`, `UrlActivation::url` as a validated `Uri` from `<huxerui/data.h>`, `FileActivation` carrying `FileReference` capabilities, and `NotificationActivation` carrying stable notification IDs and optional data), permissions, local notifications, desktop system tray, and `Quit()`. Set `AppOptions::single_instance = true` for desktop apps that should keep one running process per user session and forward secondary launches to `ApplicationContext::OnActivation()` (call `WindowHandle::Activate()` there to focus or restore your window; Android, iOS, and Web ignore the flag).

### Permissions and local notifications

Permission and notification APIs live in `<huxerui/system.h>`. Query or request OS permissions (location, notifications, contacts, calendar, media library, Bluetooth, camera, microphone) from a task and update `State` directly:

```cpp
tasks.Launch([=]() -> Task<void> {
  camera_status = co_await application.RequestPermissionAsync(Permission::Camera);
});
```

App packages own required manifest declarations, privacy descriptions, and entitlements. `OpenPermissionSettingsAsync(permission)` opens app settings (or `PermissionSettingsTarget::System` for system-wide pages); re-query when the app returns to foreground, and handle `PermissionStatus::Limited` where partial access works.

`application.LocalNotifications()` provides capability queries, authorization (`Granted` and `Provisional` allow submission), immediate display, durable one-shot scheduling, and idempotent cancellation by stable ID. `LocalNotification::data` carries a resource-free `PlatformPayload` (up to 64 KiB HUXP; rejects `ExternalTexture`, `FileReference`, and `BufferReference`) returned in `NotificationActivation::data`—treat it as untrusted routing input. Set `LocalNotification::presentation` to `TemplateNotificationPresentation{.identifier = "..."}` only when `capabilities.can_use_templates` is true and the native shell defines that identifier (Windows uses `LocalNotificationTemplateProvider` XML, Android API 24+ uses `RemoteViews`, iOS uses Notification Content Extension categories, macOS returns `Unavailable`; unknown templates return `Unavailable` without fallback). Windows requires [notification identity registration](packaging.md#windows-notification-registration), and Linux/Web report unavailable capabilities. See [Application Permissions](../design/permissions.md) and [Local Notifications](../design/local-notifications.md).

### System tray and window controls

On desktop, `application.SystemTray()` manages one tray item using `MenuItem`, `MenuEntry`, and `MenuSection` (with raster `ImageAsset` icons). Register the primary click handler once via `SystemTrayHandle::OnActivate(handler)` in an `ApplicationHook` on the app thread; capture a specific `WindowHandle` or service instead of calling `UseWindow()` inside it. Combine with `UseWindow()` visibility, minimize, and close handlers to implement minimize-to-tray behavior cleanly.

For system-wide desktop shortcuts that work even when the app is unfocused or minimized to the tray, use `application.GlobalShortcuts()` (`<huxerui/system.h>`). Install the single activation handler via `OnActivated()`, declare the full desired set declaratively via `co_await SetShortcutsAsync(...)` (using `GlobalShortcut` and `KeyCombination`), inspect per-item `GlobalShortcutStatus` results (`Bound`, `Unbound`, `Conflict`, `Unsupported`, `Denied`, `Unavailable`, `Failed`), observe `Bindings()` during composition for UI display or Wayland portal updates, and call `ClearAsync()` when removing all bindings. Desktop platforms use OS-sanctioned mechanisms (Windows `RegisterHotKey`, macOS Carbon `RegisterEventHotKey` without Accessibility permissions, Linux XDG `GlobalShortcuts` portal with X11 `XGrabKey` fallback); Android, iOS, and Web report unavailable capabilities cleanly without throwing.

## Multiple windows

One Runtime drives all windows on the application UI thread. Check `SupportsMultipleWindows()` and open additional desktop windows with `OpenWindow(content, options)`:

```cpp
auto application = UseApplication();
auto model = UseService<DocumentModel>();
return Button("New window").OnClick([application, model] {
  application.OpenWindow([model] { return DocumentView(model); }, {
      .title = "Document",
      .initial_size = {800.0F, 600.0F},
  });
}).With(Enabled(application.SupportsMultipleWindows()));
```

`WindowHandle` is non-owning (discarding it keeps the window open) and never rebinds to a later window. `IsOpen()` is observable during composition (hidden and minimized windows count as open). `Close()` invokes `OnCloseRequest()`, where returning `true` consumes the request; minimize and close handlers may invoke each other, recursive calls to the same command are ignored, and closing suppresses any pending native minimize/close.

Each window has its own root scope, local `UseState`, `Environment`, `WindowOptions`, resource configuration, services, layers, focus, and frame scheduling, while application services and app-owned `State` are shared across all windows (updating shared `State` invalidates subscribed scopes in every live window). Pass data and options into the new window's content factory—neither `WindowOptions` nor the opener's `Environment` is inherited.

- **Platform support**: Windows, macOS, and Linux support `OpenWindow()` (must be called on the app thread outside composition/hooks; throws `std::invalid_argument` for invalid arguments, `std::logic_error` for wrong thread/timing, `std::runtime_error` for native failure). On iOS/iPadOS, set `UIApplicationSupportsMultipleScenes` to `true` in `App/Info.plist`, check `CanOpenWindow()`, and `co_await OpenWindowAsync(content, options)` (UIKit may temporarily disconnect scenes while `IsOpen()` stays true, so store document state at the application level).
- **HarmonyOS**: Query `CanOpenWindow()` once the main window is attached in the foreground and await `OpenWindowAsync(content, options)`. The system creates a child of the main window and constrains its preferred initial size. The Task returns after attachment and presentation. `Show()`, `Hide()`, `Activate()`, and `Close()` operate on the child, and closing the main window closes its children. Canceling an open request destroys any window the system creates for it later.
- **Runtime geometry and displays**: `WindowOptions` supports optional `maximum_size`, `initial_position`, and `center_on_open` (`initial_position` and `center_on_open` are mutually exclusive; `minimum_size` cannot exceed `maximum_size`). At runtime, `WindowHandle` exposes composition-observable `Title()`, `IsMaximized()`, `IsMinimized()`, `ClientSize()`, `Position()`, and `CurrentDisplay()`, together with `SetTitle()`, `SetClientSize()`, `SetMinimumSize()`, `SetMaximumSize()`, `SetResizable()`, `SetPosition()`, and `Center()`. On desktop (Windows, macOS, and Linux), `ApplicationHandle::Displays()` and `WindowHandle::CurrentDisplay()` observe connected displays (`DisplayInfo` with top-left-origin logical `bounds`, `work_area`, `scale_factor`, and `is_primary`); mobile and Web report empty displays and `std::nullopt`. Check `application.WindowSupport()` for `resize_control` and `position_control`: Windows and macOS support both; Linux GTK 4 supports `resize_control` (`SetTitle`, `SetClientSize`, `SetMinimumSize`, `SetResizable`) while reporting `position_control = false` and returning `false` from `SetMaximumSize`, `SetPosition`, and `Center`; Web updates `document.title` via `SetTitle`; geometry mutations return `false` while maximized, fullscreen, closed, or unsupported.
- **Fullscreen and shortcuts**: `window.SetFullscreen(bool)` and observable `window.IsFullscreen()` manage fullscreen (Web requires a user-gesture callback; Android/iOS ignore fullscreen; on Windows, `Maximize()`/`Restore()`/`ToggleMaximize()` do nothing during fullscreen). Register window shortcuts with `window.OnShortcut(key, modifiers, handler, deps...)`. `KeyModifiers::Primary()` selects Command on Apple platforms and Ctrl elsewhere, including in a browser. Matching requires the exact modifiers. Duplicate active bindings in one window are an error. Focused controls run first, and returning `true` consumes the key. Unhandled F11 toggles fullscreen on Windows and Linux unless overridden.
- **Shutdown policy**: Closing the last framework-owned desktop window exits by default. Set `AppOptions::quit_on_last_window_closed = false` to stay alive for tray or activation callbacks. `ApplicationHandle::Quit()` exits immediately without running per-window close handlers.

See [examples/multi_window/main.cpp](../../examples/multi_window/main.cpp) for dragging tabs across windows via shared application state.

### Platform window access

Use the platform header getters on the window's application thread when native APIs need the underlying host object (returning an empty handle or `emscripten::val::null()` when unavailable, such as a disconnected iOS scene):

| Header | Function | Result |
| --- | --- | --- |
| `<huxerui/windows/platform_registry.h>` | `windows::GetPlatformWindow` | Borrowed `HWND` |
| `<huxerui/macos/platform_registry.h>` | `macos::GetPlatformWindow` | Borrowed `NSWindow*` |
| `<huxerui/linux/platform_registry.h>` | `linux::GetPlatformWindow` | Borrowed `GtkWindow*` |
| `<huxerui/ios/platform_registry.h>` | `ios::GetPlatformWindow` | Borrowed `UIWindow*` |
| `<huxerui/android/jni.h>` | `android::GetWindowView` | `LocalRef<jobject>` (`HuxerUIView`) |
| `<huxerui/web/platform_registry.h>` | `web::GetWindowRootElement` | `emscripten::val` root element |

Retain `WindowHandle` (not the native handle) across deferred work and re-query when needed; release Android local refs within their JNI frame and Web refs on the browser main thread.

### Desktop floating windows

Use `WindowChromeMode::None` for borderless windows, `WindowDragRegion{}` to mark draggable areas (interactive children still handle input), and `WindowOptions::resizable = false` to lock size. Query `application.WindowSupport()` for `transparent_background`, `always_on_top`, `non_activating` (`activatable = false`; `Activate()` shows it), `pointer_pass_through`, `resize_control`, and `position_control`, and toggle `window.SetAlwaysOnTop(bool)` / `window.SetPointerPassThrough(bool)` at runtime (enabling pass-through cancels active pointer input, so keep a control in another window to turn it off). Windows and macOS support all six capabilities; Linux queries display support for transparency and pass-through, supports `resize_control`, and reports false for `always_on_top`, `non_activating`, and `position_control`. See [examples/desktop_lyrics/main.cpp](../../examples/desktop_lyrics/main.cpp).

## Offscreen rendering and snapshots

Use `Bitmap::Render()` to draw once on a transparent background. The same painter works with `Canvas` on screen.

```cpp
const CanvasPainter badge = [](PaintContext& paint, Size size) {
  paint.DrawCircle({size.width / 2, size.height / 2}, 12.0F, Color::Rgb(33, 111, 219));
};
auto image = Bitmap::Render({32, 32}, 2.0F, badge);
```

The painter receives 32 × 32 logical units and the result contains 64 × 64 pixels on success. Omit the scale for one pixel per logical unit. The callback runs synchronously and HuxerUI calls `Finish()` for you. Check `image.Succeeded()` before using the bitmap.

To reuse recorded commands at several scales, record a `Drawing` with `PaintContext`, call `Finish()`, then call `drawing.RenderBitmap(size, scale)` for each output. Use `TextMeasurer::Create()` to prepare text layouts when needed. Both rendering paths require the application thread on Android and Web.

Render a component into a bitmap without opening a native window using `CreateOffscreenSession()`:

```cpp
auto image = application.CreateOffscreenSession([] { return Text("Preview"); }, {320.0F, 200.0F}).RenderBitmap(2.0F);
```

Retain the `OffscreenSession` for interactive previews: attach `SetFrameCallback()`, feed logical viewport events via `SendPointerEvent()`, `SendScrollInput()`, `SendTransformInput()`, and `SendKeyEvent()`, and read frames synchronously with `WithFrame()`. For offscreen IME, attach a `PlatformTextInput` via `SetPlatformTextInput()` on the application thread and interact through `SendTextInputCommands()` and `QueryTextInputContext()` (pass `nullptr` to detach).

For live windows, `window.RenderViewBitmap(view, scale)` renders a mounted subtree onto transparency, while `window.SnapshotAsync()` captures the latest committed client frame (optionally cropped to a rect or view bounds, returning `SnapshotError` if unavailable). See [Offscreen rendering and snapshots](../design/rendering.md#offscreen-rendering-snapshots-and-remote-sessions).

## Runtime model

Each `UiWindow` owns composition, reconciliation, layout, interaction, scrolling, animation, semantics, and render-scene generation; its `Runtime` owns application services, event dispatch, and timers; platform adapters bridge lifecycle, scheduling, input, text, accessibility, and rendering:

```text
component declarations
  -> composition and ViewSpec compilation
  -> reconciliation and MountedNode state
  -> layout, interaction, animation, and semantics
  -> immutable frame commit
  -> platform renderer and, where supported, accessibility bridge
```

See [Architecture](../design/architecture.md) for internal ownership and invariants.
