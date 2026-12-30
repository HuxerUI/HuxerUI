#include <huxerui/view.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <huxerui/animation.h>
#include <huxerui/semantics.h>
#include <huxerui/theme.h>

#include "graphics/paint_internal.h"
#include "internal_access.h"
#include "runtime/mounted_node_internal.h"
#include "indication_internal.h"
#include "resources/resource_internal.h"

namespace huxerui {

namespace detail {

std::optional<ResolvedImageAsset> InternalAccess::ResolveIcon(SegmentedButtonItem& item) {
  return ResolveOptionalControlIcon(item.icon_);
}

std::string InternalAccess::ResolveLabel(SegmentedButtonItem& item) {
  return UseString(std::move(item.label_));
}

bool InternalAccess::ShowsLabel(const SegmentedButtonItem& item) noexcept {
  return item.show_label_;
}

bool InternalAccess::HasIcon(const SegmentedButtonItem& item) noexcept {
  return item.icon_.has_value();
}

bool InternalAccess::HasBlankLiteralLabel(const SegmentedButtonItem& item) noexcept {
  return IsBlankStringVariantLiteral(item.label_);
}

void InternalAccess::ValidateIcon(const SegmentedButtonItem& item) {
  if (item.icon_.has_value()) {
    ValidateImageVariant(*item.icon_);
  }
}

} // namespace detail

namespace {

using detail::ResolveStyle;

struct SegmentedButtonBorderWidth {
  using Value = float;
};

struct SegmentedButtonBehavior {
  static const detail::ModifierDescriptor& Descriptor();

  std::size_t selected_index;
  SegmentedButtonStyle style;
  EventEmitter events;
};

class SegmentedButtonBehaviorExtension final : public NodeExtension {
public:
  SegmentedButtonBehaviorExtension(ViewNode& node, const SegmentedButtonBehavior& modifier) {
    Update(node, modifier);
  }

  void Update(ViewNode&, const SegmentedButtonBehavior& modifier) {
    const bool selection_changed = initialized_ && selected_index_ != modifier.selected_index;
    selected_index_ = modifier.selected_index;
    style_ = modifier.style;
    events_ = modifier.events;
    if (selection_changed) {
      animate_glider_ = true;
    }
    initialized_ = true;
    InvalidatePaint(PaintInvalidation::Content);
  }

  PaintInvalidation PrepareGeometry(ViewNode& node, TextMeasurer&) override {
    if (!style_.track_background.has_value() || selected_index_ >= node.ChildCount()) {
      return PaintInvalidation::None;
    }
    const ViewNode& selected = node.ChildAt(selected_index_);
    const Point offset = selected.LayoutOffset();
    const Size size = selected.LayoutSize();
    bool changed = false;
    glider_y_ = offset.y;
    glider_height_ = size.height;
    if (!glider_initialized_) {
      glider_x_.Set(offset.x);
      glider_width_.Set(size.width);
      glider_initialized_ = true;
      changed = true;
    } else if (glider_x_.Target() != offset.x || glider_width_.Target() != size.width) {
      if (animate_glider_ && style_.selection_animation.has_value()) {
        glider_x_.AnimateTo(offset.x, *style_.selection_animation);
        glider_width_.AnimateTo(size.width, *style_.selection_animation);
      } else {
        glider_x_.Set(offset.x);
        glider_width_.Set(size.width);
      }
      changed = true;
    }
    animate_glider_ = false;
    return changed ? PaintInvalidation::Content : PaintInvalidation::None;
  }

  FrameResult OnFrame(ViewNode&, const FrameInfo& frame) override {
    if (frame.reduced_motion) animate_glider_ = false;
    if (!style_.track_background.has_value() || !glider_initialized_) {
      return {};
    }
    const float prev_x = glider_x_.Value();
    const float prev_w = glider_width_.Value();
    const MotionAdvanceResult rx = glider_x_.Advance(frame);
    const MotionAdvanceResult rw = glider_width_.Advance(frame);
    if (glider_x_.Value() != prev_x || glider_width_.Value() != prev_w) {
      InvalidatePaint(PaintInvalidation::Content);
    }
    // PrepareGeometry sets the new target after OnFrame, so the first sample needs another frame.
    return {
        .needs_frame = (animate_glider_ && style_.selection_animation.has_value()) || rx.needs_frame || rw.needs_frame,
        .wake_after = detail::EarliestWakeAfter(rx.wake_after, rw.wake_after),
    };
  }

