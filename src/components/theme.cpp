#include <huxerui/theme.h>

#include <optional>

#include <huxerui/modifier.h>
#include <huxerui/navigation.h>
#include <huxerui/presentation.h>

#include "runtime/view_internal.h"

namespace huxerui {

namespace {

AnimationSpec InteractionTween(double duration) {
  return TweenSpec{.duration = duration, .easing = Easing::EaseOut};
}

AnimationSpec ThemeTiming(const MotionScheme& motion, AnimationSpec animation) {
  if (motion.reduced_motion) return SnapSpec{};
  return animation;
}

constexpr float compact_button_height = 30.0F;
constexpr float compact_icon_spacing = 6.0F;
constexpr float compact_field_height = 32.0F;
constexpr EdgeInsets compact_field_padding = EdgeInsets::Symmetric(10.0F, 4.0F);
constexpr float compact_item_height = 28.0F;
constexpr EdgeInsets compact_item_padding = EdgeInsets::Symmetric(8.0F, 4.0F);
constexpr float compact_toggle_size = 24.0F;

template <ButtonVariant Variant> void ApplyCompactSize(ButtonStyleFor<Variant>& style) {
  style.padding = EdgeInsets::Symmetric(Variant == ButtonVariant::Text ? 8.0F : 12.0F, 4.0F);
  style.minimum_height = compact_button_height;
  style.icon_size = 16.0F;
  style.icon_spacing = compact_icon_spacing;
}

void ApplyCompactSize(IconButtonStyle& style) {
  style.icon_size = 18.0F;
  style.minimum_interactive_size = 28.0F;
  style.state_layer_size = 26.0F;
}

void ApplyCompactSize(ChipStyle& style) {
  style.padding = EdgeInsets::Symmetric(10.0F, 3.0F);
  style.icon_size = 16.0F;
  style.icon_spacing = compact_icon_spacing;
  style.minimum_height = 26.0F;
}

void ApplyCompactSize(SegmentedButtonStyle& style) {
  style.padding = EdgeInsets::Symmetric(8.0F, 3.0F);
  style.icon_size = 16.0F;
  style.icon_spacing = compact_icon_spacing;
  style.minimum_segment_width = 36.0F;
  // The track adds its own padding outside the segments.
  style.minimum_height = compact_button_height - style.track_padding.Vertical();
}

void ApplyCompactSize(TabsStyle& style) {
  style.item_padding = EdgeInsets::Symmetric(10.0F, 4.0F);
  style.icon_size = 18.0F;
  style.icon_spacing = compact_icon_spacing;
  style.minimum_item_width = 48.0F;
  style.minimum_height = 32.0F;
}

void ApplyCompactSize(SelectStyle& style) {
  style.trigger_padding = compact_field_padding;
  style.item_padding = compact_item_padding;
  style.minimum_width = 104.0F;
  style.minimum_height = compact_field_height;
  style.minimum_item_height = compact_item_height;
  style.indicator_size = 16.0F;
}

void ApplyCompactSize(TextFieldStyle& style) {
  style.standard.minimum_height = compact_field_height;
  style.filled.minimum_height = compact_field_height;
  style.outlined.minimum_height = compact_field_height;
  style.padding = compact_field_padding;
  style.leading_icon_size = 18.0F;
  style.trailing_icon_size = 18.0F;
  style.icon_spacing = compact_icon_spacing;
}

void ApplyCompactSize(ComboBoxStyle& style) {
  style.item_padding = compact_item_padding;
  style.minimum_item_height = compact_item_height;
}

void ApplyCompactToggleSize(auto& style) {
  style.minimum_interactive_size = compact_toggle_size;
  style.state_layer_size = compact_toggle_size;
}

void ApplyCompactSize(SpinBoxStyle& style) {
  style.minimum_height = compact_field_height;
  style.padding = compact_field_padding;
  style.button_width = 24.0F;
  style.split_button_width = 28.0F;
  style.icon_size = 10.0F;
}

void ApplyCompactSize(MenuStyle& style) {
  style.item_padding = compact_item_padding;
  style.icon_size = 16.0F;
  style.minimum_item_height = compact_item_height;
}

constexpr float huxer_item_radius = 8.0F;
constexpr float huxer_popup_item_height = 38.0F;

struct HuxerTokens {
  Color bar_background;
  Color card_background;
  Color card_border;
  Color floating_background;
  Color glass_border;
  Color line;
  Color line_strong;
  Color soft;
  Color soft_hover;
  Color accent_soft;
  Color accent_ink;
  Color glider_fill;
  std::optional<Shadow> shadow_card;
  Shadow shadow_float;
  std::optional<Shadow> shadow_pill;
  std::optional<BackdropFilter> blur_chrome;
  std::optional<BackdropFilter> blur_overlay;
};

HuxerTokens ResolveHuxerTokens(const ThemeSpec& theme, HuxerThemeOptions options = {}) {
  const auto blur = [options](float sigma) -> std::optional<BackdropFilter> {
    if (options.glass) {
      return BackdropFilter::GaussianBlur(sigma);
    }
    return std::nullopt;
  };
  const Color accent = theme.colors.primary;
  if (theme.brightness == ThemeBrightness::Dark) {
    return {
        .bar_background = theme.colors.surface_container_low.WithAlpha(options.glass ? 0.62F : 1.0F),
        .card_background = theme.colors.surface,
        .card_border = Color::Rgb(208, 223, 255, 0.11F),
        .floating_background = theme.colors.surface.WithAlpha(options.glass ? 0.84F : 1.0F),
        .glass_border = Color::Rgb(255, 255, 255, 0.135F),
        .line = Color::Rgb(255, 255, 255, 0.075F),
        .line_strong = Color::Rgb(255, 255, 255, 0.13F),
        .soft = Color::Rgb(255, 255, 255, 0.062F),
        .soft_hover = Color::Rgb(255, 255, 255, 0.11F),
        .accent_soft = accent.WithAlpha(0.18F),
        .accent_ink = theme.colors.on_primary_container,
        .glider_fill = theme.colors.surface_container_highest,
        .shadow_card = std::nullopt,
        .shadow_float = Shadow{Color::Rgb(0, 0, 0, 0.44F), {0.0F, 14.0F}, 36.0F, -6.0F},
        .shadow_pill = std::nullopt,
        .blur_chrome = blur(10.0F),
        .blur_overlay = blur(12.0F),
    };
  }
  return {
      .bar_background = theme.colors.surface_container_low.WithAlpha(options.glass ? 0.72F : 1.0F),
      .card_background = theme.colors.surface,
      .card_border = Color::Rgb(24, 42, 68, 0.09F),
      .floating_background = theme.colors.surface.WithAlpha(options.glass ? 0.82F : 1.0F),
      .glass_border = Color::Rgb(255, 255, 255, 0.92F),
      .line = Color::Rgb(0, 0, 0, 0.07F),
      .line_strong = Color::Rgb(0, 0, 0, 0.12F),
      .soft = Color::Rgb(0, 0, 0, 0.045F),
      .soft_hover = Color::Rgb(0, 0, 0, 0.08F),
      .accent_soft = accent.WithAlpha(0.10F),
      .accent_ink = theme.colors.on_primary_container,
      .glider_fill = Color::White(),
      .shadow_card = Shadow{Color::Rgb(0, 0, 0, 0.04F), {0.0F, 1.0F}, 3.0F, 0.0F},
      .shadow_float = Shadow{Color::Rgb(0, 0, 0, 0.12F), {0.0F, 12.0F}, 32.0F, -6.0F},
      .shadow_pill = Shadow{Color::Rgb(0, 0, 0, 0.08F), {0.0F, 1.0F}, 3.0F, 0.0F},
      .blur_chrome = blur(10.0F),
      .blur_overlay = blur(12.0F),
  };
}

Indication HuxerIndication(Color color, const ThemeSpec& theme, float hover_opacity = 0.075F,
                          float press_opacity = 0.14F) {
  Color hover = color;
  color.alpha *= press_opacity;
  hover.alpha *= hover_opacity;
  return {
      .hover = IndicationLayer{
          .fill = hover,
          .enter = InteractionTween(theme.motion.reduced_motion ? 0.0 : 0.10),
          .exit = InteractionTween(theme.motion.reduced_motion ? 0.0 : 0.14),
      },
      .press = IndicationLayer{
          .fill = color,
          .enter = InteractionTween(theme.motion.reduced_motion ? 0.0 : 0.045),
          .exit = InteractionTween(theme.motion.reduced_motion ? 0.0 : 0.16),
      },
  };
}

Indication HuxerItemIndication(const ThemeSpec& theme) {
  return HuxerIndication(theme.colors.on_surface, theme, 0.05F, 0.10F);
}

SurfaceStyle HuxerSurfaceStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  return {
      .background = VisualFill{c.card_background},
      .border = Border{c.card_border, 1.0F},
      .corner_radii = CornerRadii{theme.shapes.extra_large},
      .shadow = c.shadow_card,
  };
}

VisualFill HuxerButtonFill(Color accent) {
  const Color highlight{accent.red * 0.9F + 0.1F, accent.green * 0.9F + 0.1F, accent.blue * 0.9F + 0.1F, accent.alpha};
  return LinearGradient{
      .start = {0.5F, 0.0F},
      .end = {0.5F, 1.0F},
      .stops = {{0.0F, highlight}, {1.0F, accent}},
  };
}

template <ButtonVariant Variant> ButtonStyleFor<Variant> HuxerButtonStyle(const ThemeSpec& theme) {
  const bool dark = theme.brightness == ThemeBrightness::Dark;
  Color disabled_bg = theme.colors.on_surface;
  disabled_bg.alpha *= dark ? 0.085F : 0.06F;
  Color disabled_label = theme.colors.on_surface;
  disabled_label.alpha *= theme.interactions.disabled_opacity;
  ButtonStyleFor<Variant> style{
      .normal = {.corner_radii = CornerRadii{10.0F}},
      .disabled = {.foreground = disabled_label},
      .label_style = {
          Font::FromFamily(theme.typography.family, theme.typography.label_large).WithWeight(FontWeight::SemiBold),
          Variant == ButtonVariant::Filled ? theme.colors.on_primary : theme.colors.on_primary_container,
      },
      .padding = EdgeInsets::Symmetric(Variant == ButtonVariant::Text ? 12.0F : 20.0F, 10.0F),
  };
  if constexpr (Variant == ButtonVariant::Filled) {
    style.normal.background = HuxerButtonFill(theme.colors.primary);
    style.normal.shadow = Shadow{theme.colors.primary.WithAlpha(0.20F), {0.0F, 2.0F}, 6.0F, -1.0F};
    style.disabled.background = disabled_bg;
    style.disabled.shadow = Shadow{Color::Transparent()};
    style.indication = theme.interactions.indication;
    auto& indication = *style.indication;
    if (indication.hover && !indication.hover->shadow) {
      indication.hover->shadow = Shadow{theme.colors.primary.WithAlpha(0.26F), {0.0F, 3.0F}, 9.0F, -1.0F};
    }
    if (indication.press && !indication.press->shadow) {
      indication.press->shadow = Shadow{Color::Transparent()};
    }
  } else {
    if constexpr (Variant == ButtonVariant::Tonal) {
      style.normal.background = theme.colors.primary_container;
      style.disabled.background = disabled_bg;
    } else if constexpr (Variant == ButtonVariant::Outlined) {
      style.normal.border = Border{theme.colors.outline};
      style.disabled.border = Border{disabled_bg};
    }
    style.indication = HuxerIndication(style.label_style.foreground, theme);
  }
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactSize(style);
  }
  return style;
}

IconButtonStyle HuxerIconButtonStyle(const ThemeSpec& theme) {
  Color disabled = theme.colors.on_surface;
  disabled.alpha *= theme.interactions.disabled_opacity;
  IconButtonStyle style{
      .normal = {
          .foreground = theme.colors.on_surface_variant,
          .corner_radii = CornerRadii{19.0F},
      },
      .disabled = {.foreground = disabled},
      .icon_size = 20.0F,
      .minimum_interactive_size = 38.0F,
      .state_layer_size = 36.0F,
      .indication = HuxerIndication(theme.colors.on_surface, theme, 0.06F, 0.11F),
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactSize(style);
  }
  return style;
}

ChipStyle HuxerChipStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  Color disabled_bg = theme.colors.on_surface;
  disabled_bg.alpha *= 0.04F;
  Color disabled_sel_bg = theme.colors.on_surface;
  disabled_sel_bg.alpha *= 0.09F;
  Color disabled_text = theme.colors.on_surface;
  disabled_text.alpha *= theme.interactions.disabled_opacity;
  ChipStyle style{
      .normal = {
          .background = c.soft,
          .corner_radii = CornerRadii{theme.shapes.full},
      },
      .selected = {
          .background = c.accent_soft,
          .foreground = c.accent_ink,
      },
      .disabled = {
          .background = disabled_bg,
          .foreground = disabled_text,
      },
      .disabled_selected = {.background = disabled_sel_bg},
      .label_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.label_large).WithWeight(FontWeight::Medium),
          theme.colors.on_surface,
      },
      .padding = EdgeInsets::Symmetric(14.0F, 7.0F),
      .icon_size = 16.0F,
      .icon_spacing = 7.0F,
      .minimum_height = 34.0F,
      .indication = HuxerIndication(theme.colors.on_surface, theme, 0.05F, 0.10F),
      .selected_indication = HuxerIndication(theme.colors.primary, theme, 0.07F, 0.13F),
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactSize(style);
  }
  return style;
}

SegmentedButtonStyle HuxerSegmentedButtonStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  SegmentedButtonStyle style{
      .track_background = c.soft,
      .track_border = std::nullopt,
      .corner_radii = CornerRadii{theme.shapes.full},
      .track_shadow = std::nullopt,
      .track_backdrop = std::nullopt,
      .track_padding = EdgeInsets::All(3.0F),
      .background = Color::Transparent(),
      .selected_background = c.glider_fill,
      .label_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.label_large).WithWeight(FontWeight::Medium),
          theme.colors.on_surface_variant,
      },
      .selected_label = theme.colors.on_surface,
      .border = Border{Color::Transparent(), 0.0F},
      .selected_border = Border{Color::Transparent(), 0.0F},
      .segment_corner_radii = CornerRadii{theme.shapes.full},
      .selected_shadow = c.shadow_pill,
      .padding = EdgeInsets::Symmetric(10.0F, 6.0F),
      .icon_size = 16.0F,
      .icon_spacing = 6.0F,
      .minimum_segment_width = 40.0F,
      .minimum_height = 31.0F,
      .indication = HuxerIndication(theme.colors.on_surface, theme, 0.04F, 0.075F),
      .selected_indication = HuxerIndication(theme.colors.on_surface, theme, 0.025F, 0.05F),
      .selection_animation = ThemeTiming(theme.motion, theme.motion.responsive),
  };
  if (theme.control_density == ControlDensity::Compact) {
    style.track_padding = EdgeInsets::All(2.0F);
    ApplyCompactSize(style);
  }
  return style;
}

