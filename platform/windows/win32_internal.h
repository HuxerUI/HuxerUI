#pragma once

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <huxerui/event.h>
#include <huxerui/render_scene.h>
#include <huxerui/window.h>

namespace huxerui::detail {

inline std::wstring Utf8ToWide(std::string_view text) {
  if (text.empty()) {
    return {};
  }
  const int input_size =
      static_cast<int>(std::min<std::size_t>(text.size(), static_cast<std::size_t>(std::numeric_limits<int>::max())));
  const int output_size = MultiByteToWideChar(CP_UTF8, 0, text.data(), input_size, nullptr, 0);
  if (output_size <= 0) {
    return {};
  }
  std::wstring result(static_cast<std::size_t>(output_size), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), input_size, result.data(), output_size);
  return result;
}

inline std::string WideToUtf8(std::wstring_view text) {
  if (text.empty()) {
    return {};
  }
  const int input_size =
      static_cast<int>(std::min<std::size_t>(text.size(), static_cast<std::size_t>(std::numeric_limits<int>::max())));
  const int output_size = WideCharToMultiByte(CP_UTF8, 0, text.data(), input_size, nullptr, 0, nullptr, nullptr);
  if (output_size <= 0) {
    return {};
  }
  std::string result(static_cast<std::size_t>(output_size), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.data(), input_size, result.data(), output_size, nullptr, nullptr);
  return result;
}

inline std::optional<std::wstring> StrictUtf8ToWide(std::string_view text) {
  if (text.empty()) {
    return std::wstring{};
  }
  if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
    return std::nullopt;
  }
  const int input_size = static_cast<int>(text.size());
  const int output_size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), input_size, nullptr, 0);
  if (output_size <= 0) {
    return std::nullopt;
  }
  std::wstring result(static_cast<std::size_t>(output_size), L'\0');
  if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(), input_size, result.data(), output_size) !=
      output_size) {
    return std::nullopt;
  }
  return result;
}

inline std::optional<std::string> StrictWideToUtf8(std::wstring_view text) {
  if (text.empty()) {
    return std::string{};
  }
  if (text.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
    return std::nullopt;
  }
  const int input_size = static_cast<int>(text.size());
  const int output_size =
      WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), input_size, nullptr, 0, nullptr, nullptr);
  if (output_size <= 0) {
    return std::nullopt;
  }
  std::string result(static_cast<std::size_t>(output_size), '\0');
  if (WideCharToMultiByte(
          CP_UTF8,
          WC_ERR_INVALID_CHARS,
          text.data(),
          input_size,
          result.data(),
          output_size,
          nullptr,
          nullptr
      ) != output_size) {
    return std::nullopt;
  }
  return result;
}

struct Win32DamageRegion {
  bool full = false;
  std::vector<RECT> rects;
};

inline RECT InsetWin32MaximizedClientRect(RECT proposed_window, LONG horizontal_inset, LONG vertical_inset) noexcept {
  const LONG resolved_horizontal_inset = std::max(0L, horizontal_inset);
  const LONG resolved_vertical_inset = std::max(0L, vertical_inset);
  proposed_window.left += resolved_horizontal_inset;
  proposed_window.top += resolved_vertical_inset;
  proposed_window.right -= resolved_horizontal_inset;
  proposed_window.bottom -= resolved_vertical_inset;
  return proposed_window;
}

inline float ResolveWin32CaptionButtonWidth(float system_width) noexcept {
  constexpr float modern_caption_button_width = 46.0F;
  return std::max(modern_caption_button_width, system_width);
}

inline WindowTitleBarMetrics ConstrainWin32TitleBarMetrics(WindowTitleBarMetrics metrics, Size viewport) noexcept {
  metrics.height = std::clamp(metrics.height, 0.0F, std::max(0.0F, viewport.height));
  metrics.left_inset = std::clamp(metrics.left_inset, 0.0F, std::max(0.0F, viewport.width));
  metrics.right_inset = std::clamp(metrics.right_inset, 0.0F, std::max(0.0F, viewport.width - metrics.left_inset));
  return metrics;
}

inline POINT ResolveWin32MinimumTrackSize(
    Size minimum_client_size, float scale, SIZE frame_extent, POINT native_minimum
) noexcept {
  const auto resolve_dimension = [scale](float logical_size, LONG frame_size, LONG native_size) {
    if (!std::isfinite(logical_size) || !std::isfinite(scale) || logical_size <= 0.0F || scale <= 0.0F) {
      return native_size;
    }
    const double pixels = std::ceil(static_cast<double>(logical_size) * scale) + std::max(0L, frame_size);
    const LONG requested = static_cast<LONG>(
        std::clamp(pixels, 1.0, static_cast<double>(std::numeric_limits<LONG>::max()))
    );
    return std::max(native_size, requested);
  };
  return {
      resolve_dimension(minimum_client_size.width, frame_extent.cx, native_minimum.x),
      resolve_dimension(minimum_client_size.height, frame_extent.cy, native_minimum.y),
  };
}

