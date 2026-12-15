#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include <huxerui/event.h>
#include <huxerui/platform_registry.h>
#include <huxerui/resource.h>
#include <huxerui/task.h>

namespace huxerui {

/// Identifies the access an application or library can check or request.
/// The application declares the required permissions and privacy descriptions in its package.
/// Each host implements the permissions it can check, request, or manage through settings.
enum class Permission {
  /// Access to cameras used for still-image or video capture.
  Camera,
  /// Access to microphones used for audio capture.
  Microphone,
  /// Location access while the application is in use. Approximate access satisfies this permission.
  Location,
  /// Full-accuracy location access while the application is in use. An approximate grant reports Limited.
  PreciseLocation,
  /// Permission to receive location beyond foreground use. Location precision and background execution are separate.
  BackgroundLocation,
  /// Application-level notification authorization, independent of individual channels and delivery configuration.
  Notifications,
  /// Access to read contacts from the contact store. Access to selected contacts reports Limited.
  ContactsRead,
  /// Access to add events to the calendar. This permission is satisfied by an existing read-write grant.
  CalendarAdd,
  /// Access to read and write events in the calendar.
  CalendarReadWrite,
  /// Access to read photos in the media library. Access to selected items reports Limited.
  PhotosRead,
  /// Access to read videos in the media library. Access to selected items reports Limited.
  VideosRead,
  /// Access to add assets to the photo library. Browsing existing assets has its own permission.
  PhotoLibraryAdd,
  /// Access to discover nearby Bluetooth devices.
  BluetoothScan,
  /// Access to communicate with Bluetooth devices.
  BluetoothConnect,
};

/// Describes the current authorization state of an application capability.
///
/// A capability returns only the states its host can distinguish. Grants describe current access and may change.
/// The local notification service also uses this type.
enum class PermissionStatus {
  /// The user has not made an authorization decision.
  NotDetermined,
  /// The application currently has access.
  Granted,
  /// Access is currently denied. Another prompt may be possible.
  Denied,
  /// The application cannot prompt again. The user may still change access in Settings.
  PermanentlyDenied,
  /// A policy such as parental controls or device management restricts access.
  Restricted,
  /// The host does not support the permission, or a required application declaration is missing.
  Unavailable,
  /// Provisional access is granted with reduced behavior, such as quiet notification delivery.
  ///
  /// Applications can request ordinary authorization when appropriate. The duration depends on the service.
  Provisional,
  /// The application has access to a smaller scope, such as selected items or approximate location.
  Limited,
  /// The switch for this capability is off across applications. The application may still hold a grant.
  SystemDisabled,
};

/// Selects where the user can manage the requested permission in Settings.
enum class PermissionSettingsTarget {
  /// The page where the user can manage this application's access. The destination may also list other applications.
  Application,
  /// The system-wide settings page for the requested capability, when available.
  System,
};

/// Reports which external-opening operations are supported by the currently connected host.
///
/// These flags describe host capability, not whether a specific URI scheme, file path, or handler will succeed.
struct ExternalOpenCapabilities {
  /// Whether the host can ask the OS or browser to open external URIs such as `https://` or `mailto:`.
  bool can_open_uri = false;
  /// Whether the host can ask the OS to open a local `File` or `FileReference` with a default viewer or app.
  bool can_open_file = false;
  /// Whether the host can reveal and highlight a local file or folder in the system file manager.
  bool can_reveal_in_file_manager = false;

  bool operator==(const ExternalOpenCapabilities&) const = default;
};

class ApplicationHandle;
class Environment;

namespace detail {
class GlobalShortcutService;
class LocalNotificationService;
}

/// Reports independently available local-notification operations for the currently connected host.
///
/// These flags describe configured native capabilities, not authorization, delivery policy, or whether a submitted
/// notification will become visible. Applications must not infer one flag from another.
struct LocalNotificationCapabilities {
  /// Whether the host can submit an immediate notification to its native notification service.
  bool can_show = false;
  /// Whether the host can retain a one-shot scheduled request after the HuxerUI process terminates.
  bool can_schedule = false;
  /// Whether the host can cancel pending and remove delivered HuxerUI notifications by stable identifier.
  bool can_cancel = false;
  /// Whether a primary notification interaction can enter the application activation path.
  bool can_activate = false;
  /// Whether the host has any application-shell template mechanism.
  ///
  /// This does not guarantee that a particular template identifier is declared or available.
  bool can_use_templates = false;