TabsStyle HuxerTabsStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  Color disabled = theme.colors.on_surface;
  disabled.alpha *= theme.interactions.disabled_opacity;
  TabsStyle style{
      .background = Color::Transparent(),
      .container_border = std::nullopt,
      .container_corner_radii = {},
      .container_padding = {},
      .label_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.label_large).WithWeight(FontWeight::Medium),
          theme.colors.on_surface_variant,
      },
      .selected_label = c.accent_ink,
      .disabled_label = disabled,
      .indicator_style = TabIndicatorStyle::Underline,
      .indicator = theme.colors.primary,
      .indicator_sizing = TabIndicatorSizing::Content,
      .indicator_min_width = 24.0F,
      .indicator_height = 3.0F,
      .indicator_corner_radius = 1.5F,
      .indicator_border = std::nullopt,
      .indicator_shadow = std::nullopt,
      .divider_color = c.line,
      .divider_height = 1.0F,
      .item_padding = EdgeInsets::Symmetric(16.0F, 10.0F),
      .icon_size = 18.0F,
      .icon_spacing = 7.0F,
      .minimum_item_width = 56.0F,
      .minimum_height = 40.0F,
      .expand_items = false,
      .indication = HuxerIndication(theme.colors.on_surface, theme, 0.04F, 0.08F),
      .indicator_motion = ThemeTiming(theme.motion, theme.motion.responsive),
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactSize(style);
  }
  return style;
}

TreeViewStyle HuxerTreeViewStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  Color disabled = theme.colors.on_surface;
  disabled.alpha *= theme.interactions.disabled_opacity;
  TreeViewStyle style{
      .background = Color::Transparent(),
      .foreground = theme.colors.on_surface,
      .disabled_foreground = disabled,
      .selected_background = c.accent_soft,
      .active_background = c.soft,
      .focus_indicator = theme.colors.primary,
      .show_focus_indicator = true,
      .indent_guide = c.line_strong,
      .show_indent_guides = false,
      .item_extent = 34.0F,
      .item_spacing = 0.0F,
      .item_inset = 0.0F,
      .indentation = 20.0F,
      .indicator_size = 12.0F,
      .show_disclosure = true,
      .item_padding = 10.0F,
      .item_corner_radii = CornerRadii{huxer_item_radius},
      .disclosure_motion = TweenSpec{
          .duration = theme.motion.reduced_motion ? 0.0 : theme.motion.fast,
          .easing = Easing::EaseOut,
      },
      .indication = HuxerItemIndication(theme),
  };
  if (theme.control_density == ControlDensity::Compact) {
    style.item_extent = compact_item_height;
    style.indentation = 16.0F;
    style.item_padding = 8.0F;
  }
  return style;
}

FocusRing HuxerFieldFocusRing(const ThemeSpec& theme) {
  return {theme.colors.primary.WithAlpha(0.12F), 3.0F, 0.0F};
}

SelectStyle HuxerSelectStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  SelectStyle style{
      .background = theme.colors.surface,
      .foreground = theme.colors.on_surface,
      .border = Border{c.line_strong, 1.0F},
      .focused_border = Border{theme.colors.primary, 2.0F},
      .focus_ring = HuxerFieldFocusRing(theme),
      .indicator = theme.colors.on_surface_variant,
      .popup_surface = {
          .background = c.floating_background,
          .border = Border{c.line_strong, 1.0F},
          .corner_radii = CornerRadii{14.0F},
          .shadow = c.shadow_float,
          .backdrop = c.blur_overlay,
      },
      .active_item_background = c.soft,
      .selected_item_background = c.accent_soft,
      .validation_error = theme.colors.error,
      .validation_text_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_small),
          theme.colors.error,
      },
      .trigger_padding = EdgeInsets::Symmetric(12.0F, 10.0F),
      .item_padding = EdgeInsets::Symmetric(14.0F, 9.0F),
      .popup_padding = EdgeInsets::All(6.0F),
      .content_spacing = 8.0F,
      .validation_spacing = 4.0F,
      .minimum_width = 140.0F,
      .minimum_height = 40.0F,
      .minimum_item_height = huxer_popup_item_height,
      .maximum_popup_height = 320.0F,
      .indicator_size = 18.0F,
      .corner_radii = CornerRadii{10.0F},
      .item_corner_radii = CornerRadii{huxer_item_radius},
      .indication = std::nullopt,
      .item_indication = HuxerItemIndication(theme),
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactSize(style);
  }
  return style;
}

DatePickerStyle HuxerDatePickerStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  Color disabled = theme.colors.on_surface;
  disabled.alpha *= theme.interactions.disabled_opacity;
  return {
      .background = theme.colors.surface,
      .foreground = theme.colors.on_surface,
      .secondary_foreground = theme.colors.on_surface_variant,
      .disabled_foreground = disabled,
      .selected_background = theme.colors.primary,
      .selected_foreground = theme.colors.on_primary,
      .hover_background = c.accent_soft,
      .border = Border{c.line_strong, 1.0F},
      .shadow = std::nullopt,
      .validation_error = theme.colors.error,
      .title_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_large).WithWeight(FontWeight::SemiBold),
          theme.colors.on_surface,
      },
      .weekday_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_small).WithWeight(FontWeight::Medium),
          theme.colors.on_surface_variant,
      },
      .day_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_medium),
          theme.colors.on_surface,
      },
      .label_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_medium).WithWeight(FontWeight::Medium),
          theme.colors.on_surface,
      },
      .validation_text_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_small),
          theme.colors.error,
      },
      .padding = EdgeInsets::All(16.0F),
      .cell_size = 36.0F,
      .column_spacing = 4.0F,
      .row_spacing = 4.0F,
      .header_height = 44.0F,
      .corner_radii = CornerRadii{16.0F},
      .selection_corner_radius = theme.shapes.full,
      .label_spacing = 8.0F,
      .validation_spacing = 4.0F,
  };
}

TimePickerStyle HuxerTimePickerStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  Color disabled = theme.colors.on_surface;
  disabled.alpha *= theme.interactions.disabled_opacity;
  return {
      .background = theme.colors.surface,
      .dial_background = theme.colors.background,
      .foreground = theme.colors.on_surface,
      .disabled_foreground = disabled,
      .selected_background = theme.colors.primary,
      .selected_foreground = theme.colors.on_primary,
      .field_background = theme.colors.background,
      .selected_field_background = c.accent_soft,
      .selected_field_foreground = c.accent_ink,
      .selected_period_background = c.accent_soft,
      .selected_period_foreground = c.accent_ink,
      .period_border = Border{c.line_strong, 1.0F},
      .hand = theme.colors.primary,
      .border = Border{c.line_strong, 1.0F},
      .shadow = std::nullopt,
      .validation_error = theme.colors.error,
      .header_style = TextStyle{
          Font::FromFamily(theme.typography.family, 44.0F).WithWeight(FontWeight::Medium),
          theme.colors.on_surface,
      },
      .period_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_medium).WithWeight(FontWeight::Medium),
          theme.colors.on_surface_variant,
      },
      .dial_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_medium),
          theme.colors.on_surface,
      },
      .label_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_medium).WithWeight(FontWeight::Medium),
          theme.colors.on_surface,
      },
      .validation_text_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_small),
          theme.colors.error,
      },
      .padding = EdgeInsets::All(18.0F),
      .dial_size = 232.0F,
      .header_height = 68.0F,
      .field_width = 84.0F,
      .separator_width = 20.0F,
      .field_corner_radii = CornerRadii{14.0F},
      .period_width = 48.0F,
      .period_spacing = 10.0F,
      .period_corner_radii = CornerRadii{12.0F},
      .content_spacing = 18.0F,
      .selection_radius = 18.0F,
      .hand_width = 2.0F,
      .corner_radii = CornerRadii{16.0F},
      .label_spacing = 8.0F,
      .validation_spacing = 4.0F,
  };
}

DividerStyle HuxerDividerStyle(const HuxerTokens& c) {
  return {
      .color = c.line,
      .thickness = 1.0F,
  };
}

TextFieldStyle HuxerTextFieldStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  const FocusRing focus_ring = HuxerFieldFocusRing(theme);
  Color disabled_content = theme.colors.on_surface;
  disabled_content.alpha *= theme.interactions.disabled_opacity;
  Color disabled_border = c.line;
  Color disabled_container = c.soft;
  Color placeholder = theme.colors.on_surface_variant;
  placeholder.alpha *= 0.72F;
  TextFieldStyle style{
      .variant = TextFieldVariant::Outlined,
      .label_placement = TextFieldLabelPlacement::Above,
      .standard = {
          .background = Color::Transparent(),
          .border = c.line_strong,
          .hovered_border = theme.colors.on_surface_variant,
          .focused_border = theme.colors.primary,
          .disabled_border = disabled_border,
          .corner_radii = {},
          .minimum_height = 44.0F,
      },
      .filled = {
          .background = c.soft,
          .disabled_background = disabled_container,
          .border = c.line,
          .hovered_border = c.line_strong,
          .focused_border = theme.colors.primary,
          .disabled_border = disabled_border,
          .corner_radii = CornerRadii::Top(10.0F),
          .minimum_height = 44.0F,
      },
      .outlined = {
          .background = theme.colors.surface,
          .disabled_background = disabled_container,
          .border = c.line_strong,
          .hovered_border = theme.colors.on_surface_variant,
          .focused_border = theme.colors.primary,
          .disabled_border = disabled_border,
          .focused_shadow = Shadow{focus_ring.color, {}, 0.0F, focus_ring.width},
          .corner_radii = CornerRadii{10.0F},
          .minimum_height = 40.0F,
      },
      .text_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_medium),
          theme.colors.on_surface,
      },
      .label_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_small).WithWeight(FontWeight::Medium),
          theme.colors.on_surface_variant,
      },
      .floating_label_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_small).WithWeight(FontWeight::Medium),
          theme.colors.on_surface_variant,
      },
      .placeholder_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_medium),
          placeholder,
      },
      .disabled_text = disabled_content,
      .focused_label = theme.colors.primary,
      .disabled_label = disabled_content,
      .error_label = theme.colors.error,
      .disabled_placeholder = disabled_content,
      .disabled_supporting_text = disabled_content,
      .leading_icon = theme.colors.on_surface_variant,
      .focused_leading_icon = theme.colors.primary,
      .disabled_leading_icon = disabled_content,
      .error_leading_icon = theme.colors.error,
      .trailing_icon = theme.colors.on_surface_variant,
      .focused_trailing_icon = theme.colors.on_surface,
      .disabled_trailing_icon = disabled_content,
      .error_trailing_icon = theme.colors.error,
      .selection = theme.colors.primary.WithAlpha(0.24F),
      .caret = theme.colors.primary,
      .error_caret = theme.colors.error,
      .composition = theme.colors.primary,
      .caret_width = 2.0F,
      .border_width = 1.0F,
      .focused_border_width = 2.0F,
      .padding = EdgeInsets::Symmetric(12.0F, 10.0F),
      .leading_icon_size = 18.0F,
      .trailing_icon_size = 18.0F,
      .icon_spacing = 8.0F,
      .label_spacing = 6.0F,
      .label_cutout_padding = 5.0F,
      .label_animation_duration = theme.motion.reduced_motion ? 0.0 : theme.motion.fast,
      .caret_blink_interval = theme.motion.reduced_motion ? 0.0 : 0.5,
      .validation_error = theme.colors.error,
      .validation_border_width = 1.0F,
      .focused_validation_border_width = 2.0F,
      .validation_text_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_small),
          theme.colors.error,
      },
      .validation_spacing = 4.0F,
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactSize(style);
    style.label_spacing = 4.0F;
  }
  return style;
}

ComboBoxStyle HuxerComboBoxStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  ComboBoxStyle style{
      .popup_surface = {
          .background = c.floating_background,
          .border = Border{c.line_strong, 1.0F},
          .corner_radii = CornerRadii{14.0F},
          .shadow = c.shadow_float,
          .backdrop = c.blur_overlay,
      },
      .foreground = theme.colors.on_surface,
      .active_item_background = c.soft,
      .item_padding = EdgeInsets::Symmetric(14.0F, 9.0F),
      .popup_padding = EdgeInsets::All(6.0F),
      .minimum_item_height = huxer_popup_item_height,
      .maximum_popup_height = 320.0F,
      .item_corner_radii = CornerRadii{huxer_item_radius},
      .item_indication = HuxerItemIndication(theme),
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactSize(style);
  }
  return style;
}

CheckboxStyle HuxerCheckboxStyle(const ThemeSpec& theme) {
  Color disabled = theme.colors.on_surface;
  disabled.alpha *= theme.interactions.disabled_opacity;
  Color unchecked_border = theme.brightness == ThemeBrightness::Dark
      ? Color::Rgb(255, 255, 255, 0.28F)
      : Color::Rgb(17, 24, 39, 0.24F);
  CheckboxStyle style{
      .size = 20.0F,
      .minimum_interactive_size = 36.0F,
      .state_layer_size = 34.0F,
      .checked_background = theme.colors.primary,
      .checkmark = theme.colors.on_primary,
      .unchecked_border = Border{unchecked_border, 1.5F},
      .disabled_checked_background = disabled,
      .disabled_checkmark = theme.colors.surface,
      .disabled_unchecked_border = Border{disabled, 1.5F},
      .corner_radii = CornerRadii{6.5F},
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactToggleSize(style);
  }
  return style;
}

RadioButtonStyle HuxerRadioButtonStyle(const ThemeSpec& theme) {
  Color disabled = theme.colors.on_surface;
  disabled.alpha *= theme.interactions.disabled_opacity;
  Color unselected = theme.brightness == ThemeBrightness::Dark
      ? Color::Rgb(255, 255, 255, 0.28F)
      : Color::Rgb(17, 24, 39, 0.24F);
  RadioButtonStyle style{
      .size = 20.0F,
      .minimum_interactive_size = 36.0F,
      .state_layer_size = 34.0F,
      .selected_color = theme.colors.primary,
      .unselected_color = unselected,
      .disabled_selected_color = disabled,
      .disabled_unselected_color = disabled,
      .border_width = 1.75F,
      .dot_radius = 5.0F,
      .animation_duration = theme.motion.reduced_motion ? 0.0 : theme.motion.fast,
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactToggleSize(style);
  }
  return style;
}

SwitchStyle HuxerSwitchStyle(const ThemeSpec& theme) {
  Color disabled_track = theme.colors.on_surface;
  disabled_track.alpha *= 0.12F;
  Color disabled_thumb = theme.colors.on_surface;
  disabled_thumb.alpha *= 0.36F;
  Color off_track = theme.brightness == ThemeBrightness::Dark
      ? Color::Rgb(255, 255, 255, 0.16F)
      : Color::Rgb(15, 32, 68, 0.14F);
  SwitchStyle style{
      .width = 44.0F,
      .height = 24.0F,
      .minimum_interactive_height = 36.0F,
      .state_layer_size = 34.0F,
      .unchecked_track = off_track,
      .checked_track = theme.colors.primary,
      .unchecked_track_border = Color::Transparent(),
      .checked_track_border = Color::Transparent(),
      .track_border_width = 0.0F,
      .corner_radius = 12.0F,
      .unchecked_thumb = Color::White(),
      .checked_thumb = Color::White(),
      .unchecked_thumb_radius = 9.0F,
      .checked_thumb_radius = 9.0F,
      .thumb_border = std::nullopt,
      .thumb_shadow = Shadow{Color::Rgb(0, 0, 0, 0.15F), {0.0F, 1.0F}, 3.0F, 0.0F},
      .pressed_thumb_extension = theme.motion.reduced_motion ? 0.0F : 4.5F,
      .disabled_unchecked_track = disabled_track,
      .disabled_checked_track = disabled_track,
      .disabled_unchecked_track_border = Color::Transparent(),
      .disabled_checked_track_border = Color::Transparent(),
      .disabled_unchecked_thumb = disabled_thumb,
      .disabled_checked_thumb = theme.colors.surface,
      .motion = ThemeTiming(theme.motion, theme.motion.responsive),
  };
  if (theme.control_density == ControlDensity::Compact) {
    style.width = 36.0F;
    style.height = 20.0F;
    style.minimum_interactive_height = compact_toggle_size;
    style.state_layer_size = compact_toggle_size;
    style.corner_radius = 10.0F;
    style.unchecked_thumb_radius = 7.0F;
    style.checked_thumb_radius = 7.0F;
  }
  return style;
}