inline POINT ResolveWin32MaximumTrackSize(Size maximum_client_size, float scale, SIZE frame_extent,
                                          POINT minimum_track, POINT native_maximum) noexcept {
  const auto resolve_dimension = [scale](float logical_size, LONG frame_size, LONG min_size, LONG native_size) {
    if (!std::isfinite(logical_size) || !std::isfinite(scale) || logical_size <= 0.0F || scale <= 0.0F) {
      return native_size;
    }
    const double pixels = std::ceil(static_cast<double>(logical_size) * scale) + std::max(0L, frame_size);
    LONG requested = static_cast<LONG>(std::clamp(pixels, 1.0, static_cast<double>(std::numeric_limits<LONG>::max())));
    if (native_size > 0) {
      requested = std::min(native_size, requested);
    }
    return std::max(min_size, requested);
  };
  return {
      resolve_dimension(maximum_client_size.width, frame_extent.cx, minimum_track.x, native_maximum.x),
      resolve_dimension(maximum_client_size.height, frame_extent.cy, minimum_track.y, native_maximum.y),
  };
}

struct Win32PhysicalMonitor {
  std::string id;
  std::string name;
  RECT bounds{};
  RECT work_area{};
  float scale_factor = 1.0F;
  bool is_primary = false;
};

struct Win32DisplayMapping {
  Win32PhysicalMonitor physical;
  DisplayInfo logical;
};

inline std::vector<Win32DisplayMapping> BuildWin32DisplayLayout(std::span<const Win32PhysicalMonitor> monitors) {
  std::vector<Win32DisplayMapping> layout;
  layout.reserve(monitors.size());
  if (monitors.empty()) {
    return layout;
  }

  std::size_t primary_index = 0;
  for (std::size_t i = 0; i < monitors.size(); ++i) {
    if (monitors[i].is_primary) {
      primary_index = i;
      break;
    }
  }

  for (const Win32PhysicalMonitor& monitor : monitors) {
    const float scale = (std::isfinite(monitor.scale_factor) && monitor.scale_factor > 0.0F)
        ? monitor.scale_factor : 1.0F;
    Win32DisplayMapping entry;
    entry.physical = monitor;
    entry.physical.scale_factor = scale;
    entry.logical.id = monitor.id;
    entry.logical.name = monitor.name;
    entry.logical.scale_factor = scale;
    entry.logical.is_primary = monitor.is_primary;
    entry.logical.bounds.width = static_cast<float>(std::max(0L, monitor.bounds.right - monitor.bounds.left)) / scale;
    entry.logical.bounds.height = static_cast<float>(std::max(0L, monitor.bounds.bottom - monitor.bounds.top)) / scale;
    layout.push_back(std::move(entry));
  }

  std::vector<bool> placed(layout.size(), false);
  const auto finalize_work_area = [&](std::size_t index) {
    auto& entry = layout[index];
    const float scale = entry.logical.scale_factor;
    entry.logical.work_area = {
        entry.logical.bounds.x + static_cast<float>(entry.physical.work_area.left - entry.physical.bounds.left) / scale,
        entry.logical.bounds.y + static_cast<float>(entry.physical.work_area.top - entry.physical.bounds.top) / scale,
        static_cast<float>(std::max(0L, entry.physical.work_area.right - entry.physical.work_area.left)) / scale,
        static_cast<float>(std::max(0L, entry.physical.work_area.bottom - entry.physical.work_area.top)) / scale,
    };
  };

  {
    auto& primary = layout[primary_index];
    primary.logical.bounds.x = static_cast<float>(primary.physical.bounds.left) / primary.logical.scale_factor;
    primary.logical.bounds.y = static_cast<float>(primary.physical.bounds.top) / primary.logical.scale_factor;
    finalize_work_area(primary_index);
    placed[primary_index] = true;
  }

  std::vector<std::size_t> queue{primary_index};
  for (std::size_t head = 0; head < queue.size(); ++head) {
    const auto& anchor = layout[queue[head]];
    const RECT& ab = anchor.physical.bounds;
    const float anchor_scale = anchor.logical.scale_factor;

    for (std::size_t i = 0; i < layout.size(); ++i) {
      if (placed[i]) continue;
      auto& candidate = layout[i];
      const RECT& cb = candidate.physical.bounds;
      const float candidate_scale = candidate.logical.scale_factor;

      const bool vertical_overlap = std::min(ab.bottom, cb.bottom) > std::max(ab.top, cb.top);
      const bool horizontal_overlap = std::min(ab.right, cb.right) > std::max(ab.left, cb.left);
      if (vertical_overlap && (cb.left == ab.right || cb.right == ab.left)) {
        candidate.logical.bounds.x = cb.left == ab.right
            ? anchor.logical.bounds.x + anchor.logical.bounds.width
            : anchor.logical.bounds.x - candidate.logical.bounds.width;
        const LONG shared_y = std::max(ab.top, cb.top);
        const float shared_logical_y =
            anchor.logical.bounds.y + static_cast<float>(shared_y - ab.top) / anchor_scale;
        candidate.logical.bounds.y =
            shared_logical_y - static_cast<float>(shared_y - cb.top) / candidate_scale;
        finalize_work_area(i);
        placed[i] = true;
        queue.push_back(i);
      } else if (horizontal_overlap && (cb.top == ab.bottom || cb.bottom == ab.top)) {
        candidate.logical.bounds.y = cb.top == ab.bottom
            ? anchor.logical.bounds.y + anchor.logical.bounds.height
            : anchor.logical.bounds.y - candidate.logical.bounds.height;
        const LONG shared_x = std::max(ab.left, cb.left);
        const float shared_logical_x =
            anchor.logical.bounds.x + static_cast<float>(shared_x - ab.left) / anchor_scale;
        candidate.logical.bounds.x =
            shared_logical_x - static_cast<float>(shared_x - cb.left) / candidate_scale;
        finalize_work_area(i);
        placed[i] = true;
        queue.push_back(i);
      }
    }
  }

  const auto& primary = layout[primary_index];
  for (std::size_t i = 0; i < layout.size(); ++i) {
    if (placed[i]) continue;
    auto& candidate = layout[i];
    candidate.logical.bounds.x =
        primary.logical.bounds.x +
        static_cast<float>(candidate.physical.bounds.left - primary.physical.bounds.left) / primary.logical.scale_factor;
    candidate.logical.bounds.y =
        primary.logical.bounds.y +
        static_cast<float>(candidate.physical.bounds.top - primary.physical.bounds.top) / primary.logical.scale_factor;
    finalize_work_area(i);
    placed[i] = true;
  }

  return layout;
}