  bool operator==(const LocalNotificationCapabilities&) const = default;
};

/// Describes the terminal result of a local-notification mutation.
enum class LocalNotificationOperationStatus {
  /// The native service accepted the requested state transition, without a delivery or visibility guarantee.
  Accepted,
  /// The host supports the operation, but current notification authorization prevents it.
  Unauthorized,
  /// The operation, requested template, or required native application configuration is unavailable.
  Unavailable,
  /// A supported and configured native notification operation failed while applying the request.
  Failed,
};

/// Requests the host's ordinary system-controlled notification presentation.
///
/// The operating system retains control over the final layout and foreground presentation behavior.
struct DefaultNotificationPresentation {
  bool operator==(const DefaultNotificationPresentation&) const = default;
};

/// Selects an application-shell-defined native notification template.
///
/// A template is not a HuxerUI View and has no cross-platform layout schema. The native application shell declares
/// supported identifiers and owns the template UI. Unsupported identifiers return `Unavailable` rather than falling
/// back to `DefaultNotificationPresentation`.
struct TemplateNotificationPresentation {
  /// Non-empty application-owned UTF-8 identifier, without null characters, declared by the native shell.
  std::string identifier;

  bool operator==(const TemplateNotificationPresentation&) const = default;
};

/// Selects ordinary system presentation by default or one application-shell template.
using LocalNotificationPresentation = std::variant<DefaultNotificationPresentation, TemplateNotificationPresentation>;

/// Declares the platform-neutral content of one local operating-system notification.
///
/// Submission validates all identifiers and resolved text as UTF-8 without embedded null characters. At least one of
/// the resolved title or body must be non-empty.
struct LocalNotification {
  /// Non-empty stable application-owned UTF-8 identifier, without null characters.
  ///
  /// This is a logical identifier used for replacement, cancellation, and activation rather than a native handle,
  /// integer tag, or request identifier.
  std::string identifier;
  /// Optional title resolved against the effective resource configuration when ShowAsync or ScheduleAsync is called.
  StringVariant title;
  /// Optional body resolved with the title. An accepted schedule retains the resolved strings.
  StringVariant body;
  /// Presentation request. The default uses ordinary system-controlled notification UI.
  LocalNotificationPresentation presentation;
  /// Application-owned snapshot supplied to native templates and returned with primary activation.
  ///
  /// Null is the default. Only scalar, byte, list, and object values are supported; retained ExternalTexture,
  /// FileReference, and BufferReference capabilities are rejected recursively. The HUXP encoding must not exceed 64 KiB.
  /// This is persisted notification content, not protected storage or live application state.
  PlatformPayload data;
};

/// Represents application activation through primary interaction with a local notification.
///
/// This value enters `ApplicationActivation`; dismissals and custom actions are not represented. It intentionally
/// carries the submitted data snapshot, which may be stale or originate from an external activation. Applications
/// validate business fields and authorization before acting on it.
struct NotificationActivation {
  /// Stable application-owned identifier supplied with the submitted notification.
  std::string identifier;
  /// The submitted application data snapshot, or Null when no data was supplied.
  PlatformPayload data;

  bool operator==(const NotificationActivation&) const = default;
};

/// Provides application access to local operating-system notifications for the current Runtime.
///
/// Obtain this handle through `UseApplication().LocalNotifications()` and capture it into application-thread event
/// handlers or Tasks. Each operation captures its calling source; ShowAsync and ScheduleAsync resolve localized
/// content when called. Acquiring a handle does not capture a UI or Environment.
/// Authorization checks run independently; authorization requests, presentation, scheduling, and cancellation retain
/// submission order within one Runtime. Awaiting Tasks resume through the application dispatcher.
///
/// Native application configuration and final product policy remain application-shell responsibilities. A captured
/// handle survives UiWindow destruction. After Runtime retirement it reports no capabilities and `Unavailable`
/// operation results. Runtime retirement does not withdraw notifications or schedules accepted by the operating system.
class LocalNotificationHandle final {
public:
  /// Returns the connected host's current independent capability snapshot.
  ///
  /// All flags are false after the owning Runtime disconnects. This result is not an authorization query.
  ///
  /// @return The independently available operations for the currently connected host.
  LocalNotificationCapabilities Capabilities() const;

