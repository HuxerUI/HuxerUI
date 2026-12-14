#include "linux_internal.h"

#include <dlfcn.h>
#include <gio/gio.h>
#include <glib-unix.h>
#include <gtk/gtk.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "application/global_shortcut_internal.h"

namespace huxerui::detail {

namespace {

constexpr const char* kPortalService = "org.freedesktop.portal.Desktop";
constexpr const char* kPortalObject = "/org/freedesktop/portal/desktop";
constexpr const char* kGlobalShortcutsInterface = "org.freedesktop.portal.GlobalShortcuts";
constexpr const char* kPortalRequestInterface = "org.freedesktop.portal.Request";
constexpr const char* kPortalSessionInterface = "org.freedesktop.portal.Session";
constexpr int kPortalProbeTimeoutMs = 1500;
constexpr int kPortalCallTimeoutMs = 30000;

struct XDisplay;
using XWindow = unsigned long;
using XKeySym = unsigned long;
using XTime = unsigned long;
using XKeyCode = unsigned char;

struct XKeyEvent {
  int type;
  unsigned long serial;
  int send_event;
  XDisplay* display;
  XWindow window;
  XWindow root;
  XWindow subwindow;
  XTime time;
  int x;
  int y;
  int x_root;
  int y_root;
  unsigned int state;
  unsigned int keycode;
  int same_screen;
};

struct XErrorEvent {
  int type;
  XDisplay* display;
  unsigned long resourceid;
  unsigned long serial;
  unsigned char error_code;
  unsigned char request_code;
  unsigned char minor_code;
};

union XEvent {
  int type;
  XKeyEvent xkey;
  long pad[24];
};

struct XModifierKeymap {
  int max_keypermod;
  XKeyCode* modifiermap;
};

using XErrorHandler = int (*)(XDisplay*, XErrorEvent*);

constexpr int kXKeyPress = 2;
constexpr int kXKeyRelease = 3;
constexpr unsigned char kXBadAccess = 10;
constexpr int kXGrabModeAsync = 1;
constexpr unsigned int kXShiftMask = 1U << 0U;
constexpr unsigned int kXLockMask = 1U << 1U;
constexpr unsigned int kXControlMask = 1U << 2U;
constexpr unsigned int kXMod1Mask = 1U << 3U;
constexpr unsigned int kXMod2Mask = 1U << 4U;
constexpr unsigned int kXMod3Mask = 1U << 5U;
constexpr unsigned int kXMod4Mask = 1U << 6U;
constexpr unsigned int kXMod5Mask = 1U << 7U;

struct X11Library {
  void* handle = nullptr;
  XDisplay* (*open_display)(const char*) = nullptr;
  int (*close_display)(XDisplay*) = nullptr;
  XWindow (*default_root_window)(XDisplay*) = nullptr;
  int (*connection_number)(XDisplay*) = nullptr;
  XKeySym (*string_to_keysym)(const char*) = nullptr;
  XKeyCode (*keysym_to_keycode)(XDisplay*, XKeySym) = nullptr;
  int (*grab_key)(XDisplay*, int, unsigned int, XWindow, int, int, int) = nullptr;
  int (*ungrab_key)(XDisplay*, int, unsigned int, XWindow) = nullptr;
  int (*sync)(XDisplay*, int) = nullptr;
  int (*flush)(XDisplay*) = nullptr;
  int (*pending)(XDisplay*) = nullptr;
  int (*next_event)(XDisplay*, XEvent*) = nullptr;
  int (*peek_event)(XDisplay*, XEvent*) = nullptr;
  XErrorHandler (*set_error_handler)(XErrorHandler) = nullptr;
  XModifierKeymap* (*get_modifier_mapping)(XDisplay*) = nullptr;
  int (*free_modifiermap)(XModifierKeymap*) = nullptr;

  bool Load() noexcept {
    if (handle != nullptr) {
      return true;
    }
    handle = dlopen("libX11.so.6", RTLD_LAZY | RTLD_LOCAL);
    if (handle == nullptr) {
      return false;
    }
    const auto load_symbol = [this]<class Fn>(Fn& target, const char* name) -> bool {
      target = reinterpret_cast<Fn>(dlsym(handle, name));
      return target != nullptr;
    };
    const bool ok = load_symbol(open_display, "XOpenDisplay") &&
                    load_symbol(close_display, "XCloseDisplay") &&
                    load_symbol(default_root_window, "XDefaultRootWindow") &&
                    load_symbol(connection_number, "XConnectionNumber") &&
                    load_symbol(string_to_keysym, "XStringToKeysym") &&
                    load_symbol(keysym_to_keycode, "XKeysymToKeycode") &&
                    load_symbol(grab_key, "XGrabKey") &&
                    load_symbol(ungrab_key, "XUngrabKey") &&
                    load_symbol(sync, "XSync") &&
                    load_symbol(flush, "XFlush") &&
                    load_symbol(pending, "XPending") &&
                    load_symbol(next_event, "XNextEvent") &&
                    load_symbol(peek_event, "XPeekEvent") &&
                    load_symbol(set_error_handler, "XSetErrorHandler") &&
                    load_symbol(get_modifier_mapping, "XGetModifierMapping") &&
                    load_symbol(free_modifiermap, "XFreeModifiermap");
    if (!ok) {
      dlclose(handle);
      handle = nullptr;
      return false;
    }
    return true;
  }

