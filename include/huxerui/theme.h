#pragma once

#include <any>
#include <concepts>
#include <functional>
#include <memory>
#include <optional>
#include <type_traits>
#include <typeindex>
#include <utility>

#include <huxerui/animation.h>
#include <huxerui/color.h>
#include <huxerui/environment.h>
#include <huxerui/geometry.h>
#include <huxerui/indication.h>
#include <huxerui/modifier.h>
#include <huxerui/paint.h>
#include <huxerui/text.h>
#include <huxerui/view.h>
#include <huxerui/window.h>

namespace huxerui {

struct ColorScheme {
  Color primary = Color::Rgb(31, 111, 235);
  Color on_primary = Color::White();
  Color primary_container = Color::Rgb(221, 235, 255);
  Color on_primary_container = Color::Rgb(12, 65, 128);
  Color secondary = Color::Rgb(87, 96, 106);
  Color on_secondary = Color::White();
  Color secondary_container = Color::Rgb(218, 225, 232);
  Color on_secondary_container = Color::Rgb(31, 35, 40);
  Color tertiary_container = Color::Rgb(236, 226, 247);
  Color on_tertiary_container = Color::Rgb(74, 45, 98);
  Color background = Color::Rgb(246, 248, 250);
  Color surface = Color::White();
  Color surface_container_low = Color::White();
  Color surface_container = Color::White();
  Color surface_container_high = Color::White();
  Color surface_container_highest = Color::Rgb(239, 241, 243);
  Color on_surface = Color::Rgb(31, 35, 40);
  Color on_surface_variant = Color::Rgb(87, 96, 106);
  Color outline = Color::Rgb(87, 96, 106);
  Color inverse_surface = Color::Rgb(31, 35, 40);
  Color inverse_on_surface = Color::White();
  Color scrim = Color::Rgb(0, 0, 0, 0.42F);
  Color error = Color::Rgb(207, 34, 46);

  bool operator==(const ColorScheme&) const = default;
};

struct TypographyScheme {
  float body_large = 16.0F;
  float body_medium = 14.0F;
  float body_small = 12.0F;
  float label_large = 14.0F;
  float title_large = 20.0F;
  float headline_small = 24.0F;

  /// Family used by theme-derived text; role sizes and component emphasis remain independent.
  FontFamily family = FontFamily::System();
  FontWeight title_weight = FontWeight::Regular;
  FontWeight label_weight = FontWeight::Regular;

  bool operator==(const TypographyScheme&) const = default;
};

struct ShapeScheme {
  float extra_small = 4.0F;
  float small = 8.0F;
  float medium = 12.0F;
  float large = 16.0F;
  float extra_large = 28.0F;
  float full = 10000.0F;

  bool operator==(const ShapeScheme&) const = default;
};

struct SpacingScheme {
  float extra_small = 4.0F;
  float small = 8.0F;
  float medium = 16.0F;
  float large = 24.0F;
  float extra_large = 32.0F;

  bool operator==(const SpacingScheme&) const = default;
};

struct ElevationScheme {
  float low = 2.0F;
  float medium = 8.0F;
  float high = 20.0F;

  bool operator==(const ElevationScheme&) const = default;
};

/// Shared theme timings in seconds, easing curves and spring presets.
struct MotionScheme {
  /// Short interaction timing.
  double fast = 0.12;
  /// Standard transition timing.
  double normal = 0.2;
  /// Extended transition timing.
  double slow = 0.32;
  /// Curve for changes between visible states.
  TimingCurve standard = Easing::EaseInOut;
  /// Deceleration for appearing content.
  TimingCurve enter = CubicBezierCurve{0.2F, 0.0F, 0.0F, 1.0F};
  /// Acceleration for disappearing content.
  TimingCurve exit = CubicBezierCurve{0.4F, 0.0F, 1.0F, 1.0F};
  /// Spring for large surfaces and drag recovery.
  SpringSpec gentle{360.0F, 0.88F};
  /// Spring for small controls and selection indicators.
  SpringSpec responsive{460.0F, 0.80F};
  /// Immediately resolve animations to their targets.
  bool reduced_motion = false;

  bool operator==(const MotionScheme&) const = default;
};

struct InteractionScheme {
  Indication indication;
  FocusRing focus_ring{Color::Rgb(31, 111, 235), 2.0F, 2.0F};
  float disabled_opacity = 0.42F;

  bool operator==(const InteractionScheme&) const = default;
};

/// Selects the default sizing of controls within a theme.
enum class ControlDensity {
  /// Use the theme's regular control sizes and spacing.
  Standard,
  /// Reduce control padding and interaction areas for precise pointer input.
  Compact,
};

struct ThemeSpec {
  ColorScheme colors;
  TypographyScheme typography;
  ShapeScheme shapes;
  SpacingScheme spacing;
  ElevationScheme elevation;
  MotionScheme motion;
  InteractionScheme interactions;
  /// Semantic theme appearance; changing this value does not transform the palette.
  ThemeBrightness brightness = ThemeBrightness::Light;
  /// Controls the sizing of generated component styles without scaling fonts or page spacing.
  ControlDensity control_density = ControlDensity::Standard;

  static ThemeSpec Default();

