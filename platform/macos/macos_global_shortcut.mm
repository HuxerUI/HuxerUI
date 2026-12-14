#include "macos_application_internal.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "application/global_shortcut_internal.h"

#import <Carbon/Carbon.h>

namespace huxerui::detail {

namespace {

// Four-character signature 'HUXR' written in hex to avoid -Wfour-char-constants under -Wpedantic.
constexpr OSType kGlobalShortcutSignature = 0x48555852U;

std::optional<UInt32> MapMacKeyCode(Key key) noexcept {
  switch (key) {
  case Key::A: return kVK_ANSI_A;
  case Key::B: return kVK_ANSI_B;
  case Key::C: return kVK_ANSI_C;
  case Key::D: return kVK_ANSI_D;
  case Key::E: return kVK_ANSI_E;
  case Key::F: return kVK_ANSI_F;
  case Key::G: return kVK_ANSI_G;
  case Key::H: return kVK_ANSI_H;
  case Key::I: return kVK_ANSI_I;
  case Key::J: return kVK_ANSI_J;
  case Key::K: return kVK_ANSI_K;
  case Key::L: return kVK_ANSI_L;
  case Key::M: return kVK_ANSI_M;
  case Key::N: return kVK_ANSI_N;
  case Key::O: return kVK_ANSI_O;
  case Key::P: return kVK_ANSI_P;
  case Key::Q: return kVK_ANSI_Q;
  case Key::R: return kVK_ANSI_R;
  case Key::S: return kVK_ANSI_S;
  case Key::T: return kVK_ANSI_T;
  case Key::U: return kVK_ANSI_U;
  case Key::V: return kVK_ANSI_V;
  case Key::W: return kVK_ANSI_W;
  case Key::X: return kVK_ANSI_X;
  case Key::Y: return kVK_ANSI_Y;
  case Key::Z: return kVK_ANSI_Z;
  case Key::Digit0: return kVK_ANSI_0;
  case Key::Digit1: return kVK_ANSI_1;
  case Key::Digit2: return kVK_ANSI_2;
  case Key::Digit3: return kVK_ANSI_3;
  case Key::Digit4: return kVK_ANSI_4;
  case Key::Digit5: return kVK_ANSI_5;
  case Key::Digit6: return kVK_ANSI_6;
  case Key::Digit7: return kVK_ANSI_7;
  case Key::Digit8: return kVK_ANSI_8;
  case Key::Digit9: return kVK_ANSI_9;
  case Key::Backquote: return kVK_ANSI_Grave;
  case Key::Minus: return kVK_ANSI_Minus;
  case Key::Equal: return kVK_ANSI_Equal;
  case Key::BracketLeft: return kVK_ANSI_LeftBracket;
  case Key::BracketRight: return kVK_ANSI_RightBracket;
  case Key::Backslash: return kVK_ANSI_Backslash;
  case Key::Semicolon: return kVK_ANSI_Semicolon;
  case Key::Quote: return kVK_ANSI_Quote;
  case Key::Comma: return kVK_ANSI_Comma;
  case Key::Period: return kVK_ANSI_Period;
  case Key::Slash: return kVK_ANSI_Slash;
  case Key::IntlBackslash: return kVK_ISO_Section;
  case Key::IntlRo: return kVK_JIS_Underscore;
  case Key::IntlYen: return kVK_JIS_Yen;
  case Key::Backspace: return kVK_Delete;
  case Key::Tab: return kVK_Tab;
  case Key::Enter: return kVK_Return;
  case Key::Escape: return kVK_Escape;
  case Key::Space: return kVK_Space;
  case Key::Delete: return kVK_ForwardDelete;
  case Key::Home: return kVK_Home;
  case Key::End: return kVK_End;
  case Key::PageUp: return kVK_PageUp;
  case Key::PageDown: return kVK_PageDown;
  case Key::ArrowLeft: return kVK_LeftArrow;
  case Key::ArrowRight: return kVK_RightArrow;
  case Key::ArrowUp: return kVK_UpArrow;
  case Key::ArrowDown: return kVK_DownArrow;
  case Key::F1: return kVK_F1;
  case Key::F2: return kVK_F2;
  case Key::F3: return kVK_F3;
  case Key::F4: return kVK_F4;
  case Key::F5: return kVK_F5;
  case Key::F6: return kVK_F6;
  case Key::F7: return kVK_F7;
  case Key::F8: return kVK_F8;
  case Key::F9: return kVK_F9;
  case Key::F10: return kVK_F10;
  case Key::F11: return kVK_F11;
  case Key::F12: return kVK_F12;
  case Key::F13: return kVK_F13;
  case Key::F14: return kVK_F14;
  case Key::F15: return kVK_F15;
  case Key::F16: return kVK_F16;
  case Key::F17: return kVK_F17;
  case Key::F18: return kVK_F18;
  case Key::F19: return kVK_F19;
  case Key::F20: return kVK_F20;
  case Key::ContextMenu: return kVK_ContextualMenu;
  case Key::Help: return kVK_Help;
  case Key::Numpad0: return kVK_ANSI_Keypad0;
  case Key::Numpad1: return kVK_ANSI_Keypad1;
  case Key::Numpad2: return kVK_ANSI_Keypad2;
  case Key::Numpad3: return kVK_ANSI_Keypad3;
  case Key::Numpad4: return kVK_ANSI_Keypad4;
  case Key::Numpad5: return kVK_ANSI_Keypad5;
  case Key::Numpad6: return kVK_ANSI_Keypad6;
  case Key::Numpad7: return kVK_ANSI_Keypad7;
  case Key::Numpad8: return kVK_ANSI_Keypad8;
  case Key::Numpad9: return kVK_ANSI_Keypad9;
  case Key::NumpadDecimal: return kVK_ANSI_KeypadDecimal;
  case Key::NumpadDivide: return kVK_ANSI_KeypadDivide;
  case Key::NumpadMultiply: return kVK_ANSI_KeypadMultiply;
  case Key::NumpadSubtract: return kVK_ANSI_KeypadMinus;
  case Key::NumpadAdd: return kVK_ANSI_KeypadPlus;
  case Key::NumpadEnter: return kVK_ANSI_KeypadEnter;
  case Key::NumpadEqual: return kVK_ANSI_KeypadEquals;
  case Key::NumpadComma: return kVK_JIS_KeypadComma;
  case Key::NumpadClear: return kVK_ANSI_KeypadClear;
  default: return std::nullopt;
  }
}

UInt32 MapMacModifiers(const KeyModifiers& modifiers) noexcept {
  UInt32 flags = 0;
  if (modifiers.shift) {
    flags |= shiftKey;
  }
  if (modifiers.control) {
    flags |= controlKey;
  }
  if (modifiers.alt) {
    flags |= optionKey;
  }
  if (modifiers.meta) {
    flags |= cmdKey;
  }
  return flags;
}

class MacGlobalShortcutTransport final : public GlobalShortcutTransport {
public:
  MacGlobalShortcutTransport() = default;
  ~MacGlobalShortcutTransport() override {
    Destroy();
  }
  MacGlobalShortcutTransport(const MacGlobalShortcutTransport&) = delete;
  MacGlobalShortcutTransport& operator=(const MacGlobalShortcutTransport&) = delete;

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

