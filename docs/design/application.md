# Application Activation and Lifecycle

The application shell, `Runtime`, and `ApplicationHandle` define the boundary for startup activation, subsequent external activation, current application lifecycle state, clipboard access, and standard directories. Public declarations live in [app.h](../../include/huxerui/app.h), [system.h](../../include/huxerui/system.h), and [transfer.h](../../include/huxerui/transfer.h); shared implementation lives in `src/application/application.cpp`, `src/application/application_internal.h`, `src/application/application_runtime.cpp`, and `src/application/transfer.cpp`.

## Activation model

`ApplicationActivation` is a closed `std::variant` over four platform-neutral values:

- `LaunchActivation`: an ordinary launch with no external payload.
- `UrlActivation`: a validated immutable `Uri` whose syntax and serialization belong to [Files and URIs](files.md).
- `FileActivation`: a non-empty `std::vector<FileReference>` of platform-granted file capabilities; platform grants are never projected into assumed local paths.
- `NotificationActivation`: the validated stable application identifier and resource-free `PlatformPayload` snapshot of a local notification that received primary interaction; see [Local Notifications](local-notifications.md). Applications treat notification data as potentially stale or externally supplied and validate business fields and authorization independently.

Runtime validates, queues, schedules, and delivers activations. It never parses routes, opens documents, selects windows, or inspects `NavigationStack`. Application code maps `ApplicationActivation` into domain policy and updates an application-owned `NavigationPath`, which is the single source of truth for route history. `FileReference` may be held by a document service while importing, while URL-backed or restorable routes store stable document identifiers. Browser address-bar URL changes bind directly to `BrowserNavigationStack`.

## ApplicationHandle and hooks

Runtime installs its internal application service before executing `AppOptions::application_hooks`. Hooks receive `ApplicationContext` to register application-lifetime handlers (`OnActivation()` and `OnLifecycleChanged()`) before queued work or any `UiWindow` initializes. Components and application-thread callbacks obtain `ApplicationHandle` via `UseApplication()`.

The application API separates four timing contracts:

- `StartupActivation()`: immutable for the Runtime lifetime, validated before the first root composition, and defaulting to `LaunchActivation` when a host supplies no other value.
- `ApplicationContext::OnActivation()`: installs at most one application-lifetime handler per Runtime (an empty handler or second registration is rejected). It receives only post-construction activations and never replays the startup value, and delivery does not require a mounted `UiWindow`.
- `LifecycleState()`: returns the current observable `ApplicationLifecycleState` (`Active`, `Inactive`, or `Background`). Reading it during composition subscribes only the current scope; rapid updates may coalesce before recomposition.
- `OnLifecycleChanged()`: supports multiple observers and delivers every distinct state transition in FIFO order on the application thread, even without a mounted window or while backgrounded. The `ApplicationContext` overload lives until Runtime shutdown; the `ApplicationHandle` overload binds to `Lifecycle()` and disconnects on unmount or dependency change. Each transition snapshots currently connected observers, disconnecting drops undelivered transitions, late observers see only future transitions, and `LifecycleState()` may already reflect a newer state when a callback runs.

`ApplicationHandle` also exposes per-Runtime capabilities that share application lifetime:

- `Clipboard()` returns the Runtime's shared `Clipboard` without requiring an active composition once obtained. Disconnecting the application service invalidates captured instances before platform Runtime teardown; platform integration uses `PlatformClipboard`.
- `Directories()` returns the `AppDirectories` initialized by the platform Runtime and registered with deletion safeguards; hosts without the capability throw `std::logic_error`. Retained directory handles and copied `File` values stay usable after Runtime destruction because they represent paths rather than live platform access. `CurrentDirectory()` queries the process working directory on each call, including outside composition and after Runtime destruction.
- `SystemTray()` and `Quit()` expose desktop tray presentation and orderly application termination; see [Windowing](windowing.md).
- `GlobalShortcuts()` returns `GlobalShortcutHandle` for OS-sanctioned desktop global shortcuts (`RegisterHotKey` on Windows including Win7 compat, Carbon `RegisterEventHotKey` on macOS, `org.freedesktop.portal.GlobalShortcuts` with X11 `XGrabKey` fallback on Linux; `Unavailable` on Android, iOS, and Web). Operations serialize in submission order on the application thread, `Bindings()` is observable during composition, `OnActivated()` installs one non-repeating application-lifetime handler independently of mounted windows, and `Runtime::Retire()` unregisters all shortcuts automatically.

## Startup and subsequent delivery

Platform shells normalize startup input before constructing Runtime, install the application service, run `application_hooks`, compose the application root (where `StartupActivation()` is already readable), and commit the first frame. When a native OS exposes launch-causing input only through a post-launch delegate callback (such as iOS and macOS User Notifications), the shell queues it for subsequent delivery after Runtime construction instead of mutating `StartupActivation()`.

