#include <huxerui/view.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>
#include <variant>

#include <huxerui/animation.h>
#include <huxerui/environment.h>
#include <huxerui/semantics.h>
#include <huxerui/state.h>
#include <huxerui/theme.h>

#include "huxerui_builtin_resources.h"
#include "graphics/paint_internal.h"
#include "runtime/mounted_node_internal.h"

namespace huxerui {

namespace {

using detail::ResolveStyle;
using detail::ValidateFocusRing;

constexpr float range_epsilon = 1e-6F;

enum class ActiveThumb {
  None,
  Pending,
  Start,
  End,
};

struct RangeSliderConfiguration {
  static const detail::ModifierDescriptor& Descriptor();

  float start = 0.0F;
  float end = 1.0F;
  float minimum = 0.0F;
  float maximum = 1.0F;
  std::optional<float> step;
  float min_separation = 0.0F;
  std::optional<StringVariant> start_label;
  std::optional<StringVariant> end_label;
};

struct RangeSliderLayoutData {
  SliderStyle style;
  float start = 0.0F;
  float end = 1.0F;
  float minimum = 0.0F;
  float maximum = 1.0F;

  bool operator==(const RangeSliderLayoutData&) const = default;
};

struct RangeSliderLayoutBinding {
  using Value = RangeSliderLayoutData;
};

std::pair<float, float> ClampRangePair(
    float raw_start,
    float raw_end,
    float minimum,
    float maximum,
    float min_separation
) noexcept {
  float start = std::clamp(raw_start, minimum, maximum);
  float end = std::clamp(raw_end, minimum, maximum);
  if (end < start) {
    end = start;
  }
  if (end - start < min_separation) {
    end = std::min(maximum, start + min_separation);
    if (end - start < min_separation) {
      start = std::max(minimum, end - min_separation);
    }
  }
  return {start, end};
}

float SnapThumbValue(
    float proposed,
    bool is_start,
    float other,
    float minimum,
    float maximum,
    std::optional<float> step,
    float min_separation
) noexcept {
  const float lo = is_start ? minimum : std::min(maximum, other + min_separation);
  const float hi = is_start ? std::max(minimum, other - min_separation) : maximum;
  const float clamped = std::clamp(proposed, lo, hi);
  if (!step.has_value() || clamped == lo || clamped == hi) {
    return clamped;
  }
  const float steps = std::round((clamped - minimum) / *step);
  float snapped = minimum + steps * *step;
  // Preserve non-crossing and min_separation strictly even when step does not divide the range evenly.
  if (snapped < lo - range_epsilon) {
    snapped = minimum + std::ceil((lo - minimum - range_epsilon) / *step) * *step;
  } else if (snapped > hi + range_epsilon) {
    snapped = minimum + std::floor((hi - minimum + range_epsilon) / *step) * *step;
  }
  return std::clamp(snapped, lo, hi);
}

Rect ResolveTrackBoundsForSize(Rect frame, const SliderStyle& style) noexcept {
  const float maximum_thumb_width =
      std::max({style.thumb_width, style.hovered_thumb_width, style.pressed_thumb_width, 0.0F});
  const float inset = std::min(frame.width * 0.5F, maximum_thumb_width * 0.5F);
  const float height = std::clamp(style.track_height, 0.0F, frame.height);
  return {
      frame.x + inset,
      frame.y + (frame.height - height) * 0.5F,
      std::max(0.0F, frame.width - inset * 2.0F),
      height,
  };
}

class RangeSliderLayout final : public Layout<RangeSliderLayout> {
public:
  using Layout::Layout;

  static LayoutResult Measure(LayoutContext& context, ViewNode& node, Constraints constraints) {
    const RangeSliderLayoutData data = node.LayoutValueOr<RangeSliderLayoutBinding>({});
    const float width = constraints.ConstrainWidth(std::max(0.0F, data.style.width));
    const float height = constraints.ConstrainHeight(std::max(0.0F, data.style.height));
    const Rect frame{0.0F, 0.0F, width, height};
    const Rect track = ResolveTrackBoundsForSize(frame, data.style);
    const float span = data.maximum - data.minimum;
    const float start_progress = span > 0.0F ? std::clamp((data.start - data.minimum) / span, 0.0F, 1.0F) : 0.0F;
    const float end_progress = span > 0.0F ? std::clamp((data.end - data.minimum) / span, 0.0F, 1.0F) : 1.0F;
    const float start_x = track.x + track.width * start_progress;
    const float end_x = track.x + track.width * end_progress;

    const float thumb_w = std::clamp(
        std::max({data.style.thumb_width, data.style.hovered_thumb_width, data.style.pressed_thumb_width, 16.0F}),
        0.0F, width
    );
    const float thumb_h = std::clamp(
        std::max({data.style.thumb_height, data.style.hovered_thumb_height, data.style.pressed_thumb_height, 16.0F}),
        0.0F, height
    );

    LayoutResult result;
    std::size_t index = 0;
    for (ViewNode& child : node.Children()) {
      const float center_x = index == 0 ? start_x : end_x;
      const float x = std::clamp(center_x - thumb_w * 0.5F, 0.0F, std::max(0.0F, width - thumb_w));
      const float y = (height - thumb_h) * 0.5F;
      context.Measure(child, Constraints{thumb_w, thumb_w, thumb_h, thumb_h});
      result.Place(child, {x, y});
      ++index;
    }
    result.SetSize({width, height});
    return result;
  }
};

struct RangeSliderSession {
  EventEmitter events;
  SliderStyle style;
  std::optional<ViewHandle> start_handle;
  std::optional<ViewHandle> end_handle;
  float start_value = 0.0F;
  float end_value = 1.0F;
  float minimum = 0.0F;
  float maximum = 1.0F;
  std::optional<float> step;
  float min_separation = 0.0F;
  float last_emitted_start = 0.0F;
  float last_emitted_end = 1.0F;
  std::optional<std::int64_t> pointer_id;
  ActiveThumb active_thumb = ActiveThumb::None;
  ActiveThumb hovered_thumb = ActiveThumb::None;
  float drag_origin_x = 0.0F;
  bool start_focused = false;
  bool end_focused = false;
  bool enabled = true;
  bool cancel_pending = false;
  std::function<void()> on_visual_state_changed;

