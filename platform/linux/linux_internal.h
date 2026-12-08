#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <unordered_set>

#include <huxerui/app.h>
#include <huxerui/event.h>
#include <huxerui/render_scene.h>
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

// Accumulates RenderFrame damage and host invalidation signals across commits until GTK snapshots the canvas.
class LinuxFrameDamageTracker final {
public:
  void MarkFullRedraw() noexcept {
    damage_.full = true;
    damage_.rects.clear();
    redraw_pending_ = true;
  }

  void MarkPresentationRedraw() noexcept {
    redraw_pending_ = true;
  }

  void Merge(const DamageRegion& damage, bool force_full_redraw) {
    if (force_full_redraw || damage.full) {
      MarkFullRedraw();
      return;
    }
    if (damage.rects.empty()) {
      return;
    }
    redraw_pending_ = true;
    if (damage_.full) {
      return;
    }
    if (damage_.rects.size() + damage.rects.size() > kMaxTrackedRects) {
      damage_.full = true;
      damage_.rects.clear();
      return;
    }
    damage_.rects.insert(damage_.rects.end(), damage.rects.begin(), damage.rects.end());
  }

  [[nodiscard]] bool ShouldQueueDraw() const noexcept {
    return redraw_pending_ || damage_.full || !damage_.rects.empty();
  }

  [[nodiscard]] DamageRegion ConsumeForSnapshot() noexcept {
    DamageRegion result = std::move(damage_);
    damage_ = {};
    redraw_pending_ = false;
    return result;
  }

  void Reset() noexcept {
    damage_ = {};
    redraw_pending_ = true;
    damage_.full = true;
  }

private:
  static constexpr std::size_t kMaxTrackedRects = 64;

  DamageRegion damage_{.full = true, .rects = {}};
  bool redraw_pending_ = true;
};

} // namespace huxerui::detail