  /// Queries the current notification authorization without presenting system UI.
  ///
  /// `Granted` and `Provisional` permit submission; provisional authorization retains native presentation limits.
  /// Native ephemeral authorization maps to `Granted` while effective, without exposing its expiration time.
  ///
  /// @return A Task resolving to the current notification authorization, or `Unavailable` when it cannot be queried.
  Task<PermissionStatus> CheckAuthorizationAsync() const;

  /// Requests notification authorization when the host and native application configuration permit it.
  ///
  /// This operation may present native UI, but a host with no applicable prompt may only return its current state.
  ///
  /// @return A Task resolving to the notification authorization reported after the request.
  Task<PermissionStatus> RequestAuthorizationAsync() const;

  /// Requests immediate operating-system presentation.
  ///
  /// Reusing an identifier replaces both the matching pending schedule and delivered presentation. `Accepted` means
  /// only that the native service accepted the state transition; authorization settings and operating-system policy
  /// may still suppress or delay presentation. An unknown or unsupported template returns `Unavailable` without
  /// falling back to system presentation.
  ///
  /// @param notification Platform-neutral content, stable identifier, and requested presentation.
  /// @return A Task resolving to the terminal submission result reported by the connected host.
  /// @throws std::invalid_argument if an identifier or resolved text is invalid, both resolved text fields are empty,
  /// a template identifier is invalid, or data contains retained capabilities or exceeds the encoded size limit.
  Task<LocalNotificationOperationStatus> ShowAsync(LocalNotification notification) const;

  /// Requests best-effort one-shot delivery at an absolute system-clock time.
  ///
  /// Reusing an identifier replaces the matching pending schedule but does not remove an already delivered
  /// presentation. The absolute time is not a local calendar value and does not change with the device time zone.
  /// `Accepted` does not guarantee an exact delivery time, user visibility, or persistence across device restart.
  /// Localized content is resolved when this method is called and is not relocalized after acceptance. An unknown or
  /// unsupported template returns `Unavailable` without falling back to system presentation.
  ///
  /// @param notification Platform-neutral content, stable identifier, and requested presentation.
  /// @param delivery_time Absolute system-clock time that must be later than this call.
  /// @return A Task resolving to the terminal scheduling result reported by the connected host.
  /// @throws std::invalid_argument under the same content conditions as `ShowAsync()`, or when `delivery_time` is not
  /// later than the call.
  Task<LocalNotificationOperationStatus>
  ScheduleAsync(LocalNotification notification, std::chrono::system_clock::time_point delivery_time) const;

  /// Idempotently cancels a pending schedule and removes a delivered presentation for an identifier.
  ///
  /// An identifier that is already absent returns `Accepted` when the host supports the operation.
  ///
  /// @param identifier Stable logical identifier previously supplied through `LocalNotification`.
  /// @return A Task resolving to the terminal cancellation result reported by the connected host.
  /// @throws std::invalid_argument if `identifier` is empty, malformed UTF-8, or contains a null character.
  Task<LocalNotificationOperationStatus> CancelAsync(std::string_view identifier) const;

private:
  explicit LocalNotificationHandle(std::shared_ptr<detail::LocalNotificationService> service) : service_(std::move(service)) {}

  std::shared_ptr<detail::LocalNotificationService> service_;

  friend class ApplicationHandle;
};

/// Reports desktop global-shortcut capabilities for the currently connected host.
struct GlobalShortcutCapabilities {
  /// Whether the connected host can register system-wide shortcuts.
  bool available = false;
  /// Whether the operating system owns and may modify bindings outside the application (for example, Linux Wayland
  /// XDG GlobalShortcuts portal).
  bool system_managed_bindings = false;