  bool HasActivePointerDrag() const noexcept {
    return pointer_id.has_value();
  }

  void NotifyVisualChanged() const {
    if (on_visual_state_changed) {
      on_visual_state_changed();
    }
  }

  void EmitPair(float next_start, float next_end) {
    if (next_start == last_emitted_start && next_end == last_emitted_end) {
      return;
    }
    last_emitted_start = next_start;
    last_emitted_end = next_end;
    events.Emit<RangeSliderEvents::Changed>(next_start, next_end);
  }

  void EmitThumbAdjustment(bool is_start, float proposed) {
    if (!enabled || HasActivePointerDrag()) {
      return;
    }
    const float current_start = last_emitted_start;
    const float current_end = last_emitted_end;
    const float next_start =
        is_start ? SnapThumbValue(proposed, true, current_end, minimum, maximum, step, min_separation) : current_start;
    const float next_end =
        is_start ? current_end : SnapThumbValue(proposed, false, current_start, minimum, maximum, step, min_separation);
    if (next_start == current_start && next_end == current_end) {
      return;
    }
    events.Emit<RangeSliderEvents::Started>(start_value, end_value);
    EmitPair(next_start, next_end);
    events.Emit<RangeSliderEvents::Committed>(next_start, next_end);
  }

  void CancelPointerDrag() {
    cancel_pending = false;
    if (!pointer_id.has_value()) {
      return;
    }
    pointer_id.reset();
    active_thumb = ActiveThumb::None;
    last_emitted_start = start_value;
    last_emitted_end = end_value;
    NotifyVisualChanged();
    events.Emit<RangeSliderEvents::Canceled>();
  }
};

struct RangeSliderSurfaceModifier {
  static const detail::ModifierDescriptor& Descriptor();

  std::shared_ptr<RangeSliderSession> session;
  SliderStyle style;
  float start = 0.0F;
  float end = 1.0F;
  float minimum = 0.0F;
  float maximum = 1.0F;
  std::optional<float> step;
  float min_separation = 0.0F;

  bool operator==(const RangeSliderSurfaceModifier& other) const {
    return session == other.session && style == other.style && start == other.start && end == other.end &&
           minimum == other.minimum && maximum == other.maximum && step == other.step &&
           min_separation == other.min_separation;
  }
};

class RangeSliderSurfaceExtension final : public NodeExtension {
public:
  RangeSliderSurfaceExtension(ViewNode& node, const RangeSliderSurfaceModifier& modifier) {
    Update(node, modifier);
  }

  ~RangeSliderSurfaceExtension() override {
    if (session_) {
      session_->on_visual_state_changed = nullptr;
    }
  }

  void Update(ViewNode& node, const RangeSliderSurfaceModifier& modifier) {
    session_ = modifier.session;
    style_ = modifier.style;
    const bool geometry_changed = minimum_ != modifier.minimum || maximum_ != modifier.maximum ||
                                  step_ != modifier.step || min_separation_ != modifier.min_separation;
    const bool enabled = node.IsEnabled();
    if (session_ && session_->HasActivePointerDrag() && (!enabled || geometry_changed)) {
      // Declarative updates only mark cancellation; mounted input or frame dispatch owns its event.
      session_->cancel_pending = true;
    }
    minimum_ = modifier.minimum;
    maximum_ = modifier.maximum;
    step_ = modifier.step;
    min_separation_ = modifier.min_separation;
    start_ = modifier.start;
    end_ = modifier.end;

    if (session_) {
      session_->enabled = enabled;
      session_->style = style_;
      session_->minimum = minimum_;
      session_->maximum = maximum_;
      session_->step = step_;
      session_->min_separation = min_separation_;
      session_->start_value = start_;
      session_->end_value = end_;
      // Controlled writeback and theme recomposition must not replace the active pointer's final proposal.
      if (!session_->HasActivePointerDrag()) {
        session_->last_emitted_start = start_;
        session_->last_emitted_end = end_;
      }
      session_->on_visual_state_changed = [this] {
        UpdateThumbSizes(session_ && session_->enabled);
        InvalidatePaint();
      };
    }
    if (!enabled && session_) {
      session_->hovered_thumb = ActiveThumb::None;
    }
    UpdateThumbSizes(enabled);
    InvalidatePaint();
  }

  void OnInteraction(ViewNode&, const InteractionState& interaction, const std::optional<InteractionEvent>&) override {
    if (!session_) {
      return;
    }
    session_->enabled = interaction.enabled;
    if (!interaction.enabled) {
      session_->hovered_thumb = ActiveThumb::None;
      if (session_->HasActivePointerDrag()) {
        session_->cancel_pending = true;
      }
    }
    UpdateThumbSizes(interaction.enabled);
    InvalidatePaint();
  }

