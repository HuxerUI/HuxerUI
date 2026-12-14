#include "win32_application_internal.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "application/global_shortcut_internal.h"

namespace huxerui::detail {

namespace {

constexpr int kMaxWin32HotKeyId = 0xBFFF;

class Win32GlobalShortcutTransport final : public GlobalShortcutTransport {
public:
  Win32GlobalShortcutTransport() = default;
  ~Win32GlobalShortcutTransport() override {
    Destroy();
  }
  Win32GlobalShortcutTransport(const Win32GlobalShortcutTransport&) = delete;
  Win32GlobalShortcutTransport& operator=(const Win32GlobalShortcutTransport&) = delete;

  GlobalShortcutCapabilities Capabilities() const noexcept override {
    return GlobalShortcutCapabilities{
        .available = true,
        .system_managed_bindings = false,
    };
  }

  void SetCallbacks(GlobalShortcutTransportCallbacks callbacks) override {
    callbacks_ = std::move(callbacks);
  }

  std::function<void()> SetShortcuts(std::vector<ResolvedGlobalShortcut> shortcuts,
                                     GlobalShortcutSetCompletion completion) override {
    if (shortcuts.empty()) {
      UnregisterAll();
      completion({});
      return {};
    }

    if (!EnsureWindow()) {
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

    // Preserve unchanged active bindings to avoid disrupting existing registrations.
    std::unordered_map<std::string, std::optional<KeyCombination>> desired_triggers;
    desired_triggers.reserve(shortcuts.size());
    for (const ResolvedGlobalShortcut& shortcut : shortcuts) {
      desired_triggers.emplace(shortcut.identifier, shortcut.preferred_trigger);
    }

    for (auto it = active_by_identifier_.begin(); it != active_by_identifier_.end();) {
      const auto desired = desired_triggers.find(it->first);
      if (desired == desired_triggers.end() || !desired->second.has_value() || *desired->second != it->second.trigger) {
        UnregisterHotKey(hwnd_, it->second.id);
        active_by_id_.erase(it->second.id);
        it = active_by_identifier_.erase(it);
      } else {
        ++it;
      }
    }

    std::vector<GlobalShortcutBinding> bindings;
    bindings.reserve(shortcuts.size());

    for (const ResolvedGlobalShortcut& shortcut : shortcuts) {
      if (!shortcut.preferred_trigger.has_value()) {
        bindings.push_back(GlobalShortcutBinding{
            .identifier = shortcut.identifier,
            .status = GlobalShortcutStatus::Unbound,
            .trigger = std::nullopt,
            .trigger_description = {},
        });
        continue;
      }

      const KeyCombination trigger = *shortcut.preferred_trigger;
      const auto existing = active_by_identifier_.find(shortcut.identifier);
      if (existing != active_by_identifier_.end() && existing->second.trigger == trigger) {
        bindings.push_back(GlobalShortcutBinding{
            .identifier = shortcut.identifier,
            .status = GlobalShortcutStatus::Bound,
            .trigger = trigger,
            .trigger_description = FormatKeyCombination(trigger),
        });
        continue;
      }

      const std::optional<unsigned int> virtual_key = MapWin32GlobalShortcutVirtualKey(trigger.key);
      if (!virtual_key.has_value()) {
        bindings.push_back(GlobalShortcutBinding{
            .identifier = shortcut.identifier,
            .status = GlobalShortcutStatus::Unsupported,
            .trigger = std::nullopt,
            .trigger_description = {},
        });
        continue;
      }

      const std::optional<int> hotkey_id = AllocateHotKeyId();
      if (!hotkey_id.has_value()) {
        bindings.push_back(GlobalShortcutBinding{
            .identifier = shortcut.identifier,
            .status = GlobalShortcutStatus::Failed,
            .trigger = std::nullopt,
            .trigger_description = {},
        });
        continue;
      }

      const UINT modifiers = static_cast<UINT>(MapWin32GlobalShortcutModifiers(trigger.modifiers));
      if (RegisterHotKey(hwnd_, *hotkey_id, modifiers, static_cast<UINT>(*virtual_key)) != FALSE) {
        active_by_id_.emplace(*hotkey_id, shortcut.identifier);
        active_by_identifier_.emplace(
            shortcut.identifier,
            ActiveEntry{
                .id = *hotkey_id,
                .identifier = shortcut.identifier,
                .trigger = trigger,
            }
        );
        bindings.push_back(GlobalShortcutBinding{
            .identifier = shortcut.identifier,
            .status = GlobalShortcutStatus::Bound,
            .trigger = trigger,
            .trigger_description = FormatKeyCombination(trigger),
        });
        continue;
      }

      const DWORD error = GetLastError();
      GlobalShortcutStatus status = GlobalShortcutStatus::Failed;
      if (error == ERROR_HOTKEY_ALREADY_REGISTERED) {
        status = GlobalShortcutStatus::Conflict;
      } else if (error == ERROR_ACCESS_DENIED) {
        status = GlobalShortcutStatus::Denied;
      }
      bindings.push_back(GlobalShortcutBinding{
          .identifier = shortcut.identifier,
          .status = status,
          .trigger = std::nullopt,
          .trigger_description = {},
      });
    }

    completion(std::move(bindings));
    return {};
  }

  std::function<void()> Clear(GlobalShortcutClearCompletion completion) override {
    UnregisterAll();
    completion();
    return {};
  }

  void Disconnect() noexcept override {
    Destroy();
  }

private:
  struct ActiveEntry {
    int id = 0;
    std::string identifier;
    KeyCombination trigger;
  };

  bool EnsureWindow() noexcept {
    if (hwnd_ != nullptr) {
      return true;
    }
    static std::atomic<unsigned long long> next_class_id = 0;
    class_name_ = L"HuxerUI.GlobalShortcut." + std::to_wstring(next_class_id.fetch_add(1));
    instance_ = GetModuleHandleW(nullptr);
    WNDCLASSW window_class{};
    window_class.lpfnWndProc = WindowProc;
    window_class.hInstance = instance_;
    window_class.lpszClassName = class_name_.c_str();
    if (RegisterClassW(&window_class) == 0) {
      class_name_.clear();
      return false;
    }
    hwnd_ = CreateWindowExW(0, class_name_.c_str(), L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance_, this);
    if (hwnd_ == nullptr) {
      UnregisterClassW(class_name_.c_str(), instance_);
      class_name_.clear();
      return false;
    }
    return true;
  }

  std::optional<int> AllocateHotKeyId() noexcept {
    for (int attempt = 0; attempt < kMaxWin32HotKeyId; ++attempt) {
      const int candidate = next_hotkey_id_;
      next_hotkey_id_ = next_hotkey_id_ >= kMaxWin32HotKeyId ? 1 : next_hotkey_id_ + 1;
      if (!active_by_id_.contains(candidate)) {
        return candidate;
      }
    }
    return std::nullopt;
  }

  void UnregisterAll() noexcept {
    if (hwnd_ != nullptr) {
      for (const auto& [id, identifier] : active_by_id_) {
        (void)identifier;
        UnregisterHotKey(hwnd_, id);
      }
    }
    active_by_id_.clear();
    active_by_identifier_.clear();
  }

  void Destroy() noexcept {
    callbacks_ = {};
    UnregisterAll();
    if (hwnd_ != nullptr) {
      DestroyWindow(hwnd_);
      hwnd_ = nullptr;
    }
    if (!class_name_.empty()) {
      UnregisterClassW(class_name_.c_str(), instance_);
      class_name_.clear();
    }
  }

  static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    Win32GlobalShortcutTransport* self = nullptr;
    if (message == WM_NCCREATE) {
      const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lparam);
      self = static_cast<Win32GlobalShortcutTransport*>(create->lpCreateParams);
      SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    } else {
      self = reinterpret_cast<Win32GlobalShortcutTransport*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    }
    if (message == WM_HOTKEY && self != nullptr) {
      const auto found = self->active_by_id_.find(static_cast<int>(wparam));
      if (found != self->active_by_id_.end() && self->callbacks_.on_activated) {
        try {
          self->callbacks_.on_activated(found->second);
        } catch (...) {
        }
      }
      return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
  }