  bool operator==(const GlobalShortcutCapabilities&) const = default;
};

/// Describes the binding outcome of one declared global shortcut.
enum class GlobalShortcutStatus {
  /// The shortcut is actively registered with the operating system.
  Bound,
  /// The shortcut is declared without an active trigger (for example, no preferred trigger was supplied or the user
  /// cleared it in system settings).
  Unbound,
  /// The requested trigger is already reserved by another application or the operating system.
  Conflict,
  /// The requested key or modifier combination cannot be represented by the host global-shortcut API.
  Unsupported,
  /// The user or system policy declined the shortcut binding request.
  Denied,
  /// Global shortcuts are unavailable on the current host, session, or disconnected Runtime.
  Unavailable,
  /// The host supports global shortcuts, but registration failed unexpectedly.
  Failed,
};

/// Declares one application-owned desktop global shortcut.
///
/// Global shortcuts are registered declaratively as one set through `GlobalShortcutHandle::SetShortcutsAsync()`.
/// Each entry has a stable application-owned `identifier`, a human-readable `description` shown in system shortcut
/// settings where applicable (such as Linux XDG Desktop Portal), and an optional `preferred_trigger` suggestion.
struct GlobalShortcut {
  /// Non-empty stable application-owned UTF-8 identifier, without null characters, unique within the declared set.
  std::string identifier{};
  /// Human-readable description resolved against the effective resource configuration when `SetShortcutsAsync()` runs.
  StringVariant description{};
  /// Optional suggested trigger combination. Platforms with system-managed bindings treat this as a hint and may keep
  /// or assign another user-chosen binding.
  std::optional<KeyCombination> preferred_trigger = std::nullopt;
};

/// Reports the effective host-side binding state of one declared global shortcut.
struct GlobalShortcutBinding {
  /// Stable application-owned identifier matching the declared `GlobalShortcut`.
  std::string identifier{};
  /// Current binding status reported by the host.
  GlobalShortcutStatus status = GlobalShortcutStatus::Unavailable;
  /// Effective portable key combination when the host exposes a direct binding, or `std::nullopt` when unbound or
  /// managed opaquely by the system.
  std::optional<KeyCombination> trigger = std::nullopt;
  /// Human-readable shortcut label supplied by the host or formatted from `trigger` for UI display.
  std::string trigger_description{};

  bool operator==(const GlobalShortcutBinding&) const = default;
};

/// Represents one non-repeating system-wide activation of a bound global shortcut.
struct GlobalShortcutActivation {
  /// Stable application-owned identifier of the triggered shortcut.
  std::string identifier{};

  bool operator==(const GlobalShortcutActivation&) const = default;
};

/// Provides application access to operating-system global shortcuts for the current Runtime.
///
/// Obtain this handle through `UseApplication().GlobalShortcuts()`. Global shortcuts use OS-sanctioned registration
/// mechanisms rather than low-level keyboard hooks and remain active independently of individual `UiWindow` lifetimes
/// (including while running windowless with a system tray icon).
///
/// Register the single activation handler once via `OnActivated()`, then declare the full desired shortcut set via
/// `SetShortcutsAsync()`. Operations serialize in submission order on the owning application thread and unregister
/// automatically when the Runtime retires.
/// @code{.cpp}
/// auto shortcuts = UseApplication().GlobalShortcuts();
/// shortcuts.OnActivated([](const GlobalShortcutActivation& activation) {
///   if (activation.identifier == "quick_capture") {
///     OpenQuickCapture();
///   }
/// });
/// co_await shortcuts.SetShortcutsAsync({
///     GlobalShortcut{
///         .identifier = "quick_capture",
///         .description = "Open Quick Capture",
///         .preferred_trigger = KeyCombination{
///             .key = Key::K,
///             .modifiers = {.shift = true, .control = true},
///         },
///     },
/// });
/// @endcode
class GlobalShortcutHandle final {
public:
  /// Returns the connected host's global-shortcut capabilities.
  ///
  /// Returns all flags false after Runtime disconnection or on platforms without desktop global-shortcut support.
  GlobalShortcutCapabilities Capabilities() const;

  /// Returns the most recently reported global-shortcut bindings.
  ///
  /// Reading this value during composition subscribes the current scope to updates from `SetShortcutsAsync()`,
  /// `ClearAsync()`, and external system-managed binding changes.
  std::vector<GlobalShortcutBinding> Bindings() const;