  FrameResult OnFrame(ViewNode& node, const FrameInfo& frame) override {
    if (session_ && (session_->cancel_pending || (!node.IsEnabled() && session_->HasActivePointerDrag()))) {
      session_->CancelPointerDrag();
    }
    const float prev_sw = start_thumb_width_.Value();
    const float prev_sh = start_thumb_height_.Value();
    const float prev_ew = end_thumb_width_.Value();
    const float prev_eh = end_thumb_height_.Value();
    const MotionAdvanceResult sw = start_thumb_width_.Advance(frame);
    const MotionAdvanceResult sh = start_thumb_height_.Advance(frame);
    const MotionAdvanceResult ew = end_thumb_width_.Advance(frame);
    const MotionAdvanceResult eh = end_thumb_height_.Advance(frame);
    if (start_thumb_width_.Value() != prev_sw || start_thumb_height_.Value() != prev_sh ||
        end_thumb_width_.Value() != prev_ew || end_thumb_height_.Value() != prev_eh) {
      InvalidatePaint();
    }
    const bool needs_frame = sw.needs_frame || sh.needs_frame || ew.needs_frame || eh.needs_frame;
    std::optional<double> wake = detail::EarliestWakeAfter(sw.wake_after, sh.wake_after);
    wake = detail::EarliestWakeAfter(wake, ew.wake_after);
    wake = detail::EarliestWakeAfter(wake, eh.wake_after);
    return {.needs_frame = needs_frame, .wake_after = wake};
  }

  bool HitTest(ViewNode& node, Point position) const override {
    return node.IsEnabled() && node.Bounds().Contains(position);
  }

  bool HoverHitTest(ViewNode& node, Point position) const override {
    return HitTest(node, position);
  }

  void OnHover(ViewNode& node, const HoverEvent& event) override {
    if (!session_) {
      return;
    }
    ActiveThumb next = ActiveThumb::None;
    if (node.IsEnabled() && event.type != HoverEventType::Leave) {
      const Rect track = ResolveTrackBoundsForSize(node.Bounds(), style_);
      const float span = maximum_ - minimum_;
      const float sx = track.x + track.width * ((start_ - minimum_) / span);
      const float ex = track.x + track.width * ((end_ - minimum_) / span);
      next = std::abs(event.position.x - sx) <= std::abs(event.position.x - ex) ? ActiveThumb::Start
                                                                                 : ActiveThumb::End;
    }
    if (session_->hovered_thumb != next) {
      session_->hovered_thumb = next;
      UpdateThumbSizes(node.IsEnabled());
      InvalidatePaint();
    }
  }

  PointerResult OnPointer(ViewNode& node, const PointerEvent& event) override {
    if (!session_) {
      return PointerResult::Ignored;
    }
    if (!node.IsEnabled() || session_->cancel_pending) {
      session_->CancelPointerDrag();
      return PointerResult::Ignored;
    }
    if (event.type == PointerEventType::Down) {
      if (event.changed_button != PointerButton::Primary || session_->HasActivePointerDrag()) {
        return PointerResult::Ignored;
      }
      const Rect track = ResolveTrackBoundsForSize(node.Bounds(), style_);
      const float span = maximum_ - minimum_;
      const float sx = track.x + track.width * ((start_ - minimum_) / span);
      const float ex = track.x + track.width * ((end_ - minimum_) / span);

      session_->pointer_id = event.pointer_id;
      session_->last_emitted_start = start_;
      session_->last_emitted_end = end_;
      session_->drag_origin_x = event.position.x;

      if (std::abs(end_ - start_) <= range_epsilon) {
        // When both thumbs overlap, decide by clear click offset or lock on the first drag direction so overlapped
        // thumbs never trap the user at an endpoint.
        if (event.position.x < sx - 2.0F && start_ > minimum_ + range_epsilon) {
          session_->active_thumb = ActiveThumb::Start;
        } else if (event.position.x > ex + 2.0F && end_ < maximum_ - range_epsilon) {
          session_->active_thumb = ActiveThumb::End;
        } else {
          session_->active_thumb = ActiveThumb::Pending;
        }
      } else {
        const float dist_start = std::abs(event.position.x - sx);
        const float dist_end = std::abs(event.position.x - ex);
        if (dist_start < dist_end) {
          session_->active_thumb = ActiveThumb::Start;
        } else if (dist_end < dist_start) {
          session_->active_thumb = ActiveThumb::End;
        } else {
          session_->active_thumb = event.position.x >= (sx + ex) * 0.5F ? ActiveThumb::End : ActiveThumb::Start;
        }
      }

      FocusActiveThumb();
      UpdateThumbSizes(true);
      InvalidatePaint();
      session_->events.Emit<RangeSliderEvents::Started>(start_, end_);
      if (session_->active_thumb != ActiveThumb::Pending) {
        EmitPointerValue(node, event.position.x);
      }
      return PointerResult::Capture;
    }
    if (!session_->HasActivePointerDrag() || *session_->pointer_id != event.pointer_id) {
      return PointerResult::Ignored;
    }
    if (event.type == PointerEventType::Move) {
      ResolvePendingThumb(event.position.x);
      if (session_->active_thumb != ActiveThumb::Pending) {
        EmitPointerValue(node, event.position.x);
      }
      return PointerResult::Handled;
    }
    if (event.type == PointerEventType::Up) {
      ResolvePendingThumb(event.position.x);
      if (session_->active_thumb != ActiveThumb::Pending) {
        EmitPointerValue(node, event.position.x);
      }
      const float final_start = session_->last_emitted_start;
      const float final_end = session_->last_emitted_end;
      // Clear ownership before callbacks so later cancellation cannot terminate the same adjustment twice.
      session_->pointer_id.reset();
      session_->active_thumb = ActiveThumb::None;
      UpdateThumbSizes(true);
      InvalidatePaint();
      session_->events.Emit<RangeSliderEvents::Committed>(final_start, final_end);
      return PointerResult::Handled;
    }
    if (event.type == PointerEventType::Cancel) {
      session_->CancelPointerDrag();
      return PointerResult::Handled;
    }
    return PointerResult::Ignored;
  }