ProgressCircleStyle HuxerProgressCircleStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  return {
      .size = 32.0F,
      .stroke_width = 3.2F,
      .track_color = c.soft_hover,
      .indeterminate_track_color = c.accent_soft,
      .indicator_color = theme.colors.primary,
      .track_gap = 0.0F,
      .indeterminate_motion = ProgressCircleIndeterminateMotion::PulsingArc,
      .minimum_indeterminate_arc_fraction = 0.14F,
      .maximum_indeterminate_arc_fraction = 0.80F,
      .animation_duration = theme.motion.reduced_motion ? 0.0 : 4.8,
  };
}

RefreshBoxStyle HuxerRefreshBoxStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  ProgressCircleStyle indicator = HuxerProgressCircleStyle(theme, c);
  indicator.size = 22.0F;
  indicator.stroke_width = 2.8F;
  return {
      .indicator = std::move(indicator),
      .container_color = theme.colors.surface,
      .container_size = 38.0F,
      .pull_resistance = 0.45F,
      .maximum_pull_distance = 96.0F,
      .trigger_distance = 68.0F,
      .refresh_distance = 52.0F,
      .settle_motion = TweenSpec{
          .duration = theme.motion.reduced_motion ? 0.0 : theme.motion.normal,
          .easing = Easing::EaseOut,
      },
  };
}

ProgressBarStyle HuxerProgressBarStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  return {
      .width = 240.0F,
      .height = 6.5F,
      .track_color = c.soft_hover,
      .indicator = theme.colors.primary,
      .corner_radius = 3.25F,
      .track_gap = 0.0F,
      .stop_indicator_size = 0.0F,
      .indeterminate_motion = ProgressBarIndeterminateMotion::Sweep,
      .indeterminate_fraction = 0.34F,
      .animation_duration = theme.motion.reduced_motion ? 0.0 : 1.35,
  };
}

SliderStyle HuxerSliderStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  const bool dark = theme.brightness == ThemeBrightness::Dark;
  Color disabled_active = theme.colors.on_surface;
  disabled_active.alpha *= 0.34F;
  Color disabled_inactive = theme.colors.on_surface;
  disabled_inactive.alpha *= 0.12F;
  return {
      .width = 200.0F,
      .height = 36.0F,
      .track_height = 6.0F,
      .inactive_track = c.soft_hover,
      .active_track = theme.colors.primary,
      .thumb = theme.colors.surface,
      .thumb_border = Border{theme.colors.primary, 2.25F},
      .thumb_shadow = Shadow{
          dark ? Color::Rgb(0, 0, 0, 0.30F) : Color::Rgb(15, 23, 42, 0.12F),
          {0.0F, 1.0F},
          4.0F,
          0.0F,
      },
      .stop_indicator = Color::Transparent(),
      .active_tick = Color::Rgb(255, 255, 255, 0.55F),
      .inactive_tick = theme.colors.on_surface_variant.WithAlpha(0.30F),
      .disabled_inactive_track = disabled_inactive,
      .disabled_active_track = disabled_active,
      .disabled_thumb = disabled_active,
      .disabled_stop_indicator = Color::Transparent(),
      .disabled_active_tick = disabled_inactive,
      .disabled_inactive_tick = disabled_active,
      .thumb_width = 18.0F,
      .thumb_height = 18.0F,
      .hovered_thumb_width = 20.0F,
      .hovered_thumb_height = 20.0F,
      .pressed_thumb_width = 22.0F,
      .pressed_thumb_height = 20.0F,
      .thumb_track_gap = 0.0F,
      .track_inside_corner_radius = 3.0F,
      .stop_indicator_size = 0.0F,
      .tick_size = 2.0F,
      .focus_ring = theme.interactions.focus_ring,
      .animation_duration = theme.motion.reduced_motion ? 0.0 : theme.motion.fast,
  };
}

SpinBoxStyle HuxerSpinBoxStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  Color disabled = theme.colors.on_surface;
  disabled.alpha *= theme.interactions.disabled_opacity;
  SpinBoxStyle style{
      .variant = TextFieldVariant::Outlined,
      .button_placement = SpinBoxButtonPlacement::Compact,
      .minimum_height = 40.0F,
      .padding = EdgeInsets::Symmetric(12.0F, 8.0F),
      .button_width = 28.0F,
      .split_button_width = 36.0F,
      .icon_size = 12.0F,
      .affix_spacing = 6.0F,
      .button_foreground = theme.colors.on_surface_variant,
      .hovered_button_foreground = theme.colors.on_surface,
      .pressed_button_foreground = theme.colors.primary,
      .disabled_button_foreground = disabled,
      .button_hover_background = c.soft,
      .button_press_background = c.accent_soft,
      .divider = c.line,
      .affix_foreground = theme.colors.on_surface_variant,
      .disabled_affix_foreground = disabled,
      .repeat_delay = 0.4,
      .repeat_interval = 0.075,
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactSize(style);
  }
  return style;
}

BreadcrumbStyle HuxerBreadcrumbStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  Color disabled = theme.colors.on_surface;
  disabled.alpha *= theme.interactions.disabled_opacity;
  return {
      .item_text_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_medium),
          theme.colors.on_surface_variant,
      },
      .current_text_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_medium).WithWeight(FontWeight::SemiBold),
          theme.colors.on_surface,
      },
      .hovered_foreground = theme.colors.on_surface,
      .disabled_foreground = disabled,
      .hover_background = c.soft,
      .press_background = c.accent_soft,
      .separator_color = theme.colors.on_surface_variant.WithAlpha(0.46F),
      .minimum_item_height = 32.0F,
      .item_padding = EdgeInsets::Symmetric(10.0F, 6.0F),
      .icon_spacing = 6.0F,
      .icon_size = 14.0F,
      .separator_size = 12.0F,
      .item_spacing = 2.0F,
      .maximum_item_width = 220.0F,
      .item_corner_radii = CornerRadii{8.0F},
      .indication = HuxerIndication(theme.colors.on_surface, theme, 0.06F, 0.11F),
  };
}

ScrollBarStyle HuxerScrollBarStyle(const ThemeSpec& theme) {
  Color thumb = theme.colors.on_surface;
  thumb.alpha *= theme.brightness == ThemeBrightness::Dark ? 0.18F : 0.14F;
  return {
      .thickness = 3.5F,
      .minimum_thumb_extent = 28.0F,
      .margin = 4.0F,
      .corner_radius = 1.75F,
      .fade_in_duration = theme.motion.reduced_motion ? 0.0F : 0.12F,
      .fade_out_delay = 0.5F,
      .fade_out_duration = theme.motion.reduced_motion ? 0.0F : 0.24F,
      .track_color = Color::Transparent(),
      .thumb_color = thumb,
  };
}

std::optional<ScrimMotion> HuxerScrimMotion(const ThemeSpec& theme) {
  if (theme.motion.reduced_motion) return std::nullopt;
  return ScrimMotion{TweenSpec{0.18, theme.motion.enter}, TweenSpec{0.14, theme.motion.exit}};
}

ToastStyle HuxerToastStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  return {
      .surface = {
          .background = c.floating_background,
          .border = Border{c.line_strong, 1.0F},
          .corner_radii = CornerRadii{theme.shapes.full},
          .shadow = c.shadow_float,
          .backdrop = c.blur_overlay,
      },
      .text_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_medium).WithWeight(FontWeight::Medium),
          theme.colors.on_surface,
      },
      .padding = EdgeInsets::Symmetric(20.0F, 12.0F),
      .minimum_height = 44.0F,
      .maximum_width = 520.0F,
      .viewport_padding = EdgeInsets{16.0F, 16.0F, 24.0F, 16.0F},
      .placement = VerticalPlacement::Bottom,
      .motion = theme.motion.reduced_motion
          ? std::nullopt
          : std::optional{PresentationMotion{
                .enter = PresentationEffect{theme.motion.responsive}
                             .Opacity(0.0F, TweenSpec{0.11, theme.motion.enter})
                             .Offset({0.0F, 14.0F}),
                .exit = PresentationEffect{TweenSpec{0.125, theme.motion.exit}}.Opacity(0.0F).Offset({0.0F, 6.0F}),
            }},
  };
}

SnackBarStyle HuxerSnackBarStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  return {
      .surface = {
          .background = c.floating_background,
          .border = Border{c.line_strong, 1.0F},
          .corner_radii = CornerRadii{theme.shapes.full},
          .shadow = c.shadow_float,
          .backdrop = c.blur_overlay,
      },
      .message_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_medium).WithWeight(FontWeight::Medium),
          theme.colors.on_surface,
      },
      .action_text_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.label_large).WithWeight(FontWeight::SemiBold),
          c.accent_ink,
      },
      .action_background = c.accent_soft,
      .action_padding = EdgeInsets::Symmetric(14.0F, 7.0F),
      .action_minimum_height = 34.0F,
      .action_corner_radii = CornerRadii{theme.shapes.full},
      .action_indication = HuxerIndication(theme.colors.primary, theme, 0.12F, 0.20F),
      .padding = EdgeInsets::Symmetric(18.0F, 10.0F),
      .content_spacing = 12.0F,
      .minimum_height = 50.0F,
      .maximum_width = 560.0F,
      .viewport_padding = EdgeInsets{16.0F, 16.0F, 24.0F, 16.0F},
      .motion = theme.motion.reduced_motion
          ? std::nullopt
          : std::optional{PresentationMotion{
                .enter = PresentationEffect{theme.motion.gentle}
                             .Opacity(0.0F, TweenSpec{0.13, theme.motion.enter})
                             .Offset({0.0F, 18.0F}),
                .exit = PresentationEffect{TweenSpec{0.14, theme.motion.exit}}.Opacity(0.0F).Offset({0.0F, 8.0F}),
            }},
  };
}

TooltipStyle HuxerTooltipStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  return {
      .surface = {
          .background = c.floating_background,
          .border = Border{c.line_strong, 1.0F},
          .corner_radii = CornerRadii{10.0F},
          .shadow = c.shadow_pill.value_or(Shadow{}),
          .backdrop = c.blur_chrome,
      },
      .text_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_small).WithWeight(FontWeight::Medium),
          theme.colors.on_surface,
      },
      .padding = EdgeInsets::Symmetric(11.0F, 6.0F),
      .minimum_height = 28.0F,
      .maximum_width = 240.0F,
      .placement = AnchorPlacement{AnchorSide::Above, AnchorAlignment::Center},
      .gap = 6.0F,
      .viewport_margin = 8.0F,
      .hover_delay = 0.45,
      .exit_delay = 0.1,
      .long_press_delay = 0.45,
      .touch_show_duration = 1.5,
  };
}

DialogStyle HuxerDialogStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  return {
      .scrim = theme.colors.scrim,
      .surface = {
          .background = c.floating_background,
          .border = Border{c.glass_border, 1.0F},
          .corner_radii = CornerRadii{20.0F},
          .shadow = c.shadow_float,
          .backdrop = c.blur_overlay,
      },
      .title_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.title_large).WithWeight(FontWeight::SemiBold),
          theme.colors.on_surface,
      },
      .message_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_medium),
          theme.colors.on_surface_variant,
      },
      .positive_action_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.label_large).WithWeight(FontWeight::SemiBold),
          theme.colors.on_primary,
      },
      .negative_action_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.label_large).WithWeight(FontWeight::Medium),
          theme.colors.on_surface,
      },
      .positive_action_background = HuxerButtonFill(theme.colors.primary),
      .positive_action_shadow = std::nullopt,
      .negative_action_background = c.soft,
      .negative_action_border = std::nullopt,
      .positive_action_indication = HuxerIndication(Color::White(), theme, 0.12F, 0.20F),
      .negative_action_indication = HuxerIndication(theme.colors.on_surface, theme, 0.05F, 0.10F),
      .action_separator_color = Color::Transparent(),
      .content_padding = EdgeInsets::All(26.0F),
      .action_padding = EdgeInsets::Symmetric(20.0F, 10.0F),
      .content_spacing = 12.0F,
      .action_spacing = 10.0F,
      .action_separator_thickness = 0.0F,
      .action_corner_radii = CornerRadii{theme.shapes.full},
      .minimum_action_height = 38.0F,
      .minimum_width = 300.0F,
      .maximum_width = 480.0F,
      .viewport_margin = 24.0F,
      .placement = VerticalPlacement::Center,
      .content_alignment = HorizontalAlignment::Start,
      .action_layout = Axis::Horizontal,
      .action_alignment = HorizontalAlignment::End,
      .motion = theme.motion.reduced_motion
          ? std::nullopt
          : std::optional{PresentationMotion{
                .enter = PresentationEffect{theme.motion.responsive}
                             .Opacity(0.0F, TweenSpec{0.14, theme.motion.enter})
                             .Offset({0.0F, 8.0F})
                             .Scale(0.94F),
                .exit = PresentationEffect{TweenSpec{0.15, theme.motion.exit}}
                            .Opacity(0.0F, TweenSpec{0.10, theme.motion.exit})
                            .Offset({0.0F, 5.0F})
                            .Scale(0.975F),
            }},
      .scrim_motion = HuxerScrimMotion(theme),
  };
}

BottomSheetStyle HuxerBottomSheetStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  return {
      .scrim = theme.colors.scrim,
      .surface = {
          .background = c.floating_background,
          .border = Border{c.line_strong, 1.0F},
          .corner_radii = CornerRadii::Top(22.0F),
          .shadow = c.shadow_float,
          .backdrop = c.blur_overlay,
      },
      .drag_handle = theme.colors.on_surface_variant.WithAlpha(0.30F),
      .drag_handle_size = {38.0F, 4.0F},
      .drag_handle_padding = EdgeInsets{14.0F, 0.0F, 10.0F, 0.0F},
      .maximum_width = 640.0F,
      .hidden_opacity = 1.0F,
      .enter = ThemeTiming(theme.motion, theme.motion.gentle),
      .exit = ThemeTiming(theme.motion, TweenSpec{0.215, theme.motion.exit}),
      .settle_motion = ThemeTiming(theme.motion, theme.motion.gentle),
      .scrim_motion = HuxerScrimMotion(theme),
  };
}

std::optional<PresentationMotion> HuxerPopupMotion(const ThemeSpec& theme) {
  if (theme.motion.reduced_motion) return std::nullopt;
  return PresentationMotion{
      .enter = PresentationEffect{TweenSpec{0.19, theme.motion.enter}}
                   .Opacity(0.0F, TweenSpec{0.105, theme.motion.enter})
                   .Scale(0.96F),
      .exit = PresentationEffect{TweenSpec{0.105, theme.motion.exit}}.Opacity(0.0F).Scale(0.98F),
  };
}