  void PaintBehindContent(const ViewNode& node, PaintContext& context) const override {
    if (!style_.track_background.has_value() || !glider_initialized_) {
      return;
    }
    const Rect frame = node.Bounds();
    Rect pill{
        frame.x + glider_x_.Value(),
        frame.y + glider_y_,
        std::max(0.0F, glider_width_.Value()),
        std::max(0.0F, glider_height_),
    };
    if (pill.width <= 0.0F || pill.height <= 0.0F) {
      return;
    }
    if (style_.selection_animation) {
      pill = detail::SelectionIndicatorBounds(pill, glider_x_, *style_.selection_animation);
    }
    const CornerRadii radii = style_.segment_corner_radii.value_or(style_.corner_radii);
    if (style_.selected_shadow.has_value() && style_.selected_shadow->color.alpha > 0.0F) {
      const Shadow& s = *style_.selected_shadow;
      context.DrawShadow(pill, s.color, s.offset, s.blur_radius, s.spread, radii);
    }
    detail::PaintVisualFill(context, pill, style_.selected_background, radii);
    detail::PaintSurfaceBorder(context, pill, style_.selected_border, radii);
  }

  bool OnKey(ViewNode& node, const KeyEvent& event) override {
    const std::size_t segment_count = node.ChildCount();
    if (!node.IsEnabled() || segment_count == 0 || event.type != KeyEventType::Down || event.modifiers.alt ||
        event.modifiers.control || event.modifiers.meta) {
      return false;
    }
    std::optional<std::size_t> requested;
    if (event.key == Key::ArrowLeft) {
      requested = selected_index_ == 0 ? segment_count - 1 : selected_index_ - 1;
    } else if (event.key == Key::ArrowRight) {
      requested = selected_index_ + 1 == segment_count ? 0 : selected_index_ + 1;
    } else if (event.key == Key::Home) {
      requested = 0;
    } else if (event.key == Key::End) {
      requested = segment_count - 1;
    }
    if (requested.has_value() && *requested != selected_index_) {
      events_.Emit<SegmentedButtonEvents::Changed>(*requested);
    }
    return requested.has_value();
  }

private:
  EventEmitter events_;
  SegmentedButtonStyle style_;
  MotionController glider_x_;
  MotionController glider_width_;
  float glider_y_ = 0.0F;
  float glider_height_ = 0.0F;
  std::size_t selected_index_ = 0;
  bool initialized_ = false;
  bool glider_initialized_ = false;
  bool animate_glider_ = false;
};

const detail::ModifierDescriptor& SegmentedButtonBehavior::Descriptor() {
  return detail::ModifierDescriptorFor<SegmentedButtonBehavior, SegmentedButtonBehaviorExtension>();
}

struct SegmentedButtonLayoutPolicy {
  static LayoutResult Measure(LayoutContext& context, ViewNode& node, Constraints constraints) {
    const std::size_t count = node.ChildCount();
    if (count == 0) {
      LayoutResult empty;
      empty.SetSize(constraints.Constrain({}));
      return empty;
    }

    float maximum_width = 0.0F;
    float maximum_height = 0.0F;
    for (ViewNode& child : node.Children()) {
      const Size size = context.Measure(child, constraints.Loose());
      maximum_width = std::max(maximum_width, size.width);
      maximum_height = std::max(maximum_height, size.height);
    }

    const float requested_overlap = std::max(0.0F, node.LayoutValueOr<SegmentedButtonBorderWidth>(0.0F));
    const float count_value = static_cast<float>(count);
    const float natural_width =
        maximum_width * count_value - std::min(requested_overlap, maximum_width) * static_cast<float>(count - 1);
    const float width = constraints.ConstrainWidth(natural_width);
    const float overlap = std::min(requested_overlap, std::max(0.0F, width));
    const float segment_width = (width + overlap * static_cast<float>(count - 1)) / count_value;
    const float height = constraints.ConstrainHeight(maximum_height);

    LayoutResult result;
    float x = 0.0F;
    for (ViewNode& child : node.Children()) {
      context.Measure(child, {segment_width, segment_width, height, height});
      result.Place(child, {x, 0.0F});
      x += segment_width - overlap;
    }
    result.SetSize({width, height});
    return result;
  }
};

CornerRadii SegmentCornerRadii(std::size_t index, std::size_t count, CornerRadii radii) {
  radii.top_left = std::max(0.0F, radii.top_left);
  radii.top_right = std::max(0.0F, radii.top_right);
  radii.bottom_right = std::max(0.0F, radii.bottom_right);
  radii.bottom_left = std::max(0.0F, radii.bottom_left);
  if (count <= 1) {
    return radii;
  }
  if (index == 0) {
    return {radii.top_left, 0.0F, 0.0F, radii.bottom_left};
  }
  if (index + 1 == count) {
    return {0.0F, radii.top_right, radii.bottom_right, 0.0F};
  }
  return {};
}

struct ResolvedSegmentedButtonItem {
  std::string label;
  std::optional<detail::ResolvedImageAsset> icon;
  bool show_label = true;
};

class SegmentedButtonLabel final : public View {
public:
  SegmentedButtonLabel(
      std::string label,
      std::optional<detail::ResolvedImageAsset> icon,
      bool show_label,
      const SegmentedButtonStyle& style,
      bool selected,
      std::size_t index,
      std::size_t count
  )
      : View(MakeSpec(std::move(label), std::move(icon), show_label, style, selected, index, count)) {
    TextStyle text_style = style.label_style;
    if (selected) {
      text_style.foreground = style.selected_label;
      if (style.track_background.has_value()) {
        text_style.font = text_style.font.WithWeight(FontWeight::SemiBold);
      }
    }
    SetTextStyle(std::move(text_style));
  }

private:
  static std::shared_ptr<detail::ViewSpec> MakeSpec(
      std::string label,
      std::optional<detail::ResolvedImageAsset> icon,
      bool show_label,
      const SegmentedButtonStyle& style,
      bool selected,
      std::size_t index,
      std::size_t count
  ) {
    auto spec = std::make_shared<detail::ViewSpec>(detail::NodeKind::Text);
    spec->text = std::move(label);
    if (icon.has_value()) {
      spec->image_properties.SetResolvedAsset(std::move(*icon));
      spec->layout_values.insert_or_assign(
          typeid(detail::LabelContentMetrics),
          detail::MakeErasedLayoutValue(detail::LabelContentMetrics{
              {std::max(0.0F, style.icon_size), std::max(0.0F, style.icon_size)},
              std::max(0.0F, style.icon_spacing),
              show_label,
          })
      );
    }
    const bool capsule_track = style.track_background.has_value();
    spec->properties.padding = style.padding;
    if (capsule_track) {
      spec->properties.background = Color::Transparent();
      spec->properties.border = std::nullopt;
      spec->properties.corner_radii = style.segment_corner_radii.value_or(style.corner_radii);
    } else {
      spec->properties.background = selected ? style.selected_background : style.background;
      spec->properties.border = selected ? style.selected_border : style.border;
      spec->properties.corner_radii = SegmentCornerRadii(index, count, style.corner_radii);
    }
    spec->properties.frame.min_width = std::max(0.0F, style.minimum_segment_width);
    spec->properties.frame.min_height = std::max(0.0F, style.minimum_height);
    spec->properties.text_layout_options = {
        .shaping = {},
        .align = spec->image_properties.HasValue() ? TextAlign::Leading : TextAlign::Center,
        .vertical_align = TextVerticalAlign::Center,
        .wrap = TextWrap::NoWrap,
    };
    const auto& indication = selected && style.selected_indication ? style.selected_indication : style.indication;
    spec->component_semantics.role = SemanticRole::RadioButton;
    spec->component_semantics.label = detail::StringLiteral(spec->text);
    spec->component_semantics.checked =
        selected ? SemanticCheckedState::Checked : SemanticCheckedState::Unchecked;
    spec->component_semantics.selected = selected;
    spec->component_semantics.collection_item = SemanticCollectionItem{
        .index = index,
        .row_index = 0,
        .column_index = index,
    };
    spec->modifiers.push_back(detail::MakeModifierSpec(detail::DefaultIndication{indication}));
    return spec;
  }
};

class SegmentedButtonLayoutView final : public View {
public:
  SegmentedButtonLayoutView(
      std::vector<View> segments,
      std::size_t selected_index,
      const SegmentedButtonStyle& style,
      EventEmitter events
  )
      : View(MakeSpec(std::move(segments), selected_index, style, std::move(events))) {}

private:
  static std::shared_ptr<detail::ViewSpec> MakeSpec(
      std::vector<View> segments,
      std::size_t selected_index,
      const SegmentedButtonStyle& style,
      EventEmitter events
  ) {
    auto spec = detail::MakeLayoutSpec(detail::LayoutDescriptorFor<SegmentedButtonLayoutPolicy>(), std::move(segments));
    spec->focusable = true;
    spec->component_semantics.collection = SemanticCollection{
        .item_count = spec->children.size(),
        .row_count = 1,
        .column_count = spec->children.size(),
    };
    const bool capsule_track = style.track_background.has_value();
    spec->properties.corner_radii = SegmentCornerRadii(0, 1, style.corner_radii);
    if (capsule_track) {
      spec->properties.background = *style.track_background;
      spec->properties.border = style.track_border;
      spec->properties.shadow = style.track_shadow;
      spec->properties.backdrop = style.track_backdrop;
      spec->properties.padding = style.track_padding;
      spec->properties.clip_children = false;
      spec->layout_values.insert_or_assign(typeid(SegmentedButtonBorderWidth), detail::MakeErasedLayoutValue(0.0F));
    } else {
      spec->properties.clip_children = true;
      const float seam_overlap =
          std::max(0.0F, std::max(std::min(style.border.widths.left, style.border.widths.right),
                                  std::min(style.selected_border.widths.left, style.selected_border.widths.right)));
      spec->layout_values.insert_or_assign(
          typeid(SegmentedButtonBorderWidth),
          detail::MakeErasedLayoutValue(seam_overlap)
      );
    }
    spec->modifiers.push_back(detail::MakeModifierSpec(SegmentedButtonBehavior{
        selected_index,
        style,
        std::move(events),
    }));
    return spec;
  }
};

std::shared_ptr<detail::ViewSpec>
MakeSegmentedButtonSpec(std::vector<SegmentedButtonItem> items, std::size_t selected_index) {
  if (items.empty()) {
    throw std::invalid_argument("HuxerUI SegmentedButton requires at least one item");
  }
  if (selected_index >= items.size()) {
    throw std::invalid_argument("HuxerUI SegmentedButton selected index is out of range");
  }

  for (const SegmentedButtonItem& item : items) {
    if (detail::InternalAccess::HasBlankLiteralLabel(item)) {
      throw std::invalid_argument("HuxerUI SegmentedButton item requires a non-empty semantic label");
    }
    if (!detail::InternalAccess::ShowsLabel(item) && !detail::InternalAccess::HasIcon(item)) {
      throw std::invalid_argument("HuxerUI icon-only SegmentedButton item requires an icon and semantic label");
    }
    detail::InternalAccess::ValidateIcon(item);
  }

  return detail::MakeScopeSpec([items = std::move(items), selected_index]() -> View {
    std::vector<ResolvedSegmentedButtonItem> resolved_items;
    resolved_items.reserve(items.size());
    for (SegmentedButtonItem item : items) {
      ResolvedSegmentedButtonItem resolved{
          detail::InternalAccess::ResolveLabel(item),
          detail::InternalAccess::ResolveIcon(item),
          detail::InternalAccess::ShowsLabel(item),
      };
      if (resolved.label.empty()) {
        throw std::invalid_argument("HuxerUI SegmentedButton item requires a non-empty semantic label");
      }
      resolved_items.push_back(std::move(resolved));
    }

    const std::shared_ptr<const Environment> environment = detail::CurrentEnvironment();
    const ThemeSpec& theme = detail::ResolveThemeSpec(environment);
    const SegmentedButtonStyle style = ResolveStyle(environment, detail::DefaultSegmentedButtonStyle, theme);
    const EventEmitter events = UseEvents();

    std::vector<View> segments;
    segments.reserve(resolved_items.size());
    for (std::size_t index = 0; index < resolved_items.size(); ++index) {
      segments.push_back(
          std::move(SegmentedButtonLabel(
                        resolved_items[index].label,
                        resolved_items[index].icon,
                        resolved_items[index].show_label,
                        style,
                        index == selected_index,
                        index,
                        resolved_items.size()
                    ))
              .OnClick([events, index, selected_index] {
                if (index != selected_index) {
                  events.Emit<SegmentedButtonEvents::Changed>(index);
                }
              })
              .Key(index)
      );
    }

    return SegmentedButtonLayoutView(std::move(segments), selected_index, style, events);
  });
}

std::shared_ptr<detail::ViewSpec>
MakeSegmentedButtonSpec(std::vector<StringVariant> labels, std::size_t selected_index) {
  std::vector<SegmentedButtonItem> items;
  items.reserve(labels.size());
  for (StringVariant& label : labels) {
    items.emplace_back(std::move(label));
  }
  return MakeSegmentedButtonSpec(std::move(items), selected_index);
}

} // namespace

SegmentedButtonItem::SegmentedButtonItem(StringVariant label) : label_(std::move(label)) {}

SegmentedButtonItem::SegmentedButtonItem(ImageVariant icon, StringVariant label)
    : icon_(std::move(icon)), label_(std::move(label)) {
  detail::ValidateImageVariant(*icon_);
}

SegmentedButtonItem SegmentedButtonItem::IconOnly(ImageVariant icon, StringVariant semantic_label) {
  SegmentedButtonItem item(std::move(icon), std::move(semantic_label));
  item.show_label_ = false;
  return item;
}

SegmentedButton::SegmentedButton(std::vector<StringVariant> labels, std::size_t selected_index)
    : detail::TypedView<SegmentedButton>(MakeSegmentedButtonSpec(std::move(labels), selected_index)) {}

SegmentedButton::SegmentedButton(std::vector<SegmentedButtonItem> items, std::size_t selected_index)
    : detail::TypedView<SegmentedButton>(MakeSegmentedButtonSpec(std::move(items), selected_index)) {}

} // namespace huxerui