Subsequent activations enter the application service queue on the application thread through `Runtime::HandleApplicationActivation()` or the equivalent internal submission with a native activation token. The queue buffers values until a handler connects, at which point dispatch is scheduled if work is pending. Each dispatch turn snapshots the queue length at entry and delivers items in FIFO order; any activation submitted by a handler defers to a later turn, preventing recursive delivery and starvation. Consecutive equal activations are not deduplicated.

Each `Runtime` defines the application-service and delivery boundary, while each attached `UiWindow` owns its own composition. The platform shell selects the target `Runtime` for external activations; embedded platform views never consume an enclosing shell's activation implicitly and rely on their owner to forward input.

## Lifecycle states

`ApplicationLifecycleState` models `Active`, `Inactive`, and `Background`; startup belongs to `StartupActivation()`, and suspension or termination callbacks cannot be delivered reliably across platforms. `Runtime::UpdateApplicationLifecycleState()` validates input, ignores equal values, stores the latest distinct state, and invalidates subscribed scopes. Window focus, minimization, and chrome state belong to `UseWindow()` in [Windowing](windowing.md).

| Platform | Active | Inactive | Background |
| --- | --- | --- | --- |
| Windows | Active restored window | Deactivated window | Minimized window |
| Android | Activity resumed | Activity paused or foreground transition | Activity stopped (embedded owners update `HuxerUIView`) |
| iOS | Any connected `UIWindowScene` active | Any foreground scene present | All scenes backgrounded |
| macOS | Application active | Application inactive | Application hidden |
| Linux | Top-level GTK window focused | Top-level GTK window unfocused | Minimized or unmapped |
| Web | Visible focused document | Visible unfocused document | Hidden document |

## Platform activation mappings

### Windows

Before Runtime construction, the shell inspects process arguments: no payload yields `LaunchActivation`; a single valid RFC 3986 URI with a non-drive scheme yields `UrlActivation`; one or more existing regular files yield `FileActivation` backed by Windows `FileReference` capabilities; unknown flags, directories, missing files, or mixed arguments fall back to `LaunchActivation`.

For an external URL or file launch, a new process looks for a window owned by the same executable path. If found, it resolves relative file arguments against its own working directory, grants foreground permission with `AllowSetForegroundWindow()`, forwards the UTF-16 arguments via a bounded `WM_COPYDATA` message, and exits. The receiver validates and resolves fresh URL or `FileReference` values and submits them through `Runtime::HandleApplicationActivation()`. When `AppOptions::single_instance` is `false` (default), ordinary launches never forward so multiple instances can coexist. When `AppOptions::single_instance` is `true`, the primary instance holds a per-session named mutex derived from the executable identity until Runtime teardown completes; secondary launches—including ordinary launches without arguments—forward their activation (ordinary launches deliver `LaunchActivation`) over `WM_COPYDATA` and exit `0`, retrying both lock acquisition and forwarding for a bounded window so launches during primary shutdown smoothly promote to primary. The framework never forces window selection or calls `WindowHandle::Activate()` automatically; applications decide how to restore or focus windows in `ApplicationContext::OnActivation()`.

URL protocol registration uses `windows::RegisterUrlScheme()` and `windows::UnregisterUrlScheme()` in [system.h](../../include/huxerui/system.h) before `RunApplication()`. Registration writes current-user registry keys for the running executable, quotes the path, notifies the Shell, and works on the Windows 7 compatibility backend without COM/WinRT or notification identity. The same executable may re-register, but keys owned by another executable, non-protocol classes, machine-wide keys, and user default-app choices are never overwritten. Unregistration checks cooperative ownership before removing keys; this is not a security boundary against same-user processes. File associations and machine-wide packaging belong to the application installer.

### Android

`HuxerUIActivity` normalizes its startup `Intent` before attaching `HuxerUIView` and submits later `onNewIntent()` values to that View's Runtime; Activity launch modes such as `singleTop` are application policy. Embedded hosts pass startup input via `HuxerUIView.setStartupApplicationIntent()` before attachment and forward later values via `dispatchApplicationIntent()` on the UI thread (pre-attachment values buffer at the platform boundary until Runtime exists).

Only `ACTION_VIEW` and `ACTION_EDIT` Intents with a data URI are accepted: `content://` and `file://` become single-element `FileActivation` values, while other schemes become `UrlActivation`. Main-launch, share, malformed, and unsupported Intents become `LaunchActivation` on cold start or are ignored later. `FileReference` retains the provider URI, resolves display name, optional size, MIME type, and write capability at the boundary, and routes I/O through `ContentResolver`. Temporary read/write grants follow the Activity and Android task lifetime and are neither persisted nor widened; unusable grants surface as `IoError`.

A HuxerUI local-notification Intent carries a HuxerUI-namespaced action, a package-scoped identifier URI, and the matching stable identifier; all three must agree. New Activities receive it as `StartupActivation()`, `onNewIntent()` delivers it to `OnActivation()`, and the `PendingIntent` requests `singleTop` when the launch Activity is already on top. Shape validation does not authenticate the caller of an exported Activity, so applications still enforce normal authorization.

### macOS