  /// Replaces the application's declared global-shortcut set and returns the per-item host binding results.
  ///
  /// Unchanged active bindings are preserved without disruptive re-registration when the backend supports diffing.
  /// Localized descriptions are resolved when called. On unsupported hosts or after Runtime retirement, resolves
  /// cleanly with `GlobalShortcutStatus::Unavailable` for each entry without throwing.
  ///
  /// @param shortcuts Desired shortcut set with unique, non-empty UTF-8 identifiers and non-empty resolved
  /// descriptions. Any supplied `preferred_trigger` must name a valid non-modifier `Key`.
  /// @return A Task resolving on the application thread to one `GlobalShortcutBinding` per input entry in order.
  /// @throws std::invalid_argument If an identifier is empty/malformed/duplicated, a resolved description is
  /// empty/malformed, or a preferred trigger uses `Key::Unknown`, a modifier/lock key, or an invalid enum value.
  /// @throws std::logic_error If called from another thread or another application context.
  Task<std::vector<GlobalShortcutBinding>> SetShortcutsAsync(std::vector<GlobalShortcut> shortcuts) const;

  /// Unregisters every global shortcut currently owned by this application.
  ///
  /// Idempotent when no shortcuts are registered or on unsupported/disconnected hosts.
  /// @throws std::logic_error If called from another thread or another application context.
  Task<void> ClearAsync() const;

  /// Installs the application's single global-shortcut activation handler.
  ///
  /// Activations are delivered non-repeating on the application thread independently of mounted `UiWindow` lifetimes.
  /// @param handler Non-empty callback invoked on each activation until Runtime retirement.
  /// @throws std::invalid_argument If `handler` is empty.
  /// @throws std::logic_error If called on another thread, after disconnection, or when a handler is already installed.
  void OnActivated(std::function<void(const GlobalShortcutActivation&)> handler) const;

private:
  explicit GlobalShortcutHandle(std::shared_ptr<detail::GlobalShortcutService> service)
      : service_(std::move(service)) {}

  std::shared_ptr<detail::GlobalShortcutService> service_;

