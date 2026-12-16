#pragma once

#include <algorithm>
#include <memory>
#include <map>
#include <optional>
#include <span>
#include <tuple>
#include <utility>

#include <huxerui/window.h>
#include <huxerui/presentation.h>

namespace huxerui {

class Environment;
class UiWindow;

namespace detail {

struct MountedNode;
struct ApplicationRuntimeState;
struct ExecutionContext;

struct MenuBarModel {
  struct Item {
    const StringVariant& label;
    std::optional<MenuRole> role;
    bool enabled;
    std::optional<bool> checked;
    std::optional<std::pair<Key, KeyModifiers>> shortcut;
    std::span<const MenuEntry> children;
    const std::function<void()>* action;
    std::optional<TextEditingAction> editing_action;
  };

  std::vector<MenuItem> menus;
  std::shared_ptr<ExecutionContext> context;

  static Item Inspect(const MenuItem& item);

  static const MenuItem* AsItem(const MenuEntry& entry);

  static Key EditingKey(TextEditingAction action) noexcept;

  static void Validate(std::span<const MenuItem> menus, bool application,
                       std::span<const MenuItem> application_menus = {});

  static const MenuItem* FindShortcut(std::span<const MenuItem> menus, Key key, KeyModifiers modifiers,
                                      bool application_only = false, bool enabled_only = false);

  static bool Invoke(const MenuItem& item, UiWindow* window, const std::shared_ptr<ExecutionContext>& context);
};

void ValidateWindowOptions(const WindowOptions& options);

void ValidateWindowSupport(const WindowOptions& options, const WindowCapabilities& support);

inline Size ResolveInitialWindowSize(const WindowOptions& options) noexcept {
  Size resolved = options.initial_size;
  if (options.maximum_size.has_value()) {
    resolved.width = std::min(resolved.width, options.maximum_size->width);
    resolved.height = std::min(resolved.height, options.maximum_size->height);
  }
  if (options.minimum_size.has_value()) {
    resolved.width = std::max(resolved.width, options.minimum_size->width);
    resolved.height = std::max(resolved.height, options.minimum_size->height);
  }
  return resolved;
}

// Floating and undocked tablet keyboards hover within the viewport without replacing its bottom work area.
inline bool IsBottomDockedKeyboard(const Rect& keyboard, Size viewport) noexcept {
  if (keyboard.IsEmpty() || viewport.width <= 0.0F || viewport.height <= 0.0F) {
    return false;
  }
  constexpr float edge_tolerance = 1.0F;
  return keyboard.x <= edge_tolerance && keyboard.x + keyboard.width >= viewport.width - edge_tolerance &&
         keyboard.y + keyboard.height >= viewport.height - edge_tolerance && keyboard.y < viewport.height;
}

inline WindowMetrics ResolveKeyboardWindowMetrics(Size host_viewport, EdgeInsets safe_area,
                                                  const std::optional<Rect>& keyboard_bounds,
                                                  KeyboardAvoidance avoidance) noexcept {
  const bool resize = avoidance == KeyboardAvoidance::Resize && keyboard_bounds.has_value() &&
                      IsBottomDockedKeyboard(*keyboard_bounds, host_viewport);
  return {
      .viewport = {host_viewport.width, resize ? std::max(0.0F, keyboard_bounds->y) : host_viewport.height},
      .safe_area = {
          .top = safe_area.top,
          .right = safe_area.right,
          .bottom = resize ? 0.0F : safe_area.bottom,
          .left = safe_area.left,
      },
      .keyboard_bounds = keyboard_bounds,
  };
}

struct WindowState {
  explicit WindowState(const WindowOptions& options)
      : content_mode(options.content_mode), chrome_mode(options.chrome_mode), caption_labels(options.caption_labels),
        activatable(options.activatable), resizable(options.resizable), keyboard_avoidance(options.keyboard_avoidance) {}

  std::optional<Rect> OverlayKeyboardBounds() const noexcept {
    return keyboard_avoidance == KeyboardAvoidance::Overlay ? metrics.keyboard_bounds : std::nullopt;
  }

  std::optional<float> OverlayDockedKeyboardTop() const noexcept {
    if (keyboard_avoidance != KeyboardAvoidance::Overlay || !metrics.keyboard_bounds.has_value() ||
        !IsBottomDockedKeyboard(*metrics.keyboard_bounds, metrics.viewport)) {
      return std::nullopt;
    }
    return std::max(0.0F, metrics.keyboard_bounds->y);
  }

  WindowContentMode content_mode = WindowContentMode::SafeArea;
  WindowChromeMode chrome_mode = WindowChromeMode::System;
  WindowCaptionLabels caption_labels;
  bool activatable;
  bool resizable;
  KeyboardAvoidance keyboard_avoidance;
  WindowMetrics metrics;
  SystemBarsAppearance appearance = SystemBarsAppearance::Default();
  Color caption_foreground = Color::Rgb(32, 32, 32);
  // This cache suppresses redundant native system-bar updates; the resolved appearance remains the paint authority.
  std::optional<std::pair<SystemBarContentBrightness, SystemBarContentBrightness>> committed_system_bar_brightness;
};

class WindowService : public std::enable_shared_from_this<WindowService> {
public:
  explicit WindowService(UiWindow& ui_window);
  explicit WindowService(std::function<void(WindowCommand)> session_command);

  WindowHandle Handle();

  void Attach(UiWindow& ui_window);

  void Disconnect() noexcept;

  void EndSession() noexcept;