  bool operator==(const ThemeSpec&) const = default;
};

/// Surface, label and interaction feedback for one Button variant.
/// Each specialization has its own theme entry. Use the named aliases for fixed variants.
template <ButtonVariant Variant> struct ButtonStyleFor {
  /// Base appearance before local modifiers and interaction feedback.
  SurfaceStyle normal{};
  /// Overrides applied at the disabled boundary.
  SurfaceStyle disabled{};
  /// Label typography and default foreground for text and vector icons.
  TextStyle label_style{Font::System(14.0F), Color::White()};
  /// Insets around the combined icon and label.
  EdgeInsets padding = EdgeInsets::Symmetric(14.0F, 8.0F);
  /// Minimum button width in logical pixels.
  float minimum_width = 0.0F;
  /// Minimum button height in logical pixels.
  float minimum_height = 0.0F;
  /// Transient feedback. An absent value inherits the theme indication.
  std::optional<Indication> indication{};
  /// Side length of the optional leading icon in logical pixels.
  float icon_size = 18.0F;
  /// Gap between the leading icon and the label in logical pixels.
  float icon_spacing = 8.0F;

  /// Returns the default Huxer Design style for this variant.
  static ButtonStyleFor Default();

  bool operator==(const ButtonStyleFor&) const = default;
};

/// Style for ButtonVariant::Filled, including buttons with no explicit variant.
using ButtonStyle = ButtonStyleFor<ButtonVariant::Filled>;

/// Style for ButtonVariant::Tonal.
using TonalButtonStyle = ButtonStyleFor<ButtonVariant::Tonal>;

/// Style for ButtonVariant::Outlined.
using OutlinedButtonStyle = ButtonStyleFor<ButtonVariant::Outlined>;

/// Style for ButtonVariant::Text.
using TextButtonStyle = ButtonStyleFor<ButtonVariant::Text>;

/// Icon button surfaces and independent hit and feedback dimensions.
struct IconButtonStyle {
  /// Base appearance including the icon tint.
  SurfaceStyle normal{};
  /// Overrides applied at the disabled boundary.
  SurfaceStyle disabled{};
  float icon_size = 20.0F;
  float minimum_interactive_size = 40.0F;
  float state_layer_size = 32.0F;
  std::optional<Indication> indication;

  /// Returns the default Huxer Design icon button style.
  static IconButtonStyle Default();

  bool operator==(const IconButtonStyle&) const = default;
};

/// Chip surfaces are applied in declaration order for the current selection and enabled state.
struct ChipStyle {
  /// Base appearance shared by all chips.
  SurfaceStyle normal{};
  /// Overrides for a selected chip.
  SurfaceStyle selected{};
  /// Overrides at the disabled boundary, regardless of selection.
  SurfaceStyle disabled{};
  /// Additional overrides when both disabled and selected.
  SurfaceStyle disabled_selected{};
  TextStyle label_style{Font::System(14.0F), Color::Rgb(31, 35, 40)};
  EdgeInsets padding = EdgeInsets::Symmetric(12.0F, 5.0F);
  float icon_size = 16.0F;
  float icon_spacing = 8.0F;
  float minimum_height = 28.0F;
  std::optional<Indication> indication;
  std::optional<Indication> selected_indication;

  /// Returns the default Huxer Design chip style.
  static ChipStyle Default();

  bool operator==(const ChipStyle&) const = default;
};

/// Shared line appearance for Divider and the pane separators in SplitLayout and DockLayout.
struct DividerStyle {
  /// Color of the line.
  Color color = Color::Rgb(31, 35, 40, 0.12F);

  /// Line thickness in logical pixels. This does not set the resize handle's hit area.
  float thickness = 1.0F;

  /// Returns the default Huxer Design divider style.
  static DividerStyle Default();

  bool operator==(const DividerStyle&) const = default;
};

struct SegmentedButtonStyle {
  std::optional<VisualFill> track_background{};
  std::optional<Border> track_border{};
  CornerRadii corner_radii{8.0F};
  std::optional<Shadow> track_shadow{};
  std::optional<BackdropFilter> track_backdrop{};
  EdgeInsets track_padding{};
  VisualFill background = Color::White();
  VisualFill selected_background = Color::Rgb(31, 111, 235);
  TextStyle label_style{Font::System(14.0F), Color::Rgb(31, 35, 40)};
  Color selected_label = Color::White();
  Border border{Color::Rgb(31, 35, 40, 0.24F), 1.0F};
  Border selected_border{Color::Rgb(31, 111, 235), 1.0F};
  std::optional<CornerRadii> segment_corner_radii{};
  std::optional<Shadow> selected_shadow{};
  EdgeInsets padding = EdgeInsets::Symmetric(14.0F, 7.0F);
  float icon_size = 16.0F;
  float icon_spacing = 8.0F;
  float minimum_segment_width = 48.0F;
  float minimum_height = 32.0F;
  std::optional<Indication> indication;
  std::optional<Indication> selected_indication;
  std::optional<AnimationSpec> selection_animation{};

  static SegmentedButtonStyle Default();

  bool operator==(const SegmentedButtonStyle&) const = default;
};

enum class TabIndicatorSizing {
  Item,
  Content,
};

enum class TabIndicatorStyle {
  Underline,
  Pill,
};

struct TabsStyle {
  VisualFill background = Color::Transparent();
  std::optional<Border> container_border{};
  CornerRadii container_corner_radii{};
  EdgeInsets container_padding{};
  TextStyle label_style{Font::System(14.0F), Color::Rgb(31, 35, 40)};
  Color selected_label = Color::Rgb(31, 111, 235);
  Color disabled_label = Color::Rgb(31, 35, 40, 0.38F);
  TabIndicatorStyle indicator_style = TabIndicatorStyle::Underline;
  Brush indicator = Color::Rgb(31, 111, 235);
  TabIndicatorSizing indicator_sizing = TabIndicatorSizing::Item;
  float indicator_min_width = 0.0F;
  float indicator_height = 2.0F;
  float indicator_corner_radius = 1.0F;
  std::optional<Border> indicator_border{};
  std::optional<Shadow> indicator_shadow{};
  Color divider_color = Color::Transparent();
  float divider_height = 0.0F;
  EdgeInsets item_padding = EdgeInsets::Symmetric(12.0F, 8.0F);
  float icon_size = 18.0F;
  float icon_spacing = 8.0F;
  float minimum_item_width = 48.0F;
  float minimum_height = 36.0F;
  bool expand_items = false;
  std::optional<Indication> indication;
  AnimationSpec indicator_motion = TweenSpec{.duration = 0.16};

