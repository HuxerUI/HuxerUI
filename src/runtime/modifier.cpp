#include "mounted_node_internal.h"
#include "internal_access.h"

#include <algorithm>
#include <any>
#include <array>
#include <cmath>
#include <concepts>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <variant>

#include <huxerui/theme.h>

#include "graphics/paint_internal.h"
#include "resources/resource_internal.h"

namespace huxerui {

namespace {

ScrollBarStyle ResolveScrollBarStyle(
    const std::shared_ptr<const Environment>& environment, const std::optional<ScrollBarStyle>& explicit_style
) {
  if (explicit_style.has_value()) {
    return *explicit_style;
  }
  return detail::ResolveStyle(environment, detail::DefaultScrollBarStyle, detail::ResolveThemeSpec(environment));
}

class ScrollBarExtension final : public NodeExtension {
public:
  ScrollBarExtension(ViewNode& node, const ScrollBar& modifier) {
    Update(node, modifier);
  }

  void Update(ViewNode&, const ScrollBar& modifier) {
    if (!modifier.style.has_value()) {
      throw std::logic_error("HuxerUI compiled scroll bar style is missing");
    }
    style_ = *modifier.style;
  }

  NodeExtension::FrameResult OnFrame(ViewNode& node, const FrameInfo& frame) override {
    auto& mounted = static_cast<detail::MountedNode&>(node);
    const float previous_opacity = opacity_.Value();
    const auto finish = [&](NodeExtension::FrameResult result) {
      if (opacity_.Value() != previous_opacity) {
        InvalidatePaint();
      }
      return result;
    };
    const bool has_bar = mounted.scroll_state && std::ranges::any_of(mounted.scroll_state->Axes(), [&](Axis axis) {
      return detail::ResolveScrollBarGeometry(mounted, axis).has_value();
    });
    if (!node.IsEnabled() || !has_bar) {
      opacity_.Set(0.0F);
      initialized_ = false;
      return finish({});
    }

    if (!initialized_) {
      opacity_.Set(1.0F);
      hide_deadline_ = frame.timestamp + style_.fade_out_delay;
      initialized_ = true;
    }
    if (activity_pending_) {
      opacity_.AnimateTo(1.0F, TweenSpec{style_.fade_in_duration});
      hide_deadline_ = frame.timestamp + style_.fade_out_delay;
      activity_pending_ = false;
    }
    if (hide_delay_pending_) {
      hide_deadline_ = frame.timestamp + style_.fade_out_delay;
      hide_delay_pending_ = false;
    }

    const bool held = hovered_ || pointer_dragging_ || scroll_dragging_[0] || scroll_dragging_[1];
    if (held) {
      opacity_.AnimateTo(1.0F, TweenSpec{style_.fade_in_duration});
    } else if (frame.timestamp >= hide_deadline_) {
      opacity_.AnimateTo(0.0F, TweenSpec{style_.fade_out_duration});
    }

    const MotionAdvanceResult opacity_result = opacity_.Advance(frame);
    if (opacity_result.needs_frame) {
      return finish({
          true,
          opacity_result.wake_after,
      });
    }
    if (!held && opacity_.Value() > 0.0F && frame.timestamp < hide_deadline_) {
      return finish({
          false,
          hide_deadline_ - frame.timestamp,
      });
    }
    return finish({});
  }

  void OnScrollActivity(ViewNode&, const ScrollActivity& activity) override {
    activity_pending_ = true;
    InvalidatePaint();
    if (activity.phase == ScrollPhase::Begin) {
      scroll_dragging_[detail::ScrollAxisIndex(activity.axis)] = true;
    } else if (activity.phase == ScrollPhase::End || activity.phase == ScrollPhase::Cancel) {
      scroll_dragging_[detail::ScrollAxisIndex(activity.axis)] = false;
      hide_delay_pending_ = true;
    }
  }

  bool HitTest(ViewNode& node, Point position) const override {
    return node.IsEnabled() && opacity_.Value() > 0.01F && BarAt(node, position).has_value();
  }

  bool HoverHitTest(ViewNode& node, Point position) const override {
    return HitTest(node, position);
  }

  void OnHover(ViewNode&, const HoverEvent& event) override {
    const bool hovered = event.type != HoverEventType::Leave;
    if (hovered_ == hovered) {
      return;
    }
    hovered_ = hovered;
    if (hovered) {
      activity_pending_ = true;
    } else {
      hide_delay_pending_ = true;
    }
  }