MenuStyle HuxerMenuStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  MenuStyle style{
      .surface = {
          .background = c.floating_background,
          .border = Border{c.line_strong, 1.0F},
          .corner_radii = CornerRadii{14.0F},
          .shadow = c.shadow_float,
          .backdrop = c.blur_overlay,
      },
      .foreground = theme.colors.on_surface,
      .shortcut_foreground = theme.colors.on_surface_variant.WithAlpha(0.65F),
      .icon_tint = theme.colors.on_surface_variant,
      .item_indication = HuxerItemIndication(theme),
      .separator_color = c.line,
      .separator_mode = MenuSeparatorMode::BetweenSections,
      .separator_thickness = 1.0F,
      .separator_padding = EdgeInsets::Symmetric(10.0F, 4.0F),
      .content_padding = EdgeInsets::All(6.0F),
      .item_padding = EdgeInsets::Symmetric(12.0F, 8.0F),
      .item_corner_radii = CornerRadii{huxer_item_radius},
      .item_content_spacing = 10.0F,
      .shortcut_spacing = 24.0F,
      .icon_size = 18.0F,
      .minimum_width = 168.0F,
      .minimum_item_height = huxer_popup_item_height,
      .motion = HuxerPopupMotion(theme),
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactSize(style);
  }
  return style;
}

NavigationStyle HuxerNavigationStyle(const ThemeSpec& theme) {
  const TweenSpec timing{theme.motion.normal, theme.motion.standard};
  const Transition enter{SlideTransition{}, timing};
  return {.motion = PageTransition{enter, enter.Reversed(timing), enter}};
}

TopAppBarStyle HuxerTopAppBarStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  return {
      .surface = {
          .background = c.bar_background,
          .backdrop = c.blur_chrome,
      },
      .title_style = TextStyle{
          Font::FromFamily(theme.typography.family, 22.0F).WithWeight(FontWeight::Bold),
          theme.colors.on_surface,
      },
      .height = 62.0F,
      .horizontal_padding = 14.0F,
      .title_inset = 24.0F,
      .title_spacing = 8.0F,
      .action_spacing = 4.0F,
      .outer_margin = {},
      .floating = true,
  };
}

NavigationBarStyle HuxerNavigationBarStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  Color disabled = theme.colors.on_surface;
  disabled.alpha *= theme.interactions.disabled_opacity;
  return {
      .surface = {
          .background = c.floating_background,
          .border = Border{c.glass_border, 1.0F},
          .corner_radii = CornerRadii{theme.shapes.full},
          .shadow = c.shadow_float,
          .backdrop = c.blur_chrome,
      },
      .label_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_small).WithWeight(FontWeight::Medium),
          theme.colors.on_surface_variant,
      },
      .selected_content = theme.colors.on_primary,
      .disabled_content = disabled,
      .indicator = theme.colors.primary,
      .indicator_size = {56.0F, 32.0F},
      .indicator_corner_radius = theme.shapes.full,
      .indicator_border = std::nullopt,
      .indicator_shadow = std::nullopt,
      .sliding_indicator = true,
      .outer_margin = EdgeInsets::Symmetric(8.0F, 4.0F),
      .bar_padding = EdgeInsets::All(5.0F),
      .item_padding = EdgeInsets::Symmetric(10.0F, 6.0F),
      .icon_size = 20.0F,
      .icon_spacing = 3.0F,
      .minimum_item_width = 76.0F,
      .height = 62.0F,
      .indication = HuxerIndication(theme.colors.on_surface, theme, 0.04F, 0.08F),
      .selection_animation = ThemeTiming(theme.motion, theme.motion.responsive),
  };
}

NavigationPaneStyle HuxerNavigationPaneStyle(const ThemeSpec& theme) {
  Color disabled = theme.colors.on_surface;
  disabled.alpha *= theme.interactions.disabled_opacity;
  return {
      .surface = {.background = Color::Transparent()},
      .label_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.label_large).WithWeight(FontWeight::Medium),
          theme.colors.on_surface_variant,
      },
      .selected_content = theme.colors.on_primary,
      .disabled_content = disabled,
      .indicator = theme.colors.primary,
      .compact_indicator_size = {48.0F, 36.0F},
      .indicator_corner_radius = theme.shapes.full,
      .indicator_border = std::nullopt,
      .indicator_shadow = std::nullopt,
      .indicator_accent_bar = std::nullopt,
      .sliding_indicator = true,
      .item_margin = EdgeInsets::Symmetric(12.0F, 2.0F),
      .item_padding = EdgeInsets::Symmetric(15.0F, 0.0F),
      .compact_width = 72.0F,
      .expanded_min_width = 240.0F,
      .item_height = 40.0F,
      .icon_size = 19.0F,
      .icon_spacing = 12.0F,
      .indication = HuxerIndication(theme.colors.on_surface, theme, 0.045F, 0.085F),
      .selection_animation = ThemeTiming(theme.motion, theme.motion.responsive),
  };
}

DrawerStyle HuxerDrawerStyle(const ThemeSpec& theme, const HuxerTokens& c) {
  return {
      .surface = {
          .background = c.bar_background,
          .border = Border{c.glass_border, 1.0F},
          .shadow = c.shadow_float,
          .backdrop = c.blur_overlay,
      },
      .scrim = theme.colors.scrim,
      .preferred_width = 320.0F,
      .minimum_width = 240.0F,
      .minimum_content_width = 360.0F,
      .modal_content_reveal = 56.0F,
      .edge_drag_width = 24.0F,
      .corner_radius = 20.0F,
      .motion = theme.motion.reduced_motion
          ? std::optional<DrawerMotion>{std::nullopt}
          : std::optional<DrawerMotion>{DrawerMotion{
                .open = theme.motion.gentle,
                .close = TweenSpec{0.21, theme.motion.exit},
                .scrim_motion = HuxerScrimMotion(theme),
            }},
  };
}

ThemeDefinition HuxerDefinition(ThemeSpec theme, HuxerThemeOptions options) {
  const HuxerTokens c = ResolveHuxerTokens(theme, options);
  ThemeDefinition definition{theme};
  definition.Set(SystemBarsAppearance{
      .status_bar_background = theme.colors.background,
      .navigation_bar_background = theme.colors.surface,
  });
  definition.Set(HuxerSurfaceStyle(theme, c));
  definition.Set(HuxerButtonStyle<ButtonVariant::Filled>(theme));
  definition.Set(HuxerButtonStyle<ButtonVariant::Tonal>(theme));
  definition.Set(HuxerButtonStyle<ButtonVariant::Outlined>(theme));
  definition.Set(HuxerButtonStyle<ButtonVariant::Text>(theme));
  definition.Set(HuxerIconButtonStyle(theme));
  definition.Set(HuxerChipStyle(theme, c));
  definition.Set(HuxerSegmentedButtonStyle(theme, c));
  definition.Set(HuxerTabsStyle(theme, c));
  definition.Set(HuxerTreeViewStyle(theme, c));
  definition.Set(HuxerSelectStyle(theme, c));
  definition.Set(HuxerDatePickerStyle(theme, c));
  definition.Set(HuxerTimePickerStyle(theme, c));
  definition.Set(HuxerDividerStyle(c));
  definition.Set(HuxerTextFieldStyle(theme, c));
  definition.Set(HuxerComboBoxStyle(theme, c));
  definition.Set(HuxerCheckboxStyle(theme));
  definition.Set(HuxerRadioButtonStyle(theme));
  definition.Set(HuxerSwitchStyle(theme));
  definition.Set(HuxerProgressCircleStyle(theme, c));
  definition.Set(HuxerRefreshBoxStyle(theme, c));
  definition.Set(HuxerProgressBarStyle(theme, c));
  definition.Set(HuxerSliderStyle(theme, c));
  definition.Set(HuxerSpinBoxStyle(theme, c));
  definition.Set(HuxerBreadcrumbStyle(theme, c));
  definition.Set(HuxerScrollBarStyle(theme));
  definition.Set(HuxerToastStyle(theme, c));
  definition.Set(HuxerSnackBarStyle(theme, c));
  definition.Set(HuxerTooltipStyle(theme, c));
  definition.Set(HuxerDialogStyle(theme, c));
  definition.Set(HuxerBottomSheetStyle(theme, c));
  definition.Set(PopupStyle{.motion = HuxerPopupMotion(theme)});
  definition.Set(HuxerMenuStyle(theme, c));
  definition.Set(HuxerNavigationStyle(theme));
  definition.Set(HuxerTopAppBarStyle(theme, c));
  definition.Set(HuxerNavigationBarStyle(theme, c));
  definition.Set(HuxerNavigationPaneStyle(theme));
  definition.Set(HuxerDrawerStyle(theme, c));
  return definition;
}

constexpr float material_shadow_blur_per_elevation = 4.0F;

Indication MaterialIndication(Color color, const ThemeSpec& theme) {
  Color hover = color;
  color.alpha *= 0.12F;
  hover.alpha *= 0.08F;
  return {
      .hover = IndicationLayer{
          .fill = hover,
          .enter = InteractionTween(theme.motion.reduced_motion ? 0.0 : theme.motion.fast),
          .exit = InteractionTween(theme.motion.reduced_motion ? 0.0 : theme.motion.normal),
      },
      .ripple = RippleEffect{
          .color = color,
          .expansion = TweenSpec{
              .duration = theme.motion.reduced_motion ? 0.0 : theme.motion.slow,
              .easing = Easing::Linear,
          },
          .fade_out = TweenSpec{
              .duration = theme.motion.reduced_motion ? 0.0 : theme.motion.normal,
              .easing = Easing::Linear,
          },
      },
  };
}

Shadow MaterialShadow(Color color, float elevation) {
  return {color, {}, elevation * material_shadow_blur_per_elevation, 0.0F};
}

template <ButtonVariant Variant> ButtonStyleFor<Variant> MaterialButtonStyle(const ThemeSpec& theme) {
  Color disabled_background = theme.colors.on_surface;
  disabled_background.alpha *= 0.12F;
  Color disabled_label = theme.colors.on_surface;
  disabled_label.alpha *= 0.38F;
  ButtonStyleFor<Variant> style{
      .normal = {.corner_radii = CornerRadii{20.0F}},
      .disabled = {.foreground = disabled_label},
      .label_style = {
          Font::FromFamily(theme.typography.family, theme.typography.label_large).WithWeight(FontWeight::Medium),
          theme.colors.primary,
      },
      .padding = EdgeInsets::Symmetric(Variant == ButtonVariant::Text ? 12.0F : 24.0F, 8.0F),
      .minimum_width = 58.0F,
      .minimum_height = 40.0F,
  };
  if constexpr (Variant == ButtonVariant::Filled || Variant == ButtonVariant::Tonal) {
    constexpr bool tonal = Variant == ButtonVariant::Tonal;
    style.normal.background = tonal ? theme.colors.secondary_container : theme.colors.primary;
    style.label_style.foreground = tonal ? theme.colors.on_secondary_container : theme.colors.on_primary;
    style.disabled.background = disabled_background;
  } else if constexpr (Variant == ButtonVariant::Outlined) {
    style.normal.border = Border{theme.colors.outline};
    style.disabled.border = Border{disabled_background};
  }
  style.indication = MaterialIndication(style.label_style.foreground, theme);
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactSize(style);
  }
  return style;
}

IconButtonStyle MaterialIconButtonStyle(const ThemeSpec& theme) {
  Color disabled_foreground = theme.colors.on_surface;
  disabled_foreground.alpha *= 0.38F;
  IconButtonStyle style{
      .normal = {
          .foreground = theme.colors.on_surface_variant,
          .corner_radii = CornerRadii{24.0F},
      },
      .disabled = {.foreground = disabled_foreground},
      .icon_size = 24.0F,
      .minimum_interactive_size = 48.0F,
      .state_layer_size = 40.0F,
      .indication = MaterialIndication(theme.colors.on_surface_variant, theme),
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactSize(style);
  }
  return style;
}

ChipStyle MaterialChipStyle(const ThemeSpec& theme) {
  Color disabled_container = theme.colors.on_surface;
  disabled_container.alpha *= 0.12F;
  Color disabled_content = theme.colors.on_surface;
  disabled_content.alpha *= 0.38F;
  Color disabled_border = theme.colors.on_surface;
  disabled_border.alpha *= 0.12F;
  ChipStyle style{
      .normal = {
          .background = Color::Transparent(),
          .border = Border{theme.colors.outline, 1.0F},
          .corner_radii = CornerRadii{theme.shapes.small},
      },
      .selected = {
          .background = theme.colors.secondary_container,
          .foreground = theme.colors.on_secondary_container,
          .border = Border{Color::Transparent(), 0.0F},
      },
      .disabled = {
          .background = Color::Transparent(),
          .foreground = disabled_content,
          .border = Border{disabled_border, 1.0F},
      },
      .disabled_selected = {
          .background = disabled_container,
          .border = Border{Color::Transparent(), 0.0F},
      },
      .label_style = TextStyle{Font::FromFamily(theme.typography.family, theme.typography.label_large),
                               theme.colors.on_surface_variant},
      .padding = EdgeInsets::Symmetric(theme.spacing.medium, theme.spacing.extra_small),
      .icon_size = 18.0F,
      .icon_spacing = theme.spacing.small,
      .minimum_height = 32.0F,
      .indication = MaterialIndication(theme.colors.on_surface_variant, theme),
      .selected_indication = MaterialIndication(theme.colors.on_secondary_container, theme),
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactSize(style);
  }
  return style;
}

SegmentedButtonStyle MaterialSegmentedButtonStyle(const ThemeSpec& theme) {
  SegmentedButtonStyle style{
      .corner_radii = CornerRadii{20.0F},
      .background = Color::Transparent(),
      .selected_background = theme.colors.secondary_container,
      .label_style =
          TextStyle{Font::FromFamily(theme.typography.family, theme.typography.label_large), theme.colors.on_surface},
      .selected_label = theme.colors.on_secondary_container,
      .border = Border{theme.colors.outline, 1.0F},
      .selected_border = Border{theme.colors.outline, 1.0F},
      .padding = EdgeInsets::Symmetric(theme.spacing.medium, theme.spacing.small),
      .icon_size = 18.0F,
      .icon_spacing = theme.spacing.small,
      .minimum_segment_width = 48.0F,
      .minimum_height = 40.0F,
      .indication = MaterialIndication(theme.colors.on_surface, theme),
      .selected_indication = MaterialIndication(theme.colors.on_secondary_container, theme),
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactSize(style);
  }
  return style;
}

