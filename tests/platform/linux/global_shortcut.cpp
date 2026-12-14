#include "linux_internal.h"

#include <catch2/catch_amalgamated.hpp>

#include <optional>
#include <string>
#include <vector>

#include "application/global_shortcut_internal.h"

namespace huxerui::test {

TEST_CASE("Linux global shortcut XDG trigger formatting matches XDG Shortcuts Specification") {
  REQUIRE(detail::MapLinuxGlobalShortcutKeySymName(Key::K) == std::optional<std::string>("k"));
  REQUIRE(detail::MapLinuxGlobalShortcutKeySymName(Key::Space) == std::optional<std::string>("space"));
  REQUIRE(detail::MapLinuxGlobalShortcutKeySymName(Key::F12) == std::optional<std::string>("F12"));
  REQUIRE(detail::MapLinuxGlobalShortcutKeySymName(Key::Enter) == std::optional<std::string>("Return"));
  REQUIRE(detail::MapLinuxGlobalShortcutKeySymName(Key::Numpad5) == std::optional<std::string>("KP_5"));
  REQUIRE_FALSE(detail::MapLinuxGlobalShortcutKeySymName(Key::Unknown).has_value());

  REQUIRE(detail::FormatXdgGlobalShortcutTrigger({
              .key = Key::K,
              .modifiers = {.shift = true, .control = true},
          }) == std::optional<std::string>("CTRL+SHIFT+k"));

  REQUIRE(detail::FormatXdgGlobalShortcutTrigger({
              .key = Key::Space,
              .modifiers = {.alt = true, .meta = true},
          }) == std::optional<std::string>("ALT+LOGO+space"));
}

TEST_CASE("LinuxGlobalShortcutTransport binds, detects duplicate conflicts, and clears on X11") {
  const auto transport = detail::CreateLinuxGlobalShortcutTransport();
  REQUIRE(transport != nullptr);
  const GlobalShortcutCapabilities caps = transport->Capabilities();
  if (!caps.available || caps.system_managed_bindings) {
    SKIP("Direct X11 global shortcut test requires an X11 session without an active portal override");
  }

  const KeyCombination primary_trigger{
      .key = Key::F10,
      .modifiers = {.shift = true, .control = true, .alt = true},
  };

  std::vector<GlobalShortcutBinding> bindings;
  transport->SetShortcuts(
      {
          detail::ResolvedGlobalShortcut{
              .identifier = "primary",
              .description = "Primary X11 shortcut",
              .preferred_trigger = primary_trigger,
          },
          detail::ResolvedGlobalShortcut{
              .identifier = "duplicate_conflict",
              .description = "Duplicate X11 shortcut",
              .preferred_trigger = primary_trigger,
          },
          detail::ResolvedGlobalShortcut{
              .identifier = "unbound",
              .description = "No trigger",
              .preferred_trigger = std::nullopt,
          },
      },
      [&](std::vector<GlobalShortcutBinding> result) { bindings = std::move(result); }
  );

  REQUIRE(bindings.size() == 3);
  REQUIRE(bindings[0].status == GlobalShortcutStatus::Bound);
  REQUIRE(bindings[0].trigger == primary_trigger);
  REQUIRE(bindings[0].trigger_description == "Ctrl+Alt+Shift+F10");
  REQUIRE(bindings[1].status == GlobalShortcutStatus::Conflict);
  REQUIRE(bindings[2].status == GlobalShortcutStatus::Unbound);

  bool cleared = false;
  transport->Clear([&]() { cleared = true; });
  REQUIRE(cleared);
  transport->Disconnect();
}

} // namespace huxerui::test