  static TabsStyle Default();

  bool operator==(const TabsStyle&) const = default;
};

struct TreeViewStyle {
  VisualFill background = Color::Transparent();
  Color foreground = Color::Rgb(31, 35, 40);
  Color disabled_foreground = Color::Rgb(31, 35, 40, 0.38F);
  Color selected_background = Color::Rgb(31, 111, 235, 0.14F);
  Color active_background = Color::Rgb(31, 111, 235, 0.08F);
  Color focus_indicator = Color::Rgb(31, 111, 235);
  /// Draws the leading vertical focus indicator bar on the active row while the tree holds focus.
  bool show_focus_indicator = true;
  /// Color of hierarchical vertical indentation guide lines when `show_indent_guides` is enabled.
  Color indent_guide = Color::Rgb(31, 35, 40, 0.14F);
  /// Draws vertical indentation guide lines aligned beneath ancestor levels.
  bool show_indent_guides = false;
  float item_extent = 32.0F;
  /// Vertical gap in logical pixels placed between adjacent rows.
  float item_spacing = 0.0F;
  /// Horizontal inset in logical pixels applied to both sides of each row highlight box within the viewport.
  float item_inset = 0.0F;
  float indentation = 20.0F;
  float indicator_size = 12.0F;
  /// Reserves and renders the leading disclosure indicator column across tree rows.
  bool show_disclosure = true;
  float item_padding = 8.0F;
  /// Corner radii for row highlights and interaction feedback.
  CornerRadii item_corner_radii{};
  TweenSpec disclosure_motion{0.12, Easing::EaseOut};
  std::optional<Indication> indication;

  static TreeViewStyle Default();

  bool operator==(const TreeViewStyle&) const = default;
};

struct SelectStyle {
  VisualFill background = Color::White();
  Color foreground = Color::Rgb(31, 35, 40);
  Border border{Color::Rgb(87, 96, 106, 0.55F), 1.0F};
  /// Inner border shown when the trigger has visible focus. Invalid choices retain their error color.
  std::optional<Border> focused_border{};
  std::optional<Shadow> trigger_shadow{};
  /// Optional replacement for the theme focus ring around the trigger.
  std::optional<FocusRing> focus_ring{};
  Color indicator = Color::Rgb(87, 96, 106);
  /// Surface of the choices popup.
  SurfaceStyle popup_surface{
      .background = Color::White(),
      .corner_radii = CornerRadii{6.0F},
      .shadow = Shadow{Color::Rgb(0, 0, 0, 0.2F), {}, 8.0F, 0.0F},
  };
  Color active_item_background = Color::Rgb(31, 111, 235, 0.10F);
  Color selected_item_background = Color::Rgb(31, 111, 235, 0.14F);
  Color validation_error = Color::Rgb(207, 34, 46);
  TextStyle validation_text_style{Font::System(12.0F), Color::Rgb(207, 34, 46)};
  EdgeInsets trigger_padding = EdgeInsets::Symmetric(12.0F, 8.0F);
  EdgeInsets item_padding = EdgeInsets::Symmetric(12.0F, 8.0F);
  EdgeInsets popup_padding;
  float content_spacing = 8.0F;
  float validation_spacing = 4.0F;
  float minimum_width = 120.0F;
  float minimum_height = 36.0F;
  float minimum_item_height = 36.0F;
  float maximum_popup_height = 320.0F;
  float indicator_size = 16.0F;
  CornerRadii corner_radii{6.0F};
  /// Corner radii for choice highlights and interaction feedback inside the popup.
  CornerRadii item_corner_radii{};
  std::optional<Indication> indication;
  std::optional<Indication> item_indication;

  static SelectStyle Default();

  bool operator==(const SelectStyle&) const = default;
};

struct DatePickerStyle {
  VisualFill background = Color::White();
  Color foreground = Color::Rgb(31, 35, 40);
  Color secondary_foreground = Color::Rgb(87, 96, 106);
  Color disabled_foreground = Color::Rgb(31, 35, 40, 0.38F);
  Color selected_background = Color::Rgb(31, 111, 235);
  Color selected_foreground = Color::White();
  Color hover_background = Color::Rgb(31, 111, 235, 0.08F);
  std::optional<Border> border = Border{Color::Rgb(31, 35, 40, 0.18F), 1.0F};
  std::optional<Shadow> shadow{};
  Color validation_error = Color::Rgb(207, 34, 46);
  TextStyle title_style{Font::System(16.0F).WithWeight(FontWeight::Medium), Color::Rgb(31, 35, 40)};
  TextStyle weekday_style{Font::System(12.0F), Color::Rgb(87, 96, 106)};
  TextStyle day_style{Font::System(14.0F), Color::Rgb(31, 35, 40)};
  TextStyle label_style{Font::System(14.0F), Color::Rgb(31, 35, 40)};
  TextStyle validation_text_style{Font::System(12.0F), Color::Rgb(207, 34, 46)};
  EdgeInsets padding = EdgeInsets::All(8.0F);
  float cell_size = 32.0F;
  float column_spacing = 2.0F;
  float row_spacing = 2.0F;
  float header_height = 44.0F;
  CornerRadii corner_radii{8.0F};
  float selection_corner_radius = 4.0F;
  float label_spacing = 6.0F;
  float validation_spacing = 4.0F;