TabsStyle MaterialTabsStyle(const ThemeSpec& theme) {
  Color disabled_label = theme.colors.on_surface;
  disabled_label.alpha *= 0.38F;
  Color divider_color = theme.colors.outline;
  divider_color.alpha *= 0.4F;
  TabsStyle style{
      .background = theme.colors.surface,
      .label_style =
          TextStyle{
              Font::FromFamily(theme.typography.family, theme.typography.label_large).WithWeight(FontWeight::Medium),
              theme.colors.on_surface_variant,
          },
      .selected_label = theme.colors.primary,
      .disabled_label = disabled_label,
      .indicator = theme.colors.primary,
      .indicator_sizing = TabIndicatorSizing::Content,
      .indicator_min_width = 24.0F,
      .indicator_height = 3.0F,
      .indicator_corner_radius = 1.5F,
      .divider_color = divider_color,
      .divider_height = 1.0F,
      .item_padding = EdgeInsets::Symmetric(theme.spacing.medium, theme.spacing.small),
      .icon_size = 24.0F,
      .icon_spacing = theme.spacing.small,
      .minimum_item_width = 64.0F,
      .minimum_height = 48.0F,
      .expand_items = true,
      .indication = MaterialIndication(theme.colors.primary, theme),
      .indicator_motion = TweenSpec{.duration = theme.motion.reduced_motion ? 0.0 : theme.motion.normal},
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactSize(style);
  }
  return style;
}

SelectStyle MaterialSelectStyle(const ThemeSpec& theme) {
  Color active_item_background = theme.colors.primary;
  active_item_background.alpha *= 0.08F;
  Color selected_item_background = theme.colors.primary;
  selected_item_background.alpha *= 0.12F;
  SelectStyle style{
      .background = theme.colors.surface_container_highest,
      .foreground = theme.colors.on_surface,
      .border = Border{theme.colors.outline, 1.0F},
      .indicator = theme.colors.on_surface_variant,
      .popup_surface = {
          .background = theme.colors.surface_container,
          .corner_radii = CornerRadii{theme.shapes.small},
          .shadow = MaterialShadow(Color::Rgb(0, 0, 0, 0.24F), theme.elevation.medium),
      },
      .active_item_background = active_item_background,
      .selected_item_background = selected_item_background,
      .validation_error = theme.colors.error,
      .validation_text_style =
          TextStyle{Font::FromFamily(theme.typography.family, theme.typography.body_small), theme.colors.error},
      .trigger_padding = EdgeInsets::Symmetric(theme.spacing.medium, theme.spacing.small),
      .item_padding = EdgeInsets::Symmetric(theme.spacing.medium, theme.spacing.small),
      .popup_padding = {},
      .content_spacing = theme.spacing.small,
      .validation_spacing = theme.spacing.extra_small,
      .minimum_width = 120.0F,
      .minimum_height = 48.0F,
      .minimum_item_height = 40.0F,
      .maximum_popup_height = 320.0F,
      .indicator_size = 20.0F,
      .corner_radii = CornerRadii{theme.shapes.extra_small},
      .indication = MaterialIndication(theme.colors.on_surface, theme),
      .item_indication = MaterialIndication(theme.colors.on_surface, theme),
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactSize(style);
  }
  return style;
}

DatePickerStyle MaterialDatePickerStyle(const ThemeSpec& theme) {
  Color disabled = theme.colors.on_surface;
  disabled.alpha *= theme.interactions.disabled_opacity;
  Color hover = theme.colors.primary;
  hover.alpha *= 0.08F;
  return {
      .background = theme.colors.surface_container_high,
      .foreground = theme.colors.on_surface,
      .secondary_foreground = theme.colors.on_surface_variant,
      .disabled_foreground = disabled,
      .selected_background = theme.colors.primary,
      .selected_foreground = theme.colors.on_primary,
      .hover_background = hover,
      .border = std::nullopt,
      .validation_error = theme.colors.error,
      .title_style =
          TextStyle{
              Font::FromFamily(theme.typography.family, theme.typography.body_large).WithWeight(FontWeight::Medium),
              theme.colors.on_surface,
          },
      .weekday_style = TextStyle{Font::FromFamily(theme.typography.family, theme.typography.body_medium),
                                 theme.colors.on_surface_variant},
      .day_style =
          TextStyle{Font::FromFamily(theme.typography.family, theme.typography.body_medium), theme.colors.on_surface},
      .label_style =
          TextStyle{Font::FromFamily(theme.typography.family, theme.typography.body_medium), theme.colors.on_surface},
      .validation_text_style =
          TextStyle{Font::FromFamily(theme.typography.family, theme.typography.body_small), theme.colors.error},
      .padding = EdgeInsets::All(theme.spacing.small + theme.spacing.extra_small),
      .cell_size = 40.0F,
      .column_spacing = 4.0F,
      .row_spacing = 4.0F,
      .header_height = 48.0F,
      .corner_radii = CornerRadii{theme.shapes.extra_large},
      .selection_corner_radius = theme.shapes.full,
      .label_spacing = theme.spacing.small,
      .validation_spacing = theme.spacing.extra_small,
  };
}

TimePickerStyle MaterialTimePickerStyle(const ThemeSpec& theme) {
  Color disabled = theme.colors.on_surface;
  disabled.alpha *= theme.interactions.disabled_opacity;
  return {
      .background = theme.colors.surface_container_high,
      .dial_background = theme.colors.surface_container_highest,
      .foreground = theme.colors.on_surface,
      .disabled_foreground = disabled,
      .selected_background = theme.colors.primary,
      .selected_foreground = theme.colors.on_primary,
      .field_background = theme.colors.surface_container_highest,
      .selected_field_background = theme.colors.primary_container,
      .selected_field_foreground = theme.colors.on_primary_container,
      .selected_period_background = theme.colors.tertiary_container,
      .selected_period_foreground = theme.colors.on_tertiary_container,
      .period_border = Border{theme.colors.outline, 1.0F},
      .hand = theme.colors.primary,
      .border = std::nullopt,
      .validation_error = theme.colors.error,
      .header_style =
          TextStyle{
              Font::FromFamily(theme.typography.family, 56.0F),
              theme.colors.on_surface,
          },
      .period_style =
          TextStyle{
              Font::FromFamily(theme.typography.family, theme.typography.body_large).WithWeight(FontWeight::Medium),
              theme.colors.on_surface_variant,
          },
      .dial_style =
          TextStyle{Font::FromFamily(theme.typography.family, theme.typography.body_large), theme.colors.on_surface},
      .label_style =
          TextStyle{Font::FromFamily(theme.typography.family, theme.typography.body_medium), theme.colors.on_surface},
      .validation_text_style =
          TextStyle{Font::FromFamily(theme.typography.family, theme.typography.body_small), theme.colors.error},
      .padding = EdgeInsets::All(theme.spacing.large),
      .dial_size = 256.0F,
      .header_height = 80.0F,
      .field_width = 96.0F,
      .separator_width = 24.0F,
      .field_corner_radii = CornerRadii{theme.shapes.small},
      .period_width = 52.0F,
      .period_spacing = theme.spacing.small + theme.spacing.extra_small,
      .period_corner_radii = CornerRadii{theme.shapes.small},
      .content_spacing = theme.spacing.large,
      .selection_radius = 20.0F,
      .hand_width = 2.0F,
      .corner_radii = CornerRadii{theme.shapes.extra_large},
      .label_spacing = theme.spacing.small,
      .validation_spacing = theme.spacing.extra_small,
  };
}

DividerStyle MaterialDividerStyle(const ThemeSpec& theme) {
  Color color = theme.colors.outline;
  color.alpha *= 0.4F;
  return {
      .color = color,
      .thickness = 1.0F,
  };
}

TextFieldStyle MaterialTextFieldStyle(const ThemeSpec& theme) {
  Color disabled_content = theme.colors.on_surface;
  disabled_content.alpha *= 0.38F;
  Color disabled_indicator = theme.colors.on_surface;
  disabled_indicator.alpha *= 0.38F;
  Color disabled_outline = theme.colors.on_surface;
  disabled_outline.alpha *= 0.12F;
  Color disabled_container = theme.colors.on_surface;
  disabled_container.alpha *= 0.04F;
  TextFieldStyle style{
      .variant = TextFieldVariant::Filled,
      .label_placement = TextFieldLabelPlacement::Floating,
      .standard =
          {
              .background = Color::Transparent(),
              .border = theme.colors.on_surface_variant,
              .hovered_border = theme.colors.on_surface,
              .focused_border = theme.colors.primary,
              .disabled_border = disabled_indicator,
              .corner_radii = {},
              .minimum_height = 56.0F,
          },
      .filled =
          {
              .background = theme.colors.surface_container_highest,
              .disabled_background = disabled_container,
              .border = theme.colors.on_surface_variant,
              .hovered_border = theme.colors.on_surface,
              .focused_border = theme.colors.primary,
              .disabled_border = disabled_indicator,
              .corner_radii = CornerRadii::Top(theme.shapes.extra_small),
              .minimum_height = 56.0F,
          },
      .outlined =
          {
              .background = Color::Transparent(),
              .border = theme.colors.outline,
              .hovered_border = theme.colors.on_surface,
              .focused_border = theme.colors.primary,
              .disabled_border = disabled_outline,
              .corner_radii = CornerRadii{theme.shapes.extra_small},
              .minimum_height = 56.0F,
          },
      .text_style =
          TextStyle{Font::FromFamily(theme.typography.family, theme.typography.body_large), theme.colors.on_surface},
      .label_style = TextStyle{Font::FromFamily(theme.typography.family, theme.typography.body_large),
                               theme.colors.on_surface_variant},
      .floating_label_style = TextStyle{Font::FromFamily(theme.typography.family, theme.typography.body_small),
                                        theme.colors.on_surface_variant},
      .placeholder_style = TextStyle{Font::FromFamily(theme.typography.family, theme.typography.body_large),
                                     theme.colors.on_surface_variant},
      .disabled_text = disabled_content,
      .focused_label = theme.colors.primary,
      .disabled_label = disabled_content,
      .error_label = theme.colors.error,
      .disabled_placeholder = disabled_content,
      .disabled_supporting_text = disabled_content,
      .leading_icon = theme.colors.on_surface_variant,
      .focused_leading_icon = theme.colors.on_surface_variant,
      .disabled_leading_icon = disabled_content,
      .error_leading_icon = theme.colors.on_surface_variant,
      .trailing_icon = theme.colors.on_surface_variant,
      .focused_trailing_icon = theme.colors.on_surface_variant,
      .disabled_trailing_icon = disabled_content,
      .error_trailing_icon = theme.colors.error,
      .selection =
          Color{
              theme.colors.primary.red,
              theme.colors.primary.green,
              theme.colors.primary.blue,
              0.4F,
          },
      .caret = theme.colors.primary,
      .error_caret = theme.colors.error,
      .composition = theme.colors.primary,
      .caret_width = 2.0F,
      .border_width = 1.0F,
      .focused_border_width = 2.0F,
      .padding = EdgeInsets::All(theme.spacing.medium),
      .leading_icon_size = 24.0F,
      .trailing_icon_size = 24.0F,
      .icon_spacing = theme.spacing.small,
      .label_spacing = theme.spacing.extra_small,
      .label_cutout_padding = theme.spacing.extra_small,
      .label_animation_duration = theme.motion.reduced_motion ? 0.0 : theme.motion.normal,
      .caret_blink_interval = theme.motion.reduced_motion ? 0.0 : 0.5,
      .validation_error = theme.colors.error,
      .validation_border_width = 1.0F,
      .focused_validation_border_width = 2.0F,
      .validation_text_style =
          TextStyle{Font::FromFamily(theme.typography.family, theme.typography.body_small), theme.colors.error},
      .validation_spacing = theme.spacing.extra_small,
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactSize(style);
    style.label_spacing = 2.0F;
  }
  return style;
}

ComboBoxStyle MaterialComboBoxStyle(const ThemeSpec& theme) {
  Color active_item_background = theme.colors.primary;
  active_item_background.alpha *= 0.08F;
  ComboBoxStyle style{
      .popup_surface = {
          .background = theme.colors.surface_container,
          .corner_radii = CornerRadii{theme.shapes.small},
          .shadow = MaterialShadow(Color::Rgb(0, 0, 0, 0.24F), theme.elevation.medium),
      },
      .foreground = theme.colors.on_surface,
      .active_item_background = active_item_background,
      .item_padding = EdgeInsets::Symmetric(theme.spacing.medium, theme.spacing.small),
      .popup_padding = {},
      .minimum_item_height = 40.0F,
      .maximum_popup_height = 320.0F,
      .item_indication = MaterialIndication(theme.colors.on_surface, theme),
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactSize(style);
  }
  return style;
}

CheckboxStyle MaterialCheckboxStyle(const ThemeSpec& theme) {
  Color disabled = theme.colors.on_surface;
  disabled.alpha *= 0.38F;
  CheckboxStyle style{
      .size = 18.0F,
      .minimum_interactive_size = 48.0F,
      .state_layer_size = 40.0F,
      .checked_background = theme.colors.primary,
      .checkmark = theme.colors.on_primary,
      .unchecked_border = Border{theme.colors.on_surface_variant, 2.0F},
      .disabled_checked_background = disabled,
      .disabled_checkmark = theme.colors.surface,
      .disabled_unchecked_border = Border{disabled, 2.0F},
      .corner_radii = CornerRadii{2.0F},
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactToggleSize(style);
  }
  return style;
}

RadioButtonStyle MaterialRadioButtonStyle(const ThemeSpec& theme) {
  Color disabled = theme.colors.on_surface;
  disabled.alpha *= 0.38F;
  RadioButtonStyle style{
      .size = 20.0F,
      .minimum_interactive_size = 48.0F,
      .state_layer_size = 40.0F,
      .selected_color = theme.colors.primary,
      .unselected_color = theme.colors.on_surface_variant,
      .disabled_selected_color = disabled,
      .disabled_unselected_color = disabled,
      .border_width = 2.0F,
      .dot_radius = 5.0F,
      .animation_duration = theme.motion.reduced_motion ? 0.0 : theme.motion.fast,
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactToggleSize(style);
  }
  return style;
}

SwitchStyle MaterialSwitchStyle(const ThemeSpec& theme) {
  Color disabled_track = theme.colors.on_surface;
  disabled_track.alpha *= 0.12F;
  Color disabled_thumb = theme.colors.on_surface;
  disabled_thumb.alpha *= 0.38F;
  SwitchStyle style{
      .width = 52.0F,
      .height = 32.0F,
      .minimum_interactive_height = 48.0F,
      .state_layer_size = 40.0F,
      .unchecked_track = theme.colors.surface_container_highest,
      .checked_track = theme.colors.primary,
      .unchecked_track_border = theme.colors.outline,
      .checked_track_border = Color::Transparent(),
      .track_border_width = 2.0F,
      .corner_radius = 16.0F,
      .unchecked_thumb = theme.colors.outline,
      .checked_thumb = theme.colors.on_primary,
      .unchecked_thumb_radius = 8.0F,
      .checked_thumb_radius = 12.0F,
      .disabled_unchecked_track = disabled_track,
      .disabled_checked_track = disabled_track,
      .disabled_unchecked_track_border = disabled_track,
      .disabled_checked_track_border = Color::Transparent(),
      .disabled_unchecked_thumb = disabled_thumb,
      .disabled_checked_thumb = theme.colors.surface,
      .motion = TweenSpec{.duration = theme.motion.reduced_motion ? 0.0 : theme.motion.normal},
  };
  if (theme.control_density == ControlDensity::Compact) {
    style.width = 40.0F;
    style.height = 24.0F;
    style.minimum_interactive_height = 28.0F;
    style.state_layer_size = 28.0F;
    style.corner_radius = 12.0F;
    style.unchecked_thumb_radius = 6.0F;
    style.checked_thumb_radius = 9.0F;
  }
  return style;
}

