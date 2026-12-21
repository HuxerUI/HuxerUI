#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include <huxerui/animation.h>
#include <huxerui/event.h>
#include <huxerui/indication.h>
#include <huxerui/modifier.h>

namespace huxerui::detail {

struct DefaultIndication {
  static const ModifierDescriptor& Descriptor();

  std::optional<Indication> value;

  bool operator==(const DefaultIndication&) const = default;
};

bool IsDefaultIndicationDescriptor(const ModifierDescriptor* descriptor) noexcept;

bool IsExplicitIndicationDescriptor(const ModifierDescriptor* descriptor) noexcept;

bool HasIndicationForeground(const Indication& indication);

const IndicationLayer* ActiveIndicationLayer(const Indication& indication, const InteractionState& state);

Rect SelectionIndicatorBounds(Rect bounds, const MotionController& position, const AnimationSpec& motion);

struct IndicationRippleState {
  std::uint64_t press_id = 0;
  Point local_origin;
  RippleEffect effect;
  MotionController expansion{0.0F};
  MotionController opacity{1.0F};
  bool expansion_pending = true;
  bool release_pending = false;
  bool released = false;
};

class IndicationController {
public:
  const Indication& Spec() const {
    return spec_;
  }

  void Update(Indication spec);

  void Reset();

  void SetInteraction(const InteractionState& state, const std::optional<InteractionEvent>& event, Rect frame);

  std::optional<Color> Foreground() const;

  MotionAdvanceResult Advance(const FrameInfo& frame);

  void Paint(PaintContext& context, Rect frame, CornerRadii corner_radii, IndicationPlacement placement,
             float opacity = 1.0F) const;

  NodeExtension::PaintInvalidation ActivePaintPhases() const noexcept;

  bool HasVisuals() const noexcept;

private:
  void RetargetLayer(MotionController& controller, bool visible, const std::optional<IndicationLayer>& layer);

  Indication spec_;
  InteractionState interaction_;
  MotionController focus_opacity_{0.0F};
  MotionController hover_opacity_{0.0F};
  MotionController press_opacity_{0.0F};
  std::vector<IndicationRippleState> ripples_;
};

} // namespace huxerui::detail
