# Application Permissions

`ApplicationHandle` is the entry point for checking authorization, requesting access, and opening system settings. Declarations live in [app.h](../../include/huxerui/app.h) and [system.h](../../include/huxerui/system.h). Applications and libraries call the same API; the application package owns manifest declarations, privacy strings, entitlements, and packaging identity, and application code decides when to prompt.

## Contract and status values

`ApplicationHandle` exposes three asynchronous operations: `CheckPermissionAsync(Permission)`, `RequestPermissionAsync(Permission)`, and `OpenPermissionSettingsAsync(Permission, PermissionSettingsTarget = Application)`. Invalid permissions or settings targets throw `std::invalid_argument` before returning a `Task`.

`CheckPermissionAsync()` never presents UI. `RequestPermissionAsync()` prompts when the platform permits and otherwise returns the current status without prompting; neither check nor request opens Settings implicitly. `PermissionSettingsTarget::Application` opens an application-scoped access page (such as app details or a per-app privacy list), while `PermissionSettingsTarget::System` opens a capability-wide settings page. An unsupported target returns `false`; `true` means the OS accepted the navigation request, and the application should recheck after returning to `Active`.

| Status | Meaning |
| --- | --- |
| `NotDetermined` | The user has not made an authorization decision. |
| `Granted` | The requested access is currently available. |
| `Denied` | Access is denied; another prompt may still be possible. |
| `PermanentlyDenied` | The application cannot prompt again, though the user can still change settings. |
| `Restricted` | A policy such as parental controls or device management blocks access. |
| `Unavailable` | The host does not support the permission, or the application lacks a required declaration. |
| `Provisional` | Provisional access with reduced behavior, such as quiet notification delivery. |
| `Limited` | Reduced scope granted, such as selected photos, approximate location for `PreciseLocation`, or write-only access for `CalendarReadWrite`. |
| `SystemDisabled` | The system-wide switch for this capability is off; recheck after it is enabled. |

The controller queries the host on every check without caching. Permanent denial, policy restrictions, and system-wide disablement are reported only when the underlying OS API distinguishes them, and an authorization grant can change independently of hardware or service availability.

## Capability matrix

Each cell lists **check / request / settings**. `Prompt` means the host can show an authorization dialog when needed; `Status` returns current state without prompting; `App` and `System` are supported settings targets; `—` means unavailable. macOS exposes no settings targets in this contract.

| Permission | Android | iOS | macOS | Windows | Web |
| --- | --- | --- | --- | --- | --- |
| `Camera`, `Microphone` | Yes / Prompt / App | Yes / Prompt / App | Yes / Prompt / — | Yes / Prompt / App, System | Yes / — / — |
| `Location` | Yes / Prompt / App, System | Yes / Prompt / App | Yes / Prompt / — | Yes / Prompt / System | Yes / — / — |
| `PreciseLocation` | Yes / Prompt / App, System | Yes / Initial prompt or Status / App | Yes / Initial prompt or Status / — | — | — |
| `BackgroundLocation` | Yes / Android 10 prompt or Status / App, System | Yes / Status / App | — | — | — |
| `Notifications` | Yes / Prompt on Android 13+ / App | Yes / Prompt / App | Yes / Prompt / — | Yes / Status / App, System | Yes / Prompt with browser activation / — |
| `ContactsRead` | Yes / Prompt / App | Yes / Prompt / App | Yes / Prompt / — | — | — |
| `CalendarAdd` | Yes / Prompt / App | Yes / Prompt on iOS 17+ / App | Yes / Prompt on macOS 14+ / — | — | — |
| `CalendarReadWrite` | Yes / Prompt / App | Yes / Prompt / App | Yes / Prompt / — | — | — |
| `PhotosRead`, `VideosRead` | Yes / Prompt / App | Yes / Prompt / App | Yes / Prompt / — | — | — |
| `PhotoLibraryAdd` | Yes / Status on Android 10+, prompt earlier / App | Yes / Prompt / App | Yes / Prompt / — | — | — |
| `BluetoothScan`, `BluetoothConnect` | Yes / Prompt when required / App, System | Yes / Prompt / App | Yes / Prompt / — | — | — |

Linux has no standalone permission transport; its location portal grants access as part of a location session. Browser permission prompts tied to feature calls such as `getUserMedia()` and `getCurrentPosition()` stay with those operations.

## Platform mappings

### Android

The manifest declares required Android permissions. Requests and settings use the Activity launcher installed on `HuxerUIView` or `HuxerUIApplication`; embedded hosts may implement the launcher's array overload for multi-permission requests and its `Intent` overload for targeted settings pages, while single-permission launchers keep working for single-string permissions. Missing declarations or a system-canceled request report `Unavailable`.