  ~X11Library() {
    if (handle != nullptr) {
      dlclose(handle);
      handle = nullptr;
    }
  }
};

std::mutex& X11ErrorMutex() {
  static std::mutex mutex;
  return mutex;
}

unsigned char g_x11_last_error_code = 0;

int TrapX11Error(XDisplay*, XErrorEvent* error) {
  if (error != nullptr) {
    g_x11_last_error_code = error->error_code;
  }
  return 0;
}

bool IsX11Session() noexcept {
  if (GdkDisplay* display = gdk_display_get_default(); display != nullptr) {
    const char* type_name = g_type_name(G_OBJECT_TYPE(display));
    return type_name != nullptr && std::strstr(type_name, "X11") != nullptr;
  }
  const char* display_env = std::getenv("DISPLAY");
  if (display_env == nullptr || display_env[0] == '\0') {
    return false;
  }
  const char* session_type = std::getenv("XDG_SESSION_TYPE");
  if (session_type != nullptr && std::strcmp(session_type, "wayland") == 0) {
    return false;
  }
  const char* wayland_display = std::getenv("WAYLAND_DISPLAY");
  if (wayland_display != nullptr && wayland_display[0] != '\0' &&
      (session_type == nullptr || std::strcmp(session_type, "x11") != 0)) {
    return false;
  }
  return true;
}

std::string SanitizeBusName(const char* unique_name) {
  std::string result = unique_name != nullptr ? unique_name : "";
  if (!result.empty() && result.front() == ':') {
    result.erase(result.begin());
  }
  std::replace(result.begin(), result.end(), '.', '_');
  return result;
}

std::string NextToken(std::string_view prefix) {
  static std::atomic<std::uint64_t> counter = 1;
  return std::string(prefix) + "_" + std::to_string(static_cast<unsigned long long>(getpid())) + "_" +
         std::to_string(counter.fetch_add(1));
}

bool ProbeGlobalShortcutsPortal(GDBusConnection* connection) noexcept {
  if (connection == nullptr) {
    return false;
  }
  GError* error = nullptr;
  GVariant* reply = g_dbus_connection_call_sync(
      connection,
      kPortalService,
      kPortalObject,
      "org.freedesktop.DBus.Properties",
      "Get",
      g_variant_new("(ss)", kGlobalShortcutsInterface, "version"),
      G_VARIANT_TYPE("(v)"),
      G_DBUS_CALL_FLAGS_NONE,
      kPortalProbeTimeoutMs,
      nullptr,
      &error
  );
  if (error != nullptr) {
    g_error_free(error);
  }
  if (reply == nullptr) {
    return false;
  }
  GVariant* boxed = nullptr;
  g_variant_get(reply, "(v)", &boxed);
  bool supported = false;
  if (boxed != nullptr && g_variant_is_of_type(boxed, G_VARIANT_TYPE_UINT32)) {
    supported = g_variant_get_uint32(boxed) >= 1U;
  }
  if (boxed != nullptr) {
    g_variant_unref(boxed);
  }
  g_variant_unref(reply);
  return supported;
}

std::vector<GlobalShortcutBinding> ParsePortalShortcuts(
    GVariant* shortcuts_variant,
    const std::vector<ResolvedGlobalShortcut>* declared_order
) {
  std::unordered_map<std::string, std::string> descriptions;
  if (shortcuts_variant != nullptr && g_variant_is_of_type(shortcuts_variant, G_VARIANT_TYPE("a(sa{sv})"))) {
    GVariantIter iter;
    g_variant_iter_init(&iter, shortcuts_variant);
    const char* shortcut_id = nullptr;
    GVariant* props = nullptr;
    while (g_variant_iter_next(&iter, "(&s@a{sv})", &shortcut_id, &props)) {
      std::string trigger_description;
      if (props != nullptr) {
        const char* trigger_str = nullptr;
        if (g_variant_lookup(props, "trigger_description", "&s", &trigger_str) && trigger_str != nullptr) {
          trigger_description = trigger_str;
        }
        g_variant_unref(props);
      }
      if (shortcut_id != nullptr) {
        descriptions[shortcut_id] = std::move(trigger_description);
      }
    }
  }

  std::vector<GlobalShortcutBinding> bindings;
  if (declared_order != nullptr) {
    bindings.reserve(declared_order->size());
    for (const ResolvedGlobalShortcut& shortcut : *declared_order) {
      const auto found = descriptions.find(shortcut.identifier);
      const std::string trigger_desc = found != descriptions.end() ? found->second : std::string{};
      bindings.push_back(GlobalShortcutBinding{
          .identifier = shortcut.identifier,
          .status = trigger_desc.empty() ? GlobalShortcutStatus::Unbound : GlobalShortcutStatus::Bound,
          .trigger = std::nullopt,
          .trigger_description = trigger_desc,
      });
    }
    return bindings;
  }

  bindings.reserve(descriptions.size());
  for (const auto& [identifier, trigger_desc] : descriptions) {
    bindings.push_back(GlobalShortcutBinding{
        .identifier = identifier,
        .status = trigger_desc.empty() ? GlobalShortcutStatus::Unbound : GlobalShortcutStatus::Bound,
        .trigger = std::nullopt,
        .trigger_description = trigger_desc,
    });
  }
  return bindings;
}

} // namespace

std::optional<std::string> MapLinuxGlobalShortcutKeySymName(Key key) {
  if (key >= Key::A && key <= Key::Z) {
    return std::string(1, static_cast<char>('a' + static_cast<int>(key) - static_cast<int>(Key::A)));
  }
  if (key >= Key::Digit0 && key <= Key::Digit9) {
    return std::string(1, static_cast<char>('0' + static_cast<int>(key) - static_cast<int>(Key::Digit0)));
  }
  if (key >= Key::F1 && key <= Key::F24) {
    return "F" + std::to_string(1 + static_cast<int>(key) - static_cast<int>(Key::F1));
  }
  if (key >= Key::Numpad0 && key <= Key::Numpad9) {
    return "KP_" + std::to_string(static_cast<int>(key) - static_cast<int>(Key::Numpad0));
  }
  switch (key) {
  case Key::Backspace: return "BackSpace";
  case Key::Tab: return "Tab";
  case Key::Enter: return "Return";
  case Key::Escape: return "Escape";
  case Key::Space: return "space";
  case Key::Insert: return "Insert";
  case Key::Delete: return "Delete";
  case Key::Home: return "Home";
  case Key::End: return "End";
  case Key::PageUp: return "Page_Up";
  case Key::PageDown: return "Page_Down";
  case Key::ArrowLeft: return "Left";
  case Key::ArrowRight: return "Right";
  case Key::ArrowUp: return "Up";
  case Key::ArrowDown: return "Down";
  case Key::Backquote: return "grave";
  case Key::Minus: return "minus";
  case Key::Equal: return "equal";
  case Key::BracketLeft: return "bracketleft";
  case Key::BracketRight: return "bracketright";
  case Key::Backslash: return "backslash";
  case Key::Semicolon: return "semicolon";
  case Key::Quote: return "apostrophe";
  case Key::Comma: return "comma";
  case Key::Period: return "period";
  case Key::Slash: return "slash";
  case Key::IntlYen: return "yen";
  case Key::PrintScreen: return "Print";
  case Key::Pause: return "Pause";
  case Key::ContextMenu: return "Menu";
  case Key::Help: return "Help";
  case Key::NumpadDecimal: return "KP_Decimal";
  case Key::NumpadDivide: return "KP_Divide";
  case Key::NumpadMultiply: return "KP_Multiply";
  case Key::NumpadSubtract: return "KP_Subtract";
  case Key::NumpadAdd: return "KP_Add";
  case Key::NumpadEnter: return "KP_Enter";
  case Key::NumpadEqual: return "KP_Equal";
  case Key::NumpadComma: return "KP_Separator";
  case Key::NumpadClear: return "KP_Begin";
  default: return std::nullopt;
  }
}

std::optional<std::string> FormatXdgGlobalShortcutTrigger(const KeyCombination& combination) {
  const std::optional<std::string> keysym = MapLinuxGlobalShortcutKeySymName(combination.key);
  if (!keysym.has_value()) {
    return std::nullopt;
  }
  std::string trigger;
  if (combination.modifiers.control) {
    trigger += "CTRL+";
  }
  if (combination.modifiers.alt) {
    trigger += "ALT+";
  }
  if (combination.modifiers.shift) {
    trigger += "SHIFT+";
  }
  if (combination.modifiers.meta) {
    trigger += "LOGO+";
  }
  trigger += *keysym;
  return trigger;
}

namespace {

struct LinuxGlobalShortcutImpl final : public std::enable_shared_from_this<LinuxGlobalShortcutImpl> {
  enum class Backend {
    None,
    Portal,
    X11,
  };