  NodeExtension::PointerResult OnPointer(ViewNode& node, const PointerEvent& event) override {
    auto& mounted = static_cast<detail::MountedNode&>(node);
    if (!node.IsEnabled()) {
      if (pointer_dragging_) {
        detail::NotifyScrollNodeActivity(mounted, pointer_axis_, ScrollSource::Scrollbar, ScrollPhase::Cancel, 0.0F);
      }
      pointer_id_.reset();
      pointer_dragging_ = false;
      pointer_draggable_ = false;
      return NodeExtension::PointerResult::Ignored;
    }
    if (event.type == PointerEventType::Down) {
      const auto geometry = BarAt(node, event.position);
      if (!geometry || opacity_.Value() <= 0.01F) {
        return NodeExtension::PointerResult::Ignored;
      }

      pointer_id_ = event.pointer_id;
      pointer_axis_ = geometry->axis;
      pointer_origin_ = geometry->axis == Axis::Vertical ? event.position.y : event.position.x;
      offset_origin_ = geometry->scroll_offset;
      maximum_offset_ = geometry->maximum_offset;
      thumb_travel_ = geometry->thumb_travel;
      pointer_draggable_ = geometry->thumb_travel > 0.0F && geometry->thumb.Contains(event.position);
      pointer_dragging_ = true;
      activity_pending_ = true;
      detail::NotifyScrollNodeActivity(mounted, pointer_axis_, ScrollSource::Scrollbar, ScrollPhase::Begin, 0.0F);
      return NodeExtension::PointerResult::Capture;
    }

    if (!pointer_id_.has_value() || *pointer_id_ != event.pointer_id) {
      return NodeExtension::PointerResult::Ignored;
    }

    if (event.type == PointerEventType::Move && pointer_draggable_ && thumb_travel_ > 0.0F) {
      const float pointer = pointer_axis_ == Axis::Vertical ? event.position.y : event.position.x;
      const float desired = std::clamp(
          offset_origin_ + (pointer - pointer_origin_) * maximum_offset_ / thumb_travel_,
          0.0F,
          maximum_offset_
      );
      const float current = mounted.scroll_state->Offset(pointer_axis_);
      if (detail::ScrollNodeBy(mounted, pointer_axis_, desired - current, ScrollSource::Scrollbar) != 0.0F) {
        activity_pending_ = true;
        InvalidatePaint();
      }
      return NodeExtension::PointerResult::Handled;
    }

    if (event.type == PointerEventType::Up || event.type == PointerEventType::Cancel) {
      const ScrollPhase phase = event.type == PointerEventType::Up ? ScrollPhase::End : ScrollPhase::Cancel;
      detail::NotifyScrollNodeActivity(mounted, pointer_axis_, ScrollSource::Scrollbar, phase, 0.0F);
      pointer_id_.reset();
      pointer_dragging_ = false;
      pointer_draggable_ = false;
      hide_delay_pending_ = true;
      return NodeExtension::PointerResult::Handled;
    }

    return NodeExtension::PointerResult::Handled;
  }

  void PaintAboveContent(const ViewNode& node, PaintContext& context) const override {
    const auto& mounted = static_cast<const detail::MountedNode&>(node);
    if (!mounted.scroll_state || opacity_.Value() <= 0.0F) {
      return;
    }
    for (Axis axis : mounted.scroll_state->Axes()) {
      const auto geometry = detail::ResolveScrollBarGeometry(mounted, axis);
      if (!geometry) {
        continue;
      }
      Color track_color = geometry->style.track_color;
      track_color.alpha *= opacity_.Value();
      Color thumb_color = geometry->style.thumb_color;
      thumb_color.alpha *= opacity_.Value();
      if (track_color.alpha > 0.0F) {
        context.DrawRect(geometry->track, track_color, geometry->style.corner_radius);
      }
      if (thumb_color.alpha > 0.0F) {
        context.DrawRect(geometry->thumb, thumb_color, geometry->style.corner_radius);
      }
    }
  }

private:
  static std::optional<detail::ScrollBarGeometry> BarAt(const ViewNode& node, Point position) {
    const auto& mounted = static_cast<const detail::MountedNode&>(node);
    if (mounted.scroll_state) {
      for (Axis axis : mounted.scroll_state->Axes()) {
        auto geometry = detail::ResolveScrollBarGeometry(mounted, axis);
        if (geometry && geometry->track.Contains(position)) {
          return geometry;
        }
      }
    }
    return std::nullopt;
  }

