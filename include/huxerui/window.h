#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <typeindex>
#include <unordered_set>
#include <utility>
#include <vector>

#include <huxerui/bitmap.h>
#include <huxerui/color.h>
#include <huxerui/environment.h>
#include <huxerui/event.h>
#include <huxerui/geometry.h>
#include <huxerui/layer.h>
#include <huxerui/lifecycle.h>
#include <huxerui/resource.h>
#include <huxerui/task.h>
#include <huxerui/view.h>

namespace huxerui {

class UiWindow;

namespace detail {
/// Rejects a window service key already owned by the application's service table.
/// @param type Exact C++ key about to be installed by WindowContext::Provide.
void ValidateRootServiceType(std::type_index type);
} // namespace detail

/// Installs services and presentation layers for one UiWindow before its first composition.
/// The context is borrowed only during a WindowHook callback on the application thread. Window services remain
/// available
/// through that window's composition and captured event contexts, then disconnect when the window retires.
/// Application services and factory registrations belong to ApplicationContext.
/// @code{.cpp}
/// void InstallWindow(WindowContext& context) {
///   context.Provide(std::make_shared<WindowPresenter>(context.Layers()));
/// }
///
/// const Application application{App, {.window_hooks = {InstallWindow}}};
/// @endcode
class WindowContext {
public:
  /// Installs one service for this window's lifetime.
  /// @tparam Service Exact type used by UseService; base classes are not registered implicitly.
  /// @param service Non-null shared instance owned by the window and any retained caller copies.
  /// @throws std::invalid_argument If service is null.
  /// @throws std::logic_error If the type was already provided in this window or conflicts with an application service.
  template <class Service> void Provide(std::shared_ptr<Service> service) {
    if (!service) {
      throw std::invalid_argument("HuxerUI root service must not be empty");
    }
    detail::ValidateRootServiceType(typeid(Service));
    if (!service_types_->insert(typeid(Service)).second) {
      throw std::logic_error("HuxerUI root service type was provided more than once");
    }
    services_->push_back(service);
    detail::SetEnvironmentValue(*environment_, typeid(Service), std::move(service));
  }

  /// Borrows this window's presentation-layer controller during service installation.
  /// @return Controller owned by this UiWindow; a service using it must respect window retirement.
  LayerController& Layers() noexcept {
    return *layers_;
  }

private:
  WindowContext(
      LayerController& layers, Environment& environment, std::unordered_set<std::type_index>& service_types,
      std::vector<std::shared_ptr<void>>& services
  ) : layers_(&layers), environment_(&environment), service_types_(&service_types), services_(&services) {}

  LayerController* layers_;
  Environment* environment_;
  std::unordered_set<std::type_index>* service_types_;
  std::vector<std::shared_ptr<void>>* services_;

  friend class UiWindow;
};

/// A callback borrowing WindowContext during installation of one UiWindow.
/// Hooks run in AppOptions declaration order on the application thread before first composition. Do not retain the
/// context argument. Throwing aborts window initialization and releases services already installed for that window.
using WindowHook = std::function<void(WindowContext&)>;


/// Foreground state of one native window or scene, independently of application-wide lifecycle.
/// Read it through WindowHandle::LifecycleState; observe distinct queued changes through OnLifecycleChanged.
enum class WindowLifecycleState {
  /// The attachment is foreground and accepts user interaction.
  Active,
  /// The attachment remains visible but is not the active input surface.
  Inactive,
  /// The attachment is hidden, minimized, or otherwise outside foreground presentation.
  Background,
};

namespace detail {
struct ModifierDescriptor;
class WindowService;
} // namespace detail

/// Controls how the application root consumes the current window safe area.
enum class WindowContentMode {
  SafeArea,  ///< Insets ordinary application content from platform obstructions automatically.
  EdgeToEdge, ///< Lays out the application across the complete viewport and leaves inset consumption to its Views.
};

/// Controls whether a software keyboard changes the window's layout viewport.
enum class KeyboardAvoidance {
  Resize,  ///< Uses the host's keyboard-adjusted viewport.
  Overlay, ///< Keeps the underlying layout and lets individual views avoid the keyboard.
};

/// Selects platform-owned or application-defined top-level window chrome.
enum class WindowChromeMode {
  System, ///< Retains the platform's ordinary title bar and decorations.
  Custom, ///< Lets application content occupy title-bar space while HuxerUI preserves native window behavior.
  None,   ///< Omits window decorations and lets the application mark its own drag regions.
};

/// A top-level window operation understood by UiWindow and WindowHandle.
enum class WindowCommand {
  Minimize,      ///< Requests the platform's minimized state.
  Maximize,      ///< Requests the platform's maximized or equivalent zoomed state.
  Restore,       ///< Restores the window from its minimized or maximized state.
  ToggleMaximize, ///< Toggles between the maximized and restored states.
  Close,         ///< Requests the platform's normal close path.
  Show,          ///< Makes the window visible without otherwise changing placement.
  Hide,          ///< Hides the window without closing the application.
  Activate,      ///< Shows and brings the window to the foreground when the platform permits it.
};

/// Selects the foreground brightness of native system-bar text and icons.
enum class SystemBarContentBrightness {
  Automatic, ///< Derives light or dark foreground content from the declared background color.
  Light,     ///< Requests light foreground content.
  Dark,      ///< Requests dark foreground content.
};

/// Platform-resolved title-bar geometry in logical units for one committed frame.
///
/// The value is available only when application content occupies native title-bar space. Insets already account for
/// control placement and layout direction, so application layout treats them as physical left and right reservations.
struct WindowTitleBarMetrics {
  /// The minimum logical height reserved for the title bar and its standard controls.
  float height = 0.0F;