  struct X11Binding {
    std::string identifier;
    KeyCombination trigger;
    XKeyCode keycode = 0;
    unsigned int modifiers = 0;
  };

  struct PortalRequest {
    std::weak_ptr<LinuxGlobalShortcutImpl> owner;
    guint subscription_id = 0;
    bool finished = false;
    std::function<void(guint32, GVariant*)> on_response;
  };

  ~LinuxGlobalShortcutImpl() {
    Destroy();
  }

  void EnsureBackendProbed() noexcept {
    if (probed) {
      return;
    }
    probed = true;

    GError* error = nullptr;
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (error != nullptr) {
      g_error_free(error);
    }
    if (bus != nullptr) {
      if (ProbeGlobalShortcutsPortal(bus)) {
        dbus_connection = bus;
        backend = Backend::Portal;
        return;
      }
      g_object_unref(bus);
    }

    if (IsX11Session() && x11.Load()) {
      backend = Backend::X11;
    }
  }

  GlobalShortcutCapabilities QueryCapabilities() noexcept {
    EnsureBackendProbed();
    if (backend == Backend::Portal) {
      return GlobalShortcutCapabilities{
          .available = true,
          .system_managed_bindings = true,
      };
    }
    if (backend == Backend::X11) {
      return GlobalShortcutCapabilities{
          .available = true,
          .system_managed_bindings = false,
      };
    }
    return {};
  }

  // --- Portal implementation ---

  void EnsurePortalSignals() {
    if (dbus_connection == nullptr) {
      return;
    }
    if (activated_sub_id == 0) {
      activated_sub_id = g_dbus_connection_signal_subscribe(
          dbus_connection,
          kPortalService,
          kGlobalShortcutsInterface,
          "Activated",
          kPortalObject,
          nullptr,
          G_DBUS_SIGNAL_FLAGS_NONE,
          &LinuxGlobalShortcutImpl::OnPortalActivated,
          this,
          nullptr
      );
    }
    if (changed_sub_id == 0) {
      changed_sub_id = g_dbus_connection_signal_subscribe(
          dbus_connection,
          kPortalService,
          kGlobalShortcutsInterface,
          "ShortcutsChanged",
          kPortalObject,
          nullptr,
          G_DBUS_SIGNAL_FLAGS_NONE,
          &LinuxGlobalShortcutImpl::OnPortalShortcutsChanged,
          this,
          nullptr
      );
    }
  }

  void ClosePortalSession() noexcept {
    if (dbus_connection != nullptr && !portal_session_handle.empty()) {
      g_dbus_connection_call(
          dbus_connection,
          kPortalService,
          portal_session_handle.c_str(),
          kPortalSessionInterface,
          "Close",
          nullptr,
          nullptr,
          G_DBUS_CALL_FLAGS_NONE,
          -1,
          nullptr,
          nullptr,
          nullptr
      );
    }
    portal_session_handle.clear();
    portal_declared_shortcuts.clear();
  }