  ScrollBarStyle style_;
  MotionController opacity_{1.0F};
  double hide_deadline_ = 0.0;
  bool initialized_ = false;
  bool activity_pending_ = false;
  bool hide_delay_pending_ = false;
  bool hovered_ = false;
  bool pointer_dragging_ = false;
  std::array<bool, 2> scroll_dragging_{};
  std::optional<std::int64_t> pointer_id_;
  Axis pointer_axis_ = Axis::Vertical;
  float pointer_origin_ = 0.0F;
  float offset_origin_ = 0.0F;
  float maximum_offset_ = 0.0F;
  float thumb_travel_ = 0.0F;
  bool pointer_draggable_ = false;
};

void ValidateScrollBarStyle(const ScrollBarStyle& style) {
  if (!std::isfinite(style.thickness) || style.thickness <= 0.0F || !std::isfinite(style.minimum_thumb_extent) ||
      style.minimum_thumb_extent <= 0.0F || !std::isfinite(style.margin) || style.margin < 0.0F ||
      !std::isfinite(style.corner_radius) || style.corner_radius < 0.0F || !std::isfinite(style.fade_in_duration) ||
      style.fade_in_duration < 0.0F || !std::isfinite(style.fade_out_delay) || style.fade_out_delay < 0.0F ||
      !std::isfinite(style.fade_out_duration) || style.fade_out_duration < 0.0F) {
    throw std::invalid_argument("HuxerUI scroll bar style values must be finite and valid");
  }
}

ScrollBar CompileScrollBar(
    detail::ViewSpec& spec, const std::shared_ptr<const Environment>& environment, const ScrollBar& modifier
) {
  const ScrollBarStyle style = ResolveScrollBarStyle(environment, modifier.style);
  ValidateScrollBarStyle(style);
  spec.layout_values.insert_or_assign(typeid(detail::ScrollBarBinding), detail::MakeErasedLayoutValue(style));
  return ScrollBar{style};
}

} // namespace

const detail::ModifierDescriptor& ScrollBar::Descriptor() {
  static const detail::ModifierDescriptor descriptor{
      [](detail::ViewSpec& spec,
         detail::ModifierSpec& modifier,
         const std::shared_ptr<const Environment>& environment,
         detail::AppResources&) {
        modifier.value = std::make_shared<ScrollBar>(
            CompileScrollBar(spec, environment, *static_cast<const ScrollBar*>(modifier.value.get()))
        );
      },
      [](ViewNode& node, const void* value) -> std::unique_ptr<NodeExtension> {
        return std::make_unique<ScrollBarExtension>(node, *static_cast<const ScrollBar*>(value));
      },
      [](NodeExtension& extension, ViewNode& node, const void* value) {
        static_cast<ScrollBarExtension&>(extension).Update(node, *static_cast<const ScrollBar*>(value));
      },
      false,
      detail::ErasedEqualsFor<ScrollBar>(),
  };
  return descriptor;
}

namespace {

void ApplyScrollOverrides(auto& result, const ScrollPhysics& fields) {
  if (fields.fling_enabled) result.fling_enabled = *fields.fling_enabled;
  if (fields.decay) result.decay = *fields.decay;
  if (fields.minimum_fling_velocity) result.minimum_fling_velocity = *fields.minimum_fling_velocity;
  if (fields.maximum_fling_velocity) result.maximum_fling_velocity = *fields.maximum_fling_velocity;
  if (fields.overscroll) result.overscroll = *fields.overscroll;
  if (fields.overscroll_resistance) result.overscroll_resistance = *fields.overscroll_resistance;
  if (fields.maximum_overscroll) result.maximum_overscroll = *fields.maximum_overscroll;
  if (fields.overscroll_settle_rate) result.overscroll_settle_rate = *fields.overscroll_settle_rate;
}

void ApplyScrollPhysics(detail::ViewSpec& spec, const ScrollPhysics& physics) {
  auto [it, inserted] = spec.layout_values.try_emplace(typeid(ScrollPhysics));
  if (inserted) {
    it->second = detail::MakeErasedLayoutValue(physics);
  } else {
    ApplyScrollOverrides(std::any_cast<ScrollPhysics&>(it->second.value), physics);
  }
}

} // namespace

detail::ResolvedScrollPhysics detail::ResolvedScrollPhysics::With(const ScrollPhysics& overrides) const {
  auto result = *this;
  ApplyScrollOverrides(result, overrides);
  const auto positive = [](float value) { return std::isfinite(value) && value > 0.0F; };
  if (!positive(result.minimum_fling_velocity) || !positive(result.maximum_fling_velocity) ||
      result.minimum_fling_velocity > result.maximum_fling_velocity || !positive(result.overscroll_resistance) ||
      result.overscroll_resistance > 1.0F || !positive(result.maximum_overscroll) ||
      !positive(result.overscroll_settle_rate)) {
    throw std::invalid_argument("HuxerUI scroll physics values must be finite and valid");
  }
  return result;
}

const detail::ModifierDescriptor& ScrollPhysics::Descriptor() {
  static const detail::ModifierDescriptor descriptor{
      [](detail::ViewSpec& spec,
         detail::ModifierSpec& modifier,
         const std::shared_ptr<const Environment>&,
         detail::AppResources&) { ApplyScrollPhysics(spec, *static_cast<const ScrollPhysics*>(modifier.value.get())); },
      nullptr,
      nullptr,
  };
  return descriptor;
}

} // namespace huxerui