ProgressCircleStyle MaterialProgressCircleStyle(const ThemeSpec& theme) {
  return {
      .size = 40.0F,
      .stroke_width = 4.0F,
      .track_color = theme.colors.secondary_container,
      .indeterminate_track_color = Color::Transparent(),
      .indicator_color = theme.colors.primary,
      .track_gap = 4.0F,
      .indeterminate_motion = ProgressCircleIndeterminateMotion::PulsingArc,
      .minimum_indeterminate_arc_fraction = 0.1F,
      .maximum_indeterminate_arc_fraction = 0.87F,
      .animation_duration = theme.motion.reduced_motion ? 0.0 : 6.0,
  };
}

RefreshBoxStyle MaterialRefreshBoxStyle(const ThemeSpec& theme) {
  ProgressCircleStyle indicator = MaterialProgressCircleStyle(theme);
  indicator.size = 24.0F;
  indicator.stroke_width = 3.0F;
  return {
      .indicator = std::move(indicator),
      .container_color = theme.colors.surface_container_high,
      .container_size = 40.0F,
      .pull_resistance = 0.45F,
      .maximum_pull_distance = 96.0F,
      .trigger_distance = 72.0F,
      .refresh_distance = 56.0F,
      .settle_motion = TweenSpec{
          .duration = theme.motion.reduced_motion ? 0.0 : theme.motion.normal,
          .easing = Easing::EaseOut,
      },
  };
}

ProgressBarStyle MaterialProgressBarStyle(const ThemeSpec& theme) {
  return {
      .width = 240.0F,
      .height = 4.0F,
      .track_color = theme.colors.secondary_container,
      .indicator = theme.colors.primary,
      .corner_radius = 2.0F,
      .track_gap = 4.0F,
      .stop_indicator_size = 4.0F,
      .indeterminate_motion = ProgressBarIndeterminateMotion::Segmented,
      .indeterminate_fraction = 0.35F,
      .animation_duration = theme.motion.reduced_motion ? 0.0 : 1.75,
  };
}

SliderStyle MaterialSliderStyle(const ThemeSpec& theme) {
  Color disabled_active = theme.colors.on_surface;
  disabled_active.alpha *= 0.38F;
  Color disabled_inactive = theme.colors.on_surface;
  disabled_inactive.alpha *= 0.12F;
  return {
      .width = 160.0F,
      .height = 48.0F,
      .track_height = 16.0F,
      .inactive_track = theme.colors.secondary_container,
      .active_track = theme.colors.primary,
      .thumb = theme.colors.primary,
      .stop_indicator = theme.colors.primary,
      .active_tick = theme.colors.secondary_container,
      .inactive_tick = theme.colors.primary,
      .disabled_inactive_track = disabled_inactive,
      .disabled_active_track = disabled_active,
      .disabled_thumb = disabled_active,
      .disabled_stop_indicator = disabled_active,
      .disabled_active_tick = disabled_inactive,
      .disabled_inactive_tick = disabled_active,
      .thumb_width = 4.0F,
      .thumb_height = 44.0F,
      .hovered_thumb_width = 4.0F,
      .hovered_thumb_height = 44.0F,
      .pressed_thumb_width = 2.0F,
      .pressed_thumb_height = 44.0F,
      .thumb_track_gap = 6.0F,
      .track_inside_corner_radius = 2.0F,
      .stop_indicator_size = 4.0F,
      .tick_size = 4.0F,
      .focus_ring = FocusRing{theme.colors.primary, 0.0F, 0.0F},
      .animation_duration = theme.motion.reduced_motion ? 0.0 : theme.motion.fast,
  };
}

SpinBoxStyle MaterialSpinBoxStyle(const ThemeSpec& theme) {
  Color disabled = theme.colors.on_surface;
  disabled.alpha *= 0.38F;
  Color hover_bg = theme.colors.on_surface;
  hover_bg.alpha *= 0.08F;
  Color press_bg = theme.colors.on_surface;
  press_bg.alpha *= 0.12F;
  Color divider = theme.colors.outline;
  divider.alpha *= 0.4F;
  SpinBoxStyle style{
      .variant = TextFieldVariant::Filled,
      .button_placement = SpinBoxButtonPlacement::Compact,
      .minimum_height = 44.0F,
      .padding = EdgeInsets::Symmetric(12.0F, 8.0F),
      .button_width = 28.0F,
      .split_button_width = 38.0F,
      .icon_size = 12.0F,
      .affix_spacing = 6.0F,
      .button_foreground = theme.colors.on_surface_variant,
      .hovered_button_foreground = theme.colors.on_surface,
      .pressed_button_foreground = theme.colors.primary,
      .disabled_button_foreground = disabled,
      .button_hover_background = hover_bg,
      .button_press_background = press_bg,
      .divider = divider,
      .affix_foreground = theme.colors.on_surface_variant,
      .disabled_affix_foreground = disabled,
      .repeat_delay = 0.4,
      .repeat_interval = 0.075,
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactSize(style);
  }
  return style;
}

BreadcrumbStyle MaterialBreadcrumbStyle(const ThemeSpec& theme) {
  Color disabled = theme.colors.on_surface;
  disabled.alpha *= 0.38F;
  Color hover_bg = theme.colors.primary;
  hover_bg.alpha *= 0.08F;
  Color press_bg = theme.colors.primary;
  press_bg.alpha *= 0.14F;
  Color separator = theme.colors.on_surface_variant;
  separator.alpha *= 0.55F;
  return {
      .item_text_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_medium),
          theme.colors.on_surface_variant,
      },
      .current_text_style = TextStyle{
          Font::FromFamily(theme.typography.family, theme.typography.body_medium).WithWeight(FontWeight::Medium),
          theme.colors.on_surface,
      },
      .hovered_foreground = theme.colors.on_surface,
      .disabled_foreground = disabled,
      .hover_background = hover_bg,
      .press_background = press_bg,
      .separator_color = separator,
      .minimum_item_height = 32.0F,
      .item_padding = EdgeInsets::Symmetric(10.0F, 6.0F),
      .icon_spacing = 6.0F,
      .icon_size = 14.0F,
      .separator_size = 12.0F,
      .item_spacing = 2.0F,
      .maximum_item_width = 220.0F,
      .item_corner_radii = CornerRadii{theme.shapes.small},
      .indication = MaterialIndication(theme.colors.primary, theme),
  };
}

ScrollBarStyle MaterialScrollBarStyle(const ThemeSpec& theme) {
  Color thumb = theme.colors.on_surface;
  thumb.alpha *= 0.38F;
  return {
      .thickness = 4.0F,
      .minimum_thumb_extent = 24.0F,
      .margin = 2.0F,
      .corner_radius = 2.0F,
      .fade_in_duration = theme.motion.reduced_motion ? 0.0F : static_cast<float>(theme.motion.fast),
      .fade_out_delay = 0.4F,
      .fade_out_duration = theme.motion.reduced_motion ? 0.0F : 0.25F,
      .track_color = Color::Transparent(),
      .thumb_color = thumb,
  };
}

std::optional<PresentationMotion> MaterialMessageMotion(const ThemeSpec& theme) {
  if (theme.motion.reduced_motion) return std::nullopt;
  return PresentationMotion{
      .enter = PresentationEffect{TweenSpec{theme.motion.normal}}.Opacity(0.0F).Offset({0.0F, 12.0F}),
      .exit = PresentationEffect{TweenSpec{theme.motion.fast}}.Opacity(0.0F).Offset({0.0F, 12.0F}),
  };
}

ToastStyle MaterialToastStyle(const ThemeSpec& theme) {
  return {
      .surface = {
          .background = theme.colors.inverse_surface,
          .corner_radii = CornerRadii{theme.shapes.extra_small},
          .shadow = MaterialShadow(Color::Rgb(0, 0, 0, 0.18F), theme.elevation.medium),
      },
      .text_style = TextStyle{Font::FromFamily(theme.typography.family, theme.typography.body_medium),
                              theme.colors.inverse_on_surface},
      .padding = EdgeInsets::Symmetric(theme.spacing.medium, 14.0F),
      .minimum_height = 48.0F,
      .maximum_width = 600.0F,
      .viewport_padding = EdgeInsets{16.0F, 16.0F, 24.0F, 16.0F},
      .placement = VerticalPlacement::Bottom,
      .motion = MaterialMessageMotion(theme),
  };
}

SnackBarStyle MaterialSnackBarStyle(const ThemeSpec& theme) {
  return {
      .surface = {
          .background = theme.colors.inverse_surface,
          .corner_radii = CornerRadii{theme.shapes.extra_small},
          .shadow = MaterialShadow(Color::Rgb(0, 0, 0, 0.18F), theme.elevation.medium),
      },
      .message_style = TextStyle{Font::FromFamily(theme.typography.family, theme.typography.body_medium),
                                 theme.colors.inverse_on_surface},
      .action_text_style =
          TextStyle{Font::FromFamily(theme.typography.family, theme.typography.label_large), theme.colors.primary},
      .action_background = Color::Transparent(),
      .action_padding = EdgeInsets::Symmetric(12.0F, 8.0F),
      .action_minimum_height = 40.0F,
      .action_corner_radii = CornerRadii{theme.shapes.full},
      .action_indication = MaterialIndication(theme.colors.primary, theme),
      .padding = EdgeInsets::Symmetric(16.0F, 8.0F),
      .content_spacing = 8.0F,
      .minimum_height = 48.0F,
      .maximum_width = 600.0F,
      .viewport_padding = EdgeInsets{16.0F, 16.0F, 24.0F, 16.0F},
      .motion = MaterialMessageMotion(theme),
  };
}

TooltipStyle MaterialTooltipStyle(const ThemeSpec& theme) {
  return {
      .surface = {
          .background = theme.colors.inverse_surface,
          .corner_radii = CornerRadii{theme.shapes.extra_small},
          .shadow = Shadow{},
      },
      .text_style = TextStyle{Font::FromFamily(theme.typography.family, theme.typography.body_small),
                              theme.colors.inverse_on_surface},
      .padding = EdgeInsets::Symmetric(8.0F, 4.0F),
      .minimum_height = 24.0F,
      .maximum_width = 200.0F,
      .placement = AnchorPlacement{AnchorSide::Above, AnchorAlignment::Center},
      .gap = 4.0F,
      .viewport_margin = 8.0F,
      .hover_delay = 0.5,
      .exit_delay = 0.1,
      .long_press_delay = 0.5,
      .touch_show_duration = 1.5,
  };
}

DialogStyle MaterialDialogStyle(const ThemeSpec& theme) {
  return {
      .scrim = theme.colors.scrim,
      .surface = {
          .background = theme.colors.surface_container_high,
          .corner_radii = CornerRadii{theme.shapes.extra_large},
          .shadow = MaterialShadow(Color::Rgb(0, 0, 0, 0.16F), theme.elevation.medium),
      },
      .title_style = TextStyle{Font::FromFamily(theme.typography.family, theme.typography.headline_small),
                               theme.colors.on_surface},
      .message_style = TextStyle{Font::FromFamily(theme.typography.family, theme.typography.body_medium),
                                 theme.colors.on_surface_variant},
      .positive_action_style =
          TextStyle{
              Font::FromFamily(theme.typography.family, theme.typography.label_large).WithWeight(FontWeight::Medium),
              theme.colors.primary},
      .negative_action_style =
          TextStyle{
              Font::FromFamily(theme.typography.family, theme.typography.label_large).WithWeight(FontWeight::Medium),
              theme.colors.primary},
      .positive_action_background = Color::Transparent(),
      .negative_action_background = Color::Transparent(),
      .positive_action_indication = MaterialIndication(theme.colors.primary, theme),
      .negative_action_indication = MaterialIndication(theme.colors.primary, theme),
      .action_separator_color = Color::Transparent(),
      .content_padding = EdgeInsets::All(theme.spacing.large),
      .action_padding = EdgeInsets::Symmetric(theme.spacing.small + theme.spacing.extra_small, theme.spacing.small),
      .content_spacing = theme.spacing.medium,
      .action_spacing = theme.spacing.small,
      .action_separator_thickness = 0.0F,
      .action_corner_radii = CornerRadii{20.0F},
      .minimum_action_height = 40.0F,
      .minimum_width = 280.0F,
      .maximum_width = 560.0F,
      .viewport_margin = theme.spacing.large,
      .placement = VerticalPlacement::Center,
      .content_alignment = HorizontalAlignment::Start,
      .action_layout = Axis::Horizontal,
      .action_alignment = HorizontalAlignment::End,
      .motion = theme.motion.reduced_motion
          ? std::nullopt
          : std::optional{PresentationMotion{
                .enter = PresentationEffect{TweenSpec{theme.motion.normal}}.Opacity(0.0F).Scale(0.94F),
                .exit = PresentationEffect{TweenSpec{theme.motion.fast}}.Opacity(0.0F).Scale(0.94F),
            }},
  };
}

BottomSheetStyle MaterialBottomSheetStyle(const ThemeSpec& theme) {
  return {
      .scrim = theme.colors.scrim,
      .surface = {
          .background = theme.colors.surface_container_low,
          .corner_radii = CornerRadii::Top(theme.shapes.extra_large),
          .shadow = MaterialShadow(Color::Rgb(0, 0, 0, 0.16F), theme.elevation.low),
      },
      .drag_handle = theme.colors.on_surface_variant,
      .drag_handle_size = {32.0F, 4.0F},
      .drag_handle_padding =
          EdgeInsets{theme.spacing.medium, 0.0F, theme.spacing.small + theme.spacing.extra_small, 0.0F},
      .maximum_width = 640.0F,
      .enter = ThemeTiming(theme.motion, TweenSpec{theme.motion.slow}),
      .exit = ThemeTiming(theme.motion, TweenSpec{theme.motion.normal}),
  };
}

PopupStyle MaterialPopupStyle(const ThemeSpec& theme) {
  if (theme.motion.reduced_motion) return {};
  const auto effect = PresentationEffect{TweenSpec{theme.motion.fast}}.Opacity(0.0F).Scale(0.96F);
  return {.motion = PresentationMotion{.enter = effect, .exit = effect}};
}

MenuStyle MaterialMenuStyle(const ThemeSpec& theme) {
  const float horizontal_padding = theme.spacing.small + theme.spacing.extra_small;
  Color separator = theme.colors.on_surface;
  separator.alpha *= 0.12F;
  Color shortcut_foreground = theme.colors.on_surface_variant;
  shortcut_foreground.alpha *= 0.68F;
  MenuStyle style{
      .surface = {
          .background = theme.colors.surface_container,
          .corner_radii = CornerRadii{theme.shapes.extra_small},
          .shadow = MaterialShadow(Color::Rgb(0, 0, 0, 0.18F), theme.elevation.medium),
      },
      .foreground = theme.colors.on_surface,
      .shortcut_foreground = shortcut_foreground,
      .icon_tint = theme.colors.on_surface_variant,
      .item_indication = MaterialIndication(theme.colors.on_surface, theme),
      .separator_color = separator,
      .separator_mode = MenuSeparatorMode::None,
      .separator_thickness = 1.0F,
      .separator_padding = {},
      .content_padding = {},
      .item_padding = EdgeInsets::Symmetric(horizontal_padding, theme.spacing.small),
      .item_content_spacing = theme.spacing.small,
      .shortcut_spacing = theme.spacing.large,
      .icon_size = 24.0F,
      .minimum_width = 112.0F,
      .minimum_item_height = 48.0F,
      .motion = MaterialPopupStyle(theme).motion,
  };
  if (theme.control_density == ControlDensity::Compact) {
    ApplyCompactSize(style);
  }
  return style;
}