  void CancelActivePortalRequest() noexcept {
    if (active_portal_request) {
      active_portal_request->finished = true;
      if (dbus_connection != nullptr && active_portal_request->subscription_id != 0) {
        g_dbus_connection_signal_unsubscribe(dbus_connection, active_portal_request->subscription_id);
        active_portal_request->subscription_id = 0;
      }
      active_portal_request.reset();
    }
  }

  static void OnPortalRequestResponse(
      GDBusConnection* connection,
      const gchar*,
      const gchar*,
      const gchar*,
      const gchar*,
      GVariant* parameters,
      gpointer user_data
  ) {
    auto* raw_request = static_cast<std::shared_ptr<PortalRequest>*>(user_data);
    if (raw_request == nullptr || !*raw_request) {
      return;
    }
    std::shared_ptr<PortalRequest> request = *raw_request;
    if (request->finished) {
      return;
    }
    request->finished = true;
    if (connection != nullptr && request->subscription_id != 0) {
      g_dbus_connection_signal_unsubscribe(connection, request->subscription_id);
      request->subscription_id = 0;
    }
    guint32 response_code = 2;
    GVariant* results = nullptr;
    if (parameters != nullptr && g_variant_is_of_type(parameters, G_VARIANT_TYPE("(ua{sv})"))) {
      g_variant_get(parameters, "(u@a{sv})", &response_code, &results);
    }
    if (auto owner = request->owner.lock()) {
      if (owner->active_portal_request == request) {
        owner->active_portal_request.reset();
      }
      if (request->on_response) {
        request->on_response(response_code, results);
      }
    }
    if (results != nullptr) {
      g_variant_unref(results);
    }
  }

  static void DestroyPortalRequestData(gpointer user_data) {
    delete static_cast<std::shared_ptr<PortalRequest>*>(user_data);
  }

  void SendPortalRequest(
      const char* method_name,
      GVariant* parameters,
      const std::string& handle_token,
      std::function<void(guint32, GVariant*)> on_response
  ) {
    CancelActivePortalRequest();
    const char* unique_name = g_dbus_connection_get_unique_name(dbus_connection);
    const std::string request_path =
        "/org/freedesktop/portal/desktop/request/" + SanitizeBusName(unique_name) + "/" + handle_token;

    auto request = std::make_shared<PortalRequest>();
    request->owner = weak_from_this();
    request->on_response = std::move(on_response);
    active_portal_request = request;

    request->subscription_id = g_dbus_connection_signal_subscribe(
        dbus_connection,
        kPortalService,
        kPortalRequestInterface,
        "Response",
        request_path.c_str(),
        nullptr,
        G_DBUS_SIGNAL_FLAGS_NONE,
        &LinuxGlobalShortcutImpl::OnPortalRequestResponse,
        new std::shared_ptr<PortalRequest>(request),
        &LinuxGlobalShortcutImpl::DestroyPortalRequestData
    );

    auto* call_data = new std::shared_ptr<PortalRequest>(request);
    g_dbus_connection_call(
        dbus_connection,
        kPortalService,
        kPortalObject,
        kGlobalShortcutsInterface,
        method_name,
        parameters,
        G_VARIANT_TYPE("(o)"),
        G_DBUS_CALL_FLAGS_NONE,
        kPortalCallTimeoutMs,
        nullptr,
        [](GObject* source, GAsyncResult* result, gpointer user_data) {
          std::unique_ptr<std::shared_ptr<PortalRequest>> holder(static_cast<std::shared_ptr<PortalRequest>*>(user_data));
          std::shared_ptr<PortalRequest> req = holder ? *holder : nullptr;
          GError* error = nullptr;
          GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
          if (reply != nullptr) {
            g_variant_unref(reply);
          }
          if (error != nullptr) {
            g_error_free(error);
            if (req && !req->finished) {
              req->finished = true;
              if (auto owner = req->owner.lock()) {
                if (owner->dbus_connection != nullptr && req->subscription_id != 0) {
                  g_dbus_connection_signal_unsubscribe(owner->dbus_connection, req->subscription_id);
                  req->subscription_id = 0;
                }
                if (owner->active_portal_request == req) {
                  owner->active_portal_request.reset();
                }
                if (req->on_response) {
                  req->on_response(2U, nullptr);
                }
              }
            }
          }
        },
        call_data
    );
  }