  void PaintAboveContent(const ViewNode& node, PaintContext& context) const override {
    const Rect frame = node.Bounds();
    if (frame.width <= 0.0F || frame.height <= 0.0F) {
      return;
    }
    const Rect track = ResolveTrackBoundsForSize(frame, style_);
    const float span = maximum_ - minimum_;
    const float start_progress = span > 0.0F ? (start_ - minimum_) / span : 0.0F;
    const float end_progress = span > 0.0F ? (end_ - minimum_) / span : 1.0F;
    const float start_x = track.x + track.width * start_progress;
    const float end_x = track.x + track.width * end_progress;

    const float start_w = std::clamp(start_thumb_width_.Value(), 0.0F, frame.width);
    const float start_h = std::clamp(start_thumb_height_.Value(), 0.0F, frame.height);
    const float end_w = std::clamp(end_thumb_width_.Value(), 0.0F, frame.width);
    const float end_h = std::clamp(end_thumb_height_.Value(), 0.0F, frame.height);

    const float start_gap = style_.thumb_track_gap > 0.0F ? start_w * 0.5F + style_.thumb_track_gap : 0.0F;
    const float end_gap = style_.thumb_track_gap > 0.0F ? end_w * 0.5F + style_.thumb_track_gap : 0.0F;

    const float left_end = std::clamp(start_x - start_gap, track.x, track.x + track.width);
    const float active_start = std::clamp(start_x + start_gap, track.x, track.x + track.width);
    const float active_end = std::clamp(end_x - end_gap, track.x, track.x + track.width);
    const float right_start = std::clamp(end_x + end_gap, track.x, track.x + track.width);

    const bool disabled = !node.IsEnabled();
    const Color inactive_track = disabled ? style_.disabled_inactive_track : style_.inactive_track;
    const Color active_tick = disabled ? style_.disabled_active_tick : style_.active_tick;
    const Color inactive_tick = disabled ? style_.disabled_inactive_tick : style_.inactive_tick;
    const Color stop_indicator = disabled ? style_.disabled_stop_indicator : style_.stop_indicator;
    const Color thumb = disabled ? style_.disabled_thumb : style_.thumb;

    const Brush active_fill = disabled ? Brush{style_.disabled_active_track} : style_.active_track;
    DrawTrackSegment(context, {track.x, track.y, left_end - track.x, track.height}, inactive_track, true, false);
    if (active_end > active_start) {
      DrawTrackSegment(context, {active_start, track.y, active_end - active_start, track.height}, active_fill, false,
                       false);
    }
    DrawTrackSegment(context, {right_start, track.y, track.x + track.width - right_start, track.height}, inactive_track,
                     false, true);

    DrawTicks(context, track, start_x, end_x, start_progress, end_progress, start_gap, end_gap, active_tick,
              inactive_tick);
    DrawStopIndicators(context, track, start_x, end_x, start_gap, end_gap, stop_indicator);

    const bool start_on_top = session_ && (session_->active_thumb == ActiveThumb::Start ||
                                           (session_->active_thumb == ActiveThumb::None && session_->start_focused &&
                                            !session_->end_focused));
    if (start_on_top) {
      DrawThumb(context, frame, end_x, end_w, end_h, thumb, disabled);
      DrawThumb(context, frame, start_x, start_w, start_h, thumb, disabled);
    } else {
      DrawThumb(context, frame, start_x, start_w, start_h, thumb, disabled);
      DrawThumb(context, frame, end_x, end_w, end_h, thumb, disabled);
    }
  }

private:
  void FocusActiveThumb() const {
    if (!session_) {
      return;
    }
    if (session_->active_thumb == ActiveThumb::Start && session_->start_handle.has_value()) {
      session_->start_handle->RequestFocus(false);
    } else if (session_->active_thumb == ActiveThumb::End && session_->end_handle.has_value()) {
      session_->end_handle->RequestFocus(false);
    } else if (session_->active_thumb == ActiveThumb::Pending) {
      if (end_ < maximum_ - range_epsilon && session_->end_handle.has_value()) {
        session_->end_handle->RequestFocus(false);
      } else if (session_->start_handle.has_value()) {
        session_->start_handle->RequestFocus(false);
      }
    }
  }