  /// Logical width occupied by standard controls on the physical left edge.
  float left_inset = 0.0F;

  /// Logical width occupied by standard controls on the physical right edge.
  float right_inset = 0.0F;

  /// Whether the native top-level window is currently maximized or in its platform-equivalent state.
  bool maximized = false;

  /// Compares all resolved geometry and placement fields exactly.
  bool operator==(const WindowTitleBarMetrics&) const = default;
};

/// Resource-aware accessibility labels for framework-rendered caption controls.
///
/// Empty fields use HuxerUI's localized minimize, maximize or restore, and close strings. A non-empty
/// toggle_maximize label is used for both maximize and restore states.
struct WindowCaptionLabels {
  /// Label for the minimize control.
  StringVariant minimize{};

  /// Label for the maximize or restore control.
  StringVariant toggle_maximize{};

  /// Label for the close control.
  StringVariant close{};

  /// Compares the three label declarations exactly.
  bool operator==(const WindowCaptionLabels&) const = default;
};

/// Startup configuration for the current HuxerUI window or host surface.
///
/// Geometry uses logical device-independent units. Framework-owned desktop windows honor initial_size and
/// minimum_size as client-content dimensions. Android and iOS host views, and externally sized Web surfaces, remain
/// authoritative over their viewport and may ignore top-level window fields that they do not own.
///
/// initial_size, title_bar_height, and both dimensions of a present minimum_size must be finite and positive. When a
/// desktop initial size is below minimum_size, HuxerUI raises each dimension independently before creating the window.
///
/// Example:
/// @code
/// WindowOptions options{
///     .title = "Document Editor",
///     .initial_size = {960.0F, 640.0F},
///     .minimum_size = Size{600.0F, 400.0F},
///     .content_mode = WindowContentMode::EdgeToEdge,
///     .chrome_mode = WindowChromeMode::Custom,
///     .title_bar_height = 48.0F,
/// };
/// @endcode
struct WindowOptions {
  /// The top-level window or surface title. Platforms without an application-owned title may ignore it.
  std::string title = "HuxerUI";

  /// The preferred initial logical client size.
  Size initial_size = {520.0F, 360.0F};

  /// The minimum logical client size for framework-owned desktop windows. std::nullopt leaves it
  /// unconstrained by HuxerUI; the platform may still enforce a larger system minimum.
  std::optional<Size> minimum_size{};

  /// The maximum logical client size for framework-owned desktop windows. std::nullopt leaves it unconstrained.
  /// When both minimum_size and maximum_size are present, minimum_size must not exceed maximum_size.
  std::optional<Size> maximum_size{};

  /// Optional initial outer-frame top-left position in logical desktop coordinates for desktop windows.
  /// Mutually exclusive with center_on_open; hosts without position control ignore it.
  std::optional<Point> initial_position{};

  /// Centers the desktop window inside the target display work area before showing it.
  /// Mutually exclusive with initial_position; hosts without position control ignore it.
  bool center_on_open = false;