  std::function<void()> SetShortcutsPortal(std::vector<ResolvedGlobalShortcut> shortcuts,
                                           GlobalShortcutSetCompletion completion) {
    ClosePortalSession();
    if (shortcuts.empty()) {
      completion({});
      return {};
    }
    EnsurePortalSignals();

    const std::string handle_token = NextToken("huxerui_gs_create");
    const std::string session_token = NextToken("huxerui_gs_session");

    GVariantBuilder options;
    g_variant_builder_init(&options, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&options, "{sv}", "handle_token", g_variant_new_string(handle_token.c_str()));
    g_variant_builder_add(&options, "{sv}", "session_handle_token", g_variant_new_string(session_token.c_str()));

    auto shared_shortcuts = std::make_shared<std::vector<ResolvedGlobalShortcut>>(std::move(shortcuts));
    auto shared_completion = std::make_shared<GlobalShortcutSetCompletion>(std::move(completion));
    std::weak_ptr<LinuxGlobalShortcutImpl> weak = weak_from_this();

    SendPortalRequest(
        "CreateSession",
        g_variant_new("(a{sv})", &options),
        handle_token,
        [weak, shared_shortcuts, shared_completion](guint32 response_code, GVariant* results) {
          const std::shared_ptr<LinuxGlobalShortcutImpl> self = weak.lock();
          if (!self) {
            return;
          }
          const auto finish_all = [&](GlobalShortcutStatus status) {
            std::vector<GlobalShortcutBinding> bindings;
            bindings.reserve(shared_shortcuts->size());
            for (const ResolvedGlobalShortcut& shortcut : *shared_shortcuts) {
              bindings.push_back(GlobalShortcutBinding{
                  .identifier = shortcut.identifier,
                  .status = status,
                  .trigger = std::nullopt,
                  .trigger_description = {},
              });
            }
            if (*shared_completion) {
              (*shared_completion)(std::move(bindings));
            }
          };

          if (response_code == 1U) {
            finish_all(GlobalShortcutStatus::Denied);
            return;
          }
          const char* session_handle = nullptr;
          if (response_code != 0U || results == nullptr ||
              !g_variant_lookup(results, "session_handle", "&s", &session_handle) || session_handle == nullptr ||
              session_handle[0] == '\0') {
            finish_all(GlobalShortcutStatus::Failed);
            return;
          }
          self->portal_session_handle = session_handle;
          self->portal_declared_shortcuts = *shared_shortcuts;

          const std::string bind_token = NextToken("huxerui_gs_bind");
          GVariantBuilder shortcuts_builder;
          g_variant_builder_init(&shortcuts_builder, G_VARIANT_TYPE("a(sa{sv})"));
          for (const ResolvedGlobalShortcut& shortcut : *shared_shortcuts) {
            GVariantBuilder props;
            g_variant_builder_init(&props, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&props, "{sv}", "description", g_variant_new_string(shortcut.description.c_str()));
            if (shortcut.preferred_trigger.has_value()) {
              if (const std::optional<std::string> trigger =
                      FormatXdgGlobalShortcutTrigger(*shortcut.preferred_trigger)) {
                g_variant_builder_add(&props, "{sv}", "preferred_trigger", g_variant_new_string(trigger->c_str()));
              }
            }
            g_variant_builder_add(&shortcuts_builder, "(sa{sv})", shortcut.identifier.c_str(), &props);
          }

          GVariantBuilder bind_options;
          g_variant_builder_init(&bind_options, G_VARIANT_TYPE("a{sv}"));
          g_variant_builder_add(&bind_options, "{sv}", "handle_token", g_variant_new_string(bind_token.c_str()));

          self->SendPortalRequest(
              "BindShortcuts",
              g_variant_new("(oa(sa{sv})sa{sv})", self->portal_session_handle.c_str(), &shortcuts_builder, "",
                            &bind_options),
              bind_token,
              [weak, shared_shortcuts, shared_completion](guint32 bind_response, GVariant* bind_results) {
                const std::shared_ptr<LinuxGlobalShortcutImpl> active = weak.lock();
                if (!active) {
                  return;
                }
                if (bind_response == 0U && bind_results != nullptr) {
                  GVariant* shortcuts_out = g_variant_lookup_value(bind_results, "shortcuts", G_VARIANT_TYPE("a(sa{sv})"));
                  std::vector<GlobalShortcutBinding> bindings =
                      ParsePortalShortcuts(shortcuts_out, shared_shortcuts.get());
                  if (shortcuts_out != nullptr) {
                    g_variant_unref(shortcuts_out);
                  }
                  if (*shared_completion) {
                    (*shared_completion)(std::move(bindings));
                  }
                  return;
                }
                const GlobalShortcutStatus status =
                    bind_response == 1U ? GlobalShortcutStatus::Denied : GlobalShortcutStatus::Failed;
                std::vector<GlobalShortcutBinding> bindings;
                bindings.reserve(shared_shortcuts->size());
                for (const ResolvedGlobalShortcut& shortcut : *shared_shortcuts) {
                  bindings.push_back(GlobalShortcutBinding{
                      .identifier = shortcut.identifier,
                      .status = status,
                      .trigger = std::nullopt,
                      .trigger_description = {},
                  });
                }
                if (*shared_completion) {
                  (*shared_completion)(std::move(bindings));
                }
              }
          );
        }
    );

    return [weak]() {
      if (const std::shared_ptr<LinuxGlobalShortcutImpl> self = weak.lock()) {
        self->CancelActivePortalRequest();
      }
    };
  }

  static void OnPortalActivated(
      GDBusConnection*,
      const gchar*,
      const gchar*,
      const gchar*,
      const gchar*,
      GVariant* parameters,
      gpointer user_data
  ) {
    auto* self = static_cast<LinuxGlobalShortcutImpl*>(user_data);
    if (self == nullptr || parameters == nullptr || !g_variant_is_of_type(parameters, G_VARIANT_TYPE("(osta{sv})"))) {
      return;
    }
    const char* session_handle = nullptr;
    const char* shortcut_id = nullptr;
    guint64 timestamp = 0;
    GVariant* options = nullptr;
    g_variant_get(parameters, "(&o&st@a{sv})", &session_handle, &shortcut_id, &timestamp, &options);
    (void)timestamp;
    if (options != nullptr) {
      g_variant_unref(options);
    }
    if (session_handle == nullptr || shortcut_id == nullptr || self->portal_session_handle != session_handle) {
      return;
    }
    if (self->callbacks.on_activated) {
      try {
        self->callbacks.on_activated(shortcut_id);
      } catch (...) {
      }
    }
  }