  void ResolvePendingThumb(float pointer_x) {
    if (!session_ || session_->active_thumb != ActiveThumb::Pending) {
      return;
    }
    const float dx = pointer_x - session_->drag_origin_x;
    if (std::abs(dx) <= 0.5F) {
      return;
    }
    if (dx < 0.0F && session_->last_emitted_start > minimum_ + range_epsilon) {
      session_->active_thumb = ActiveThumb::Start;
    } else if (dx > 0.0F && session_->last_emitted_end < maximum_ - range_epsilon) {
      session_->active_thumb = ActiveThumb::End;
    } else if (session_->last_emitted_start > minimum_ + range_epsilon) {
      session_->active_thumb = ActiveThumb::Start;
    } else {
      session_->active_thumb = ActiveThumb::End;
    }
    FocusActiveThumb();
    UpdateThumbSizes(true);
    InvalidatePaint();
  }

  void EmitPointerValue(ViewNode& node, float pointer_x) {
    if (!session_) {
      return;
    }
    const Rect track = ResolveTrackBoundsForSize(node.Bounds(), style_);
    const float progress = track.width > 0.0F ? std::clamp((pointer_x - track.x) / track.width, 0.0F, 1.0F) : 0.0F;
    const float raw_value = minimum_ + (maximum_ - minimum_) * progress;
    if (session_->active_thumb == ActiveThumb::Start) {
      const float snapped = SnapThumbValue(raw_value, true, session_->last_emitted_end, minimum_, maximum_, step_,
                                           min_separation_);
      session_->EmitPair(snapped, session_->last_emitted_end);
    } else if (session_->active_thumb == ActiveThumb::End) {
      const float snapped = SnapThumbValue(raw_value, false, session_->last_emitted_start, minimum_, maximum_, step_,
                                           min_separation_);
      session_->EmitPair(session_->last_emitted_start, snapped);
    }
  }

  void DrawThumb(PaintContext& context, Rect frame, float center_x, float width, float height, Color color,
                 bool disabled) const {
    if (width <= 0.0F || height <= 0.0F || color.alpha <= 0.0F) {
      return;
    }
    const Rect thumb_rect{
        center_x - width * 0.5F,
        frame.y + (frame.height - height) * 0.5F,
        width,
        height,
    };
    const CornerRadii thumb_radii{std::min(width, height) * 0.5F};
    if (!disabled && style_.thumb_shadow.has_value() && style_.thumb_shadow->color.alpha > 0.0F) {
      const Shadow& s = *style_.thumb_shadow;
      context.DrawShadow(thumb_rect, s.color, s.offset, s.blur_radius, s.spread, thumb_radii);
    }
    context.DrawRect(thumb_rect, color, thumb_radii);
    if (!disabled && style_.thumb_border.has_value() && style_.thumb_border->width > 0.0F &&
        style_.thumb_border->color.alpha > 0.0F) {
      context.DrawBorder(thumb_rect, style_.thumb_border->color, StrokeStyle{.width = style_.thumb_border->width},
                         thumb_radii);
    }
  }

  void DrawTrackSegment(PaintContext& context, Rect segment, const Brush& brush, bool rounded_start,
                        bool rounded_end) const {
    if (segment.width <= 0.0F || segment.height <= 0.0F || !detail::BrushIsVisible(brush)) {
      return;
    }
    const float outer_radius = segment.height * 0.5F;
    const float inside_radius = std::clamp(style_.track_inside_corner_radius, 0.0F, outer_radius);
    float start_radius = rounded_start ? outer_radius : inside_radius;
    float end_radius = rounded_end ? outer_radius : inside_radius;
    const float combined_radius = start_radius + end_radius;
    if (combined_radius > segment.width) {
      const float scale = segment.width / combined_radius;
      start_radius *= scale;
      end_radius *= scale;
    }
    const float right = segment.x + segment.width;
    const float bottom = segment.y + segment.height;
    Path path;
    path.MoveTo({segment.x + start_radius, segment.y})
        .LineTo({right - end_radius, segment.y})
        .QuadraticTo({right, segment.y}, {right, segment.y + end_radius})
        .LineTo({right, bottom - end_radius})
        .QuadraticTo({right, bottom}, {right - end_radius, bottom})
        .LineTo({segment.x + start_radius, bottom})
        .QuadraticTo({segment.x, bottom}, {segment.x, bottom - start_radius})
        .LineTo({segment.x, segment.y + start_radius})
        .QuadraticTo({segment.x, segment.y}, {segment.x + start_radius, segment.y})
        .Close();
    context.FillPath(std::move(path), brush, segment);
  }

  void DrawTicks(
      PaintContext& context,
      const Rect& track,
      float start_x,
      float end_x,
      float start_progress,
      float end_progress,
      float start_gap,
      float end_gap,
      Color active_color,
      Color inactive_color
  ) const {
    const float tick_size = std::max(0.0F, style_.tick_size);
    if (!step_.has_value() || tick_size <= 0.0F || track.width <= 0.0F || track.height <= 0.0F) {
      return;
    }
    const double interval_count = std::ceil(static_cast<double>(maximum_ - minimum_) / *step_);
    if (!std::isfinite(interval_count) || interval_count <= 1.0 || interval_count > 512.0 ||
        track.width / static_cast<float>(interval_count) < tick_size * 1.5F) {
      return;
    }
    const float radius = tick_size * 0.5F;
    const float center_y = track.y + track.height * 0.5F;
    for (int interval = 1; interval < static_cast<int>(interval_count); ++interval) {
      const float tick_value = std::min(maximum_, minimum_ + static_cast<float>(interval) * *step_);
      const float tick_progress = (tick_value - minimum_) / (maximum_ - minimum_);
      const float tick_x = track.x + track.width * tick_progress;
      if (std::abs(tick_x - start_x) <= start_gap + radius || std::abs(tick_x - end_x) <= end_gap + radius) {
        continue;
      }
      const bool active = tick_progress > start_progress && tick_progress < end_progress;
      const Color color = active ? active_color : inactive_color;
      if (color.alpha > 0.0F) {
        context.DrawCircle({tick_x, center_y}, radius, color);
      }
    }
  }