NavigationStyle MaterialNavigationStyle(const ThemeSpec& theme) {
  const Transition enter{
      SlideTransition{.outgoing_offset = {-0.2F, 0.0F}}, TweenSpec{.duration = theme.motion.slow},
  };
  return {
      .motion = PageTransition{enter, enter.Reversed(TweenSpec{.duration = theme.motion.normal}), enter},
  };
}

TopAppBarStyle MaterialTopAppBarStyle(const ThemeSpec& theme) {
  return {
      .surface = {.background = theme.colors.surface},
      .title_style =
          TextStyle{Font::FromFamily(theme.typography.family, theme.typography.title_large), theme.colors.on_surface},
      .height = 64.0F,
      .horizontal_padding = 4.0F,
      .title_inset = 16.0F,
      .title_spacing = 4.0F,
      .action_spacing = 0.0F,
  };
}

NavigationBarStyle MaterialNavigationBarStyle(const ThemeSpec& theme) {
  Color disabled = theme.colors.on_surface;
  disabled.alpha *= theme.interactions.disabled_opacity;
  return {
      .surface = {.background = theme.colors.surface_container},
      .label_style = TextStyle{Font::FromFamily(theme.typography.family, theme.typography.body_small),
                               theme.colors.on_surface_variant},
      .selected_content = theme.colors.on_secondary_container,
      .disabled_content = disabled,
      .indicator = theme.colors.secondary_container,
      .indicator_size = {64.0F, 32.0F},
      .indicator_corner_radius = theme.shapes.full,
      .item_padding = EdgeInsets::Symmetric(0.0F, theme.spacing.small),
      .icon_size = 24.0F,
      .icon_spacing = theme.spacing.extra_small,
      .minimum_item_width = 64.0F,
      .height = 80.0F,
      .indication = MaterialIndication(theme.colors.on_secondary_container, theme),
      .selection_animation = TweenSpec{.duration = theme.motion.normal},
  };
}

NavigationPaneStyle MaterialNavigationPaneStyle(const ThemeSpec& theme) {
  Color disabled = theme.colors.on_surface;
  disabled.alpha *= theme.interactions.disabled_opacity;
  return {
      .surface = {.background = theme.colors.surface_container_low},
      .label_style = TextStyle{Font::FromFamily(theme.typography.family, theme.typography.label_large),
                               theme.colors.on_surface_variant},
      .selected_content = theme.colors.on_secondary_container,
      .disabled_content = disabled,
      .indicator = theme.colors.secondary_container,
      .compact_indicator_size = {56.0F, 32.0F},
      .indicator_corner_radius = theme.shapes.full,
      .item_margin = EdgeInsets::Symmetric(theme.spacing.small + theme.spacing.extra_small, 0.0F),
      .item_padding = EdgeInsets::Symmetric(theme.spacing.medium, 0.0F),
      .compact_width = 80.0F,
      .expanded_min_width = 256.0F,
      .item_height = 56.0F,
      .icon_size = 24.0F,
      .icon_spacing = theme.spacing.medium,
      .indication = MaterialIndication(theme.colors.on_secondary_container, theme),
      .selection_animation = TweenSpec{.duration = theme.motion.normal},
  };
}

DrawerStyle MaterialDrawerStyle(const ThemeSpec& theme) {
  return {
      .surface = {
          .background = theme.colors.surface_container_low,
          .shadow = MaterialShadow(Color::Rgb(0, 0, 0, 0.18F), theme.elevation.medium),
      },
      .scrim = theme.colors.scrim,
      .preferred_width = 360.0F,
      .minimum_width = 240.0F,
      .minimum_content_width = 360.0F,
      .modal_content_reveal = 56.0F,
      .edge_drag_width = 24.0F,
      .corner_radius = theme.shapes.extra_large,
      .motion = theme.motion.reduced_motion ? std::optional<DrawerMotion>{std::nullopt}
                                            : std::optional<DrawerMotion>{DrawerMotion{
                                                  .open = TweenSpec{.duration = theme.motion.slow},
                                                  .close = TweenSpec{.duration = theme.motion.normal},
                                              }},
  };
}

ThemeDefinition MaterialDefinition(ThemeSpec theme) {
  ThemeDefinition definition{theme};
  definition.Set(
      SystemBarsAppearance{
          .status_bar_background = theme.colors.surface,
          .navigation_bar_background = theme.colors.surface_container,
      }
  );
  definition.Set(MaterialButtonStyle<ButtonVariant::Filled>(theme));
  definition.Set(MaterialButtonStyle<ButtonVariant::Tonal>(theme));
  definition.Set(MaterialButtonStyle<ButtonVariant::Outlined>(theme));
  definition.Set(MaterialButtonStyle<ButtonVariant::Text>(theme));
  definition.Set(MaterialIconButtonStyle(theme));
  definition.Set(MaterialChipStyle(theme));
  definition.Set(MaterialSegmentedButtonStyle(theme));
  definition.Set(MaterialTabsStyle(theme));
  auto tree = detail::DefaultTreeViewStyle(theme);
  tree.item_corner_radii = {};
  definition.Set(std::move(tree));
  definition.Set(MaterialSelectStyle(theme));
  definition.Set(MaterialDatePickerStyle(theme));
  definition.Set(MaterialTimePickerStyle(theme));
  definition.Set(MaterialDividerStyle(theme));
  definition.Set(MaterialTextFieldStyle(theme));
  definition.Set(MaterialComboBoxStyle(theme));
  definition.Set(MaterialCheckboxStyle(theme));
  definition.Set(MaterialRadioButtonStyle(theme));
  definition.Set(MaterialSwitchStyle(theme));
  definition.Set(MaterialProgressCircleStyle(theme));
  definition.Set(MaterialRefreshBoxStyle(theme));
  definition.Set(MaterialProgressBarStyle(theme));
  definition.Set(MaterialSliderStyle(theme));
  definition.Set(MaterialSpinBoxStyle(theme));
  definition.Set(MaterialBreadcrumbStyle(theme));
  definition.Set(MaterialScrollBarStyle(theme));
  definition.Set(MaterialToastStyle(theme));
  definition.Set(MaterialSnackBarStyle(theme));
  definition.Set(MaterialTooltipStyle(theme));
  definition.Set(MaterialDialogStyle(theme));
  definition.Set(MaterialBottomSheetStyle(theme));
  definition.Set(MaterialPopupStyle(theme));
  definition.Set(MaterialMenuStyle(theme));
  definition.Set(MaterialNavigationStyle(theme));
  definition.Set(MaterialTopAppBarStyle(theme));
  definition.Set(MaterialNavigationBarStyle(theme));
  definition.Set(MaterialNavigationPaneStyle(theme));
  definition.Set(MaterialDrawerStyle(theme));
  return definition;
}

View MakeThemeView(ThemeDefinition definition, View content) {
  Environment environment;
  detail::ApplyThemeDefinition(environment, definition);
  return ProvideEnvironment(std::move(environment), std::move(content));
}

} // namespace

ThemeSpec ThemeSpec::Default() {
  return HuxerLightThemeSpec();
}

namespace detail {

void ApplyThemeDefinition(Environment& environment, const ThemeDefinition& definition) {
  MergeEnvironment(environment, definition.overrides_);
}

const ThemeSpec& ResolveThemeSpec(std::shared_ptr<const Environment> environment) {
  if (const std::any* value = FindEnvironmentValue(std::move(environment), typeid(ThemeSpec))) {
    if (const auto* theme = std::any_cast<ThemeSpec>(value)) {
      return *theme;
    }
    throw std::logic_error("HuxerUI theme environment value has an invalid type");
  }
  static const ThemeSpec default_theme = ThemeSpec::Default();
  return default_theme;
}

const std::any* FindThemeStyleValue(std::shared_ptr<const Environment> environment, std::type_index key) {
  for (auto current = std::move(environment); current != nullptr; current = EnvironmentParent(*current)) {
    if (const std::any* value = FindLocalEnvironmentValue(*current, key)) {
      return value;
    }
    if (FindLocalEnvironmentValue(*current, typeid(ThemeSpec))) {
      return nullptr;
    }
  }
  return nullptr;
}

TextStyle DefaultTextStyle(const ThemeSpec& theme, TextRole role) {
  float font_size = theme.typography.body_medium;
  FontWeight weight = FontWeight::Regular;
  if (role == TextRole::Label) {
    font_size = theme.typography.label_large;
    weight = theme.typography.label_weight;
  } else if (role == TextRole::Title) {
    font_size = theme.typography.title_large;
    weight = theme.typography.title_weight;
  }
  return {
      Font::FromFamily(theme.typography.family, font_size).WithWeight(weight),
      theme.colors.on_surface,
  };
}

template <ButtonVariant Variant> ButtonStyleFor<Variant> DefaultButtonStyle(const ThemeSpec& theme) {
  return HuxerButtonStyle<Variant>(theme);
}

template ButtonStyle DefaultButtonStyle<ButtonVariant::Filled>(const ThemeSpec&);
template TonalButtonStyle DefaultButtonStyle<ButtonVariant::Tonal>(const ThemeSpec&);
template OutlinedButtonStyle DefaultButtonStyle<ButtonVariant::Outlined>(const ThemeSpec&);
template TextButtonStyle DefaultButtonStyle<ButtonVariant::Text>(const ThemeSpec&);

IconButtonStyle DefaultIconButtonStyle(const ThemeSpec& theme) {
  return HuxerIconButtonStyle(theme);
}

ChipStyle DefaultChipStyle(const ThemeSpec& theme) {
  return HuxerChipStyle(theme, ResolveHuxerTokens(theme));
}

SegmentedButtonStyle DefaultSegmentedButtonStyle(const ThemeSpec& theme) {
  return HuxerSegmentedButtonStyle(theme, ResolveHuxerTokens(theme));
}

TabsStyle DefaultTabsStyle(const ThemeSpec& theme) {
  return HuxerTabsStyle(theme, ResolveHuxerTokens(theme));
}

TreeViewStyle DefaultTreeViewStyle(const ThemeSpec& theme) {
  return HuxerTreeViewStyle(theme, ResolveHuxerTokens(theme));
}

SelectStyle DefaultSelectStyle(const ThemeSpec& theme) {
  return HuxerSelectStyle(theme, ResolveHuxerTokens(theme));
}

DatePickerStyle DefaultDatePickerStyle(const ThemeSpec& theme) {
  return HuxerDatePickerStyle(theme, ResolveHuxerTokens(theme));
}

TimePickerStyle DefaultTimePickerStyle(const ThemeSpec& theme) {
  return HuxerTimePickerStyle(theme, ResolveHuxerTokens(theme));
}

DividerStyle DefaultDividerStyle(const ThemeSpec& theme) {
  return HuxerDividerStyle(ResolveHuxerTokens(theme));
}

TextFieldStyle DefaultTextFieldStyle(const ThemeSpec& theme) {
  return HuxerTextFieldStyle(theme, ResolveHuxerTokens(theme));
}

ComboBoxStyle DefaultComboBoxStyle(const ThemeSpec& theme) {
  return HuxerComboBoxStyle(theme, ResolveHuxerTokens(theme));
}

CheckboxStyle DefaultCheckboxStyle(const ThemeSpec& theme) {
  return HuxerCheckboxStyle(theme);
}

RadioButtonStyle DefaultRadioButtonStyle(const ThemeSpec& theme) {
  return HuxerRadioButtonStyle(theme);
}

SwitchStyle DefaultSwitchStyle(const ThemeSpec& theme) {
  return HuxerSwitchStyle(theme);
}

ProgressCircleStyle DefaultProgressCircleStyle(const ThemeSpec& theme) {
  return HuxerProgressCircleStyle(theme, ResolveHuxerTokens(theme));
}

RefreshBoxStyle DefaultRefreshBoxStyle(const ThemeSpec& theme) {
  return HuxerRefreshBoxStyle(theme, ResolveHuxerTokens(theme));
}

ProgressBarStyle DefaultProgressBarStyle(const ThemeSpec& theme) {
  return HuxerProgressBarStyle(theme, ResolveHuxerTokens(theme));
}

SliderStyle DefaultSliderStyle(const ThemeSpec& theme) {
  return HuxerSliderStyle(theme, ResolveHuxerTokens(theme));
}

SpinBoxStyle DefaultSpinBoxStyle(const ThemeSpec& theme) {
  return HuxerSpinBoxStyle(theme, ResolveHuxerTokens(theme));
}

BreadcrumbStyle DefaultBreadcrumbStyle(const ThemeSpec& theme) {
  return HuxerBreadcrumbStyle(theme, ResolveHuxerTokens(theme));
}

ScrollBarStyle DefaultScrollBarStyle(const ThemeSpec& theme) {
  return HuxerScrollBarStyle(theme);
}

} // namespace detail

TextStyle TextStyle::Default() {
  return detail::DefaultTextStyle(ThemeSpec::Default());
}

IconButtonStyle IconButtonStyle::Default() {
  return detail::DefaultIconButtonStyle(ThemeSpec::Default());
}

ChipStyle ChipStyle::Default() {
  return detail::DefaultChipStyle(ThemeSpec::Default());
}

SegmentedButtonStyle SegmentedButtonStyle::Default() {
  return detail::DefaultSegmentedButtonStyle(ThemeSpec::Default());
}

TabsStyle TabsStyle::Default() {
  return detail::DefaultTabsStyle(ThemeSpec::Default());
}

TreeViewStyle TreeViewStyle::Default() {
  return detail::DefaultTreeViewStyle(ThemeSpec::Default());
}

SelectStyle SelectStyle::Default() {
  return detail::DefaultSelectStyle(ThemeSpec::Default());
}

DatePickerStyle DatePickerStyle::Default() {
  return detail::DefaultDatePickerStyle(ThemeSpec::Default());
}

TimePickerStyle TimePickerStyle::Default() {
  return detail::DefaultTimePickerStyle(ThemeSpec::Default());
}

DividerStyle DividerStyle::Default() {
  return detail::DefaultDividerStyle(ThemeSpec::Default());
}

TextFieldStyle TextFieldStyle::Default() {
  return detail::DefaultTextFieldStyle(ThemeSpec::Default());
}

ComboBoxStyle ComboBoxStyle::Default() {
  return detail::DefaultComboBoxStyle(ThemeSpec::Default());
}

CheckboxStyle CheckboxStyle::Default() {
  return detail::DefaultCheckboxStyle(ThemeSpec::Default());
}

RadioButtonStyle RadioButtonStyle::Default() {
  return detail::DefaultRadioButtonStyle(ThemeSpec::Default());
}

SwitchStyle SwitchStyle::Default() {
  return detail::DefaultSwitchStyle(ThemeSpec::Default());
}

ProgressCircleStyle ProgressCircleStyle::Default() {
  return detail::DefaultProgressCircleStyle(ThemeSpec::Default());
}

RefreshBoxStyle RefreshBoxStyle::Default() {
  return detail::DefaultRefreshBoxStyle(ThemeSpec::Default());
}

ProgressBarStyle ProgressBarStyle::Default() {
  return detail::DefaultProgressBarStyle(ThemeSpec::Default());
}

