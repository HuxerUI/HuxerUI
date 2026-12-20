#pragma once

#include <huxerui/paint.h>

#include "geometry_internal.h"

namespace huxerui::detail {

struct ResolvedShadow {
  Rect caster;
  Rect bounds;
  CornerRadii corner_radii{};
  float standard_deviation = 0.0F;

  bool IsEmpty() const noexcept {
    return caster.IsEmpty();
  }
};

inline ResolvedShadow ResolveShadow(const DrawShadowCommand& command) noexcept {
  const Rect caster{
      command.rect.x + command.offset.x - command.spread,
      command.rect.y + command.offset.y - command.spread,
      command.rect.width + command.spread * 2.0F,
      command.rect.height + command.spread * 2.0F,
  };
  if (caster.IsEmpty()) {
    return {};
  }

  const auto& radii = command.corner_radii;
  const CornerRadii expanded{
      radii.top_left + command.spread, radii.top_right + command.spread,
      radii.bottom_right + command.spread, radii.bottom_left + command.spread,
  };
  return {
      caster,
      {
          caster.x - command.blur_radius,
          caster.y - command.blur_radius,
          caster.width + command.blur_radius * 2.0F,
          caster.height + command.blur_radius * 2.0F,
      },
      NormalizeCornerRadii(caster, expanded),
      command.blur_radius / 3.0F,
  };
}

// Backends with only a uniform rounded rectangle primitive can reuse their path shadow renderer.
inline DrawPathShadowCommand CreatePathShadow(const DrawShadowCommand& command, const ResolvedShadow& shadow) {
  const Rect caster{command.rect.x - command.spread, command.rect.y - command.spread,
                    shadow.caster.width, shadow.caster.height};
  DrawPathShadowCommand result{Path::RoundedRect(caster, shadow.corner_radii), command.color, command.offset,
                               command.blur_radius};
  if (command.spread != 0.0F) {
    result.excluded_path = Path::RoundedRect(command.rect, command.corner_radii);
  }
  return result;
}

inline Rect ShadowBounds(const DrawPathShadowCommand& command) noexcept {
  const Rect bounds = command.path.Bounds();
  return {
      bounds.x + command.offset.x - command.blur_radius,
      bounds.y + command.offset.y - command.blur_radius,
      bounds.width + command.blur_radius * 2.0F,
      bounds.height + command.blur_radius * 2.0F,
  };
}

} // namespace huxerui::detail