  void DrawStopIndicators(
      PaintContext& context,
      const Rect& track,
      float start_x,
      float end_x,
      float start_gap,
      float end_gap,
      Color color
  ) const {
    const float size = std::max(0.0F, style_.stop_indicator_size);
    if (size <= 0.0F || track.width <= 0.0F || track.height <= 0.0F || color.alpha <= 0.0F) {
      return;
    }
    const float radius = size * 0.5F;
    const float center_y = track.y + track.height * 0.5F;
    const float left_stop_x = track.x + track.height * 0.5F;
    const float right_stop_x = track.x + track.width - track.height * 0.5F;
    if (std::abs(left_stop_x - start_x) > start_gap + radius && std::abs(left_stop_x - end_x) > end_gap + radius) {
      context.DrawCircle({left_stop_x, center_y}, radius, color);
    }
    if (std::abs(right_stop_x - start_x) > start_gap + radius && std::abs(right_stop_x - end_x) > end_gap + radius) {
      context.DrawCircle({right_stop_x, center_y}, radius, color);
    }
  }

  void UpdateThumbSizes(bool enabled) {
    const auto target_for = [this, enabled](bool is_start) -> std::pair<float, float> {
      const bool pressed = session_ && session_->active_thumb == (is_start ? ActiveThumb::Start : ActiveThumb::End);
      const bool focused = session_ && (is_start ? session_->start_focused : session_->end_focused);
      const bool hovered = session_ && session_->hovered_thumb == (is_start ? ActiveThumb::Start : ActiveThumb::End);
      float w = style_.thumb_width;
      float h = style_.thumb_height;
      if (enabled && (pressed || focused)) {
        w = style_.pressed_thumb_width;
        h = style_.pressed_thumb_height;
      } else if (enabled && hovered) {
        w = style_.hovered_thumb_width;
        h = style_.hovered_thumb_height;
      }
      return {std::max(0.0F, w), std::max(0.0F, h)};
    };
    const auto [sw, sh] = target_for(true);
    const auto [ew, eh] = target_for(false);
    if (!thumb_sizes_initialized_) {
      start_thumb_width_.Set(sw);
      start_thumb_height_.Set(sh);
      end_thumb_width_.Set(ew);
      end_thumb_height_.Set(eh);
      thumb_sizes_initialized_ = true;
      return;
    }
    const TweenSpec animation{style_.animation_duration};
    start_thumb_width_.AnimateTo(sw, animation);
    start_thumb_height_.AnimateTo(sh, animation);
    end_thumb_width_.AnimateTo(ew, animation);
    end_thumb_height_.AnimateTo(eh, animation);
  }

  std::shared_ptr<RangeSliderSession> session_;
  SliderStyle style_;
  MotionController start_thumb_width_;
  MotionController start_thumb_height_;
  MotionController end_thumb_width_;
  MotionController end_thumb_height_;
  float start_ = 0.0F;
  float end_ = 1.0F;
  float minimum_ = 0.0F;
  float maximum_ = 1.0F;
  std::optional<float> step_;
  float min_separation_ = 0.0F;
  bool thumb_sizes_initialized_ = false;
};

const detail::ModifierDescriptor& RangeSliderSurfaceModifier::Descriptor() {
  return detail::ModifierDescriptorFor<RangeSliderSurfaceModifier, RangeSliderSurfaceExtension>();
}

struct RangeSliderThumbModifier {
  static const detail::ModifierDescriptor& Descriptor();

  std::shared_ptr<RangeSliderSession> session;
  bool is_start = true;
  float value = 0.0F;
  float allowed_min = 0.0F;
  float allowed_max = 1.0F;
  std::optional<float> step;
  StringVariant label;

  bool operator==(const RangeSliderThumbModifier& other) const {
    return session == other.session && is_start == other.is_start && value == other.value &&
           allowed_min == other.allowed_min && allowed_max == other.allowed_max && step == other.step &&
           label == other.label;
  }
};

class RangeSliderThumbExtension final : public NodeExtension {
public:
  RangeSliderThumbExtension(ViewNode& node, const RangeSliderThumbModifier& modifier) {
    Update(node, modifier);
  }

  ~RangeSliderThumbExtension() override {
    if (session_) {
      if (is_start_) {
        session_->start_focused = false;
      } else {
        session_->end_focused = false;
      }
    }
  }

  void Update(ViewNode&, const RangeSliderThumbModifier& modifier) {
    const bool semantics_changed = is_start_ != modifier.is_start || value_ != modifier.value ||
                                   allowed_min_ != modifier.allowed_min || allowed_max_ != modifier.allowed_max ||
                                   step_ != modifier.step || label_ != modifier.label;
    session_ = modifier.session;
    is_start_ = modifier.is_start;
    value_ = modifier.value;
    allowed_min_ = modifier.allowed_min;
    allowed_max_ = modifier.allowed_max;
    step_ = modifier.step;
    label_ = modifier.label;
    if (semantics_changed) {
      InvalidateSemantics();
    }
  }

