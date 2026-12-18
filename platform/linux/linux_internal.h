#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>

#include <huxerui/app.h>
#include <huxerui/event.h>
#include <huxerui/window.h>

namespace huxerui::detail {

inline constexpr float kLinuxCaptionButtonWidth = 46.0F;
inline constexpr float kLinuxMinTitleBarHeight = 32.0F;

enum class LinuxResizeEdge {
  NorthWest,
  North,
  NorthEast,
  East,
  SouthEast,
  South,
  SouthWest,
  West,
};

inline std::optional<LinuxResizeEdge>
ResolveLinuxResizeEdge(Point point, Size viewport, bool disabled) noexcept {
  if (disabled || !std::isfinite(point.x) || !std::isfinite(point.y) ||
      !std::isfinite(viewport.width) || !std::isfinite(viewport.height) ||
      viewport.width <= 0.0F || viewport.height <= 0.0F || point.x < 0.0F || point.y < 0.0F ||
      point.x > viewport.width || point.y > viewport.height) {
    return std::nullopt;
  }
  constexpr float border = 10.0F;
  constexpr float corner = 14.0F;
  // Overlapping zones in small windows select the nearer edge; midpoint ties select left or top.
  const bool left_half = point.x <= viewport.width * 0.5F;
  const bool top_half = point.y <= viewport.height * 0.5F;
  const float horizontal_distance = left_half ? point.x : viewport.width - point.x;
  const float vertical_distance = top_half ? point.y : viewport.height - point.y;
  if (horizontal_distance <= corner && vertical_distance <= corner) {
    if (top_half) return left_half ? LinuxResizeEdge::NorthWest : LinuxResizeEdge::NorthEast;
    return left_half ? LinuxResizeEdge::SouthWest : LinuxResizeEdge::SouthEast;
  }
  if (horizontal_distance <= border) return left_half ? LinuxResizeEdge::West : LinuxResizeEdge::East;
  if (vertical_distance <= border) return top_half ? LinuxResizeEdge::North : LinuxResizeEdge::South;
  return std::nullopt;
}

inline PointerCursorKind LinuxResizePointerCursor(LinuxResizeEdge edge) noexcept {
  switch (edge) {
  case LinuxResizeEdge::North:
  case LinuxResizeEdge::South:
    return PointerCursorKind::ResizeVertical;
  case LinuxResizeEdge::East:
  case LinuxResizeEdge::West:
    return PointerCursorKind::ResizeHorizontal;
  case LinuxResizeEdge::NorthEast:
  case LinuxResizeEdge::SouthWest:
    return PointerCursorKind::ResizeNorthEastSouthWest;
  case LinuxResizeEdge::NorthWest:
  case LinuxResizeEdge::SouthEast:
    return PointerCursorKind::ResizeNorthWestSouthEast;
  }
  return PointerCursorKind::Default;
}

inline WindowTitleBarMetrics ResolveLinuxTitleBarMetrics(
    float preferred_height, Size viewport, bool maximized
) noexcept {
  const float width = std::isfinite(viewport.width) ? std::max(0.0F, viewport.width) : 0.0F;
  const float viewport_height = std::isfinite(viewport.height) ? std::max(0.0F, viewport.height) : 0.0F;
  const float preferred = std::isfinite(preferred_height) ? std::max(0.0F, preferred_height) : 0.0F;
  return {
      .height = std::min(viewport_height, std::max(preferred, kLinuxMinTitleBarHeight)),
      .left_inset = 0.0F,
      .right_inset = std::min(width, 3.0F * kLinuxCaptionButtonWidth),
      .maximized = maximized,
  };
}

inline ApplicationLifecycleState
ResolveLinuxApplicationLifecycleState(bool mapped, bool active, bool minimized) noexcept {
  if (!mapped || minimized) {
    return ApplicationLifecycleState::Background;
  }
  return active ? ApplicationLifecycleState::Active : ApplicationLifecycleState::Inactive;
}

inline DisplayInfo ResolveLinuxDisplayInfo(std::string_view connector, std::string_view description,
                                           std::string_view model, Rect geometry, double scale, int scale_factor,
                                           std::uint32_t index, bool is_primary) {
  std::string id = !connector.empty() ? std::string(connector) : ("display-" + std::to_string(index));
  std::string name = !description.empty() ? std::string(description)
                                          : (!model.empty() ? std::string(model) : id);
  const float resolved_scale = (std::isfinite(scale) && scale > 0.0)
      ? static_cast<float>(scale) : static_cast<float>(std::max(1, scale_factor));
  const Rect bounds{
      geometry.x,
      geometry.y,
      std::max(0.0F, geometry.width),
      std::max(0.0F, geometry.height),
  };
  return DisplayInfo{
      .id = std::move(id),
      .name = std::move(name),
      .bounds = bounds,
      .work_area = bounds,
      .scale_factor = resolved_scale,
      .is_primary = is_primary,
  };
}

inline std::pair<int, int> ResolveLinuxWindowPixelSize(Size size) noexcept {
  return {std::max(1, static_cast<int>(std::lround(size.width))),
          std::max(1, static_cast<int>(std::lround(size.height)))};
}

inline std::pair<int, int> ResolveLinuxMinimumPixelSize(Size size) noexcept {
  return {std::max(1, static_cast<int>(std::ceil(size.width))),
          std::max(1, static_cast<int>(std::ceil(size.height)))};
}

struct LinuxKeyPressResult {
  bool dispatch = false;
  bool repeat = false;

  bool operator==(const LinuxKeyPressResult&) const = default;
};

class LinuxKeyTracker final {
public:
  LinuxKeyPressResult Press(std::uint32_t key_code, bool filtered_by_input_method) {
    if (filtered_by_input_method) {
      filtered_keys_.insert(key_code);
      pressed_keys_.erase(key_code);
      return {};
    }
    filtered_keys_.erase(key_code);
    return {.dispatch = true, .repeat = !pressed_keys_.insert(key_code).second};
  }

  bool Release(std::uint32_t key_code, bool filtered_by_input_method) {
    const bool filtered_press = filtered_keys_.erase(key_code) != 0;
    pressed_keys_.erase(key_code);
    return !filtered_by_input_method && !filtered_press;
  }

  void Reset() noexcept {
    pressed_keys_.clear();
    filtered_keys_.clear();
  }

private:
  std::unordered_set<std::uint32_t> pressed_keys_;
  std::unordered_set<std::uint32_t> filtered_keys_;
};

class LinuxKineticScroll final {
public:
  Point Scroll(UiWindow& window, const ScrollInputEvent& event, float scale, bool touchpad, double now);

  void Release(UiWindow& window, double vx, double vy, double now, bool animations_enabled);

  void Cancel(UiWindow& window);

private:
  struct Sample {
    std::uint64_t target = 0;
    double timestamp = 0;
    float scale = 1.0F;
  };

  std::array<Sample, 2> samples_{};
  std::array<std::uint64_t, 2> coasting_{};
};

class GlobalShortcutTransport;

std::optional<std::string> MapLinuxGlobalShortcutKeySymName(Key key);

std::optional<std::string> FormatXdgGlobalShortcutTrigger(const KeyCombination& combination);

std::shared_ptr<GlobalShortcutTransport> CreateLinuxGlobalShortcutTransport();

} // namespace huxerui::detail