inline Point Win32PhysicalPointToLogical(POINT physical, std::span<const Win32DisplayMapping> layout) noexcept {
  if (layout.empty()) {
    return {static_cast<float>(physical.x), static_cast<float>(physical.y)};
  }
  const Win32DisplayMapping* best = &layout.front();
  double best_distance = std::numeric_limits<double>::infinity();
  for (const Win32DisplayMapping& entry : layout) {
    const RECT& b = entry.physical.bounds;
    if (physical.x >= b.left && physical.x < b.right && physical.y >= b.top && physical.y < b.bottom) {
      best = &entry;
      break;
    }
    const double dx = physical.x < b.left ? static_cast<double>(b.left - physical.x)
        : (physical.x >= b.right ? static_cast<double>(physical.x - b.right + 1) : 0.0);
    const double dy = physical.y < b.top ? static_cast<double>(b.top - physical.y)
        : (physical.y >= b.bottom ? static_cast<double>(physical.y - b.bottom + 1) : 0.0);
    const double distance = dx * dx + dy * dy;
    if (distance < best_distance) {
      best_distance = distance;
      best = &entry;
    }
  }
  return {
      best->logical.bounds.x +
          static_cast<float>(physical.x - best->physical.bounds.left) / best->logical.scale_factor,
      best->logical.bounds.y +
          static_cast<float>(physical.y - best->physical.bounds.top) / best->logical.scale_factor,
  };
}

inline POINT Win32LogicalPointToPhysical(Point logical, std::span<const Win32DisplayMapping> layout) noexcept {
  if (layout.empty()) {
    return {static_cast<LONG>(std::lround(logical.x)), static_cast<LONG>(std::lround(logical.y))};
  }
  const Win32DisplayMapping* best = &layout.front();
  double best_distance = std::numeric_limits<double>::infinity();
  for (const Win32DisplayMapping& entry : layout) {
    const Rect& b = entry.logical.bounds;
    if (logical.x >= b.x && logical.x < b.x + b.width && logical.y >= b.y && logical.y < b.y + b.height) {
      best = &entry;
      break;
    }
    const double dx = logical.x < b.x ? static_cast<double>(b.x - logical.x)
        : (logical.x >= b.x + b.width ? static_cast<double>(logical.x - (b.x + b.width)) : 0.0);
    const double dy = logical.y < b.y ? static_cast<double>(b.y - logical.y)
        : (logical.y >= b.y + b.height ? static_cast<double>(logical.y - (b.y + b.height)) : 0.0);
    const double distance = dx * dx + dy * dy;
    if (distance < best_distance) {
      best_distance = distance;
      best = &entry;
    }
  }
  return {
      best->physical.bounds.left +
          static_cast<LONG>(std::lround(static_cast<double>(logical.x - best->logical.bounds.x) *
                                        best->logical.scale_factor)),
      best->physical.bounds.top +
          static_cast<LONG>(std::lround(static_cast<double>(logical.y - best->logical.bounds.y) *
                                        best->logical.scale_factor)),
  };
}