  /// The stable root safe-area policy for this UiWindow. Individual pages may still override SystemBarsAppearance.
  WindowContentMode content_mode = WindowContentMode::SafeArea;

  /// The stable title-bar ownership policy for this UiWindow.
  WindowChromeMode chrome_mode = WindowChromeMode::System;

  /// The preferred logical height in Custom mode. HuxerUI preserves any larger platform control minimum.
  float title_bar_height = 40.0F;

  /// Accessibility labels for framework-rendered desktop caption controls.
  WindowCaptionLabels caption_labels{};

  /// Lets the desktop show through unpainted client pixels and blend with partially transparent content.
  bool transparent_background = false;

  /// Places this desktop window above ordinary windows. WindowHandle::SetAlwaysOnTop() can change it after creation.
  bool always_on_top = false;

  /// Allows this desktop window to take keyboard focus. If false, showing or clicking it preserves the current
  /// keyboard focus while still allowing pointer interaction.
  bool activatable = true;

  /// Makes the entire desktop window transparent to pointer input from its first presentation.
  /// WindowHandle::SetPointerPassThrough() can change this independently of the background policy.
  bool pointer_pass_through = false;

  /// Allows the user to resize this desktop window in windowed mode. Display changes may still affect its geometry.
  bool resizable = true;

  /// Software keyboard layout policy on supported mobile hosts. Independent of focus and keyboard show requests.
  KeyboardAvoidance keyboard_avoidance = KeyboardAvoidance::Resize;

  /// Compares all startup configuration fields exactly.
  bool operator==(const WindowOptions&) const = default;
};

/// Reports optional native behaviors for framework-owned desktop windows on the current host.
/// See ApplicationHandle::WindowSupport(). OpenWindow() checks the requested configuration at creation time.
struct WindowCapabilities {
  /// Whether the host can present a window with a transparent client background.
  bool transparent_background = false;

  /// Whether a window can be placed above ordinary windows.
  bool always_on_top = false;

  /// Whether a window can be shown and accept pointer interaction without taking keyboard focus.
  bool non_activating = false;

  /// Whether the platform can pass pointer input through a whole window to the surface underneath.
  bool pointer_pass_through = false;

  /// Whether desktop window client size and resize constraints can be modified after creation.
  bool resize_control = false;

  /// Whether outer-frame window position can be queried, set, and centered in logical desktop coordinates.
  bool position_control = false;

  /// Compares all reported capabilities.
  bool operator==(const WindowCapabilities&) const = default;
};

/// Describes one logical display reported by the desktop host environment.
struct DisplayInfo {
  /// Stable platform-supplied display identifier when available.
  std::string id;
  /// Human-readable display name when available.
  std::string name;
  /// Complete display rectangle in top-left-origin logical desktop coordinates.
  Rect bounds;
  /// Usable display rectangle after excluding system taskbars, docks, and menu bars.
  Rect work_area;
  /// Display scale factor (physical pixels per logical DIP); always positive.
  float scale_factor = 1.0F;
  /// Whether the host considers this the primary display.
  bool is_primary = false;

  bool operator==(const DisplayInfo&) const = default;
};

/// Current platform-submitted window geometry in logical units.
///
/// UiWindow implementations update all fields atomically through UiWindow::SetWindowMetrics(). These metrics
/// describe the actual host viewport and are not clamped to WindowOptions::minimum_size.
struct WindowMetrics {
  /// The complete logical drawing surface after any platform-owned IME viewport adjustment.
  Size viewport;

  /// Remaining physical obstructions relative to viewport. Software-keyboard occlusion is not included.
  EdgeInsets safe_area{};

  /// Resolved title-bar geometry, present only when application content occupies native title-bar space.
  std::optional<WindowTitleBarMetrics> title_bar{};

  /// Host-reported keyboard occlusion in full window coordinates, before any viewport reduction for Resize.
  std::optional<Rect> keyboard_bounds{};

  /// Compares all submitted geometry fields exactly.
  bool operator==(const WindowMetrics&) const = default;
};

/// Declares the painted backgrounds and native foreground brightness for status and navigation system bars.
///
/// This value may be supplied by Theme or applied as a View modifier. HuxerUI paints the backgrounds; platform
/// adapters receive only the resolved foreground brightness supported by the host.
struct SystemBarsAppearance {
  /// Background painted beneath the status-bar region.
  Color status_bar_background = Color::White();