  static DatePickerStyle Default();

  bool operator==(const DatePickerStyle&) const = default;
};

struct TimePickerStyle {
  VisualFill background = Color::White();
  VisualFill dial_background = Color::Rgb(239, 241, 243);
  Color foreground = Color::Rgb(31, 35, 40);
  Color disabled_foreground = Color::Rgb(31, 35, 40, 0.38F);
  Color selected_background = Color::Rgb(31, 111, 235);
  Color selected_foreground = Color::White();
  /// Background of the inactive hour or minute field.
  VisualFill field_background = Color::Rgb(239, 241, 243);
  VisualFill selected_field_background = Color::Rgb(221, 235, 255);
  Color selected_field_foreground = Color::Rgb(12, 65, 128);
  VisualFill selected_period_background = Color::Rgb(221, 235, 255);
  Color selected_period_foreground = Color::Rgb(12, 65, 128);
  Border period_border{Color::Rgb(31, 35, 40, 0.18F), 1.0F};
  Color hand = Color::Rgb(31, 111, 235);
  std::optional<Border> border = Border{Color::Rgb(31, 35, 40, 0.18F), 1.0F};
  std::optional<Shadow> shadow{};
  Color validation_error = Color::Rgb(207, 34, 46);
  TextStyle header_style{Font::System(32.0F), Color::Rgb(31, 35, 40)};
  TextStyle period_style{Font::System(12.0F).WithWeight(FontWeight::Medium), Color::Rgb(87, 96, 106)};
  TextStyle dial_style{Font::System(14.0F), Color::Rgb(31, 35, 40)};
  TextStyle label_style{Font::System(14.0F), Color::Rgb(31, 35, 40)};
  TextStyle validation_text_style{Font::System(12.0F), Color::Rgb(207, 34, 46)};
  EdgeInsets padding = EdgeInsets::All(12.0F);
  float dial_size = 208.0F;
  float header_height = 52.0F;
  float field_width = 64.0F;
  float separator_width = 16.0F;
  CornerRadii field_corner_radii{4.0F};
  /// AM/PM is one outlined group, omitted entirely for a 24-hour locale.
  float period_width = 44.0F;
  float period_spacing = 8.0F;
  CornerRadii period_corner_radii{4.0F};
  float content_spacing = 16.0F;
  float selection_radius = 16.0F;
  float hand_width = 2.0F;
  CornerRadii corner_radii{8.0F};
  float label_spacing = 6.0F;
  float validation_spacing = 4.0F;

  static TimePickerStyle Default();

  bool operator==(const TimePickerStyle&) const = default;
};

struct TextFieldVariantStyle {
  VisualFill background = Color::Transparent();
  std::optional<VisualFill> disabled_background{};
  Color border = Color::Rgb(87, 96, 106, 0.55F);
  Color hovered_border = Color::Rgb(31, 35, 40);
  Color focused_border = Color::Rgb(31, 111, 235);
  Color disabled_border = Color::Rgb(31, 35, 40, 0.12F);
  /// Outer shadow shown while the field is focused, enabled and valid.
  std::optional<Shadow> focused_shadow{};
  CornerRadii corner_radii{6.0F};
  float minimum_height = 36.0F;

  bool operator==(const TextFieldVariantStyle&) const = default;
};

/// Placement of the visual label supplied to a text field.
enum class TextFieldLabelPlacement {
  /// Move the label from the empty editor to the top edge on focus or input.
  Floating,
  /// Keep the label above the editor without interrupting the outline.
  Above,
  /// Expose the label only to accessibility services.
  Hidden,
};

struct TextFieldStyle {
  TextFieldVariant variant = TextFieldVariant::Standard;
  /// Controls the visual label independently of the accessibility label.
  TextFieldLabelPlacement label_placement = TextFieldLabelPlacement::Floating;
  TextFieldVariantStyle standard{.corner_radii = {}, .minimum_height = 40.0F};
  TextFieldVariantStyle filled{
      .background = Color::Rgb(239, 241, 243),
      .corner_radii = CornerRadii::Top(6.0F),
      .minimum_height = 44.0F,
  };
  TextFieldVariantStyle outlined;
  TextStyle text_style;
  TextStyle label_style{Font::System(14.0F), Color::Rgb(87, 96, 106)};
  TextStyle floating_label_style{Font::System(12.0F), Color::Rgb(87, 96, 106)};
  TextStyle placeholder_style{Font::System(14.0F), Color::Rgb(87, 96, 106)};
  Color disabled_text = Color::Rgb(31, 35, 40, 0.38F);
  Color focused_label = Color::Rgb(31, 111, 235);
  Color disabled_label = Color::Rgb(31, 35, 40, 0.38F);
  Color error_label = Color::Rgb(207, 34, 46);
  Color disabled_placeholder = Color::Rgb(31, 35, 40, 0.38F);
  Color disabled_supporting_text = Color::Rgb(31, 35, 40, 0.38F);
  Color leading_icon = Color::Rgb(87, 96, 106);
  Color focused_leading_icon = Color::Rgb(87, 96, 106);
  Color disabled_leading_icon = Color::Rgb(31, 35, 40, 0.38F);
  Color error_leading_icon = Color::Rgb(207, 34, 46);
  Color trailing_icon = Color::Rgb(87, 96, 106);
  Color focused_trailing_icon = Color::Rgb(87, 96, 106);
  Color disabled_trailing_icon = Color::Rgb(31, 35, 40, 0.38F);
  Color error_trailing_icon = Color::Rgb(207, 34, 46);
  Color selection = Color::Rgb(31, 111, 235, 0.24F);
  Color caret = Color::Rgb(31, 111, 235);
  Color error_caret = Color::Rgb(207, 34, 46);
  Color composition = Color::Rgb(31, 111, 235);
  float caret_width = 2.0F;
  float border_width = 1.0F;
  float focused_border_width = 2.0F;
  EdgeInsets padding = EdgeInsets::Symmetric(10.0F, 8.0F);
  float leading_icon_size = 18.0F;
  float trailing_icon_size = 18.0F;
  float icon_spacing = 8.0F;
  float label_spacing = 4.0F;
  float label_cutout_padding = 4.0F;
  double label_animation_duration = 0.12;
  double caret_blink_interval = 0.5;
  Color validation_error = Color::Rgb(207, 34, 46);
  float validation_border_width = 1.0F;
  float focused_validation_border_width = 2.0F;
  TextStyle validation_text_style{Font::System(12.0F), Color::Rgb(207, 34, 46)};
  float validation_spacing = 4.0F;