  /// Borrows the initialized attachment on the original application's thread without observing window state.
  static UiWindow* AttachedWindow(const WindowHandle& window);

  bool IsOpen() const;

  bool IsFullscreen() const;

  std::string Title() const;

  bool SetTitle(std::string title);

  void UpdateTitle(std::string title);

  bool IsMaximized() const;

  void UpdateMaximized(bool maximized);

  bool IsMinimized() const;

  void UpdateMinimized(bool minimized);

  Size ClientSize() const;

  void UpdateClientSize(Size size);

  bool SetClientSize(Size size);

  bool SetMinimumSize(std::optional<Size> size);

  bool SetMaximumSize(std::optional<Size> size);

  bool SetResizable(bool resizable);

  std::optional<Point> Position() const;

  void UpdatePosition(std::optional<Point> position);

  bool SetPosition(Point position);

  bool Center();

  std::optional<DisplayInfo> CurrentDisplay() const;

  void UpdateDisplay(std::optional<DisplayInfo> display);

  void Open();

  void BeginClose();

  void Request(WindowCommand command);

  bool SetAlwaysOnTop(bool enabled);

  bool SetPointerPassThrough(bool enabled);

  void RequestKeyboard(bool show);

  std::optional<Rect> KeyboardBounds() const;

  void UpdateKeyboardBounds(std::optional<Rect> bounds);

  void RequestFullscreen(bool fullscreen);

  void UpdateFullscreen(bool fullscreen);

  bool HandleShortcut(const KeyEvent& event);

  bool HandleDefaultMenuShortcut(const KeyEvent& event);

  std::function<void()> ConnectShortcut(Key key, KeyModifiers modifiers, std::function<bool()> handler);

  static bool HasMenuShortcut(const UiWindow& window, const KeyEvent& event);

  bool UsesSystemMenuBar() const noexcept;

  std::span<const MenuItem> ApplicationMenus() const;

  static std::shared_ptr<const MenuBarModel> AttachedMenuBar(const UiWindow& window);

  std::function<void()> ConnectMenuBar(std::shared_ptr<const MenuBarModel> menu, std::function<bool()> open = {});

  void ValidateFallbackMenuShortcuts() const;

  void MoveMenuFocus(bool reverse);

  std::optional<std::uint64_t> FocusedNodeId() const noexcept;

  std::optional<Point> MenuInteractionOrigin() const noexcept;

  bool RestoreMenuFocus(std::optional<std::uint64_t> focus);

  bool CanEditTextFromMenu(TextEditingAction action) const;

  void EditTextFromMenu(TextEditingAction action, std::optional<std::uint64_t> focus);

  bool HandleRequest(WindowCommand command);

  [[nodiscard]] std::function<void()>
  ConnectRequest(WindowCommand command, std::function<bool()> handler);

  void ClearHandlers() noexcept;

  /// Reads the current native window state and subscribes active composition.
  /// @return This window's state, independent of application foreground aggregation.
  WindowLifecycleState LifecycleState() const;

  /// Updates this window and queues distinct transitions through the original application dispatcher.
  /// @param state Native window/scene state on the application thread; equal values produce no event.
  /// Recipient identities are captured at submission so later observers do not receive earlier transitions.
  void UpdateLifecycleState(WindowLifecycleState state);

  /// Connects one observer to future window transitions.
  /// @param handler Nonempty application-thread callback; the current value is not replayed.
  /// @return Idempotent disconnection callback using weak service ownership; retiring the window also drops delivery.
  [[nodiscard]] std::function<void()> ConnectLifecycle(std::function<void(WindowLifecycleState)> handler);

private:
  struct RequestHandler {
    std::function<bool()> handler;
    std::uint64_t connection = 0;
  };

  RequestHandler& Handler(WindowCommand command);

  void DisconnectRequest(WindowCommand command, std::uint64_t connection) noexcept;

  UiWindow* ui_window_ = nullptr;
  State<bool> open_{false};
  State<bool> fullscreen_{false};
  State<std::string> title_{std::string{}};
  State<bool> maximized_{false};
  State<bool> minimized_{false};
  State<Size> client_size_{Size{}};
  State<std::optional<Point>> position_{std::optional<Point>{}};
  State<std::optional<DisplayInfo>> current_display_{std::optional<DisplayInfo>{}};
  State<std::optional<Rect>> keyboard_bounds_{std::optional<Rect>{}};
  bool handling_minimize_request_ = false;
  bool handling_close_request_ = false;
  RequestHandler minimize_handler_;
  RequestHandler close_handler_;
  std::map<std::tuple<Key, bool, bool, bool, bool>, std::shared_ptr<std::function<bool()>>> shortcuts_;
  std::shared_ptr<const MenuBarModel> menu_bar_;
  std::function<bool()> open_menu_bar_;
  std::uint64_t next_connection_ = 1;
  State<WindowLifecycleState> lifecycle_state_{WindowLifecycleState::Background};
  std::map<std::uint64_t, std::function<void(WindowLifecycleState)>> lifecycle_handlers_;
  std::weak_ptr<ApplicationRuntimeState> application_;
  std::function<void(WindowCommand)> session_command_;
};

View MakeWindowControls(
    const std::shared_ptr<WindowService>& service,
    const std::shared_ptr<WindowState>& window,
    std::shared_ptr<const Environment> environment,
    bool visible
);

bool IsWindowControlsNode(const MountedNode& node) noexcept;

bool IsValidSystemBarsAppearance(const SystemBarsAppearance& appearance) noexcept;

} // namespace detail

} // namespace huxerui
