#include <huxerui/view.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include <huxerui/semantics.h>
#include <huxerui/theme.h>

#include "graphics/geometry_internal.h"
#include "runtime/view_internal.h"
#include "indication_internal.h"
#include "resources/resource_internal.h"

namespace huxerui {

namespace {

using detail::ResolveStyle;
using detail::ResolveComponentLabel;

void ApplyControlSurface(detail::ViewSpec& spec, const SurfaceStyle& normal, const SurfaceStyle& disabled,
                         const SurfaceStyle* selected = nullptr, const SurfaceStyle* disabled_selected = nullptr) {
  detail::ApplySurfaceStyle(spec, normal);
  if (selected) {
    detail::ApplySurfaceStyle(spec, *selected);
  }
  // The disabled boundary depends on the parent, which is only known after reconciliation.
  auto overrides = std::make_shared<SurfaceStyle>(disabled);
  if (disabled_selected) {
    if (disabled_selected->background) {
      overrides->background = disabled_selected->background;
    }
    if (disabled_selected->foreground) {
      overrides->foreground = disabled_selected->foreground;
    }
    if (disabled_selected->border) {
      overrides->border = disabled_selected->border;
    }
    if (disabled_selected->corner_radii) {
      overrides->corner_radii = disabled_selected->corner_radii;
    }
    if (disabled_selected->shadow) {
      overrides->shadow = disabled_selected->shadow;
    }
    if (disabled_selected->backdrop) {
      overrides->backdrop = disabled_selected->backdrop;
    }
  }
  spec.properties.disabled_surface = std::move(overrides);
}

void ApplyLabelLayout(detail::ViewSpec& spec, float icon_size, float icon_spacing) {
  const bool has_icon = spec.image_properties.HasValue();
  spec.properties.text_layout_options.align = has_icon ? TextAlign::Leading : TextAlign::Center;
  spec.properties.text_layout_options.vertical_align = TextVerticalAlign::Center;
  spec.properties.text_layout_options.wrap = TextWrap::NoWrap;
  if (has_icon) {
    const float size = std::max(0.0F, icon_size);
    spec.layout_values.insert_or_assign(
        typeid(detail::LabelContentMetrics),
        detail::MakeErasedLayoutValue(detail::LabelContentMetrics{{size, size}, std::max(0.0F, icon_spacing), true})
    );
  }
}

template <ButtonVariant Variant>
void ApplyButtonDefaults(detail::ViewSpec& spec, const std::shared_ptr<const Environment>& environment) {
  const ThemeSpec& theme = detail::ResolveThemeSpec(environment);
  const auto style = ResolveStyle(environment, detail::DefaultButtonStyle<Variant>, theme);
  spec.properties.padding = style.padding;
  spec.properties.text_style = style.label_style;
  ApplyControlSurface(spec, style.normal, style.disabled);
  ApplyLabelLayout(spec, style.icon_size, style.icon_spacing);
  spec.properties.frame.min_width = std::max(0.0F, style.minimum_width);
  spec.properties.frame.min_height = std::max(0.0F, style.minimum_height);
  if (style.indication) {
    spec.default_indication = std::make_shared<Indication>(*style.indication);
  }
  spec.properties.disabled_opacity = 1.0F;
  ResolveComponentLabel(spec);
  if (spec.image_properties.HasValue() &&
      detail::StringLiteral(spec.text).find_first_not_of(" \t\n\r\f\v") == std::string::npos) {
    throw std::invalid_argument("HuxerUI Button with an icon requires a non-empty label");
  }
}

void ApplyIconButtonDefaults(detail::ViewSpec& spec, const std::shared_ptr<const Environment>& environment) {
  const ThemeSpec& theme = detail::ResolveThemeSpec(environment);
  const IconButtonStyle style = ResolveStyle(environment, detail::DefaultIconButtonStyle, theme);
  const float icon_size = std::max(0.0F, style.icon_size);
  const float interactive_size = std::max(icon_size, std::max(0.0F, style.minimum_interactive_size));
  const float state_layer_size = std::min(std::max(0.0F, style.state_layer_size), interactive_size);
  spec.properties.text_style = TextStyle{
      Font::FromFamily(theme.typography.family, theme.typography.label_large), theme.colors.on_surface,
  };
  ApplyControlSurface(spec, style.normal, style.disabled);
  spec.properties.text_layout_options.align = TextAlign::Leading;
  spec.properties.text_layout_options.vertical_align = TextVerticalAlign::Center;
  spec.properties.text_layout_options.wrap = TextWrap::NoWrap;
  spec.layout_values.insert_or_assign(
      typeid(detail::LabelContentMetrics),
      detail::MakeErasedLayoutValue(detail::LabelContentMetrics{{icon_size, icon_size}, 0.0F, false})
  );
  spec.properties.frame.min_width = interactive_size;
  spec.properties.frame.min_height = interactive_size;
  Indication indication = style.indication.value_or(theme.interactions.indication);
  indication.geometry.layer_size = Size{state_layer_size, state_layer_size};
  indication.geometry.clip_corner_radii = detail::NormalizeCornerRadii(
      {0.0F, 0.0F, state_layer_size, state_layer_size}, spec.properties.corner_radii
  );
  spec.default_indication = std::make_shared<Indication>(std::move(indication));
  if (spec.image_properties.IsVector()) {
    spec.properties.disabled_opacity = 1.0F;
  }
  ResolveComponentLabel(spec);
  if (detail::StringLiteral(spec.text).find_first_not_of(" \t\n\r\f\v") == std::string::npos) {
    throw std::invalid_argument("HuxerUI IconButton requires a non-empty semantic label");
  }
}

void ApplyChipDefaults(detail::ViewSpec& spec, const std::shared_ptr<const Environment>& environment) {
  const ThemeSpec& theme = detail::ResolveThemeSpec(environment);
  const ChipStyle style = ResolveStyle(environment, detail::DefaultChipStyle, theme);
  const bool selected = spec.chip_selection.value_or(false);
  spec.properties.padding = style.padding;
  spec.properties.text_style = style.label_style;
  ApplyControlSurface(spec, style.normal, style.disabled, selected ? &style.selected : nullptr,
                      selected ? &style.disabled_selected : nullptr);
  ApplyLabelLayout(spec, style.icon_size, style.icon_spacing);
  spec.properties.frame.min_height = std::max(0.0F, style.minimum_height);
  const auto& indication = selected && style.selected_indication ? style.selected_indication : style.indication;
  if (indication) {
    spec.default_indication = std::make_shared<Indication>(*indication);
  }
  spec.properties.disabled_opacity = 1.0F;
  ResolveComponentLabel(spec);
  if (spec.image_properties.HasValue() && detail::StringLiteral(spec.text).empty()) {
    throw std::invalid_argument("HuxerUI Chip with an icon requires a non-empty label");
  }
}

void ApplyDividerDefaults(detail::ViewSpec& spec, const std::shared_ptr<const Environment>& environment) {
  const ThemeSpec& theme = detail::ResolveThemeSpec(environment);
  const DividerStyle style = ResolveStyle(environment, detail::DefaultDividerStyle, theme);
  spec.properties.background = style.color;
  spec.layout_values.insert_or_assign(
      typeid(detail::DividerThicknessBinding),
      detail::MakeErasedLayoutValue(std::max(0.0F, style.thickness))
  );
}

void ActivateClick(const detail::EventBindings& bindings) {
  detail::EmitEvent<ViewEvents::Click>(bindings);
}

std::shared_ptr<detail::ViewSpec> MakeButtonSpec(StringVariant label, std::optional<ImageVariant> icon = std::nullopt) {
  auto spec = std::make_shared<detail::ViewSpec>(detail::NodeKind::Button);
  if (icon) {
    detail::ValidateImageVariant(*icon);
    if (detail::IsBlankStringVariantLiteral(label)) {
      throw std::invalid_argument("HuxerUI Button with an icon requires a non-empty label");
    }
    spec->image_properties.SetImage(std::move(*icon));
  }
  spec->defaults = ApplyButtonDefaults<ButtonVariant::Filled>;
  spec->text = std::move(label);
  spec->focusable = true;
  spec->activation = ActivateClick;
  spec->component_semantics.role = SemanticRole::Button;
  spec->modifiers.push_back(detail::MakeModifierSpec(detail::DefaultIndication{}));
  return spec;
}

std::shared_ptr<detail::ViewSpec> MakeIconButtonSpec(ImageVariant icon, StringVariant semantic_label) {
  auto spec = std::make_shared<detail::ViewSpec>(detail::NodeKind::IconButton);
  spec->defaults = ApplyIconButtonDefaults;
  spec->text = std::move(semantic_label);
  spec->image_properties.SetImage(std::move(icon));
  spec->focusable = true;
  spec->activation = ActivateClick;
  spec->component_semantics.role = SemanticRole::Button;
  spec->modifiers.push_back(detail::MakeModifierSpec(detail::DefaultIndication{}));
  return spec;
}

std::shared_ptr<detail::ViewSpec> MakeChipSpec(
    StringVariant label,
    std::optional<bool> selection,
    std::optional<ImageVariant> icon = std::nullopt
) {
  auto spec = std::make_shared<detail::ViewSpec>(detail::NodeKind::Chip);
  spec->defaults = ApplyChipDefaults;
  spec->text = std::move(label);
  if (icon.has_value()) {
    spec->image_properties.SetImage(std::move(*icon));
  }
  spec->focusable = true;
  spec->chip_selection = selection;
  spec->component_semantics.role = SemanticRole::Button;
  spec->component_semantics.selected = selection;
  if (selection.has_value()) {
    const bool selected = *selection;
    spec->activation = [selected](const detail::EventBindings& bindings) {
      detail::EmitEvent<ViewEvents::Click>(bindings);
      detail::EmitEvent<ToggleEvents::Changed>(bindings, !selected);
    };
  } else {
    spec->activation = ActivateClick;
  }
  spec->modifiers.push_back(detail::MakeModifierSpec(detail::DefaultIndication{}));
  return spec;
}

std::shared_ptr<detail::ViewSpec> MakeDividerSpec(Axis axis) {
  auto spec = std::make_shared<detail::ViewSpec>(detail::NodeKind::Divider);
  spec->defaults = ApplyDividerDefaults;
  spec->layout_values.insert_or_assign(typeid(detail::DividerAxisBinding), detail::MakeErasedLayoutValue(axis));
  return spec;
}

std::shared_ptr<detail::ViewSpec> MakeCanvasSpec(CanvasPainter painter) {
  if (!painter) {
    throw std::invalid_argument("HuxerUI canvas painter must not be empty");
  }
  auto spec = std::make_shared<detail::ViewSpec>(detail::NodeKind::Canvas);
  spec->canvas_painter = std::move(painter);
  return spec;
}

} // namespace

std::shared_ptr<detail::ViewSpec> MakeImageSpec(ImageVariant image) {
  detail::ValidateImageVariant(image);
  auto spec = std::make_shared<detail::ViewSpec>(detail::NodeKind::Image);
  spec->image_properties.SetImage(std::move(image));
  return spec;
}

std::shared_ptr<detail::ViewSpec> MakeExternalTextureSpec(std::shared_ptr<ExternalTexture> texture) {
  if (!texture) {
    throw std::invalid_argument("HuxerUI image view asset must not be empty");
  }
  auto spec = std::make_shared<detail::ViewSpec>(detail::NodeKind::Image);
  spec->image_properties.source = std::move(texture);
  return spec;
}

Button::Button(StringVariant label) : detail::TypedView<Button>(MakeButtonSpec(std::move(label))) {}

Button::Button(ImageVariant icon, StringVariant label)
    : detail::TypedView<Button>(MakeButtonSpec(std::move(label), std::move(icon))) {}

Button Button::Variant(ButtonVariant value) && {
  EnsureUniqueSpec();
  // Defaults run before the modifier list, including modifiers declared before Variant().
  switch (value) {
  case ButtonVariant::Filled:
    spec_->defaults = ApplyButtonDefaults<ButtonVariant::Filled>;
    break;
  case ButtonVariant::Tonal:
    spec_->defaults = ApplyButtonDefaults<ButtonVariant::Tonal>;
    break;
  case ButtonVariant::Outlined:
    spec_->defaults = ApplyButtonDefaults<ButtonVariant::Outlined>;
    break;
  case ButtonVariant::Text:
    spec_->defaults = ApplyButtonDefaults<ButtonVariant::Text>;
    break;
  default:
    throw std::invalid_argument("HuxerUI Button variant must be a known value");
  }
  return std::move(*this);
}

IconButton::IconButton(ImageVariant icon, StringVariant semantic_label)
    : detail::TypedView<IconButton>([&] {
        detail::ValidateImageVariant(icon);
        if (detail::IsBlankStringVariantLiteral(semantic_label)) {
          throw std::invalid_argument("HuxerUI IconButton requires a non-empty semantic label");
        }
        return MakeIconButtonSpec(std::move(icon), std::move(semantic_label));
      }()) {}

Chip::Chip(StringVariant label) : detail::TypedView<Chip>(MakeChipSpec(std::move(label), std::nullopt)) {}

Chip::Chip(StringVariant label, bool selected)
    : detail::TypedView<Chip>(MakeChipSpec(std::move(label), selected)) {}

Chip::Chip(ImageVariant icon, StringVariant label)
    : detail::TypedView<Chip>([&] {
        detail::ValidateImageVariant(icon);
        if (detail::IsBlankStringVariantLiteral(label)) {
          throw std::invalid_argument("HuxerUI Chip with an icon requires a non-empty label");
        }
        return MakeChipSpec(std::move(label), std::nullopt, std::move(icon));
      }()) {}

Chip::Chip(ImageVariant icon, StringVariant label, bool selected)
    : detail::TypedView<Chip>([&] {
        detail::ValidateImageVariant(icon);
        if (detail::IsBlankStringVariantLiteral(label)) {
          throw std::invalid_argument("HuxerUI Chip with an icon requires a non-empty label");
        }
        return MakeChipSpec(std::move(label), selected, std::move(icon));
      }()) {}

Divider::Divider(Axis axis) : View(MakeDividerSpec(axis)) {}

Image::Image(ImageVariant image) : View(MakeImageSpec(std::move(image))) {}

Image::Image(std::shared_ptr<ExternalTexture> texture) : View(MakeExternalTextureSpec(std::move(texture))) {}

Image Image::Fit(ImageFit fit) && {
  SetImageFit(fit);
  return std::move(*this);
}

Image Image::Align(HorizontalAlignment horizontal, VerticalAlignment vertical) && {
  SetImageAlignment(horizontal, vertical);
  return std::move(*this);
}

Image Image::Sampling(ImageSampling sampling) && {
  SetImageSampling(sampling);
  return std::move(*this);
}

Image Image::Tint(Color tint) && {
  SetImageTint(tint);
  return std::move(*this);
}

Canvas::Canvas(CanvasPainter painter) : View(MakeCanvasSpec(std::move(painter))) {}

} // namespace huxerui