  static TextFieldStyle Default();

  bool operator==(const TextFieldStyle&) const = default;
};

/// Defines the suggestion popup appearance for ComboBox.
///
/// The editable field continues to use `TextFieldStyle`; this style owns only popup-specific presentation.
/// @code
/// ComboBoxStyle style = ComboBoxStyle::Default();
/// style.maximum_popup_height = 240.0F;
/// ThemeDefinition theme;
/// theme.Set(style);
/// @endcode
struct ComboBoxStyle {
  /// Surface of the choices popup.
  SurfaceStyle popup_surface{
      .background = Color::White(),
      .corner_radii = CornerRadii{6.0F},
      .shadow = Shadow{Color::Rgb(0, 0, 0, 0.2F), {}, 8.0F, 0.0F},
  };
  Color foreground = Color::Rgb(31, 35, 40);
  Color active_item_background = Color::Rgb(31, 111, 235, 0.10F);
  EdgeInsets item_padding = EdgeInsets::Symmetric(12.0F, 8.0F);
  EdgeInsets popup_padding;
  float minimum_item_height = 36.0F;
  float maximum_popup_height = 320.0F;
  /// Corner radii for suggestion highlights and interaction feedback inside the popup.
  CornerRadii item_corner_radii{};
  std::optional<Indication> item_indication;

  static ComboBoxStyle Default();

  bool operator==(const ComboBoxStyle&) const = default;
};

struct CheckboxStyle {
  float size = 20.0F;
  float minimum_interactive_size = 20.0F;
  float state_layer_size = 20.0F;
  VisualFill checked_background = Color::Rgb(31, 111, 235);
  Color checkmark = Color::White();
  Border unchecked_border{Color::Rgb(87, 96, 106), 2.0F};
  VisualFill disabled_checked_background = Color::Rgb(31, 35, 40, 0.38F);
  Color disabled_checkmark = Color::White();
  Border disabled_unchecked_border{Color::Rgb(31, 35, 40, 0.38F), 2.0F};
  CornerRadii corner_radii{4.0F};

  static CheckboxStyle Default();

  bool operator==(const CheckboxStyle&) const = default;
};

struct RadioButtonStyle {
  float size = 20.0F;
  float minimum_interactive_size = 20.0F;
  float state_layer_size = 20.0F;
  Color selected_color = Color::Rgb(31, 111, 235);
  Color unselected_color = Color::Rgb(87, 96, 106);
  Color disabled_selected_color = Color::Rgb(31, 35, 40, 0.38F);
  Color disabled_unselected_color = Color::Rgb(31, 35, 40, 0.38F);
  float border_width = 2.0F;
  float dot_radius = 5.0F;
  double animation_duration = 0.1;

  static RadioButtonStyle Default();

  bool operator==(const RadioButtonStyle&) const = default;
};

struct SwitchStyle {
  float width = 40.0F;
  float height = 24.0F;
  float minimum_interactive_height = 24.0F;
  float state_layer_size = 24.0F;
  Color unchecked_track = Color::Rgb(87, 96, 106, 0.38F);
  Brush checked_track = Color::Rgb(31, 111, 235);
  Color unchecked_track_border = Color::Transparent();
  Color checked_track_border = Color::Transparent();
  float track_border_width = 0.0F;
  float corner_radius = 12.0F;
  Color unchecked_thumb = Color::White();
  Color checked_thumb = Color::White();
  float unchecked_thumb_radius = 8.0F;
  float checked_thumb_radius = 8.0F;
  std::optional<Border> thumb_border{};
  std::optional<Shadow> thumb_shadow{};
  float pressed_thumb_extension = 0.0F;
  Color disabled_unchecked_track = Color::Rgb(31, 35, 40, 0.12F);
  Color disabled_checked_track = Color::Rgb(31, 35, 40, 0.12F);
  Color disabled_unchecked_track_border = Color::Rgb(31, 35, 40, 0.12F);
  Color disabled_checked_track_border = Color::Transparent();
  Color disabled_unchecked_thumb = Color::Rgb(31, 35, 40, 0.38F);
  Color disabled_checked_thumb = Color::Rgb(31, 35, 40, 0.38F);
  AnimationSpec motion = TweenSpec{.duration = 0.2};