  void OnFocusChanged(ViewNode&, bool focused, bool) override {
    if (!session_) {
      return;
    }
    bool& slot = is_start_ ? session_->start_focused : session_->end_focused;
    if (slot != focused) {
      slot = focused;
      session_->NotifyVisualChanged();
    }
  }

  bool OnKey(ViewNode& node, const KeyEvent& event) override {
    if (!node.IsEnabled() || !session_ || event.type != KeyEventType::Down) {
      return false;
    }
    if (event.key == Key::Escape && session_->HasActivePointerDrag()) {
      session_->CancelPointerDrag();
      return true;
    }
    if (session_->HasActivePointerDrag() || event.modifiers.alt || event.modifiers.control || event.modifiers.meta) {
      return false;
    }
    const float increment = session_->step.value_or((session_->maximum - session_->minimum) / 100.0F);
    const float page_increment = increment * 10.0F;
    const float current = is_start_ ? session_->last_emitted_start : session_->last_emitted_end;
    switch (event.key) {
    case Key::ArrowLeft:
    case Key::ArrowDown:
      session_->EmitThumbAdjustment(is_start_, current - increment);
      return true;
    case Key::ArrowRight:
    case Key::ArrowUp:
      session_->EmitThumbAdjustment(is_start_, current + increment);
      return true;
    case Key::PageDown:
      session_->EmitThumbAdjustment(is_start_, current - page_increment);
      return true;
    case Key::PageUp:
      session_->EmitThumbAdjustment(is_start_, current + page_increment);
      return true;
    case Key::Home:
      session_->EmitThumbAdjustment(is_start_, allowed_min_);
      return true;
    case Key::End:
      session_->EmitThumbAdjustment(is_start_, allowed_max_);
      return true;
    default:
      return false;
    }
  }

  void BuildSemantics(SemanticBuilder& builder) const override {
    Semantics semantics;
    semantics.role = SemanticRole::Slider;
    semantics.label = label_;
    semantics.range = SemanticRange{
        allowed_min_,
        allowed_max_,
        value_,
        step_.has_value() ? std::optional<double>{*step_} : std::nullopt,
    };
    builder.SetOwner(std::move(semantics));
    builder.AddAction(0, SemanticActionKind::SetValue);
    builder.AddAction(0, SemanticActionKind::Increment);
    builder.AddAction(0, SemanticActionKind::Decrement);
  }

  bool OnSemanticAction(std::uint64_t local_id, const SemanticAction& action) override {
    if (local_id != 0 || !session_ || !session_->enabled || session_->HasActivePointerDrag()) {
      return false;
    }
    const float increment = session_->step.value_or((session_->maximum - session_->minimum) / 100.0F);
    float requested = value_;
    if (action.kind == SemanticActionKind::SetValue) {
      const auto* value = std::get_if<double>(&action.value);
      if (value == nullptr || !std::isfinite(*value)) {
        return false;
      }
      requested = static_cast<float>(*value);
    } else if (action.kind == SemanticActionKind::Increment) {
      requested += increment;
    } else if (action.kind == SemanticActionKind::Decrement) {
      requested -= increment;
    } else {
      return false;
    }
    session_->EmitThumbAdjustment(is_start_, requested);
    return true;
  }

private:
  std::shared_ptr<RangeSliderSession> session_;
  bool is_start_ = true;
  float value_ = 0.0F;
  float allowed_min_ = 0.0F;
  float allowed_max_ = 1.0F;
  std::optional<float> step_;
  StringVariant label_;
};

const detail::ModifierDescriptor& RangeSliderThumbModifier::Descriptor() {
  return detail::ModifierDescriptorFor<RangeSliderThumbModifier, RangeSliderThumbExtension>();
}

struct RangeSliderThumbProperties {
  std::optional<FocusRing> focus_ring;

