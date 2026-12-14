#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string_view>

#include <huxerui/window.h>

namespace huxerui::detail {

enum class MacTitleBarDoubleClickAction {
  None,
  Zoom,
  Minimize,
};

inline bool EqualsAsciiIgnoreCase(std::string_view left, std::string_view right) noexcept {
  if (left.size() != right.size()) {
    return false;
  }
  for (std::size_t index = 0; index < left.size(); ++index) {
    const auto to_lower = [](char ch) noexcept {
      return ch >= 'A' && ch <= 'Z' ? static_cast<char>(ch - 'A' + 'a') : ch;
    };
    if (to_lower(left[index]) != to_lower(right[index])) {
      return false;
    }
  }
  return true;
}

inline MacTitleBarDoubleClickAction ResolveMacTitleBarDoubleClickAction(std::optional<std::string_view> preference) noexcept {
  if (!preference.has_value() || preference->empty()) {
    return MacTitleBarDoubleClickAction::Zoom;
  }
  if (EqualsAsciiIgnoreCase(*preference, "None")) {
    return MacTitleBarDoubleClickAction::None;
  }
  if (EqualsAsciiIgnoreCase(*preference, "Minimize")) {
    return MacTitleBarDoubleClickAction::Minimize;
  }
  if (EqualsAsciiIgnoreCase(*preference, "Maximize") || EqualsAsciiIgnoreCase(*preference, "Fill")) {
    return MacTitleBarDoubleClickAction::Zoom;
  }
  return MacTitleBarDoubleClickAction::Zoom;
}

inline MacTitleBarDoubleClickAction ResolveMacTitleBarDoubleClickBehavior(bool custom_chrome, bool fullscreen,
    bool activatable, bool resizable, bool miniaturizable, std::optional<std::string_view> preference) noexcept {
  if (!custom_chrome || fullscreen || !activatable) {
    return MacTitleBarDoubleClickAction::None;
  }
  const MacTitleBarDoubleClickAction action = ResolveMacTitleBarDoubleClickAction(preference);
  if (action == MacTitleBarDoubleClickAction::Zoom && !resizable) {
    return MacTitleBarDoubleClickAction::None;
  }
  if (action == MacTitleBarDoubleClickAction::Minimize && !miniaturizable) {
    return MacTitleBarDoubleClickAction::None;
  }
  return action;
}

inline bool ShouldHandleMacTitleBarDoubleClick(bool custom_chrome, std::int64_t click_count,
    bool has_disallowed_modifiers, bool previous_click_stationary_in_drag_region) noexcept {
  return custom_chrome && click_count == 2 && !has_disallowed_modifiers && previous_click_stationary_in_drag_region;
}

inline WindowTitleBarMetrics ResolveMacTitleBarMetrics(float preferred_height, float system_height,
    Size viewport, const std::optional<Rect>& system_controls, bool zoomed) noexcept {
  const float width = std::isfinite(viewport.width) ? std::max(0.0F, viewport.width) : 0.0F;
  const float viewport_height = std::isfinite(viewport.height) ? std::max(0.0F, viewport.height) : 0.0F;
  const float preferred = std::isfinite(preferred_height) ? std::max(0.0F, preferred_height) : 0.0F;
  const float system = std::isfinite(system_height) ? std::max(0.0F, system_height) : 0.0F;
  float controls_right = 0.0F;
  float controls_height = 0.0F;
  if (system_controls.has_value() && std::isfinite(system_controls->x) && std::isfinite(system_controls->y) &&
      std::isfinite(system_controls->width) && std::isfinite(system_controls->height)) {
    controls_right = std::max(0.0F, system_controls->x + std::max(0.0F, system_controls->width));
    controls_height = std::max(0.0F, system_controls->height);
  }
  return {
      .height = std::min(viewport_height, std::max({preferred, system, controls_height})),
      .left_inset = std::min(width, controls_right),
      .maximized = zoomed,
  };
}

inline float ResolveMacTitleBarControlOriginY(float title_bar_height, float controls_height) noexcept {
  const float height = std::isfinite(title_bar_height) ? std::max(0.0F, title_bar_height) : 0.0F;
  const float controls = std::isfinite(controls_height) ? std::max(0.0F, controls_height) : 0.0F;
  return std::max(0.0F, (height - controls) * 0.5F);
}

} // namespace huxerui::detail
