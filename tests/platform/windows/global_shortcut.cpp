#include <catch2/catch_amalgamated.hpp>

#include <windows.h>

#include <optional>
#include <string>
#include <vector>

#include "application/global_shortcut_internal.h"
#include "win32_application_internal.h"

namespace huxerui::test {

TEST_CASE("Windows global shortcut key and modifier mapping covers portable keys") {
  REQUIRE(detail::MapWin32GlobalShortcutVirtualKey(Key::A) == static_cast<unsigned int>('A'));
  REQUIRE(detail::MapWin32GlobalShortcutVirtualKey(Key::Z) == static_cast<unsigned int>('Z'));
  REQUIRE(detail::MapWin32GlobalShortcutVirtualKey(Key::Digit5) == static_cast<unsigned int>('5'));
  REQUIRE(detail::MapWin32GlobalShortcutVirtualKey(Key::F12) == VK_F12);
  REQUIRE(detail::MapWin32GlobalShortcutVirtualKey(Key::Space) == VK_SPACE);
  REQUIRE(detail::MapWin32GlobalShortcutVirtualKey(Key::Numpad0) == VK_NUMPAD0);
  REQUIRE_FALSE(detail::MapWin32GlobalShortcutVirtualKey(Key::Unknown).has_value());
  REQUIRE_FALSE(detail::MapWin32GlobalShortcutVirtualKey(Key::NumpadEnter).has_value());

  const unsigned int mods = detail::MapWin32GlobalShortcutModifiers({
      .shift = true,
      .control = true,
      .alt = true,
      .meta = false,
  });
  REQUIRE((mods & MOD_SHIFT) != 0U);
  REQUIRE((mods & MOD_CONTROL) != 0U);
  REQUIRE((mods & MOD_ALT) != 0U);
  REQUIRE((mods & MOD_WIN) == 0U);
  REQUIRE((mods & MOD_NOREPEAT) != 0U);
}

TEST_CASE("Win32GlobalShortcutTransport binds, preserves unchanged entries, reports conflicts, and cleans up") {
  const auto transport = detail::CreateWin32GlobalShortcutTransport();
  REQUIRE(transport != nullptr);
  REQUIRE(transport->Capabilities() == GlobalShortcutCapabilities{.available = true, .system_managed_bindings = false});

  // Pick a high function key with multiple modifiers unlikely to conflict with the desktop shell.
  const KeyCombination primary_trigger{
      .key = Key::F19,
      .modifiers = {.shift = true, .control = true, .alt = true},
  };
  const KeyCombination secondary_trigger{
      .key = Key::F20,
      .modifiers = {.shift = true, .control = true, .alt = true},
  };

  std::vector<GlobalShortcutBinding> bindings;
  transport->SetShortcuts(
      {
          detail::ResolvedGlobalShortcut{
              .identifier = "primary",
              .description = "Primary shortcut",
              .preferred_trigger = primary_trigger,
          },
          detail::ResolvedGlobalShortcut{
              .identifier = "duplicate_conflict",
              .description = "Duplicate trigger",
              .preferred_trigger = primary_trigger,
          },
          detail::ResolvedGlobalShortcut{
              .identifier = "unbound",
              .description = "No trigger",
              .preferred_trigger = std::nullopt,
          },
          detail::ResolvedGlobalShortcut{
              .identifier = "unsupported",
              .description = "Unsupported key",
              .preferred_trigger = KeyCombination{.key = Key::NumpadEnter, .modifiers = {.control = true}},
          },
      },
      [&](std::vector<GlobalShortcutBinding> result) { bindings = std::move(result); }
  );

  REQUIRE(bindings.size() == 4);
  REQUIRE(bindings[0].identifier == "primary");
  REQUIRE(bindings[0].status == GlobalShortcutStatus::Bound);
  REQUIRE(bindings[0].trigger == primary_trigger);
  REQUIRE(bindings[0].trigger_description == "Ctrl+Alt+Shift+F19");

  REQUIRE(bindings[1].identifier == "duplicate_conflict");
  REQUIRE(bindings[1].status == GlobalShortcutStatus::Conflict);
  REQUIRE_FALSE(bindings[1].trigger.has_value());

  REQUIRE(bindings[2].identifier == "unbound");
  REQUIRE(bindings[2].status == GlobalShortcutStatus::Unbound);

  REQUIRE(bindings[3].identifier == "unsupported");
  REQUIRE(bindings[3].status == GlobalShortcutStatus::Unsupported);

  // Update set: keep primary unchanged and bind secondary.
  bindings.clear();
  transport->SetShortcuts(
      {
          detail::ResolvedGlobalShortcut{
              .identifier = "primary",
              .description = "Primary shortcut",
              .preferred_trigger = primary_trigger,
          },
          detail::ResolvedGlobalShortcut{
              .identifier = "secondary",
              .description = "Secondary shortcut",
              .preferred_trigger = secondary_trigger,
          },
      },
      [&](std::vector<GlobalShortcutBinding> result) { bindings = std::move(result); }
  );
  REQUIRE(bindings.size() == 2);
  REQUIRE(bindings[0].status == GlobalShortcutStatus::Bound);
  REQUIRE(bindings[1].status == GlobalShortcutStatus::Bound);

  // Clear releases all registrations so another Win32 RegisterHotKey can claim the same key.
  bool cleared = false;
  transport->Clear([&]() { cleared = true; });
  REQUIRE(cleared);

  const int probe_id = 0x7123;
  REQUIRE(RegisterHotKey(nullptr, probe_id,
                         static_cast<UINT>(detail::MapWin32GlobalShortcutModifiers(primary_trigger.modifiers)),
                         static_cast<UINT>(*detail::MapWin32GlobalShortcutVirtualKey(primary_trigger.key))) != FALSE);

  // While claimed externally, Win32GlobalShortcutTransport must report Conflict.
  bindings.clear();
  transport->SetShortcuts(
      {
          detail::ResolvedGlobalShortcut{
              .identifier = "primary",
              .description = "Primary shortcut",
              .preferred_trigger = primary_trigger,
          },
      },
      [&](std::vector<GlobalShortcutBinding> result) { bindings = std::move(result); }
  );
  REQUIRE(bindings.size() == 1);
  REQUIRE(bindings[0].status == GlobalShortcutStatus::Conflict);

  UnregisterHotKey(nullptr, probe_id);
  transport->Disconnect();
}

} // namespace huxerui::test