namespace huxerui::detail {

std::shared_ptr<GestureRecognizer> InternalAccess::CreateGestureRecognizer(
    NodeExtension& extension,
    huxerui::ViewNode& node,
    const PointerEvent& event,
    double timestamp,
    const GestureSettings& settings,
    Transform2D frozen_node_to_window
) {
  return extension.CreateGestureRecognizer(node, event, timestamp, settings, frozen_node_to_window);
}

bool InternalAccess::AcceptsTransformInput(const NodeExtension& extension) noexcept {
  return extension.AcceptsTransformInput();
}

const DragSourceCapability* InternalAccess::GetDragSourceCapability(const NodeExtension& extension) noexcept {
  return extension.GetDragSourceCapability();
}

const DropTargetCapability* InternalAccess::GetDropTargetCapability(const NodeExtension& extension) noexcept {
  return extension.GetDropTargetCapability();
}

const ExternalDropTargetCapability*
InternalAccess::GetExternalDropTargetCapability(const NodeExtension& extension) noexcept {
  return extension.GetExternalDropTargetCapability();
}

} // namespace huxerui::detail

namespace huxerui {

namespace {

template <class Modifier, void (*Apply)(detail::ViewSpec&, const Modifier&)>
const detail::ModifierDescriptor& ApplyOnlyModifierDescriptor() {
  static const detail::ModifierDescriptor descriptor{
      [](detail::ViewSpec& spec,
         detail::ModifierSpec& modifier,
         const std::shared_ptr<const Environment>&,
         detail::AppResources&) {
        Apply(spec, *static_cast<const Modifier*>(modifier.value.get()));
      },
      nullptr,
      nullptr,
  };
  return descriptor;
}

struct TextStyleProperty {
  static const detail::ModifierDescriptor& Descriptor();