  /// Background painted beneath the navigation-bar or equivalent bottom system region.
  Color navigation_bar_background = Color::White();

  /// Foreground brightness requested for status-bar text and icons.
  SystemBarContentBrightness status_bar_content = SystemBarContentBrightness::Automatic;

  /// Foreground brightness requested for navigation-bar text and icons.
  SystemBarContentBrightness navigation_bar_content = SystemBarContentBrightness::Automatic;

  /// Returns HuxerUI's neutral white, automatically contrasted fallback appearance.
  static SystemBarsAppearance Default();

  /// Returns the property-modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Compares all background and brightness fields exactly.
  bool operator==(const SystemBarsAppearance&) const = default;
};

/// Adds the unconsumed safe-area inset on selected edges to a View's ordinary padding.
///
/// Consumed edges become zero for descendants; unselected edges remain available to a nested SafeAreaPadding.
/// Ordinary Padding and safe-area padding are additive.
///
/// Example:
/// @code
/// Content().With(
///     Padding(16.0F),
///     SafeAreaPadding{.bottom = false}
/// );
/// @endcode
struct SafeAreaPadding {
  /// Whether to consume the remaining top inset.
  bool top = true;

  /// Whether to consume the remaining right inset.
  bool right = true;

  /// Whether to consume the remaining bottom inset.
  bool bottom = true;

  /// Whether to consume the remaining left inset.
  bool left = true;

  /// Returns the property-modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// Compares the selected edges exactly.
  bool operator==(const SafeAreaPadding&) const = default;
};

/// Moves this View above an overlapping software keyboard in a window using KeyboardAvoidance::Overlay.
/// Adjusts presentation and hit testing without changing measurement, placement, or ancestor clipping.
struct AvoidKeyboard {
  /// Preferred gap in window logical units. Must be finite and non-negative.
  float gap = 0.0F;

  /// Returns the modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  bool operator==(const AvoidKeyboard&) const = default;
};

/// Marks non-interactive client content as a native window drag region in Custom or None chrome mode.
///
/// Interactive descendants retain pointer input and take precedence over a marked ancestor. Custom mode requires
/// platform title-bar metrics. WindowTitleBar applies this modifier automatically.
struct WindowDragRegion {
  /// Returns the property-modifier descriptor used by View::With().
  static const detail::ModifierDescriptor& Descriptor();

  /// WindowDragRegion has no configuration, so all values compare equal.
  bool operator==(const WindowDragRegion&) const = default;
};

/// A horizontal application title bar that reserves platform- or framework-managed standard controls.
///
/// WindowTitleBar behaves like a Row, fills bounded horizontal space, and measures to at least the resolved custom
/// title-bar height. Children are laid out between the resolved left and right control insets. When custom title-bar
/// metrics are absent, it remains an ordinary horizontal application bar with its natural child height.
///
/// Example:
/// @code
/// WindowTitleBar {
///   Text("Document Editor"),
///   Spacer().With(Grow(1.0F)),
///   Button("Save"),
/// }.With(
///     Padding(8.0F),
///     Spacing(6.0F),
///     Background(theme.colors.surface)
/// );
/// @endcode
class WindowTitleBar final : public Layout<WindowTitleBar> {
public:
  /// Constructs a title bar from an existing child collection.
  explicit WindowTitleBar(std::vector<View> children) : Layout(std::move(children)) {
    this->ApplyModifiers(WindowDragRegion{}, CrossAlign(CrossAxisAlignment::Center));
  }

  /// Constructs a title bar from ordinary View children.
  template <class... Children>
    requires(detail::ViewChild<Children> && ...)
  explicit WindowTitleBar(Children&&... children)
      : WindowTitleBar(detail::CollectChildren(std::forward<Children>(children)...)) {}