  static void OnPortalShortcutsChanged(
      GDBusConnection*,
      const gchar*,
      const gchar*,
      const gchar*,
      const gchar*,
      GVariant* parameters,
      gpointer user_data
  ) {
    auto* self = static_cast<LinuxGlobalShortcutImpl*>(user_data);
    if (self == nullptr || parameters == nullptr ||
        !g_variant_is_of_type(parameters, G_VARIANT_TYPE("(oa(sa{sv}))"))) {
      return;
    }
    const char* session_handle = nullptr;
    GVariant* shortcuts = nullptr;
    g_variant_get(parameters, "(&o@a(sa{sv}))", &session_handle, &shortcuts);
    if (session_handle != nullptr && self->portal_session_handle == session_handle &&
        self->callbacks.on_bindings_changed) {
      std::vector<GlobalShortcutBinding> bindings =
          ParsePortalShortcuts(shortcuts, self->portal_declared_shortcuts.empty() ? nullptr : &self->portal_declared_shortcuts);
      try {
        self->callbacks.on_bindings_changed(std::move(bindings));
      } catch (...) {
      }
    }
    if (shortcuts != nullptr) {
      g_variant_unref(shortcuts);
    }
  }

  // --- X11 fallback implementation ---

  bool EnsureX11Display() {
    if (x11_display != nullptr) {
      return true;
    }
    if (!x11.Load()) {
      return false;
    }
    x11_display = x11.open_display(nullptr);
    if (x11_display == nullptr) {
      return false;
    }
    x11_root = x11.default_root_window(x11_display);
    ResolveX11LockMasks();
    const int fd = x11.connection_number(x11_display);
    if (fd >= 0) {
      x11_fd_source_id = g_unix_fd_add(fd, G_IO_IN, &LinuxGlobalShortcutImpl::OnX11Readable, this);
    }
    return true;
  }

  void ResolveX11LockMasks() {
    x11_num_lock_mask = 0;
    x11_scroll_lock_mask = 0;
    const XKeySym num_lock_sym = x11.string_to_keysym("Num_Lock");
    const XKeySym scroll_lock_sym = x11.string_to_keysym("Scroll_Lock");
    const XKeyCode num_lock_code = num_lock_sym != 0 ? x11.keysym_to_keycode(x11_display, num_lock_sym) : 0;
    const XKeyCode scroll_lock_code = scroll_lock_sym != 0 ? x11.keysym_to_keycode(x11_display, scroll_lock_sym) : 0;
    XModifierKeymap* modmap = x11.get_modifier_mapping(x11_display);
    if (modmap == nullptr) {
      return;
    }
    constexpr unsigned int kMasks[8] = {
        kXShiftMask, kXLockMask, kXControlMask, kXMod1Mask, kXMod2Mask, kXMod3Mask, kXMod4Mask, kXMod5Mask,
    };
    for (int mod = 0; mod < 8; ++mod) {
      for (int idx = 0; idx < modmap->max_keypermod; ++idx) {
        const XKeyCode code = modmap->modifiermap[mod * modmap->max_keypermod + idx];
        if (code == 0) {
          continue;
        }
        if (num_lock_code != 0 && code == num_lock_code) {
          x11_num_lock_mask |= kMasks[mod];
        }
        if (scroll_lock_code != 0 && code == scroll_lock_code) {
          x11_scroll_lock_mask |= kMasks[mod];
        }
      }
    }
    x11.free_modifiermap(modmap);

    x11_ignored_masks.clear();
    const unsigned int candidates[3] = {kXLockMask, x11_num_lock_mask, x11_scroll_lock_mask};
    for (unsigned int combo = 0; combo < 8U; ++combo) {
      unsigned int mask = 0;
      for (int bit = 0; bit < 3; ++bit) {
        if ((combo & (1U << bit)) != 0U) {
          mask |= candidates[bit];
        }
      }
      if (std::find(x11_ignored_masks.begin(), x11_ignored_masks.end(), mask) == x11_ignored_masks.end()) {
        x11_ignored_masks.push_back(mask);
      }
    }
  }

  unsigned int MapX11Modifiers(const KeyModifiers& modifiers) const noexcept {
    unsigned int mask = 0;
    if (modifiers.shift) {
      mask |= kXShiftMask;
    }
    if (modifiers.control) {
      mask |= kXControlMask;
    }
    if (modifiers.alt) {
      mask |= kXMod1Mask;
    }
    if (modifiers.meta) {
      mask |= kXMod4Mask;
    }
    return mask;
  }

  bool GrabX11Key(XKeyCode keycode, unsigned int modifiers, bool& conflict) {
    conflict = false;
    std::lock_guard lock(X11ErrorMutex());
    g_x11_last_error_code = 0;
    XErrorHandler previous = x11.set_error_handler(&TrapX11Error);

    std::vector<unsigned int> grabbed;
    grabbed.reserve(x11_ignored_masks.size());
    bool ok = true;
    for (unsigned int ignored : x11_ignored_masks) {
      const unsigned int full_mask = modifiers | ignored;
      g_x11_last_error_code = 0;
      x11.grab_key(x11_display, static_cast<int>(keycode), full_mask, x11_root, 0, kXGrabModeAsync, kXGrabModeAsync);
      x11.sync(x11_display, 0);
      if (g_x11_last_error_code != 0) {
        if (g_x11_last_error_code == kXBadAccess) {
          conflict = true;
        }
        ok = false;
        break;
      }
      grabbed.push_back(full_mask);
    }

    if (!ok) {
      for (unsigned int full_mask : grabbed) {
        x11.ungrab_key(x11_display, static_cast<int>(keycode), full_mask, x11_root);
      }
      x11.sync(x11_display, 0);
    }

    x11.set_error_handler(previous);
    return ok;
  }

  void UngrabX11Key(XKeyCode keycode, unsigned int modifiers) noexcept {
    if (x11_display == nullptr) {
      return;
    }
    for (unsigned int ignored : x11_ignored_masks) {
      x11.ungrab_key(x11_display, static_cast<int>(keycode), modifiers | ignored, x11_root);
    }
  }

