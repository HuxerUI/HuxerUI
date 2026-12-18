#pragma once

#include <algorithm>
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

struct LinuxScrollInputResolution {
  ScrollInputKind kind = ScrollInputKind::Wheel;
  float scale = 1.0F;
  float delta_x = 0.0F;
  float delta_y = 0.0F;

  bool operator==(const LinuxScrollInputResolution&) const = default;
};

inline LinuxScrollInputResolution ResolveLinuxScrollInput(
    bool touchpad_device, bool surface_unit, double raw_dx, double raw_dy, float wheel_step_dips
) noexcept {
  const bool touchpad = touchpad_device || surface_unit;
  const float scale = surface_unit ? 1.0F : wheel_step_dips;
  const float dx = std::isfinite(raw_dx) ? static_cast<float>(raw_dx * scale) : 0.0F;
  const float dy = std::isfinite(raw_dy) ? static_cast<float>(raw_dy * scale) : 0.0F;
  return {
      .kind = touchpad ? ScrollInputKind::Touchpad : ScrollInputKind::Wheel,
      .scale = scale,
      .delta_x = dx,
      .delta_y = dy,
  };
}

/// Coordinates GTK4 scroll-begin, scroll, scroll-end, and kinetic decelerate signals into one balanced Touchpad
/// gesture lifecycle without dropping zero-velocity endings or double-emitting End.
class LinuxTouchpadScrollCoordinator final {
public:
  struct PendingEvents {
    std::optional<ScrollInputEvent> flushed_end;
    std::optional<ScrollInputEvent> primary;
    bool arm_end_flush = false;
    bool cancel_end_flush = false;
  };

  [[nodiscard]] bool IsActive() const noexcept {
    return active_ || end_pending_;
  }

  PendingEvents Begin(Point position, KeyModifiers modifiers, float scale) noexcept {
    PendingEvents result;
    if (end_pending_ || pending_velocity_.has_value()) {
      result.flushed_end = MakeEndEvent(last_position_);
      result.cancel_end_flush = true;
    }
    active_ = true;
    end_pending_ = false;
    pending_velocity_.reset();
    last_position_ = position;
    last_modifiers_ = modifiers;
    velocity_scale_ = std::isfinite(scale) && scale > 0.0F ? scale : 1.0F;
    result.primary = ScrollInputEvent{
        .position = position,
        .modifiers = modifiers,
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Begin,
    };
    return result;
  }

  PendingEvents Update(Point position, const LinuxScrollInputResolution& resolved, KeyModifiers modifiers) noexcept {
    PendingEvents result;
    if (end_pending_ || pending_velocity_.has_value()) {
      result.flushed_end = MakeEndEvent(last_position_);
      result.cancel_end_flush = true;
    }
    if (resolved.kind == ScrollInputKind::Touchpad) {
      active_ = true;
      last_position_ = position;
      last_modifiers_ = modifiers;
      velocity_scale_ = std::isfinite(resolved.scale) && resolved.scale > 0.0F ? resolved.scale : 1.0F;
      result.primary = ScrollInputEvent{
          .position = position,
          .delta_x = resolved.delta_x,
          .delta_y = resolved.delta_y,
          .modifiers = modifiers,
          .kind = ScrollInputKind::Touchpad,
          .phase = ScrollInputPhase::Update,
      };
      return result;
    }
    // Discrete wheel input cancels any active touchpad session inside UiWindow::HandleScrollInput.
    Reset();
    result.primary = ScrollInputEvent{
        .position = position,
        .delta_x = resolved.delta_x,
        .delta_y = resolved.delta_y,
        .modifiers = modifiers,
        .kind = ScrollInputKind::Wheel,
        .phase = ScrollInputPhase::Update,
    };
    return result;
  }

  PendingEvents End(Point position) noexcept {
    PendingEvents result;
    if (!active_) {
      return result;
    }
    last_position_ = position;
    if (pending_velocity_.has_value()) {
      result.primary = MakeEndEvent(position);
      result.cancel_end_flush = true;
      return result;
    }
    end_pending_ = true;
    result.arm_end_flush = true;
    return result;
  }

  PendingEvents Decelerate(Point position, double vel_x, double vel_y) noexcept {
    PendingEvents result;
    if (!active_ && !end_pending_) {
      return result;
    }
    last_position_ = position;
    const Point velocity{
        std::isfinite(vel_x) ? static_cast<float>(vel_x) * velocity_scale_ : 0.0F,
        std::isfinite(vel_y) ? static_cast<float>(vel_y) * velocity_scale_ : 0.0F,
    };
    pending_velocity_ = velocity;
    if (end_pending_) {
      result.primary = MakeEndEvent(position);
      result.cancel_end_flush = true;
      return result;
    }
    result.arm_end_flush = true;
    return result;
  }

  std::optional<ScrollInputEvent> FlushPendingEnd() noexcept {
    if (!end_pending_ && !pending_velocity_.has_value()) {
      return std::nullopt;
    }
    return MakeEndEvent(last_position_);
  }

  std::optional<ScrollInputEvent> Cancel() noexcept {
    if (!active_ && !end_pending_ && !pending_velocity_.has_value()) {
      return std::nullopt;
    }
    const Point position = last_position_;
    const KeyModifiers modifiers = last_modifiers_;
    Reset();
    return ScrollInputEvent{
        .position = position,
        .modifiers = modifiers,
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Cancel,
    };
  }

  void Reset() noexcept {
    active_ = false;
    end_pending_ = false;
    pending_velocity_.reset();
    velocity_scale_ = 1.0F;
    last_modifiers_ = {};
  }

private:
  ScrollInputEvent MakeEndEvent(Point position) noexcept {
    const Point velocity = pending_velocity_.value_or(Point{0.0F, 0.0F});
    const KeyModifiers modifiers = last_modifiers_;
    Reset();
    return ScrollInputEvent{
        .position = position,
        .modifiers = modifiers,
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::End,
        .release_velocity = velocity,
    };
  }

  Point last_position_{};
  KeyModifiers last_modifiers_{};
  float velocity_scale_ = 1.0F;
  std::optional<Point> pending_velocity_{};
  bool active_ = false;
  bool end_pending_ = false;
};

class GlobalShortcutTransport;

std::optional<std::string> MapLinuxGlobalShortcutKeySymName(Key key);

std::optional<std::string> FormatXdgGlobalShortcutTrigger(const KeyCombination& combination);

std::shared_ptr<GlobalShortcutTransport> CreateLinuxGlobalShortcutTransport();

} // namespace huxerui::detail