  static SwitchStyle Default();

  bool operator==(const SwitchStyle&) const = default;
};

enum class ProgressCircleIndeterminateMotion {
  Sweep,
  PulsingArc,
};

struct ProgressCircleStyle {
  float size = 24.0F;
  float stroke_width = 3.0F;
  Color track_color = Color::Rgb(87, 96, 106, 0.16F);
  Color indeterminate_track_color = Color::Rgb(87, 96, 106, 0.16F);
  Color indicator_color = Color::Rgb(31, 111, 235);
  float track_gap = 0.0F;
  ProgressCircleIndeterminateMotion indeterminate_motion = ProgressCircleIndeterminateMotion::Sweep;
  float minimum_indeterminate_arc_fraction = 0.28F;
  float maximum_indeterminate_arc_fraction = 0.28F;
  double animation_duration = 0.9;

  static ProgressCircleStyle Default();

  bool operator==(const ProgressCircleStyle&) const = default;
};

/// Defines the built-in indicator and retained motion used by RefreshBox.
struct RefreshBoxStyle {
  /// Appearance of the determinate pull and indeterminate refresh indicator.
  ProgressCircleStyle indicator;
  /// Fill behind the circular indicator.
  Color container_color = Color::White();
  /// Diameter of the indicator container in logical pixels.
  float container_size = 40.0F;
  /// Fraction of unconsumed direct pull retained near the leading boundary.
  float pull_resistance = 0.45F;
  /// Largest pull displacement retained before release.
  float maximum_pull_distance = 96.0F;
  /// Leading-edge displacement required to request a refresh.
  float trigger_distance = 72.0F;
  /// Pull distance retained by the indicator while refreshing.
  float refresh_distance = 56.0F;
  /// Motion used to reveal or settle the retained displacement.
  TweenSpec settle_motion{0.2, Easing::EaseOut};
  /// Whether the content follows the indicator during the pull, refresh, and settle.
  bool move_content_on_pull = true;

  static RefreshBoxStyle Default();

  bool operator==(const RefreshBoxStyle&) const = default;
};

enum class ProgressBarIndeterminateMotion {
  Sweep,
  Segmented,
};

struct ProgressBarStyle {
  float width = 160.0F;
  float height = 4.0F;
  Color track_color = Color::Rgb(87, 96, 106, 0.16F);
  Brush indicator = Color::Rgb(31, 111, 235);
  float corner_radius = 2.0F;
  float track_gap = 0.0F;
  float stop_indicator_size = 0.0F;
  ProgressBarIndeterminateMotion indeterminate_motion = ProgressBarIndeterminateMotion::Sweep;
  // Sweep motion uses this fraction as its moving segment width; segmented motion owns its keyframed extents.
  float indeterminate_fraction = 0.35F;
  double animation_duration = 1.2;

  static ProgressBarStyle Default();

  bool operator==(const ProgressBarStyle&) const = default;
};

struct SliderStyle {
  float width = 160.0F;
  float height = 32.0F;
  float track_height = 4.0F;
  Color inactive_track = Color::Rgb(87, 96, 106, 0.2F);
  Brush active_track = Color::Rgb(31, 111, 235);
  Color thumb = Color::Rgb(31, 111, 235);
  std::optional<Border> thumb_border{};
  std::optional<Shadow> thumb_shadow{};
  Color stop_indicator = Color::Rgb(31, 111, 235);
  Color active_tick = Color::Rgb(218, 225, 232);
  Color inactive_tick = Color::Rgb(31, 111, 235);
  Color disabled_inactive_track = Color::Rgb(31, 35, 40, 0.12F);
  Color disabled_active_track = Color::Rgb(31, 35, 40, 0.38F);
  Color disabled_thumb = Color::Rgb(31, 35, 40, 0.38F);
  Color disabled_stop_indicator = Color::Rgb(31, 35, 40, 0.38F);
  Color disabled_active_tick = Color::Rgb(31, 35, 40, 0.12F);
  Color disabled_inactive_tick = Color::Rgb(31, 35, 40, 0.38F);
  float thumb_width = 16.0F;
  float thumb_height = 16.0F;
  float hovered_thumb_width = 17.0F;
  float hovered_thumb_height = 17.0F;
  float pressed_thumb_width = 18.0F;
  float pressed_thumb_height = 18.0F;
  float thumb_track_gap = 0.0F;
  float track_inside_corner_radius = 2.0F;
  float stop_indicator_size = 0.0F;
  float tick_size = 0.0F;
  // An empty override inherits the Theme ring; zero width keeps focus in the slider's handle treatment.
  std::optional<FocusRing> focus_ring;
  double animation_duration = 0.12;

  static SliderStyle Default();