  void UngrabAllX11() noexcept {
    if (x11_display != nullptr) {
      for (const X11Binding& binding : x11_bindings) {
        UngrabX11Key(binding.keycode, binding.modifiers);
      }
      x11.flush(x11_display);
    }
    x11_bindings.clear();
    x11_pressed_keys.clear();
  }

  void DrainX11Events() {
    if (x11_display == nullptr) {
      return;
    }
    const unsigned int lock_mask = kXLockMask | x11_num_lock_mask | x11_scroll_lock_mask;
    const unsigned int relevant_mask = kXShiftMask | kXControlMask | kXMod1Mask | kXMod4Mask;
    while (x11.pending(x11_display) > 0) {
      XEvent event{};
      x11.next_event(x11_display, &event);
      if (event.type == kXKeyRelease) {
        if (x11.pending(x11_display) > 0) {
          XEvent next{};
          x11.peek_event(x11_display, &next);
          if (next.type == kXKeyPress && next.xkey.keycode == event.xkey.keycode &&
              next.xkey.time == event.xkey.time) {
            x11.next_event(x11_display, &next);
            continue;
          }
        }
        x11_pressed_keys.erase(static_cast<XKeyCode>(event.xkey.keycode));
        continue;
      }
      if (event.type == kXKeyPress) {
        const auto keycode = static_cast<XKeyCode>(event.xkey.keycode);
        if (!x11_pressed_keys.insert(keycode).second) {
          continue;
        }
        const unsigned int state = (event.xkey.state & ~lock_mask) & relevant_mask;
        for (const X11Binding& binding : x11_bindings) {
          if (binding.keycode == keycode && binding.modifiers == state) {
            if (callbacks.on_activated) {
              try {
                callbacks.on_activated(binding.identifier);
              } catch (...) {
              }
            }
            break;
          }
        }
      }
    }
  }

  static gboolean OnX11Readable(gint, GIOCondition, gpointer user_data) {
    auto* self = static_cast<LinuxGlobalShortcutImpl*>(user_data);
    if (self != nullptr) {
      self->DrainX11Events();
    }
    return G_SOURCE_CONTINUE;
  }

  std::function<void()> SetShortcutsX11(std::vector<ResolvedGlobalShortcut> shortcuts,
                                        GlobalShortcutSetCompletion completion) {
    if (shortcuts.empty()) {
      UngrabAllX11();
      completion({});
      return {};
    }
    if (!EnsureX11Display()) {
      std::vector<GlobalShortcutBinding> failed;
      failed.reserve(shortcuts.size());
      for (const ResolvedGlobalShortcut& shortcut : shortcuts) {
        failed.push_back(GlobalShortcutBinding{
            .identifier = shortcut.identifier,
            .status = GlobalShortcutStatus::Failed,
            .trigger = std::nullopt,
            .trigger_description = {},
        });
      }
      completion(std::move(failed));
      return {};
    }

    std::unordered_map<std::string, std::optional<KeyCombination>> desired_triggers;
    desired_triggers.reserve(shortcuts.size());
    for (const ResolvedGlobalShortcut& shortcut : shortcuts) {
      desired_triggers.emplace(shortcut.identifier, shortcut.preferred_trigger);
    }

    std::unordered_map<std::string, X11Binding> retained;
    for (const X11Binding& active : x11_bindings) {
      const auto desired = desired_triggers.find(active.identifier);
      if (desired == desired_triggers.end() || !desired->second.has_value() || *desired->second != active.trigger) {
        UngrabX11Key(active.keycode, active.modifiers);
      } else {
        retained.emplace(active.identifier, active);
      }
    }
    x11_bindings.clear();
    for (auto& [identifier, binding] : retained) {
      (void)identifier;
      x11_bindings.push_back(std::move(binding));
    }

    std::vector<GlobalShortcutBinding> results;
    results.reserve(shortcuts.size());
    for (const ResolvedGlobalShortcut& shortcut : shortcuts) {
      if (!shortcut.preferred_trigger.has_value()) {
        results.push_back(GlobalShortcutBinding{
            .identifier = shortcut.identifier,
            .status = GlobalShortcutStatus::Unbound,
            .trigger = std::nullopt,
            .trigger_description = {},
        });
        continue;
      }

      const KeyCombination trigger = *shortcut.preferred_trigger;
      const auto existing = std::find_if(x11_bindings.begin(), x11_bindings.end(), [&](const X11Binding& entry) {
        return entry.identifier == shortcut.identifier && entry.trigger == trigger;
      });
      if (existing != x11_bindings.end()) {
        results.push_back(GlobalShortcutBinding{
            .identifier = shortcut.identifier,
            .status = GlobalShortcutStatus::Bound,
            .trigger = trigger,
            .trigger_description = FormatKeyCombination(trigger),
        });
        continue;
      }

      const std::optional<std::string> keysym_name = MapLinuxGlobalShortcutKeySymName(trigger.key);
      if (!keysym_name.has_value()) {
        results.push_back(GlobalShortcutBinding{
            .identifier = shortcut.identifier,
            .status = GlobalShortcutStatus::Unsupported,
            .trigger = std::nullopt,
            .trigger_description = {},
        });
        continue;
      }
      const XKeySym keysym = x11.string_to_keysym(keysym_name->c_str());
      const XKeyCode keycode = keysym != 0 ? x11.keysym_to_keycode(x11_display, keysym) : 0;
      if (keycode == 0) {
        results.push_back(GlobalShortcutBinding{
            .identifier = shortcut.identifier,
            .status = GlobalShortcutStatus::Unsupported,
            .trigger = std::nullopt,
            .trigger_description = {},
        });
        continue;
      }

      const unsigned int modifiers = MapX11Modifiers(trigger.modifiers);
      const bool duplicate_local = std::any_of(x11_bindings.begin(), x11_bindings.end(), [&](const X11Binding& entry) {
        return entry.keycode == keycode && entry.modifiers == modifiers;
      });
      if (duplicate_local) {
        results.push_back(GlobalShortcutBinding{
            .identifier = shortcut.identifier,
            .status = GlobalShortcutStatus::Conflict,
            .trigger = std::nullopt,
            .trigger_description = {},
        });
        continue;
      }

      bool conflict = false;
      if (GrabX11Key(keycode, modifiers, conflict)) {
        x11_bindings.push_back(X11Binding{
            .identifier = shortcut.identifier,
            .trigger = trigger,
            .keycode = keycode,
            .modifiers = modifiers,
        });
        results.push_back(GlobalShortcutBinding{
            .identifier = shortcut.identifier,
            .status = GlobalShortcutStatus::Bound,
            .trigger = trigger,
            .trigger_description = FormatKeyCombination(trigger),
        });
      } else {
        results.push_back(GlobalShortcutBinding{
            .identifier = shortcut.identifier,
            .status = conflict ? GlobalShortcutStatus::Conflict : GlobalShortcutStatus::Failed,
            .trigger = std::nullopt,
            .trigger_description = {},
        });
      }
    }

    x11.flush(x11_display);
    completion(std::move(results));
    return {};
  }