inline Win32DamageRegion ResolveWin32Damage(const DamageRegion& damage, float scale, const RECT& client) noexcept {
  Win32DamageRegion result;
  if (damage.full || !std::isfinite(scale) || scale <= 0.0F) {
    result.full = true;
    return result;
  }

  for (const Rect& rect : damage.rects) {
    if (!std::isfinite(rect.x) || !std::isfinite(rect.y) || !std::isfinite(rect.width) || !std::isfinite(rect.height)) {
      result.full = true;
      result.rects.clear();
      return result;
    }
    if (rect.width <= 0.0F || rect.height <= 0.0F) {
      continue;
    }

    const double x = rect.x;
    const double y = rect.y;
    const double width = rect.width;
    const double height = rect.height;
    const double scale_value = scale;
    const double left = std::clamp(
        std::floor(x * scale_value) + client.left,
        static_cast<double>(client.left),
        static_cast<double>(client.right)
    );
    const double top = std::clamp(
        std::floor(y * scale_value) + client.top,
        static_cast<double>(client.top),
        static_cast<double>(client.bottom)
    );
    const double right = std::clamp(
        std::ceil((x + width) * scale_value) + client.left,
        static_cast<double>(client.left),
        static_cast<double>(client.right)
    );
    const double bottom = std::clamp(
        std::ceil((y + height) * scale_value) + client.top,
        static_cast<double>(client.top),
        static_cast<double>(client.bottom)
    );
    RECT pixel_rect{
        static_cast<LONG>(left),
        static_cast<LONG>(top),
        static_cast<LONG>(right),
        static_cast<LONG>(bottom),
    };
    if (pixel_rect.left < pixel_rect.right && pixel_rect.top < pixel_rect.bottom) {
      result.rects.push_back(pixel_rect);
    }
  }
  return result;
}

inline Rect Win32PixelRectToDips(const RECT& rect, float scale) noexcept {
  if (!std::isfinite(scale) || scale <= 0.0F) {
    return {};
  }
  return {
      static_cast<float>(rect.left) / scale,
      static_cast<float>(rect.top) / scale,
      static_cast<float>(rect.right - rect.left) / scale,
      static_cast<float>(rect.bottom - rect.top) / scale,
  };
}

inline bool Win32RectCovers(const RECT& rect, const RECT& bounds) noexcept {
  return rect.left <= bounds.left && rect.top <= bounds.top && rect.right >= bounds.right &&
         rect.bottom >= bounds.bottom;
}

inline Point ResolveWin32DirectManipulationDelta(
    float previous_tx, float previous_ty, float current_tx, float current_ty, float dpi_scale
) noexcept {
  constexpr float minimum_delta = 1.0e-4F;
  if (!std::isfinite(previous_tx) || !std::isfinite(previous_ty) || !std::isfinite(current_tx) ||
      !std::isfinite(current_ty) || !std::isfinite(dpi_scale) || dpi_scale <= 0.0F) {
    return {};
  }
  const float delta_x = -(current_tx - previous_tx) / dpi_scale;
  const float delta_y = -(current_ty - previous_ty) / dpi_scale;
  if (!std::isfinite(delta_x) || !std::isfinite(delta_y)) {
    return {};
  }
  return {
      std::abs(delta_x) < minimum_delta ? 0.0F : delta_x,
      std::abs(delta_y) < minimum_delta ? 0.0F : delta_y,
  };
}

struct Win32WheelFallback {
  ScrollInputKind kind = ScrollInputKind::Wheel;
  float delta = 0.0F;
};

inline Win32WheelFallback ResolveWin32WheelFallback(
    int raw_delta, bool from_touchpad, bool from_mouse, bool axis_touchpad_active, bool control_pressed
) noexcept {
  constexpr float wheel_notch_dips = 120.0F;
  constexpr float touchpad_fallback_notch_dips = 60.0F;
  if (raw_delta == 0) {
    return {};
  }
  const bool sub_notch = (raw_delta % WHEEL_DELTA) != 0;
  const bool touchpad = !control_pressed && (from_touchpad || sub_notch || (!from_mouse && axis_touchpad_active));
  const float scale = (touchpad ? touchpad_fallback_notch_dips : wheel_notch_dips) / static_cast<float>(WHEEL_DELTA);
  return {
      touchpad ? ScrollInputKind::Touchpad : ScrollInputKind::Wheel,
      static_cast<float>(raw_delta) * scale,
  };
}

} // namespace huxerui::detail