  /// Measures and places title-bar children inside the current platform control reservations.
  static LayoutResult Measure(LayoutContext& context, ViewNode& node, Constraints constraints);
};

/// A lightweight handle for the current UiWindow's top-level window operations.
///
/// Commands request native operations and do not mutate UiWindow placement state directly. Minimize and close handlers
/// are tied to the calling composition scope through Lifecycle: returning true consumes the request, while returning
/// false continues the platform's default operation if the window is still open.
/// Recursive requests for the same command are consumed; a handler may issue the other command independently.
///
/// Example:
/// @code
/// [[huxerui::composable]]
/// View EditorShell() {
///   const WindowHandle window = UseWindow();
///   window.OnCloseRequest([] {
///     if (!HasUnsavedChanges()) {
///       return false;
///     }
///     ShowExitConfirmation();
///     return true;
///   });
///   return Button("Close").OnClick([window] { window.Close(); });
/// }
/// @endcode
class WindowHandle {
public:
  /// Whether the original window is initialized and has not committed closure.
  /// On iOS, a temporarily disconnected scene session remains open.
  /// Reads on the application thread and observes changes during composition. Hidden/minimized windows remain open.
  /// A handle outliving its original window or Runtime reports false. A reconnected iOS scene uses the same handle.
  bool IsOpen() const;

  /// Reads the host-confirmed fullscreen state on the application thread.
  /// @return Whether the window is fullscreen. Unsupported and closed windows report false.
  /// Reading during composition subscribes the current scope to changes.
  bool IsFullscreen() const;

  /// Reads the current window title on the application thread.
  /// Reading during composition subscribes the current scope to changes.
  std::string Title() const;

  /// Reads the host-confirmed maximized state on the application thread.
  /// Unsupported and closed windows report false; reading during composition subscribes to changes.
  bool IsMaximized() const;

  /// Reads the host-confirmed minimized state on the application thread.
  /// Unsupported and closed windows report false; reading during composition subscribes to changes.
  bool IsMinimized() const;

  /// Reads the current logical client-content size on the application thread.
  /// Reading during composition subscribes the current scope to changes.
  Size ClientSize() const;

  /// Reads the current outer-frame top-left position in logical desktop coordinates on the application thread.
  /// Returns std::nullopt when closed or when the host does not support position control (such as Linux GTK 4, mobile,
  /// or Web). Reading during composition subscribes the current scope to changes.
  std::optional<Point> Position() const;

  /// Reads the display currently hosting this desktop window on the application thread.
  /// Returns std::nullopt when closed or when the host does not report displays (such as mobile or Web).
  /// Reading during composition subscribes the current scope to changes.
  std::optional<DisplayInfo> CurrentDisplay() const;

  /// Reads this window's current native foreground state on the application thread.
  /// @return The latest state; reading during composition subscribes the current scope to changes.
  /// The returned value describes only this window, not the aggregate ApplicationHandle lifecycle.
  WindowLifecycleState LifecycleState() const;

  /// Captures the latest committed client frame at its display density when the task runs on the application thread.
  /// Its pixels must match that frame. A missing or stale drawing target returns SnapshotError::Unavailable.
  Task<Result<Bitmap, SnapshotError>> SnapshotAsync() const;

  /// Crops the selected client frame using a rectangle in its logical window coordinates.
  Task<Result<Bitmap, SnapshotError>> SnapshotAsync(Rect region) const;

  /// Crops the client frame to a mounted view belonging to this window, including overlapping content.
  Task<Result<Bitmap, SnapshotError>> SnapshotAsync(ViewHandle view) const;

  /// Renders a mounted view belonging to this window and its descendants against transparency.
  /// Call on the owning application thread outside composition. Uses committed layout and paint;
  /// scale changes pixel density. A missing or foreign view returns SnapshotError::Unavailable.
  /// @throws std::invalid_argument If the output size or scale is invalid.
  /// @throws std::logic_error If called during frame construction, on another thread, or from another application.
  Result<Bitmap, SnapshotError> RenderViewBitmap(const ViewHandle& view, float scale = 1.0F) const;

  /// Observes distinct window transitions while the declaring composition Lifecycle is mounted.
  /// @tparam Dependencies Values compared by Lifecycle when deciding whether to reconnect the handler.
  /// @param handler Nonempty callback receiving queued states on the application thread without initial-state replay.
  /// @param dependencies Captured ordinary values requiring handler replacement when changed.
  /// Multiple observers may coexist; retiring the window discards its pending transitions.
  /// @throws std::invalid_argument If handler is empty.
  /// @code{.cpp}
  /// const auto window = UseWindow();
  /// const auto current = window.LifecycleState();
  /// window.OnLifecycleChanged([](WindowLifecycleState state) { HandleVisibility(state); });
  /// @endcode
  template <class... Dependencies>
  void OnLifecycleChanged(std::function<void(WindowLifecycleState)> handler, Dependencies&&... dependencies) const {
    if (!handler) throw std::invalid_argument("HuxerUI window lifecycle handler must not be empty");
    Lifecycle([window = *this, handler = std::move(handler)]() mutable {
      return window.ConnectLifecycle(std::move(handler));
    }, std::forward<Dependencies>(dependencies)...);
  }