  HINSTANCE instance_ = nullptr;
  HWND hwnd_ = nullptr;
  std::wstring class_name_;
  GlobalShortcutTransportCallbacks callbacks_;
  std::unordered_map<std::string, ActiveEntry> active_by_identifier_;
  std::unordered_map<int, std::string> active_by_id_;
  int next_hotkey_id_ = 1;
};

} // namespace

std::optional<unsigned int> MapWin32GlobalShortcutVirtualKey(Key key) noexcept {
  if (key >= Key::A && key <= Key::Z) {
    return static_cast<unsigned int>('A' + static_cast<int>(key) - static_cast<int>(Key::A));
  }
  if (key >= Key::Digit0 && key <= Key::Digit9) {
    return static_cast<unsigned int>('0' + static_cast<int>(key) - static_cast<int>(Key::Digit0));
  }
  if (key >= Key::F1 && key <= Key::F24) {
    return static_cast<unsigned int>(VK_F1 + static_cast<int>(key) - static_cast<int>(Key::F1));
  }
  if (key >= Key::Numpad0 && key <= Key::Numpad9) {
    return static_cast<unsigned int>(VK_NUMPAD0 + static_cast<int>(key) - static_cast<int>(Key::Numpad0));
  }
  switch (key) {
  case Key::Backspace: return VK_BACK;
  case Key::Tab: return VK_TAB;
  case Key::Enter: return VK_RETURN;
  case Key::Escape: return VK_ESCAPE;
  case Key::Space: return VK_SPACE;
  case Key::Insert: return VK_INSERT;
  case Key::Delete: return VK_DELETE;
  case Key::Home: return VK_HOME;
  case Key::End: return VK_END;
  case Key::PageUp: return VK_PRIOR;
  case Key::PageDown: return VK_NEXT;
  case Key::ArrowLeft: return VK_LEFT;
  case Key::ArrowRight: return VK_RIGHT;
  case Key::ArrowUp: return VK_UP;
  case Key::ArrowDown: return VK_DOWN;
  case Key::Backquote: return VK_OEM_3;
  case Key::Minus: return VK_OEM_MINUS;
  case Key::Equal: return VK_OEM_PLUS;
  case Key::BracketLeft: return VK_OEM_4;
  case Key::BracketRight: return VK_OEM_6;
  case Key::Backslash: return VK_OEM_5;
  case Key::Semicolon: return VK_OEM_1;
  case Key::Quote: return VK_OEM_7;
  case Key::Comma: return VK_OEM_COMMA;
  case Key::Period: return VK_OEM_PERIOD;
  case Key::Slash: return VK_OEM_2;
  case Key::IntlBackslash: return VK_OEM_102;
  case Key::PrintScreen: return VK_SNAPSHOT;
  case Key::Pause: return VK_PAUSE;
  case Key::ContextMenu: return VK_APPS;
  case Key::Help: return VK_HELP;
  case Key::NumpadDecimal: return VK_DECIMAL;
  case Key::NumpadDivide: return VK_DIVIDE;
  case Key::NumpadMultiply: return VK_MULTIPLY;
  case Key::NumpadSubtract: return VK_SUBTRACT;
  case Key::NumpadAdd: return VK_ADD;
  case Key::NumpadClear: return VK_CLEAR;
  default: return std::nullopt;
  }
}

unsigned int MapWin32GlobalShortcutModifiers(const KeyModifiers& modifiers) noexcept {
  unsigned int flags = MOD_NOREPEAT;
  if (modifiers.shift) {
    flags |= MOD_SHIFT;
  }
  if (modifiers.control) {
    flags |= MOD_CONTROL;
  }
  if (modifiers.alt) {
    flags |= MOD_ALT;
  }
  if (modifiers.meta) {
    flags |= MOD_WIN;
  }
  return flags;
}

std::shared_ptr<GlobalShortcutTransport> CreateWin32GlobalShortcutTransport() {
  return std::make_shared<Win32GlobalShortcutTransport>();
}

} // namespace huxerui::detail