  static const detail::ModifierDescriptor& Descriptor() {
    static const detail::ModifierDescriptor descriptor{
        [](detail::ViewSpec& spec, detail::ModifierSpec& modifier, const std::shared_ptr<const Environment>&,
           detail::AppResources&) {
          const auto& props = *static_cast<const RangeSliderThumbProperties*>(modifier.value.get());
          if (props.focus_ring.has_value()) {
            spec.properties.focus_ring = *props.focus_ring;
          }
          spec.properties.disabled_opacity = 1.0F;
        },
        nullptr,
        nullptr,
        false,
        nullptr,
        nullptr,
    };
    return descriptor;
  }
};

View BuildThumbNode(
    const std::shared_ptr<RangeSliderSession>& session,
    const SliderStyle& style,
    const ViewHandle& handle,
    bool is_start,
    float value,
    float allowed_min,
    float allowed_max,
    std::optional<float> step,
    StringVariant label
) {
  if (style.focus_ring.has_value()) {
    ValidateFocusRing(*style.focus_ring);
  }
  const float corner = std::min(style.thumb_width, style.thumb_height) * 0.5F;
  return Stack {}.With(
      Focusable{},
      handle,
      CornerRadius(std::max(0.0F, corner)),
      RangeSliderThumbProperties{.focus_ring = style.focus_ring},
      RangeSliderThumbModifier{
          .session = session,
          .is_start = is_start,
          .value = value,
          .allowed_min = allowed_min,
          .allowed_max = allowed_max,
          .step = step,
          .label = std::move(label),
      }
  );
}

std::function<View()> MakeRangeSliderScopeFactory(RangeSliderConfiguration configuration) {
  return [configuration = std::move(configuration)]() -> View {
    if (configuration.min_separation > configuration.maximum - configuration.minimum) {
      throw std::invalid_argument("HuxerUI RangeSlider minimum separation must not exceed range span");
    }
    const std::shared_ptr<const Environment> environment = detail::CurrentEnvironment();
    const ThemeSpec& theme = detail::ResolveThemeSpec(environment);
    const SliderStyle style = ResolveStyle(environment, detail::DefaultSliderStyle, theme);

    const EventEmitter events = UseEvents();
    auto session_state = UseState(std::make_shared<RangeSliderSession>());
    const ViewHandle start_handle = UseViewHandle();
    const ViewHandle end_handle = UseViewHandle();

    const auto [clamped_start, clamped_end] = ClampRangePair(
        configuration.start, configuration.end, configuration.minimum, configuration.maximum,
        configuration.min_separation
    );

    const std::shared_ptr<RangeSliderSession> session = session_state.Get();
    session->events = events;
    session->start_handle = start_handle;
    session->end_handle = end_handle;

    const StringVariant start_label = configuration.start_label.value_or(StringVariant{strings::range_slider_start});
    const StringVariant end_label = configuration.end_label.value_or(StringVariant{strings::range_slider_end});

    const float start_allowed_max = std::max(configuration.minimum, clamped_end - configuration.min_separation);
    const float end_allowed_min = std::min(configuration.maximum, clamped_start + configuration.min_separation);

    return RangeSliderLayout {
      BuildThumbNode(session, style, start_handle, true, clamped_start, configuration.minimum, start_allowed_max,
                     configuration.step, start_label),
      BuildThumbNode(session, style, end_handle, false, clamped_end, end_allowed_min, configuration.maximum,
                     configuration.step, end_label),
    }
        .LayoutValue<RangeSliderLayoutBinding>(RangeSliderLayoutData{
            .style = style,
            .start = clamped_start,
            .end = clamped_end,
            .minimum = configuration.minimum,
            .maximum = configuration.maximum,
        })
        .With(
            RangeSliderThumbProperties{},
            RangeSliderSurfaceModifier{
                .session = session,
                .style = style,
                .start = clamped_start,
                .end = clamped_end,
                .minimum = configuration.minimum,
                .maximum = configuration.maximum,
                .step = configuration.step,
                .min_separation = configuration.min_separation,
            }
        );
  };
}

const detail::ModifierDescriptor& RangeSliderConfiguration::Descriptor() {
  static const detail::ModifierDescriptor descriptor{
      [](detail::ViewSpec& spec, detail::ModifierSpec& modifier, const std::shared_ptr<const Environment>&,
         detail::AppResources&) {
        const auto& configuration = *static_cast<const RangeSliderConfiguration*>(modifier.value.get());
        spec.properties.disabled_opacity = 1.0F;
        spec.scope_factory = MakeRangeSliderScopeFactory(configuration);
      },
      nullptr,
      nullptr,
      false,
      nullptr,
      nullptr,
  };
  return descriptor;
}

} // namespace

RangeSlider::RangeSlider(float start, float end)
    : detail::TypedView<RangeSlider>(std::make_shared<detail::ViewSpec>(detail::NodeKind::Scope)),
      start_(start),
      end_(end) {
  if (!std::isfinite(start) || !std::isfinite(end)) {
    throw std::invalid_argument("HuxerUI RangeSlider values must be finite");
  }
  if (start > end) {
    throw std::invalid_argument("HuxerUI RangeSlider start must not exceed end");
  }
  UpdateModifier();
}

RangeSlider RangeSlider::Range(float minimum, float maximum) && {
  if (!std::isfinite(minimum) || !std::isfinite(maximum) || minimum >= maximum) {
    throw std::invalid_argument("HuxerUI RangeSlider range must be finite and increasing");
  }
  minimum_ = minimum;
  maximum_ = maximum;
  UpdateModifier();
  return std::move(*this);
}

RangeSlider RangeSlider::Step(float step) && {
  if (!std::isfinite(step) || step <= 0.0F) {
    throw std::invalid_argument("HuxerUI RangeSlider step must be finite and greater than zero");
  }
  step_ = step;
  UpdateModifier();
  return std::move(*this);
}

RangeSlider RangeSlider::MinSeparation(float separation) && {
  if (!std::isfinite(separation) || separation < 0.0F) {
    throw std::invalid_argument("HuxerUI RangeSlider minimum separation must be finite and non-negative");
  }
  min_separation_ = separation;
  UpdateModifier();
  return std::move(*this);
}

RangeSlider RangeSlider::StartLabel(StringVariant label) && {
  start_label_ = std::move(label);
  UpdateModifier();
  return std::move(*this);
}

RangeSlider RangeSlider::EndLabel(StringVariant label) && {
  end_label_ = std::move(label);
  UpdateModifier();
  return std::move(*this);
}

void RangeSlider::UpdateModifier() {
  SetModifier(detail::MakeModifierSpec(RangeSliderConfiguration{
      .start = start_,
      .end = end_,
      .minimum = minimum_,
      .maximum = maximum_,
      .step = step_,
      .min_separation = min_separation_,
      .start_label = start_label_,
      .end_label = end_label_,
  }));
}

} // namespace huxerui