  /// Makes the native window visible without otherwise changing placement.
  void Show() const;

  /// Hides the native window without closing the application.
  void Hide() const;

  /// Requests the software keyboard for this window's focused editor on the application thread.
  /// The platform decides whether the keyboard can be shown.
  void ShowKeyboard() const;

  /// Requests software-keyboard dismissal on the application thread while preserving editor focus and session.
  void HideKeyboard() const;

  /// Reads the current software-keyboard occlusion in window logical coordinates on the application thread.
  /// Reading during composition subscribes to changes. Hidden keyboards, hosts without geometry and detached windows
  /// return no rectangle. In Resize mode the rectangle can fall outside the current layout viewport.
  std::optional<Rect> KeyboardBounds() const;

  /// Shows and brings the native window to the foreground when permitted by the platform.
  /// Windows configured with WindowOptions::activatable set to false are only shown.
  void Activate() const;

  /// Changes whether this desktop window is placed above ordinary windows on the application thread.
  /// @param enabled True to place the window above ordinary windows, or false to restore its ordinary level.
  /// @return Whether the platform accepted the request. Closed windows and unsupported hosts return false.
  bool SetAlwaysOnTop(bool enabled) const;

  /// Changes whole-window pointer pass-through on the application thread.
  /// @param enabled True to pass pointer input to the window underneath, or false to restore interaction.
  /// Enabling releases existing pointer capture for this window without changing keyboard focus or visibility.
  /// @return Whether the platform accepted the request. Closed windows and unsupported hosts return false.
  bool SetPointerPassThrough(bool enabled) const;

  /// Updates the window or document title on the application thread.
  /// @param title Valid UTF-8 title without embedded null characters.
  /// @return True when accepted; returns false when closed or unsupported.
  /// @throws std::invalid_argument If `title` contains invalid UTF-8 or embedded null characters.
  bool SetTitle(std::string title) const;

  /// Requests a new logical client-content size on the application thread.
  /// @param size Finite positive logical dimensions.
  /// @return True when accepted; returns false when closed, unsupported, maximized, or fullscreen.
  /// @throws std::invalid_argument If `size` is not finite and positive.
  bool SetClientSize(Size size) const;

  /// Updates the minimum logical client-content size constraint on the application thread.
  /// Pass std::nullopt to clear the framework-applied minimum constraint.
  /// @return True when accepted; returns false when closed or unsupported.
  /// @throws std::invalid_argument If a present size is not finite and positive.
  bool SetMinimumSize(std::optional<Size> size) const;

  /// Updates the maximum logical client-content size constraint on the application thread.
  /// Pass std::nullopt to clear the framework-applied maximum constraint.
  /// @return True when accepted; returns false when closed or unsupported (for example on GTK 4).
  /// @throws std::invalid_argument If a present size is not finite and positive.
  bool SetMaximumSize(std::optional<Size> size) const;

  /// Changes whether the user can interactively resize this desktop window on the application thread.
  /// @return True when accepted; returns false when closed or unsupported.
  bool SetResizable(bool resizable) const;

  /// Moves this window's outer-frame top-left corner to `position` in logical desktop coordinates.
  /// @return True when accepted; returns false when closed, unsupported, maximized, or fullscreen.
  /// @throws std::invalid_argument If `position` contains non-finite coordinates.
  bool SetPosition(Point position) const;

  /// Centers this desktop window within its current display work area on the application thread.
  /// @return True when accepted; returns false when closed, unsupported, maximized, or fullscreen.
  bool Center() const;

  /// Requests the platform's minimized state after consulting the active minimize handler.
  void Minimize() const;

  /// Requests the platform's maximized or equivalent zoomed state.
  void Maximize() const;

  /// Restores the native window from its minimized or maximized state.
  void Restore() const;

  /// Toggles between the platform's maximized and restored states.
  void ToggleMaximize() const;

  /// Requests entering or exiting fullscreen on the application thread.
  /// @param fullscreen True to enter fullscreen or false to restore the windowed placement.
  /// The host may complete the request asynchronously, refuse it, or exit fullscreen independently.
  /// On Web, request entry directly from a user interaction callback. Hosts without fullscreen support ignore it.
  void SetFullscreen(bool fullscreen) const;