  friend class ApplicationHandle;
};

#if defined(_WIN32)
namespace windows {

/// Registers an application-owned URL scheme for the current executable and Windows user.
///
/// Call explicitly from application entry code, normally before RunApplication(). Creates a persistent
/// HKCU registration with a quoted executable path and URL argument; no installer, administrator, COM, or UiWindow
/// is required. Repeated registration by the same executable may update its display name. Other executables,
/// non-protocol keys, and machine-wide registrations are rejected rather than replaced. The user's default-app
/// choice is never changed, so registration does not guarantee that Windows will route every URL to this app.
/// Registration survives process exit. Validate incoming UrlActivation content before performing application actions.
/// Available in the Windows 7 compatibility backend as well as the default Windows backend.
///
/// @param scheme Bare, case-insensitive ASCII scheme: a letter followed by letters, digits, '+', '-', or '.'.
/// Use 2 to 255 characters; single-letter schemes conflict with Windows drive designators. Do not include ':'.
/// @param display_name Non-empty UTF-8 application name without embedded nulls or line breaks.
/// @throws std::invalid_argument if a parameter is invalid.
/// @throws std::runtime_error if ownership conflicts or a native operation fails.
void RegisterUrlScheme(std::string_view scheme, std::string_view display_name);

/// Removes only a matching current-user URL scheme registration owned by the current executable.
///
/// An absent registration is a no-op. Prior registration in this process is not required. Call explicitly before
/// removing or relocating the executable, not during ordinary exit. Does not alter machine-wide registrations,
/// other users, or default-app choices. An installer running as another user cannot clean up this user's registration.
///
/// @param scheme Bare scheme originally passed to RegisterUrlScheme(), with the same syntax requirements.
/// @throws std::invalid_argument if the scheme is invalid.
/// @throws std::runtime_error if ownership conflicts or a native operation fails.
void UnregisterUrlScheme(std::string_view scheme);

/// Supplies application-owned ToastGeneric XML for a Windows notification template.
///
/// Called synchronously on the host UI thread when a template is submitted, including when scheduling it, not at
/// delivery time. Parameters are borrowed for the call only; title/body are resolved UTF-8 and data is the submitted
/// resource-free snapshot. Do not retain references, block on I/O, or capture composition/UiWindow-owned state.
/// Return nullopt for an unknown template (Unavailable). Empty, malformed, oversized XML or a thrown exception causes
/// Failed. Return one UTF-8 `<toast>` document with one `<visual>` and `<binding template="ToastGeneric">`, escaping
/// dynamic text and attributes. DTDs and external entities are forbidden. Image resources must remain accessible until
/// native delivery. The final XML, including framework activation data, must fit 5 KiB.
/// The framework injects launch and owns identity, primary activation, replacement, scheduling, and cancellation.
/// Do not supply launch, activationType, or protocolActivationTargetApplicationPfn on `<toast>`. Actions, input, and
/// header elements are unsupported because their separate activation semantics are not part of NotificationActivation.
/// Native XML feature/version requirements and final layout remain Windows-owned. This is not a HuxerUI View or an
/// in-place progress update API; ShowAsync still replaces the notification and may display another popup.
using LocalNotificationTemplateProvider =
    std::function<std::optional<std::string>(std::string_view template_identifier, std::string_view title,
                                            std::string_view body, const PlatformPayload& data)>;

/// Registers the current executable's local-notification identity for the current Windows user.
///
/// Call on the application entry thread before RunApplication() on every launch, including notification launches.
/// The framework copies the identity for this process's notification host; no CMake metadata is required.
/// Only one identity may be configured per process until explicitly unregistered. Repeated registration is allowed
/// for the same executable; an identity owned by another executable or a machine-wide COM registration is rejected.
/// Creates a current-user Start menu shortcut named after app_id, or preserves a matching shortcut at that path.
/// Other shortcut locations are not searched or modified. No administrator privileges, installer, UiWindow, or
/// notification submission is required.
/// Persistent registration survives process exit so scheduled notifications and later clicks can launch the app.
/// This operation does not grant notification permission or guarantee visible delivery.
/// Successful registration replaces the in-process template provider, including clearing it when omitted. Configure
/// it before RunApplication(); do not register again while a host is running. The provider is retained in process
/// configuration and copied into the host; it is never persisted in the registry or required to handle a later click.
///
/// @param app_id Stable ASCII application ID, starting with a letter or digit, using letters, digits, '.', '_',
/// and '-', with at most 128 characters. Use a distinct ID and CLSID for a development executable.
/// @param display_name Non-empty UTF-8 application name without embedded nulls or line breaks.
/// @param activator_clsid Stable, non-null COM GUID in braced form: "{xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx}".
/// @param template_provider Optional native XML provider. An empty callback disables template capability; default
/// presentation never calls it. Unknown template identifiers return Unavailable without fallback.
/// @throws std::invalid_argument if an identity parameter is invalid.
/// @throws std::logic_error if this process already configured a different identity.
/// @throws std::runtime_error if ownership conflicts, a native operation fails,
/// or the Windows 7 compatibility backend is in use.
void RegisterLocalNotifications(
    std::string_view app_id, std::string_view display_name, std::string_view activator_clsid,
    LocalNotificationTemplateProvider template_provider = {});

/// Removes the current executable's current-user local-notification registration.
///
/// Call on the application entry thread before RunApplication() or after it returns, never while its notification
/// host is running. Cancels scheduled notifications and clears delivered history before removing owned registration.
/// Only the matching current-user COM/app identity and the matching framework-created shortcut path are removed;
/// installer-owned shortcuts, other executables, other users, application files, and application data are preserved.
/// An absent registration is a no-op. Do not call this during ordinary exit: notifications can outlive the process.
/// The application owns when to invoke cleanup before removal or relocation; machine-wide uninstall does not imply
/// cleanup for every user. Native cleanup is not transactional and can partially complete before an error is reported.
///
/// @param app_id Application ID originally passed to RegisterLocalNotifications().
/// @param activator_clsid COM GUID originally passed to RegisterLocalNotifications(). Prior registration in this
/// process is not required. Successful cleanup also clears the matching in-process identity.
/// @throws std::invalid_argument if an identity parameter is invalid.
/// @throws std::runtime_error if ownership conflicts, a native operation fails,
/// or the Windows 7 compatibility backend is in use.
void UnregisterLocalNotifications(std::string_view app_id, std::string_view activator_clsid);

} // namespace windows
#endif
} // namespace huxerui