  TextStyle value;
};

void ApplyTextStyleProperty(detail::ViewSpec& spec, const TextStyleProperty& property) {
  spec.properties.text_style = property.value;
}

const detail::ModifierDescriptor& TextStyleProperty::Descriptor() {
  return ApplyOnlyModifierDescriptor<TextStyleProperty, ApplyTextStyleProperty>();
}

} // namespace

namespace detail {

void ValidateBorder(const Border& border) {
  ValidateColor(border.color, "HuxerUI border color must be finite");
  const EdgeInsets& w = border.widths;
  if (!std::isfinite(w.top) || w.top < 0.0F || !std::isfinite(w.right) || w.right < 0.0F ||
      !std::isfinite(w.bottom) || w.bottom < 0.0F || !std::isfinite(w.left) || w.left < 0.0F) {
    throw std::invalid_argument("HuxerUI border widths must be finite and non-negative");
  }
}

void ValidateShadow(const Shadow& shadow) {
  const bool color_finite = std::isfinite(shadow.color.red) && std::isfinite(shadow.color.green) &&
                            std::isfinite(shadow.color.blue) && std::isfinite(shadow.color.alpha);
  if (!color_finite || !std::isfinite(shadow.offset.x) || !std::isfinite(shadow.offset.y) ||
      !std::isfinite(shadow.blur_radius) || shadow.blur_radius < 0.0F || !std::isfinite(shadow.spread)) {
    throw std::invalid_argument("HuxerUI shadow values must be finite with non-negative blur");
  }
}

} // namespace detail

namespace {

void ValidateVisualFill(const VisualFill& fill) {
  std::visit(
      [](const auto& value) {
        using Value = std::decay_t<decltype(value)>;
        if constexpr (std::same_as<Value, Brush>) {
          detail::ValidateBrush(value);
        } else {
          if (!std::isfinite(value.opacity) || value.opacity < 0.0F || value.opacity > 1.0F) {
            throw std::invalid_argument("HuxerUI visual fill image opacity must be finite within [0, 1]");
          }
          if (value.tint.has_value()) {
            detail::ValidateColor(*value.tint, "HuxerUI visual fill image tint must be finite");
          }
          const bool has_source = std::visit(
              [](const auto& source) {
                using Source = std::decay_t<decltype(source)>;
                if constexpr (std::same_as<Source, ImageResource>) {
                  return true;
                } else {
                  return source.HasValue();
                }
              },
              value.source
          );
          if (!has_source) {
            throw std::invalid_argument("HuxerUI visual fill image asset must not be empty");
          }
        }
      },
      fill.Get()
  );
}

} // namespace

namespace detail {

VisualFill ResolveVisualFill(const VisualFill& fill, AppResources& resources, const Locale& locale) {
  const auto* image = std::get_if<ImageFill>(&fill.Get());
  if (image == nullptr) {
    ValidateVisualFill(fill);
    return fill;
  }
  ImageFill resolved = *image;
  std::visit(
      [&resolved](auto asset) { resolved.source = std::move(asset); },
      ResolveImage(resolved.source, resources, locale)
  );
  VisualFill fill_result{std::move(resolved)};
  ValidateVisualFill(fill_result);
  return fill_result;
}

} // namespace detail

namespace {

void ApplyPadding(detail::ViewSpec& spec, const Padding& modifier) {
  spec.properties.padding = modifier.insets;
}

void ApplyBackdrop(detail::ViewSpec& spec, const Backdrop& modifier) {
  spec.properties.backdrop = modifier.filter;
}

void ApplyBackground(detail::ViewSpec& spec, const Background& modifier) {
  ValidateVisualFill(modifier.fill);
  spec.properties.background = modifier.fill;
}

void ApplyBorder(detail::ViewSpec& spec, const Border& modifier) {
  detail::ValidateBorder(modifier);
  spec.properties.border = modifier;
}

void ApplyShadow(detail::ViewSpec& spec, const Shadow& modifier) {
  detail::ValidateShadow(modifier);
  spec.properties.shadow = modifier;
}

void ApplyForeground(detail::ViewSpec& spec, const Foreground& modifier) {
  spec.properties.text_style.foreground = modifier.color;
  spec.properties.foreground = modifier.color;
}

void ApplyInheritForeground(detail::ViewSpec& spec, const InheritForeground&) {
  spec.properties.inherit_foreground = true;
}

void ApplyFontSize(detail::ViewSpec& spec, const FontSize& modifier) {
  if (!std::isfinite(modifier.value) || modifier.value <= 0.0F) {
    throw std::invalid_argument("HuxerUI font size must be finite and greater than zero");
  }
  spec.properties.text_style.font = spec.properties.text_style.font.WithSize(modifier.value);
}

void ValidateFrameValue(const std::optional<float>& value, const char* name) {
  if (value.has_value() && (!std::isfinite(*value) || *value < 0.0F)) {
    throw std::invalid_argument(std::string("HuxerUI frame ") + name + " must be finite and non-negative");
  }
}

void ValidateFrameConstraints(const Frame& frame) {
  ValidateFrameValue(frame.width, "width");
  ValidateFrameValue(frame.height, "height");
  ValidateFrameValue(frame.min_width, "minimum width");
  ValidateFrameValue(frame.max_width, "maximum width");
  ValidateFrameValue(frame.min_height, "minimum height");
  ValidateFrameValue(frame.max_height, "maximum height");
  if (frame.min_width.has_value() && frame.max_width.has_value() && *frame.min_width > *frame.max_width) {
    throw std::invalid_argument("HuxerUI frame minimum width must not exceed maximum width");
  }
  if (frame.min_height.has_value() && frame.max_height.has_value() && *frame.min_height > *frame.max_height) {
    throw std::invalid_argument("HuxerUI frame minimum height must not exceed maximum height");
  }
}

void ApplyFrame(detail::ViewSpec& spec, const Frame& modifier) {
  spec.properties.frame = detail::MergeFrame(spec.properties.frame, modifier);
}

void ApplyCornerRadius(detail::ViewSpec& spec, const CornerRadius& modifier) {
  spec.properties.corner_radii = modifier.value;
}

void ApplyClipChildren(detail::ViewSpec& spec, const ClipChildren&) {
  spec.properties.clip_children = true;
}

void ApplySpacing(detail::ViewSpec& spec, const Spacing& modifier) {
  spec.properties.spacing = modifier.value;
}

void ApplyMainAlign(detail::ViewSpec& spec, const MainAlign& modifier) {
  spec.properties.main_axis_alignment = modifier.alignment;
}

void ApplyCrossAlign(detail::ViewSpec& spec, const CrossAlign& modifier) {
  spec.properties.cross_axis_alignment = modifier.alignment;
}

void ApplyAlign(detail::ViewSpec& spec, const Align& modifier) {
  spec.properties.horizontal_alignment = modifier.horizontal;
  spec.properties.vertical_alignment = modifier.vertical;
}

void ApplyGrow(detail::ViewSpec& spec, const Grow& modifier) {
  detail::ValidateGrow(modifier);
  spec.layout_values.insert_or_assign(
      typeid(detail::GrowFactorBinding), detail::MakeErasedLayoutValue(modifier.factor)
  );
}

void ApplyLayoutPriority(detail::ViewSpec& spec, const LayoutPriority& modifier) {
  if (!std::isfinite(modifier.value)) {
    throw std::invalid_argument("HuxerUI layout priority must be finite");
  }
  spec.layout_values.insert_or_assign(typeid(LayoutPriority), detail::MakeErasedLayoutValue(modifier.value));
}

void ApplyEnabled(detail::ViewSpec& spec, const Enabled& modifier) {
  spec.local_enabled = modifier.value;
}

void ApplyFocusable(detail::ViewSpec& spec, const Focusable& modifier) {
  spec.focusable = modifier.value;
}

void ApplyPreventFocusChange(detail::ViewSpec& spec, const PreventFocusChange& modifier) {
  spec.properties.prevent_focus_change = modifier.value;
}

void ApplyPointerCursor(detail::ViewSpec& spec, const PointerCursor& modifier) {
  spec.properties.pointer_cursor = modifier.kind;
}

} // namespace

void detail::ApplySurfaceStyle(ViewSpec& spec, const SurfaceStyle& style) {
  if (style.background) {
    ApplyBackground(spec, Background{*style.background});
  }
  if (style.foreground) {
    ValidateColor(*style.foreground, "HuxerUI surface foreground color must be finite");
    ApplyForeground(spec, Foreground{*style.foreground});
  }
  if (style.border) {
    ApplyBorder(spec, *style.border);
  }
  if (style.corner_radii) {
    ValidateCornerRadii(*style.corner_radii, "HuxerUI surface corner radii must be finite and non-negative");
    ApplyCornerRadius(spec, CornerRadius{*style.corner_radii});
  }
  if (style.shadow) {
    ApplyShadow(spec, *style.shadow);
  }
  if (style.backdrop) {
    ApplyBackdrop(spec, Backdrop{*style.backdrop});
  }
}

Frame detail::MergeFrame(Frame frame, const Frame& modifier) {
  if (modifier.width.has_value()) {
    frame.width = modifier.width;
  }
  if (modifier.height.has_value()) {
    frame.height = modifier.height;
  }
  if (modifier.min_width.has_value()) {
    frame.min_width = modifier.min_width;
  }
  if (modifier.max_width.has_value()) {
    frame.max_width = modifier.max_width;
  }
  if (modifier.min_height.has_value()) {
    frame.min_height = modifier.min_height;
  }
  if (modifier.max_height.has_value()) {
    frame.max_height = modifier.max_height;
  }
  ValidateFrameConstraints(frame);
  return frame;
}

void detail::ValidateGrow(Grow grow) {
  if (!std::isfinite(grow.factor) || grow.factor < 0.0F) {
    throw std::invalid_argument("HuxerUI grow factor must be finite and non-negative");
  }
}

const detail::ModifierDescriptor& Padding::Descriptor() {
  return ApplyOnlyModifierDescriptor<Padding, ApplyPadding>();
}

const detail::ModifierDescriptor& Enabled::Descriptor() {
  return ApplyOnlyModifierDescriptor<Enabled, ApplyEnabled>();
}

const detail::ModifierDescriptor& Focusable::Descriptor() {
  return ApplyOnlyModifierDescriptor<Focusable, ApplyFocusable>();
}

const detail::ModifierDescriptor& PreventFocusChange::Descriptor() {
  return ApplyOnlyModifierDescriptor<PreventFocusChange, ApplyPreventFocusChange>();
}

const detail::ModifierDescriptor& ViewHandle::Descriptor() {
  return ApplyOnlyModifierDescriptor<ViewHandle, [](detail::ViewSpec& spec, const ViewHandle& modifier) {
    spec.view_handle = modifier.binding_;
  }>();
}

const detail::ModifierDescriptor& PointerCursor::Descriptor() {
  return ApplyOnlyModifierDescriptor<PointerCursor, ApplyPointerCursor>();
}

const detail::ModifierDescriptor& Backdrop::Descriptor() {
  return ApplyOnlyModifierDescriptor<Backdrop, ApplyBackdrop>();
}

const detail::ModifierDescriptor& Background::Descriptor() {
  return ApplyOnlyModifierDescriptor<Background, ApplyBackground>();
}

const detail::ModifierDescriptor& Border::Descriptor() {
  return ApplyOnlyModifierDescriptor<Border, ApplyBorder>();
}

const detail::ModifierDescriptor& Shadow::Descriptor() {
  return ApplyOnlyModifierDescriptor<Shadow, ApplyShadow>();
}

const detail::ModifierDescriptor& Foreground::Descriptor() {
  return ApplyOnlyModifierDescriptor<Foreground, ApplyForeground>();
}

const detail::ModifierDescriptor& InheritForeground::Descriptor() {
  return ApplyOnlyModifierDescriptor<InheritForeground, ApplyInheritForeground>();
}

const detail::ModifierDescriptor& FontSize::Descriptor() {
  return ApplyOnlyModifierDescriptor<FontSize, ApplyFontSize>();
}

const detail::ModifierDescriptor& Frame::Descriptor() {
  return ApplyOnlyModifierDescriptor<Frame, ApplyFrame>();
}

const detail::ModifierDescriptor& CornerRadius::Descriptor() {
  return ApplyOnlyModifierDescriptor<CornerRadius, ApplyCornerRadius>();
}

const detail::ModifierDescriptor& SurfaceStyle::Descriptor() {
  return ApplyOnlyModifierDescriptor<SurfaceStyle, detail::ApplySurfaceStyle>();
}

const detail::ModifierDescriptor& ClipChildren::Descriptor() {
  return ApplyOnlyModifierDescriptor<ClipChildren, ApplyClipChildren>();
}

const detail::ModifierDescriptor& Spacing::Descriptor() {
  return ApplyOnlyModifierDescriptor<Spacing, ApplySpacing>();
}

const detail::ModifierDescriptor& MainAlign::Descriptor() {
  return ApplyOnlyModifierDescriptor<MainAlign, ApplyMainAlign>();
}

const detail::ModifierDescriptor& CrossAlign::Descriptor() {
  return ApplyOnlyModifierDescriptor<CrossAlign, ApplyCrossAlign>();
}

const detail::ModifierDescriptor& Align::Descriptor() {
  return ApplyOnlyModifierDescriptor<Align, ApplyAlign>();
}

const detail::ModifierDescriptor& Grow::Descriptor() {
  return ApplyOnlyModifierDescriptor<Grow, ApplyGrow>();
}

const detail::ModifierDescriptor& LayoutPriority::Descriptor() {
  return ApplyOnlyModifierDescriptor<LayoutPriority, ApplyLayoutPriority>();
}

void View::SetTextStyle(TextStyle style) {
  AddModifier(detail::MakeModifierSpec(TextStyleProperty{std::move(style)}));
}

} // namespace huxerui