    if (!EnsureHandler()) {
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

    for (auto it = active_by_identifier_.begin(); it != active_by_identifier_.end();) {
      const auto desired = desired_triggers.find(it->first);
      if (desired == desired_triggers.end() || !desired->second.has_value() || *desired->second != it->second.trigger) {
        if (it->second.ref != nullptr) {
          UnregisterEventHotKey(it->second.ref);
        }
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

      const std::optional<UInt32> key_code = MapMacKeyCode(trigger.key);
      if (!key_code.has_value()) {
        bindings.push_back(GlobalShortcutBinding{
            .identifier = shortcut.identifier,
            .status = GlobalShortcutStatus::Unsupported,
            .trigger = std::nullopt,
            .trigger_description = {},
        });
        continue;
      }

      const UInt32 modifiers = MapMacModifiers(trigger.modifiers);
      if (HasActiveTrigger(*key_code, modifiers)) {
        bindings.push_back(GlobalShortcutBinding{
            .identifier = shortcut.identifier,
            .status = GlobalShortcutStatus::Conflict,
            .trigger = std::nullopt,
            .trigger_description = {},
        });
        continue;
      }

      const UInt32 id = next_id_++;
      if (next_id_ == 0) {
        next_id_ = 1;
      }
      EventHotKeyRef ref = nullptr;
      const EventHotKeyID hot_key_id{kGlobalShortcutSignature, id};
      const OSStatus status =
          RegisterEventHotKey(*key_code, modifiers, hot_key_id, GetApplicationEventTarget(), 0, &ref);
      if (status == noErr && ref != nullptr) {
        active_by_id_.emplace(id, shortcut.identifier);
        active_by_identifier_.emplace(
            shortcut.identifier,
            ActiveEntry{
                .id = id,
                .ref = ref,
                .key_code = *key_code,
                .modifiers = modifiers,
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

      bindings.push_back(GlobalShortcutBinding{
          .identifier = shortcut.identifier,
          .status = status == eventHotKeyExistsErr ? GlobalShortcutStatus::Conflict : GlobalShortcutStatus::Failed,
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
    UInt32 id = 0;
    EventHotKeyRef ref = nullptr;
    UInt32 key_code = 0;
    UInt32 modifiers = 0;
    KeyCombination trigger;
  };

  bool EnsureHandler() noexcept {
    if (handler_ref_ != nullptr) {
      return true;
    }
    const EventTypeSpec event_type{kEventClassKeyboard, kEventHotKeyPressed};
    const OSStatus status =
        InstallEventHandler(GetApplicationEventTarget(), &HandleHotKeyEvent, 1, &event_type, this, &handler_ref_);
    if (status != noErr) {
      handler_ref_ = nullptr;
      return false;
    }
    return true;
  }

  bool HasActiveTrigger(UInt32 key_code, UInt32 modifiers) const noexcept {
    for (const auto& [identifier, entry] : active_by_identifier_) {
      (void)identifier;
      if (entry.key_code == key_code && entry.modifiers == modifiers) {
        return true;
      }
    }
    return false;
  }

  void UnregisterAll() noexcept {
    for (const auto& [identifier, entry] : active_by_identifier_) {
      (void)identifier;
      if (entry.ref != nullptr) {
        UnregisterEventHotKey(entry.ref);
      }
    }
    active_by_identifier_.clear();
    active_by_id_.clear();
  }

  void Destroy() noexcept {
    callbacks_ = {};
    UnregisterAll();
    if (handler_ref_ != nullptr) {
      RemoveEventHandler(handler_ref_);
      handler_ref_ = nullptr;
    }
  }

  static OSStatus HandleHotKeyEvent(EventHandlerCallRef, EventRef event, void* user_data) {
    auto* self = static_cast<MacGlobalShortcutTransport*>(user_data);
    if (self == nullptr) {
      return eventNotHandledErr;
    }
    EventHotKeyID hot_key_id{};
    const OSStatus status = GetEventParameter(
        event, kEventParamDirectObject, typeEventHotKeyID, nullptr, sizeof(hot_key_id), nullptr, &hot_key_id);
    if (status != noErr) {
      return status;
    }
    if (hot_key_id.signature != kGlobalShortcutSignature) {
      return eventNotHandledErr;
    }
    const auto found = self->active_by_id_.find(hot_key_id.id);
    if (found == self->active_by_id_.end()) {
      return eventNotHandledErr;
    }
    if (self->callbacks_.on_activated) {
      try {
        self->callbacks_.on_activated(found->second);
      } catch (...) {
      }
    }
    return noErr;
  }

  EventHandlerRef handler_ref_ = nullptr;
  GlobalShortcutTransportCallbacks callbacks_;
  std::unordered_map<std::string, ActiveEntry> active_by_identifier_;
  std::unordered_map<UInt32, std::string> active_by_id_;
  UInt32 next_id_ = 1;
};

} // namespace

std::shared_ptr<GlobalShortcutTransport> CreateMacGlobalShortcutTransport() {
  return std::make_shared<MacGlobalShortcutTransport>();
}

} // namespace huxerui::detail