  void Destroy() noexcept {
    callbacks = {};
    CancelActivePortalRequest();
    ClosePortalSession();
    if (dbus_connection != nullptr) {
      if (activated_sub_id != 0) {
        g_dbus_connection_signal_unsubscribe(dbus_connection, activated_sub_id);
        activated_sub_id = 0;
      }
      if (changed_sub_id != 0) {
        g_dbus_connection_signal_unsubscribe(dbus_connection, changed_sub_id);
        changed_sub_id = 0;
      }
      g_object_unref(dbus_connection);
      dbus_connection = nullptr;
    }

    if (x11_fd_source_id != 0) {
      g_source_remove(x11_fd_source_id);
      x11_fd_source_id = 0;
    }
    UngrabAllX11();
    if (x11_display != nullptr) {
      x11.close_display(x11_display);
      x11_display = nullptr;
    }
  }

  bool probed = false;
  Backend backend = Backend::None;
  GlobalShortcutTransportCallbacks callbacks;

  GDBusConnection* dbus_connection = nullptr;
  guint activated_sub_id = 0;
  guint changed_sub_id = 0;
  std::string portal_session_handle;
  std::vector<ResolvedGlobalShortcut> portal_declared_shortcuts;
  std::shared_ptr<PortalRequest> active_portal_request;

  X11Library x11;
  XDisplay* x11_display = nullptr;
  XWindow x11_root = 0;
  guint x11_fd_source_id = 0;
  unsigned int x11_num_lock_mask = 0;
  unsigned int x11_scroll_lock_mask = 0;
  std::vector<unsigned int> x11_ignored_masks{0};
  std::vector<X11Binding> x11_bindings;
  std::unordered_set<XKeyCode> x11_pressed_keys;
};

class LinuxGlobalShortcutTransport final : public GlobalShortcutTransport {
public:
  LinuxGlobalShortcutTransport() : impl_(std::make_shared<LinuxGlobalShortcutImpl>()) {}
  ~LinuxGlobalShortcutTransport() override {
    Disconnect();
  }
  LinuxGlobalShortcutTransport(const LinuxGlobalShortcutTransport&) = delete;
  LinuxGlobalShortcutTransport& operator=(const LinuxGlobalShortcutTransport&) = delete;

  GlobalShortcutCapabilities Capabilities() const noexcept override {
    return impl_->QueryCapabilities();
  }

  void SetCallbacks(GlobalShortcutTransportCallbacks callbacks) override {
    impl_->callbacks = std::move(callbacks);
  }

  std::function<void()> SetShortcuts(std::vector<ResolvedGlobalShortcut> shortcuts,
                                     GlobalShortcutSetCompletion completion) override {
    impl_->EnsureBackendProbed();
    if (impl_->backend == LinuxGlobalShortcutImpl::Backend::Portal) {
      return impl_->SetShortcutsPortal(std::move(shortcuts), std::move(completion));
    }
    if (impl_->backend == LinuxGlobalShortcutImpl::Backend::X11) {
      return impl_->SetShortcutsX11(std::move(shortcuts), std::move(completion));
    }
    std::vector<GlobalShortcutBinding> unavailable;
    unavailable.reserve(shortcuts.size());
    for (const ResolvedGlobalShortcut& shortcut : shortcuts) {
      unavailable.push_back(GlobalShortcutBinding{
          .identifier = shortcut.identifier,
          .status = GlobalShortcutStatus::Unavailable,
          .trigger = std::nullopt,
          .trigger_description = {},
      });
    }
    completion(std::move(unavailable));
    return {};
  }

  std::function<void()> Clear(GlobalShortcutClearCompletion completion) override {
    impl_->EnsureBackendProbed();
    if (impl_->backend == LinuxGlobalShortcutImpl::Backend::Portal) {
      impl_->CancelActivePortalRequest();
      impl_->ClosePortalSession();
    } else if (impl_->backend == LinuxGlobalShortcutImpl::Backend::X11) {
      impl_->UngrabAllX11();
    }
    completion();
    return {};
  }

  void Disconnect() noexcept override {
    if (impl_) {
      impl_->Destroy();
    }
  }

private:
  std::shared_ptr<LinuxGlobalShortcutImpl> impl_;
};

} // namespace

std::shared_ptr<GlobalShortcutTransport> CreateLinuxGlobalShortcutTransport() {
  return std::make_shared<LinuxGlobalShortcutTransport>();
}

} // namespace huxerui::detail