SliderStyle SliderStyle::Default() {
  return detail::DefaultSliderStyle(ThemeSpec::Default());
}

SpinBoxStyle SpinBoxStyle::Default() {
  return detail::DefaultSpinBoxStyle(ThemeSpec::Default());
}

BreadcrumbStyle BreadcrumbStyle::Default() {
  return detail::DefaultBreadcrumbStyle(ThemeSpec::Default());
}

ScrollBarStyle ScrollBarStyle::Default() {
  return detail::DefaultScrollBarStyle(ThemeSpec::Default());
}

ToastStyle ToastStyle::Default() {
  const ThemeSpec theme = HuxerLightThemeSpec();
  return HuxerToastStyle(theme, ResolveHuxerTokens(theme));
}

SnackBarStyle SnackBarStyle::Default() {
  const ThemeSpec theme = HuxerLightThemeSpec();
  return HuxerSnackBarStyle(theme, ResolveHuxerTokens(theme));
}

TooltipStyle TooltipStyle::Default() {
  const ThemeSpec theme = HuxerLightThemeSpec();
  return HuxerTooltipStyle(theme, ResolveHuxerTokens(theme));
}

DialogStyle DialogStyle::Default() {
  const ThemeSpec theme = HuxerLightThemeSpec();
  return HuxerDialogStyle(theme, ResolveHuxerTokens(theme));
}

BottomSheetStyle BottomSheetStyle::Default() {
  const ThemeSpec theme = HuxerLightThemeSpec();
  return HuxerBottomSheetStyle(theme, ResolveHuxerTokens(theme));
}

PopupStyle PopupStyle::Default() {
  return {.motion = HuxerPopupMotion(HuxerLightThemeSpec())};
}

MenuStyle MenuStyle::Default() {
  const ThemeSpec theme = HuxerLightThemeSpec();
  return HuxerMenuStyle(theme, ResolveHuxerTokens(theme));
}

NavigationStyle NavigationStyle::Default() {
  return HuxerNavigationStyle(ThemeSpec::Default());
}

TopAppBarStyle TopAppBarStyle::Default() {
  const ThemeSpec theme = HuxerLightThemeSpec();
  return HuxerTopAppBarStyle(theme, ResolveHuxerTokens(theme));
}

NavigationBarStyle NavigationBarStyle::Default() {
  const ThemeSpec theme = HuxerLightThemeSpec();
  return HuxerNavigationBarStyle(theme, ResolveHuxerTokens(theme));
}

NavigationPaneStyle NavigationPaneStyle::Default() {
  return HuxerNavigationPaneStyle(HuxerLightThemeSpec());
}

DrawerStyle DrawerStyle::Default() {
  const ThemeSpec theme = HuxerLightThemeSpec();
  return HuxerDrawerStyle(theme, ResolveHuxerTokens(theme));
}

Theme::Theme(ThemeDefinition definition, View content)
    : detail::TypedView<Theme>(MakeThemeView(std::move(definition), std::move(content))) {}

HuxerTheme::HuxerTheme(View content)
    : detail::TypedView<HuxerTheme>(MakeThemeView(HuxerThemeDefinition(), std::move(content))) {}

HuxerTheme::HuxerTheme(ThemeSpec theme, View content)
    : detail::TypedView<HuxerTheme>(MakeThemeView(HuxerThemeDefinition(std::move(theme)), std::move(content))) {}

HuxerDarkTheme::HuxerDarkTheme(View content)
    : detail::TypedView<HuxerDarkTheme>(MakeThemeView(HuxerDarkThemeDefinition(), std::move(content))) {}

MaterialTheme::MaterialTheme(View content)
    : detail::TypedView<MaterialTheme>(MakeThemeView(MaterialThemeDefinition(), std::move(content))) {}

MaterialTheme::MaterialTheme(ThemeSpec theme, View content)
    : detail::TypedView<MaterialTheme>(MakeThemeView(MaterialThemeDefinition(std::move(theme)), std::move(content))) {}

MaterialDarkTheme::MaterialDarkTheme(View content)
    : detail::TypedView<MaterialDarkTheme>(MakeThemeView(MaterialDarkThemeDefinition(), std::move(content))) {}

ThemeSpec HuxerLightThemeSpec() {
  ThemeSpec theme;
  theme.brightness = ThemeBrightness::Light;
  theme.colors = {
      .primary = Color::Rgb(23, 99, 235),
      .on_primary = Color::White(),
      .primary_container = Color::Rgb(228, 239, 255),
      .on_primary_container = Color::Rgb(17, 89, 201),
      .secondary = Color::Rgb(86, 101, 124),
      .on_secondary = Color::White(),
      .secondary_container = Color::Rgb(237, 241, 247),
      .on_secondary_container = Color::Rgb(23, 32, 51),
      .tertiary_container = Color::Rgb(236, 253, 245),
      .on_tertiary_container = Color::Rgb(4, 120, 87),
      .background = Color::Rgb(245, 247, 251),
      .surface = Color::White(),
      .surface_container_low = Color::Rgb(249, 251, 254),
      .surface_container = Color::Rgb(237, 241, 247),
      .surface_container_high = Color::Rgb(228, 234, 243),
      .surface_container_highest = Color::Rgb(217, 225, 237),
      .on_surface = Color::Rgb(23, 32, 51),
      .on_surface_variant = Color::Rgb(86, 101, 124),
      .outline = Color::Rgb(30, 57, 86, 0.19F),
      .inverse_surface = Color::Rgb(27, 33, 45),
      .inverse_on_surface = Color::White(),
      .scrim = Color::Rgb(0, 0, 0, 0.28F),
      .error = Color::Rgb(220, 38, 38),
  };
  theme.typography = {
      .body_large = 15.0F,
      .body_medium = 13.5F,
      .body_small = 12.0F,
      .label_large = 13.5F,
      .title_large = 17.0F,
      .headline_small = 24.0F,
      .title_weight = FontWeight::SemiBold,
      .label_weight = FontWeight::Medium,
  };
  theme.shapes = {
      .extra_small = 6.0F,
      .small = 8.0F,
      .medium = 10.0F,
      .large = 14.0F,
      .extra_large = 18.0F,
      .full = 10000.0F,
  };
  theme.spacing = {
      .extra_small = 4.0F,
      .small = 8.0F,
      .medium = 16.0F,
      .large = 24.0F,
      .extra_large = 32.0F,
  };
  theme.elevation = {
      .low = 2.0F,
      .medium = 12.0F,
      .high = 24.0F,
  };
  theme.motion = {
      .fast = 0.12,
      .normal = 0.22,
      .slow = 0.34,
  };
  theme.interactions = {
      .indication = HuxerIndication(Color::Black(), theme, 0.075F, 0.14F),
      .focus_ring = FocusRing{theme.colors.primary, 2.0F, 2.0F},
      .disabled_opacity = 0.42F,
  };
  return theme;
}

ThemeSpec HuxerDarkThemeSpec() {
  ThemeSpec theme;
  theme.brightness = ThemeBrightness::Dark;
  theme.colors = {
      .primary = Color::Rgb(50, 111, 220),
      .on_primary = Color::White(),
      .primary_container = Color::Rgb(24, 51, 96),
      .on_primary_container = Color::Rgb(145, 186, 255),
      .secondary = Color::Rgb(168, 182, 201),
      .on_secondary = Color::Rgb(16, 20, 29),
      .secondary_container = Color::Rgb(40, 47, 62),
      .on_secondary_container = Color::Rgb(241, 244, 253),
      .tertiary_container = Color::Rgb(6, 58, 45),
      .on_tertiary_container = Color::Rgb(110, 231, 183),
      .background = Color::Rgb(16, 20, 29),
      .surface = Color::Rgb(27, 33, 45),
      .surface_container_low = Color::Rgb(22, 27, 38),
      .surface_container = Color::Rgb(40, 47, 62),
      .surface_container_high = Color::Rgb(48, 57, 74),
      .surface_container_highest = Color::Rgb(59, 69, 89),
      .on_surface = Color::Rgb(241, 244, 253),
      .on_surface_variant = Color::Rgb(168, 182, 201),
      .outline = Color::Rgb(204, 221, 255, 0.22F),
      .inverse_surface = Color::Rgb(245, 247, 251),
      .inverse_on_surface = Color::Rgb(23, 32, 51),
      .scrim = Color::Rgb(0, 0, 0, 0.56F),
      .error = Color::Rgb(248, 113, 113),
  };
  theme.typography = {
      .body_large = 15.0F,
      .body_medium = 13.5F,
      .body_small = 12.0F,
      .label_large = 13.5F,
      .title_large = 17.0F,
      .headline_small = 24.0F,
      .title_weight = FontWeight::SemiBold,
      .label_weight = FontWeight::Medium,
  };
  theme.shapes = {
      .extra_small = 6.0F,
      .small = 8.0F,
      .medium = 10.0F,
      .large = 14.0F,
      .extra_large = 18.0F,
      .full = 10000.0F,
  };
  theme.spacing = {
      .extra_small = 4.0F,
      .small = 8.0F,
      .medium = 16.0F,
      .large = 24.0F,
      .extra_large = 32.0F,
  };
  theme.elevation = {
      .low = 2.0F,
      .medium = 12.0F,
      .high = 24.0F,
  };
  theme.motion = {
      .fast = 0.12,
      .normal = 0.22,
      .slow = 0.34,
  };
  theme.interactions = {
      .indication = HuxerIndication(Color::White(), theme, 0.07F, 0.13F),
      .focus_ring = FocusRing{theme.colors.primary, 2.0F, 2.0F},
      .disabled_opacity = 0.42F,
  };
  return theme;
}

ThemeDefinition HuxerThemeDefinition(ThemeSpec theme, HuxerThemeOptions options) {
  return HuxerDefinition(std::move(theme), options);
}

ThemeDefinition HuxerThemeDefinition() {
  return HuxerThemeDefinition(HuxerLightThemeSpec());
}

ThemeDefinition HuxerDarkThemeDefinition() {
  return HuxerThemeDefinition(HuxerDarkThemeSpec());
}

ThemeSpec MaterialLightThemeSpec() {
  ThemeSpec theme;
  theme.colors = {
      .primary = Color::Rgb(103, 80, 164),
      .on_primary = Color::White(),
      .primary_container = Color::Rgb(234, 221, 255),
      .on_primary_container = Color::Rgb(33, 0, 93),
      .secondary = Color::Rgb(98, 91, 113),
      .on_secondary = Color::White(),
      .secondary_container = Color::Rgb(232, 222, 248),
      .on_secondary_container = Color::Rgb(29, 25, 43),
      .tertiary_container = Color::Rgb(255, 216, 228),
      .on_tertiary_container = Color::Rgb(49, 17, 29),
      .background = Color::Rgb(255, 251, 254),
      .surface = Color::Rgb(255, 251, 254),
      .surface_container_low = Color::Rgb(247, 242, 250),
      .surface_container = Color::Rgb(243, 237, 247),
      .surface_container_high = Color::Rgb(236, 230, 240),
      .surface_container_highest = Color::Rgb(230, 224, 233),
      .on_surface = Color::Rgb(28, 27, 31),
      .on_surface_variant = Color::Rgb(73, 69, 79),
      .outline = Color::Rgb(121, 116, 126),
      .inverse_surface = Color::Rgb(50, 47, 53),
      .inverse_on_surface = Color::Rgb(245, 239, 247),
      .scrim = Color::Rgb(0, 0, 0, 0.32F),
      .error = Color::Rgb(179, 38, 30),
  };
  theme.typography = {
      .body_large = 16.0F,
      .body_medium = 14.0F,
      .body_small = 12.0F,
      .label_large = 14.0F,
      .title_large = 22.0F,
      .headline_small = 24.0F,
  };
  theme.shapes = {
      .extra_small = 4.0F,
      .small = 8.0F,
      .medium = 12.0F,
      .large = 16.0F,
      .extra_large = 28.0F,
      .full = 10000.0F,
  };
  theme.elevation = {
      .low = 1.0F,
      .medium = 3.0F,
      .high = 6.0F,
  };
  theme.motion = {
      .fast = 0.1,
      .normal = 0.2,
      .slow = 0.35,
  };
  theme.interactions = {
      .indication = MaterialIndication(theme.colors.primary, theme),
      .focus_ring = FocusRing{theme.colors.secondary, 3.0F, 2.0F},
      .disabled_opacity = 0.38F,
  };
  return theme;
}

ThemeSpec MaterialDarkThemeSpec() {
  ThemeSpec theme;
  theme.brightness = ThemeBrightness::Dark;
  theme.colors = {
      .primary = Color::Rgb(208, 188, 255),
      .on_primary = Color::Rgb(56, 30, 114),
      .primary_container = Color::Rgb(79, 55, 139),
      .on_primary_container = Color::Rgb(234, 221, 255),
      .secondary = Color::Rgb(204, 194, 220),
      .on_secondary = Color::Rgb(51, 45, 65),
      .secondary_container = Color::Rgb(74, 68, 88),
      .on_secondary_container = Color::Rgb(232, 222, 248),
      .tertiary_container = Color::Rgb(99, 59, 72),
      .on_tertiary_container = Color::Rgb(255, 216, 228),
      .background = Color::Rgb(28, 27, 31),
      .surface = Color::Rgb(28, 27, 31),
      .surface_container_low = Color::Rgb(29, 27, 32),
      .surface_container = Color::Rgb(33, 31, 38),
      .surface_container_high = Color::Rgb(43, 41, 48),
      .surface_container_highest = Color::Rgb(54, 52, 59),
      .on_surface = Color::Rgb(230, 225, 229),
      .on_surface_variant = Color::Rgb(202, 196, 208),
      .outline = Color::Rgb(147, 143, 153),
      .inverse_surface = Color::Rgb(230, 225, 229),
      .inverse_on_surface = Color::Rgb(49, 48, 51),
      .scrim = Color::Rgb(0, 0, 0, 0.5F),
      .error = Color::Rgb(242, 184, 181),
  };
  theme.typography = {
      .body_large = 16.0F,
      .body_medium = 14.0F,
      .body_small = 12.0F,
      .label_large = 14.0F,
      .title_large = 22.0F,
      .headline_small = 24.0F,
  };
  theme.shapes = {
      .extra_small = 4.0F,
      .small = 8.0F,
      .medium = 12.0F,
      .large = 16.0F,
      .extra_large = 28.0F,
      .full = 10000.0F,
  };
  theme.elevation = {
      .low = 1.0F,
      .medium = 3.0F,
      .high = 6.0F,
  };
  theme.motion = {
      .fast = 0.1,
      .normal = 0.2,
      .slow = 0.35,
  };
  theme.interactions = {
      .indication = MaterialIndication(theme.colors.primary, theme),
      .focus_ring = FocusRing{theme.colors.secondary, 3.0F, 2.0F},
      .disabled_opacity = 0.38F,
  };
  return theme;
}

ThemeDefinition MaterialThemeDefinition(ThemeSpec theme) {
  return MaterialDefinition(std::move(theme));
}

ThemeDefinition MaterialThemeDefinition() {
  return MaterialThemeDefinition(MaterialLightThemeSpec());
}

ThemeDefinition MaterialDarkThemeDefinition() {
  return MaterialThemeDefinition(MaterialDarkThemeSpec());
}

} // namespace huxerui