- **Location**: `Location` uses `ACCESS_COARSE_LOCATION` and accepts coarse or fine foreground grants. `PreciseLocation` requests fine and coarse together and reports `Limited` when only coarse is granted. `BackgroundLocation` requires foreground access first: Android 10 can prompt separately, Android 11+ directs changes through app settings, and releases before Android 10 use the foreground grant. A confirmed off location switch reports `SystemDisabled`, a location-sharing user restriction reports `Restricted`, and `System` opens `ACTION_LOCATION_SOURCE_SETTINGS`.
- **Notifications**: Checks app notification settings and, on Android 13+, `POST_NOTIFICATIONS` (prompting only when targeting Android 13+). `Application` opens notification settings when available. [Local Notifications](local-notifications.md) shares this authorization and checks channels and icons separately.
- **Contacts and Calendar**: `ContactsRead` requests `READ_CONTACTS`; `CalendarAdd` uses `WRITE_CALENDAR` (Android has no narrower add-only grant); `CalendarReadWrite` requires both `READ_CALENDAR` and `WRITE_CALENDAR`.
- **Media library**: `PhotosRead` and `VideosRead` use `READ_MEDIA_IMAGES` and `READ_MEDIA_VIDEO` when both OS and target SDK are Android 13+, and `READ_EXTERNAL_STORAGE` otherwise. On Android 14+, the granular path also requests `READ_MEDIA_VISUAL_USER_SELECTED`; selected-media access reports `Limited` and may expose zero items of a given media type. `PhotoLibraryAdd` inserts app-owned assets via MediaStore without prompting under scoped storage (Android 10+), or uses `WRITE_EXTERNAL_STORAGE` on older releases and legacy storage.
- **Bluetooth, Camera, and Microphone**: `BluetoothScan` and `BluetoothConnect` use runtime permissions when both OS and target SDK are Android 12+, and legacy Bluetooth declarations plus location access earlier; `System` opens Bluetooth settings and a disabled adapter reports `SystemDisabled`. Camera and microphone use their manifest declarations and open app settings.

### iOS and macOS

Each backend verifies the required `Info.plist` usage descriptions before calling protected APIs; the application supplies sandbox entitlements where needed. Camera and microphone use AVFoundation, contacts use Contacts, calendars use EventKit, and media uses PhotoKit.

- **PhotoKit**: Combines photo and video read/write access in one grant. An existing read-write grant (including `Limited`) satisfies `PhotoLibraryAdd`; a fresh `PhotoLibraryAdd` request asks for add-only access.
- **EventKit**: Add-only requests require iOS 17+ or macOS 14+ (older releases satisfy `CalendarAdd` with an existing calendar grant). Existing write-only access reports `Limited` for `CalendarReadWrite` and can attempt an upgrade when `NSCalendarsFullAccessUsageDescription` is declared.
- **Core Location**: Reports approximate access as `Limited` for `PreciseLocation`. Foreground requests use `NSLocationWhenInUseUsageDescription` (iOS) or `NSLocationUsageDescription` (macOS); an initial foreground prompt can satisfy a precise request and returns the actual grant, while upgrading an existing approximate grant uses Settings. iOS checks background access when declared and upgrades via app settings because declining an Always upgrade can leave Core Location status unchanged without a delegate callback. macOS has no separate background location scope.
- **Core Bluetooth and UserNotifications**: `BluetoothScan` and `BluetoothConnect` share `CBManager.authorization`, and requesting can instantiate a central manager to trigger the dialog without starting a scan or connection. `Notifications` shares UserNotifications authorization with [Local Notifications](local-notifications.md); iOS 16+ routes notification app settings to the dedicated notification settings URL, other iOS targets use the app settings URL, and iOS provides no deep link to global location or Bluetooth switches.

### HarmonyOS

Declare the permissions used by the application in the entry module. The ArkTS host checks those declarations and the application's access token before requesting authorization. A permission request uses the originating `UIAbilityContext`. The `Application` settings target opens the authorization settings for the requested permissions, and the `System` target is unavailable.

`Location` uses approximate location. `PreciseLocation` requests approximate and precise location together and reports `Limited` when only approximate access is granted. `BackgroundLocation` uses the separate background grant. `PhotosRead` and `VideosRead` share the image and video read grant, and `BluetoothScan` and `BluetoothConnect` share the Bluetooth access grant. Notification authorization uses Notification Kit.

### Windows and Web

Windows queries `AppCapability` without prompting where available and requests `Location` via `Geolocator::RequestAccessAsync()`. Camera and microphone privacy pages serve both `Application` and `System` targets; the location privacy page serves `System`. `Notifications` queries the registered toast identity with no separate permission dialog. Windows 7 compatibility builds report all permissions and settings targets as unavailable.

Web queries the Permissions API for `camera`, `microphone`, and `geolocation` when supported, and uses the browser Notification API for `Notifications` (requiring an active user gesture to prompt; a browser grant does not provide a HuxerUI local-notification transport). Web has no programmatic navigation to browser site settings.

## Ownership and execution

Each `Runtime` owns one permission controller through `ApplicationService`, dispatching over `PermissionTransport`. Queries run independently, while requests and settings launches are serialized per Runtime so dialogs do not collide. Completions resume on the owning `Task` dispatcher. Canceling a `Task` detaches its continuation, though a native dialog that cannot be dismissed programmatically stays active until the host completes it. Operations tied to an expired window or launcher cannot present through a replacement endpoint.
