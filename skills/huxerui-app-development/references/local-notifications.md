# Local Notifications

Covers local OS notifications (`<huxerui/system.h>`)—not in-app `Toast`s or remote push.

## Submission, authorization, and activation

- Acquire via `UseApplication().LocalNotifications()`. Read `Capabilities()` for current host support.
- Await `CheckAuthorizationAsync()`, `RequestAuthorizationAsync()`, `ShowAsync()`, `ScheduleAsync()`, and `CancelAsync()` from a `TaskScope` (queries run independently; requests and mutations preserve submission order). Localized text resolves from the calling task's resource context (window config/Locale for window tasks; Runtime defaults for `UseApplicationTaskScope()`, which survives window close without granting OS background time).
- Authorization returns `PermissionStatus`: `Granted` and `Provisional` permit submission (ephemeral access maps to `Granted`; notifications are not in the `Permission` enum).
- Use non-empty stable UTF-8 identifiers. `ShowAsync()` replaces pending + delivered notifications with that ID; `ScheduleAsync()` replaces pending only. At least one of `title` or `body` must resolve non-empty. Scheduling is one-shot, best-effort, and requires a future `std::chrono::system_clock::time_point`.
- `LocalNotification::presentation` defaults to `DefaultNotificationPresentation`. Use `TemplateNotificationPresentation{.identifier = "..."}` only for shell-owned IDs (`capabilities.can_use_templates`; unknown IDs return `Unavailable` with no fallback).
- `LocalNotification::data` carries a resource-free `PlatformPayload` (≤ 64 KiB HUXP; never pass `ExternalTexture`, `FileReference`, or `BufferReference`), returned in `NotificationActivation::data`. Handle via `StartupActivation()` and `ApplicationContext::OnActivation()` ([navigation-and-window.md](navigation-and-window.md#activation)) and validate returned fields and current authorization independently.
- Progress updates: reuse the notification ID, throttle/coalesce submissions instead of launching per byte chunk, publish final state after output finalization, and keep notification failure separate from transfer failure.

## Platform shells and templates

- **Android**: create the channel before `HuxerUIView`; set `org.huxerui.local_notification.channel_id` and `org.huxerui.local_notification.small_icon` metadata; declare `POST_NOTIFICATIONS` (API 33+); declare non-exported `org.huxerui.HuxerUILocalNotificationReceiver` for scheduling (inexact alarms, not guaranteed across reboot). Templates (API 24+): implement `HuxerUILocalNotificationLayoutProvider` on `Application`, read params via `HuxerUILocalNotificationContent.getData()`, return `new HuxerUILocalNotificationLayout(contentView)` or the 3-arg `(compact, expanded, headsUp)` `RemoteViews` constructor.
- **iOS / macOS**: uses UserNotifications. iOS templates target embedded Notification Content Extensions via `UNNotificationExtensionCategory` (expanded UI only); read data via `HUXGetLocalNotificationData(content)` (Swift: `localNotificationData(content)`) from `<huxerui/ios/platform_registry.h>` without creating a Runtime. macOS supports default presentation and data round-trip, not templates.
- **Windows (Win32, no MSIX)**: call `windows::RegisterLocalNotifications(app_id, display_name, activator_clsid[, template_provider])` (`<huxerui/system.h>`) on the entry thread before `RunApplication()` on every launch (writes HKCU registration + `<app_id>.lnk` Start menu shortcut; never overwrite another exe). Call `windows::UnregisterLocalNotifications(app_id, activator_clsid)` only for uninstall/relocation, never normal exit.
  - `RequestAuthorizationAsync()` is read-only (`NotDetermined` before first submission is not a rejection; first `ScheduleAsync()` runs silent framework init). Full Toast XML must stay ≤ 5 KiB (including Base64); oversize returns `Failed`.
  - Optional `windows::LocalNotificationTemplateProvider(id, title, body, data)` runs synchronously on the UI thread (no blocking I/O, no retained refs) and returns complete UTF-8 `ToastGeneric` XML or `std::nullopt`. Escape dynamic text; omit `launch`, `activationType`, `protocolActivationTargetApplicationPfn`, DTDs, and `actions`/`input`/`header`. Progress requires Win10 1703 and `ShowAsync()` replaces the toast instead of updating in place.
- **Linux, Web, Windows 7 compat**: report unavailable; do not emulate with Toast, System Tray, or timers.