  bool operator==(const SliderStyle&) const = default;
};

/// Defines the step-button, affix, and repeat-timing presentation for SpinBox.
///
/// The editable field surface continues to inherit `TextFieldStyle`.
/// @code
/// SpinBoxStyle style = SpinBoxStyle::Default();
/// style.button_placement = SpinBoxButtonPlacement::Split;
/// style.split_button_width = 40.0F;
/// ThemeDefinition theme;
/// theme.Set(style);
/// @endcode
struct SpinBoxStyle {
  /// Default TextField visual variant for the outer SpinBox surface when not overridden on the control.
  TextFieldVariant variant = TextFieldVariant::Outlined;
  /// Default arrangement of increment and decrement buttons when the SpinBox does not override it.
  SpinBoxButtonPlacement button_placement = SpinBoxButtonPlacement::Compact;
  /// Minimum height in logical pixels of the SpinBox field container; must be non-negative and finite.
  float minimum_height = 36.0F;
  /// Inner padding in logical pixels around the editor and affixes; each edge must be non-negative and finite.
  EdgeInsets padding = EdgeInsets::Symmetric(10.0F, 6.0F);
  /// Width in logical pixels of the stacked button column in `Compact` placement; must be positive and finite.
  float button_width = 26.0F;
  /// Width in logical pixels of each leading/trailing button in `Split` placement; must be positive and finite.
  float split_button_width = 34.0F;
  /// Target glyph size in logical pixels for step-button chevrons or minus/plus marks; must be positive and finite.
  float icon_size = 12.0F;
  /// Horizontal gap in logical pixels between prefix/suffix text and the editor; must be non-negative and finite.
  float affix_spacing = 6.0F;
  /// Resting icon color for enabled step buttons.
  Color button_foreground = Color::Rgb(87, 96, 106);
  /// Icon color while a step button is hovered.
  Color hovered_button_foreground = Color::Rgb(31, 35, 40);
  /// Icon color while a step button is pressed.
  Color pressed_button_foreground = Color::Rgb(31, 35, 40);
  /// Icon color when the control is disabled or stepping in that direction is unavailable.
  Color disabled_button_foreground = Color::Rgb(31, 35, 40, 0.38F);
  /// Fill color behind a hovered step button.
  Color button_hover_background = Color::Rgb(31, 35, 40, 0.06F);
  /// Fill color behind a pressed step button.
  Color button_press_background = Color::Rgb(31, 35, 40, 0.12F);
  /// Hairline separator color drawn between the editor and step buttons.
  Color divider = Color::Rgb(87, 96, 106, 0.24F);
  /// Text color for non-editable prefix and suffix affixes while enabled.
  Color affix_foreground = Color::Rgb(87, 96, 106);
  /// Text color for non-editable prefix and suffix affixes while disabled.
  Color disabled_affix_foreground = Color::Rgb(31, 35, 40, 0.38F);
  /// Delay in seconds before holding a step button starts auto-repeating; must be positive and finite.
  double repeat_delay = 0.4;
  /// Interval in seconds between consecutive auto-repeat steps while holding a button; must be positive and finite.
  double repeat_interval = 0.075;

  /// Returns the default Huxer Design light SpinBoxStyle.
  static SpinBoxStyle Default();

  bool operator==(const SpinBoxStyle&) const = default;
};

/// Defines visual styling for Breadcrumb items, separators, and overflow trigger.
/// @code
/// BreadcrumbStyle style = BreadcrumbStyle::Default();
/// style.maximum_item_width = 180.0F;
/// ThemeDefinition theme;
/// theme.Set(style);
/// @endcode
struct BreadcrumbStyle {
  /// Text style for interactive ancestor breadcrumb items at rest.
  TextStyle item_text_style{Font::System(14.0F), Color::Rgb(87, 96, 106)};
  /// Text style for the non-interactive trailing current item.
  TextStyle current_text_style{Font::System(14.0F).WithWeight(FontWeight::Medium), Color::Rgb(31, 35, 40)};
  /// Foreground color for hovered or pressed ancestor items.
  Color hovered_foreground = Color::Rgb(31, 35, 40);
  /// Foreground color for disabled items.
  Color disabled_foreground = Color::Rgb(31, 35, 40, 0.38F);
  /// Background fill drawn behind hovered ancestor items when no indication layer overrides it.
  Color hover_background = Color::Rgb(31, 35, 40, 0.06F);
  /// Background fill drawn behind pressed ancestor items when no indication layer overrides it.
  Color press_background = Color::Rgb(31, 35, 40, 0.11F);
  /// Color applied to the default chevron, text separator, or tinted vector separator icon.
  Color separator_color = Color::Rgb(87, 96, 106, 0.55F);
  /// Minimum height in logical pixels of each breadcrumb item and overflow trigger; must be non-negative and finite.
  float minimum_item_height = 28.0F;
  /// Inner padding in logical pixels for each breadcrumb item and overflow trigger; edges must be non-negative and finite.
  EdgeInsets item_padding = EdgeInsets::Symmetric(8.0F, 4.0F);
  /// Horizontal gap in logical pixels between an item's icon and label; must be non-negative and finite.
  float icon_spacing = 6.0F;
  /// Icon side length in logical pixels for item icons; must be positive and finite.
  float icon_size = 14.0F;
  /// Target size in logical pixels for the default chevron or separator icon; must be positive and finite.
  float separator_size = 12.0F;
  /// Horizontal gap in logical pixels between items and separators; must be non-negative and finite.
  float item_spacing = 2.0F;
  /// Maximum width in logical pixels of a single item before its label elides; zero disables the cap.
  float maximum_item_width = 220.0F;
  /// Corner radii applied to interactive breadcrumb items and the overflow trigger.
  CornerRadii item_corner_radii{4.0F};
  /// Optional hover/press indication layer applied to interactive items and the overflow trigger.
  std::optional<Indication> indication;

  /// Returns the default Huxer Design light BreadcrumbStyle.
  static BreadcrumbStyle Default();