  /// Requests the platform's normal close path after consulting the active close handler.
  void Close() const;

  /// Registers a lifecycle-bound minimize request handler. Return true to consume the request or false to continue the
  /// native minimize operation. Changing a dependency reconnects the handler.
  template <class... Dependencies>
  void OnMinimizeRequest(std::function<bool()> handler, Dependencies&&... dependencies) const {
    RegisterRequest(WindowCommand::Minimize, std::move(handler), std::forward<Dependencies>(dependencies)...);
  }

  /// Registers a lifecycle-bound close request handler. Return true to consume the request or false to continue the
  /// native close operation. Changing a dependency reconnects the handler.
  template <class... Dependencies>
  void OnCloseRequest(std::function<bool()> handler, Dependencies&&... dependencies) const {
    RegisterRequest(WindowCommand::Close, std::move(handler), std::forward<Dependencies>(dependencies)...);
  }

  /// Binds a non-repeating key press with exactly these modifiers in this window's active composition.
  /// Runs after focused controls, including within a modal focus trap, and before framework defaults.
  /// The handler runs synchronously on the application thread. Return true to consume the press or false to continue.
  /// The binding is removed on unmount and replaced when the key, modifiers, or a dependency changes.
  /// @tparam Dependencies Values compared by Lifecycle when deciding whether to reconnect the handler.
  /// @param key Portable key identity. The host may reserve some keys.
  /// @param modifiers Exact set of required modifiers.
  /// @param handler Nonempty callback returning whether it consumed the press.
  /// @param dependencies Captured values compared by Lifecycle when deciding whether to replace the handler.
  /// @throws std::invalid_argument If the key is invalid or the handler is empty.
  /// @throws std::logic_error Outside this window's composition or if the same binding is already active.
  template <class... Dependencies>
  void OnShortcut(
      Key key, KeyModifiers modifiers, std::function<bool()> handler, Dependencies&&... dependencies
  ) const {
    if (key <= Key::Unknown || key > Key::NumpadClear || !handler) {
      throw std::invalid_argument("HuxerUI window shortcut requires a known key and a handler");
    }
    Lifecycle(
        [window = *this, key, modifiers, handler = std::move(handler)]() mutable {
          return window.ConnectShortcut(key, modifiers, std::move(handler));
        },
        service_, key, modifiers, std::forward<Dependencies>(dependencies)...
    );
  }

  bool operator==(const WindowHandle&) const noexcept = default;

private:
  template <class... Dependencies>
  void RegisterRequest(
      WindowCommand command, std::function<bool()> handler, Dependencies&&... dependencies
  ) const {
    if (!handler) {
      throw std::invalid_argument("HuxerUI window request handler must not be empty");
    }
    Lifecycle(
        [window = *this, command, handler = std::move(handler)]() mutable {
          return window.ConnectRequest(command, std::move(handler));
        },
        std::forward<Dependencies>(dependencies)...
    );
  }

  [[nodiscard]] std::function<void()>
  ConnectRequest(WindowCommand command, std::function<bool()> handler) const;

  /// Registers a window transition observer for the composition-owned Lifecycle wrapper.
  /// @param handler Nonempty callback tied to this handle's original window service.
  /// @return A callback that disconnects this observer; it is safe after the service is retired.
  [[nodiscard]] std::function<void()> ConnectLifecycle(std::function<void(WindowLifecycleState)> handler) const;

  std::function<void()> ConnectShortcut(Key key, KeyModifiers modifiers, std::function<bool()> handler) const;

  static Task<Result<Bitmap, SnapshotError>> CaptureClient(WindowHandle window, std::optional<Rect> region,
                                                          std::optional<ViewHandle> view);

  explicit WindowHandle(std::shared_ptr<detail::WindowService> service) : service_(std::move(service)) {}

  std::shared_ptr<detail::WindowService> service_;

  friend class detail::WindowService;
};

/// Returns a handle for the UiWindow in the current composition or captured window callback context.
/// @return A handle retaining that window's service, without extending the native window's lifetime.
/// @throws std::logic_error If no live window context exists; an application-only callback has no default window.
/// Methods that install composition-owned handlers still require an active composition scope. Mark reusable functions
/// that call such hooks with [[huxerui::composable]].
WindowHandle UseWindow();

} // namespace huxerui