The AppKit shell installs its application and User Notifications delegates before `finishLaunching`. `application:openURLs:` input received during launch normalizes before Runtime construction: the first entry becomes `StartupActivation()` and any subsequent entries enter the post-construction activation queue. Later calls submit directly to the current Runtime. Consecutive file URLs group into one `FileActivation` backed by security-scoped `FileReference` values, while non-file URLs stay separate `UrlActivation` entries in native order. Any invalid item, directory, or capability conversion failure rejects the entire batch with no partial submission.

Clicking the Dock or Finder icon when no windows are visible triggers `applicationShouldHandleReopen:hasVisibleWindows:`, which delivers `LaunchActivation` to `ApplicationContext::OnActivation()` so windowless apps can reopen or show a window (when visible windows already exist, AppKit brings them forward without emitting a redundant `LaunchActivation`). When `AppOptions::single_instance` is `true`, the AppKit shell also enforces single-instance ownership across terminal or `open -n` launches using a per-user `flock` lock file and `AF_UNIX` socket keyed by bundle identifier (falling back to executable path), forwarding normalized URL/file/launch activations to the primary process via GCD on the main queue and exiting `0`.

Only primary interactions with HuxerUI-created local notifications become `NotificationActivation`; even when received before Runtime construction, they queue as subsequent-only activations so warm and cold notification taps both arrive through `ApplicationContext::OnActivation()`. Custom URL schemes and document types are declared in the application bundle's `Info.plist`.

### iOS

The UIKit shell initializes one `Runtime` from its application delegate using a scene manifest. Each connected `UIWindowScene` creates an independent `UIWindow` and `IosUiWindow` with its own geometry, input, rendering, window hooks, and presentation; an initially windowless or disconnected application keeps its application services alive. Programmatically requested sessions carry a private request ID in `NSUserActivity` so Runtime completes the creation `Task` once the attachment initializes. Temporary disconnection tears down only the UI attachment while keeping the factory, options, and observable `WindowService` handle intact for reconnection; discarding a session permanently closes the handle, and a fresh process uses the default application root for restored sessions.

Platform window getters borrow the current `UIWindow` from the original `WindowService` on the application thread without subscribing to observable session state. UIKit withdraws the `UIWindow` before closing its presentation coordinator, whose failure callbacks may run synchronously.

Both scene-connection URL options and later scene-delegate URL opens submit through the subsequent activation queue and preserve `openInPlace`, treating repeated opens of the same URL as distinct activations. In-place file URLs become security-scoped `FileReference` values; when UIKit requires copying, the adapter creates a private read-only temporary snapshot (`CanWrite() == false`) before the callback returns and deletes its private directory when the last shared `FileReference` state releases. User Notifications delegate responses (installed in `willFinishLaunchingWithOptions`) and scene-connection notification responses deliver primary HuxerUI interactions once via `OnActivation()`, while `StartupActivation()` stays `LaunchActivation` (foreground start) or empty (background-only start). Applications declare URL schemes, document types, and entitlements in their Xcode project.

### Linux

Before Runtime construction, the GTK shell parses process arguments from `/proc/self/cmdline` using the same conservative mapping as Windows: a single non-`file` URI becomes `UrlActivation`, one or more existing regular files (or `file://` URIs) become `FileActivation` backed by Linux `FileReference` values, and empty or unrecognized arguments become `LaunchActivation`.

When `AppOptions::single_instance` is `true`, the primary process acquires an exclusive per-user `flock` lock file and binds a `0600` `AF_UNIX` socket under `$XDG_RUNTIME_DIR` (falling back to `/tmp` when absent or too long for `sun_path`), keyed by `$APPIMAGE` when present and otherwise the resolved executable path. Secondary launches normalize relative file arguments against their working directory, forward bounded length-prefixed UTF-8 frames over the socket (retrying both lock acquisition and forwarding during primary exit), and exit `0`; the primary watches the listening descriptor on the GLib main loop and queues each validated `LaunchActivation`, `UrlActivation`, or `FileActivation` for application delivery.

The Linux shell reads `XDG_ACTIVATION_TOKEN` without opening a display or consuming GTK’s startup state. If GDK already removed it before `main()`, the shell checks the initial environment in `/proc/self/environ`. The high bit of the argument count signals one additional length-prefixed token after the arguments. Missing, malformed or oversized tokens (over 4096 bytes or exceeding the 64 KiB frame budget) are omitted. A negative acknowledgement from an older primary causes a retry with the original argument-only format.

On Wayland the primary associates the token with its queued activation for up to five seconds. During the corresponding `OnActivation()` callback, the first eligible window activation consumes the token through the mapped GDK toplevel, showing a hidden window first. Returning or throwing discards any unused token. Tray activation tokens remain separate, and the application retains control of window selection.

### Other hosts

Hosts where the system or browser shell owns process or tab cardinality (including Android, iOS, and Web) ignore `AppOptions::single_instance` without error. Web delivers `LaunchActivation` on startup and exposes the same Runtime submission boundary.