  bool operator==(const BreadcrumbStyle&) const = default;
};

class ThemeDefinition;

namespace detail {

void ApplyThemeDefinition(Environment& environment, const ThemeDefinition& definition);

} // namespace detail

class ThemeDefinition {
public:
  ThemeDefinition() = default;
  explicit ThemeDefinition(ThemeSpec theme) {
    overrides_.Set(std::move(theme));
  }

  template <EnvironmentValue Value> ThemeDefinition& Set(Value value) {
    overrides_.Set(std::move(value));
    return *this;
  }

private:
  Environment overrides_;

  friend void detail::ApplyThemeDefinition(Environment& environment, const ThemeDefinition& definition);
};

inline const ThemeSpec& UseTheme() {
  return UseEnvironment<ThemeSpec>();
}

class Theme final : public detail::TypedView<Theme> {
public:
  Theme(ThemeDefinition definition, View content);
};

/// Controls the materials generated by Huxer Design.
struct HuxerThemeOptions {
  /// Use translucent, blurred floating surfaces. Disable to use opaque surfaces without background filtering.
  bool glass = true;

  bool operator==(const HuxerThemeOptions&) const = default;
};

/// Returns the default light Huxer Design palette, typography and interaction settings.
ThemeSpec HuxerLightThemeSpec();

/// Returns the dark Huxer Design palette, typography and interaction settings.
ThemeSpec HuxerDarkThemeSpec();

/// Builds Huxer Design component styles using the supplied tokens and material options.
ThemeDefinition HuxerThemeDefinition(ThemeSpec theme, HuxerThemeOptions options = {});

/// Returns the default light Huxer Design theme.
ThemeDefinition HuxerThemeDefinition();

/// Returns the default dark Huxer Design theme.
ThemeDefinition HuxerDarkThemeDefinition();

ThemeSpec MaterialLightThemeSpec();

ThemeSpec MaterialDarkThemeSpec();

ThemeDefinition MaterialThemeDefinition(ThemeSpec theme);

ThemeDefinition MaterialThemeDefinition();

ThemeDefinition MaterialDarkThemeDefinition();

/// Provides Huxer Design to a subtree without adding a layout node.
class HuxerTheme final : public detail::TypedView<HuxerTheme> {
public:
  /// Uses the default light palette.
  explicit HuxerTheme(View content);
  /// Uses customized tokens with the Huxer Design component styles.
  HuxerTheme(ThemeSpec theme, View content);
};

/// Provides dark Huxer Design to a subtree.
class HuxerDarkTheme final : public detail::TypedView<HuxerDarkTheme> {
public:
  /// Uses the default dark palette.
  explicit HuxerDarkTheme(View content);
};

class MaterialTheme final : public detail::TypedView<MaterialTheme> {
public:
  explicit MaterialTheme(View content);
  MaterialTheme(ThemeSpec theme, View content);
};

class MaterialDarkTheme final : public detail::TypedView<MaterialDarkTheme> {
public:
  explicit MaterialDarkTheme(View content);
};

namespace detail {

const ThemeSpec& ResolveThemeSpec(std::shared_ptr<const Environment> environment);

const std::any* FindThemeStyleValue(std::shared_ptr<const Environment> environment, std::type_index key);

TextStyle DefaultTextStyle(const ThemeSpec& theme, TextRole role = TextRole::Body);

template <ButtonVariant Variant = ButtonVariant::Filled>
ButtonStyleFor<Variant> DefaultButtonStyle(const ThemeSpec& theme);

IconButtonStyle DefaultIconButtonStyle(const ThemeSpec& theme);

ChipStyle DefaultChipStyle(const ThemeSpec& theme);

DividerStyle DefaultDividerStyle(const ThemeSpec& theme);

SegmentedButtonStyle DefaultSegmentedButtonStyle(const ThemeSpec& theme);

TabsStyle DefaultTabsStyle(const ThemeSpec& theme);

SelectStyle DefaultSelectStyle(const ThemeSpec& theme);

TreeViewStyle DefaultTreeViewStyle(const ThemeSpec& theme);

DatePickerStyle DefaultDatePickerStyle(const ThemeSpec& theme);

TimePickerStyle DefaultTimePickerStyle(const ThemeSpec& theme);

TextFieldStyle DefaultTextFieldStyle(const ThemeSpec& theme);

ComboBoxStyle DefaultComboBoxStyle(const ThemeSpec& theme);

CheckboxStyle DefaultCheckboxStyle(const ThemeSpec& theme);

RadioButtonStyle DefaultRadioButtonStyle(const ThemeSpec& theme);

SwitchStyle DefaultSwitchStyle(const ThemeSpec& theme);

ProgressCircleStyle DefaultProgressCircleStyle(const ThemeSpec& theme);

RefreshBoxStyle DefaultRefreshBoxStyle(const ThemeSpec& theme);

ProgressBarStyle DefaultProgressBarStyle(const ThemeSpec& theme);

SliderStyle DefaultSliderStyle(const ThemeSpec& theme);

SpinBoxStyle DefaultSpinBoxStyle(const ThemeSpec& theme);

BreadcrumbStyle DefaultBreadcrumbStyle(const ThemeSpec& theme);

ScrollBarStyle DefaultScrollBarStyle(const ThemeSpec& theme);

} // namespace detail

template <ButtonVariant Variant> ButtonStyleFor<Variant> ButtonStyleFor<Variant>::Default() {
  return detail::DefaultButtonStyle<Variant>(ThemeSpec::Default());
}

} // namespace huxerui
