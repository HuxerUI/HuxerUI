#include "runtime_test_support.h"
#include "font_test_support.h"

#include <array>
#include <limits>
#include <thread>

#include "image_test_support.h"

namespace huxerui::test {
namespace {

State<bool> alternate_theme;
Color observed_theme_color;
Color observed_nested_theme_color;
View NestedThemeReader();

View TestButtonTheme(std::function<View()> content);

View ThemedReader() {
  HUXERUI_SCOPE({
    observed_theme_color = UseTheme().colors.primary;
    return Column {
      Text("theme text"),
      Text("theme title", TextRole::Title),
      Text("theme label", TextRole::Label),
      Button("theme button"),
      Text("explicit text").With(huxerui::Foreground{Color::Rgb(255, 140, 0)}, huxerui::FontSize{29.0F}),
      TestButtonTheme(NestedThemeReader),
    };
  });
}

View NestedThemeReader() {
  HUXERUI_SCOPE({
    observed_nested_theme_color = UseTheme().colors.primary;
    return Button("nested button");
  });
}

View TestButtonTheme(std::function<View()> content) {
  ThemeDefinition definition;
  definition.Set(
      ButtonStyle{
          .normal = {.background = Color::Rgb(130, 80, 210), .corner_radii = CornerRadii{13.0F}},
          .label_style =
              huxerui::TextStyle{
                  huxerui::Font::Monospace(21.0F)
                      .WithWeight(huxerui::FontWeight::Bold)
                      .WithSlant(huxerui::FontSlant::Italic),
                  Color::White(),
                  huxerui::TextDecoration::Underline,
              },
          .padding = huxerui::EdgeInsets::All(11.0F),
      }
  );
  return Theme {std::move(definition), Scope(std::move(content))};
}

View TestThemeProvider(std::function<View()> content) {
  ThemeSpec spec;
  spec.colors.primary = alternate_theme ? Color::Rgb(220, 70, 50) : Color::Rgb(40, 100, 220);
  spec.colors.on_surface = Color::Rgb(30, 90, 55);
  spec.typography.body_medium = 18.0F;
  spec.typography.label_large = 16.0F;
  spec.typography.title_large = 25.0F;
  return Theme {ThemeDefinition{spec}, Scope(std::move(content))};
}

View ThemeApp() {
  alternate_theme = UseState(false);
  return TestThemeProvider(ThemedReader);
}

View HuxerDarkThemeApp() {
  return TestButtonTheme([=] {
    return huxerui::HuxerDarkTheme {
      Column {
        Text("dark body"),
        Text("dark title", TextRole::Title),
        Button("dark button"),
      },
    };
  });
}

View HuxerThemeInteractionApp() {
  return huxerui::HuxerTheme {Button("huxer interaction").OnClick([] {})};
}

View MaterialThemeApp() {
  return huxerui::MaterialTheme {Button("material button").OnClick([] {})};
}

View MaterialToggleApp() {
  return huxerui::MaterialTheme {
    Row {
      Checkbox(false),
      RadioButton(false),
      Switch(false),
    },
  };
}

View MaterialDarkThemeApp() {
  return huxerui::MaterialDarkTheme {Button("material dark button")};
}

} // namespace

TEST_CASE("TestThemeProviderUpdatesNestedContent") {
  TestPlatform platform;
  UiWindow runtime{ThemeApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  const FlattenedScene& initial = runtime.BuildFrame();

  REQUIRE(observed_theme_color.red == Color::Rgb(40, 100, 220).red);
  REQUIRE(observed_nested_theme_color.red == observed_theme_color.red);

  const DrawTextCommand* theme_text = FindText(initial, "theme text");
  REQUIRE(theme_text != nullptr);
  REQUIRE(theme_text->style.foreground.green == Color::Rgb(30, 90, 55).green);
  REQUIRE(theme_text->style.font.Size() == 18.0F);

  const DrawTextCommand* theme_title = FindText(initial, "theme title");
  REQUIRE(theme_title != nullptr);
  REQUIRE(theme_title->style.font.Size() == 25.0F);

  const DrawTextCommand* theme_label = FindText(initial, "theme label");
  REQUIRE(theme_label != nullptr);
  REQUIRE(theme_label->style.font.Size() == 16.0F);

  const DrawTextCommand* theme_button = FindText(initial, "theme button");
  REQUIRE(theme_button != nullptr);
  REQUIRE(theme_button->style.font.Size() == 16.0F);
  const DrawRectCommand* theme_button_background = FindRect(initial, theme_button->rect);
  REQUIRE(theme_button_background != nullptr);
  const auto* theme_button_background_gradient = std::get_if<LinearGradient>(&theme_button_background->brush.Get());
  REQUIRE(theme_button_background_gradient != nullptr);
  REQUIRE(theme_button_background_gradient->stops.back().color == Color::Rgb(40, 100, 220));

  const DrawTextCommand* nested_button = FindText(initial, "nested button");
  REQUIRE(nested_button != nullptr);
  REQUIRE(nested_button->style.font.Size() == 21.0F);
  REQUIRE(nested_button->style.font.FamilyKind() == FontFamilyKind::Monospace);
  REQUIRE(nested_button->style.font.Weight() == FontWeight::Bold);
  REQUIRE(nested_button->style.font.Slant() == FontSlant::Italic);
  REQUIRE(nested_button->style.decoration == TextDecoration::Underline);
  const DrawRectCommand* nested_button_background = FindRect(initial, nested_button->rect);
  REQUIRE(nested_button_background != nullptr);
  REQUIRE(nested_button_background->corner_radii == 13.0F);

  const DrawTextCommand* explicit_text = FindText(initial, "explicit text");
  REQUIRE(explicit_text != nullptr);
  REQUIRE(explicit_text->style.font.Size() == 29.0F);
  REQUIRE(explicit_text->style.foreground.red == Color::Rgb(255, 140, 0).red);

  alternate_theme = true;
  const FlattenedScene& updated = runtime.BuildFrame();
  REQUIRE(observed_theme_color.red == Color::Rgb(220, 70, 50).red);
  const DrawTextCommand* updated_button = FindText(updated, "theme button");
  REQUIRE(updated_button != nullptr);
  const DrawRectCommand* updated_button_background = FindRect(updated, updated_button->rect);
  REQUIRE(updated_button_background != nullptr);
  const auto* updated_button_background_gradient = std::get_if<LinearGradient>(&updated_button_background->brush.Get());
  REQUIRE(updated_button_background_gradient != nullptr);
  REQUIRE(updated_button_background_gradient->stops.back().color == Color::Rgb(220, 70, 50));
}

TEST_CASE("TestHuxerDarkThemeAndSemanticTextRoles") {
  TestPlatform platform;
  UiWindow runtime{HuxerDarkThemeApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const ThemeSpec dark = huxerui::HuxerDarkThemeSpec();
  const DrawTextCommand* body = FindText(scene, "dark body");
  REQUIRE(body != nullptr);
  REQUIRE(body->style.foreground.red == dark.colors.on_surface.red);
  REQUIRE(body->style.font.Size() == dark.typography.body_medium);

  const DrawTextCommand* title = FindText(scene, "dark title");
  REQUIRE(title != nullptr);
  REQUIRE(title->style.font.Size() == dark.typography.title_large);

  const DrawTextCommand* button = FindText(scene, "dark button");
  REQUIRE(button != nullptr);
  REQUIRE(button->style.foreground.red == dark.colors.on_primary.red);
  const DrawRectCommand* background = FindRect(scene, button->rect);
  REQUIRE(background != nullptr);
  const auto* background_gradient = std::get_if<LinearGradient>(&background->brush.Get());
  REQUIRE(background_gradient != nullptr);
  REQUIRE(background_gradient->stops.back().color == dark.colors.primary);
}

TEST_CASE("Default scrolling and navigation match an explicit Huxer theme") {
  const auto theme = HuxerThemeDefinition();
  REQUIRE(ScrollBarStyle::Default() == ThemeDefinitionValue<ScrollBarStyle>(theme));
  REQUIRE(NavigationStyle::Default() == ThemeDefinitionValue<NavigationStyle>(theme));
}

TEST_CASE("Button styles have independent environment defaults and overrides", "[button-variant]") {
  const auto theme = HuxerThemeDefinition();
  CHECK(ThemeDefinitionValue<ButtonStyle>(theme) == ButtonStyleFor<ButtonVariant::Filled>::Default());
  CHECK(ThemeDefinitionValue<TonalButtonStyle>(theme) == ButtonStyleFor<ButtonVariant::Tonal>::Default());
  CHECK(ThemeDefinitionValue<OutlinedButtonStyle>(theme) == ButtonStyleFor<ButtonVariant::Outlined>::Default());
  CHECK(ThemeDefinitionValue<TextButtonStyle>(theme) == ButtonStyleFor<ButtonVariant::Text>::Default());

  static State<ButtonVariant> variant;
  static State<bool> enabled;
  static State<Color> accent;
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    variant = UseState(ButtonVariant::Filled);
    enabled = UseState(true);
    accent = UseState(Color::Rgb(15, 125, 100));
    return MaterialTheme {
      Scope([]() -> View {
        auto outlined = UseEnvironment<OutlinedButtonStyle>();
        outlined.normal.foreground = accent;
        outlined.disabled.foreground = Color::Black();
        ThemeDefinition local;
        local.Set(std::move(outlined)).Set(TextButtonStyle{.normal = {.foreground = Color::White()}});
        return Theme {
          std::move(local),
          Button("Action").With(Enabled{enabled}).Variant(variant),
        };
      }),
    };
  }, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 64.0F}});
  const auto check_label = [&](Color expected) {
    const auto* text = FindText(runtime.BuildFrame(), "Action");
    REQUIRE(text);
    CHECK(text->style.foreground == expected);
  };
  const auto colors = MaterialLightThemeSpec().colors;
  check_label(colors.on_primary);
  const auto* button = FindMountedText(*runtime.RootNode(), "Action");
  REQUIRE(button);
  const auto identity = button->identity;
  variant = ButtonVariant::Outlined;
  check_label(accent);
  CHECK(FindBorderWithColor(runtime.BuildFrame(), colors.outline));
  accent = Color::Rgb(180, 60, 80);
  check_label(accent);
  enabled = false;
  check_label(Color::Black());
  enabled = true;
  variant = ButtonVariant::Tonal;
  check_label(colors.on_secondary_container);
  variant = ButtonVariant::Text;
  check_label(Color::White());
  variant = ButtonVariant::Filled;
  check_label(colors.on_primary);
  const auto* current = FindMountedText(*runtime.RootNode(), "Action");
  REQUIRE(current);
  CHECK(current->identity == identity);
}

TEST_CASE("Huxer presentation motion follows the surface") {
  for (const auto& spec : {HuxerLightThemeSpec(), HuxerDarkThemeSpec()}) {
    const auto theme = HuxerThemeDefinition(spec);
    const auto popup = ThemeDefinitionValue<PopupStyle>(theme);
    REQUIRE(popup == PopupStyle::Default());
    REQUIRE(popup.motion.has_value());
    REQUIRE(popup.motion == ThemeDefinitionValue<MenuStyle>(theme).motion);
    REQUIRE(popup.motion->enter == PresentationEffect{TweenSpec{0.19, spec.motion.enter}}
                                       .Opacity(0.0F, TweenSpec{0.105, spec.motion.enter})
                                       .Scale(0.96F));
    REQUIRE(ThemeDefinitionValue<ToastStyle>(theme).motion->enter ==
            PresentationEffect{spec.motion.responsive}.Opacity(0.0F, TweenSpec{0.11, spec.motion.enter})
                .Offset({0.0F, 14.0F}));
    REQUIRE(ThemeDefinitionValue<SnackBarStyle>(theme).motion->enter ==
            PresentationEffect{spec.motion.gentle}.Opacity(0.0F, TweenSpec{0.13, spec.motion.enter})
                .Offset({0.0F, 18.0F}));
    const auto sheet = ThemeDefinitionValue<BottomSheetStyle>(theme);
    const auto drawer = ThemeDefinitionValue<DrawerStyle>(theme);
    REQUIRE(drawer.motion.has_value());
    REQUIRE(drawer.motion->open == sheet.enter);
    REQUIRE(sheet.hidden_opacity == 1.0F);
    REQUIRE(sheet.scrim_motion.has_value());
    REQUIRE(drawer.motion->scrim_motion == sheet.scrim_motion);
    REQUIRE(ThemeDefinitionValue<DialogStyle>(theme).scrim_motion == sheet.scrim_motion);
    REQUIRE(std::get<TweenSpec>(drawer.motion->close) == TweenSpec{0.21, spec.motion.exit});
    REQUIRE(std::get<TweenSpec>(sheet.exit) == TweenSpec{0.215, spec.motion.exit});
    REQUIRE(std::holds_alternative<SpringSpec>(sheet.settle_motion.value()));
  }
}

TEST_CASE("Compact control styles preserve the palette, typography and interaction feedback", "[control-density]") {
  const bool material = GENERATE(false, true);
  const bool dark = GENERATE(false, true);
  CAPTURE(material, dark);
  auto spec = material ? (dark ? MaterialDarkThemeSpec() : MaterialLightThemeSpec())
                       : (dark ? HuxerDarkThemeSpec() : HuxerLightThemeSpec());
  const auto definition = [&] { return material ? MaterialThemeDefinition(spec) : HuxerThemeDefinition(spec); };
  REQUIRE(spec.control_density == ControlDensity::Standard);
  const auto standard = definition();
  spec.control_density = ControlDensity::Compact;
  const auto compact = definition();
  CHECK(ThemeDefinitionValue<ThemeSpec>(compact) == spec);
  const auto check_button = [&]<class Style>(const Style& after) {
    const auto before = ThemeDefinitionValue<Style>(standard);
    CHECK(after.padding.Vertical() < before.padding.Vertical());
    CHECK(after.minimum_height == 30.0F);
    CHECK(after.label_style == before.label_style);
    CHECK(after.normal == before.normal);
    CHECK(after.disabled == before.disabled);
    CHECK(after.indication == before.indication);
  };
  check_button(ThemeDefinitionValue<ButtonStyle>(compact));
  check_button(ThemeDefinitionValue<TonalButtonStyle>(compact));
  check_button(ThemeDefinitionValue<OutlinedButtonStyle>(compact));
  check_button(ThemeDefinitionValue<TextButtonStyle>(compact));

  const auto select = ThemeDefinitionValue<SelectStyle>(compact);
  const auto combo = ThemeDefinitionValue<ComboBoxStyle>(compact);
  const auto menu = ThemeDefinitionValue<MenuStyle>(compact);
  CHECK(menu.minimum_item_height == 28.0F);
  CHECK(select.minimum_item_height == menu.minimum_item_height);
  CHECK(combo.minimum_item_height == menu.minimum_item_height);
  CHECK(select.item_padding == menu.item_padding);
  CHECK(combo.item_padding == menu.item_padding);
  CHECK(ThemeDefinitionValue<TreeViewStyle>(compact).item_extent == 28.0F);
  CHECK(ThemeDefinitionValue<IconButtonStyle>(compact).state_layer_size <= 28.0F);
  CHECK(ThemeDefinitionValue<CheckboxStyle>(compact).state_layer_size <= 24.0F);
  CHECK(ThemeDefinitionValue<RadioButtonStyle>(compact).state_layer_size <= 24.0F);
}

TEST_CASE("Compact controls shrink together without overriding explicit sizes", "[control-density]") {
  static bool material;
  material = GENERATE(false, true);
  CAPTURE(material);
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{[]() -> View {
    auto spec = material ? MaterialLightThemeSpec() : HuxerLightThemeSpec();
    spec.control_density = ControlDensity::Compact;
    const auto icon = ImageAsset::FromEncoded(MakeTestPng(16, 16));
    View content = Column {
      Button(icon, "Save"),
      IconButton(icon, "Open"),
      Chip(icon, "Tag"),
      SegmentedButton({"Day", "Week"}, 0),
      Tabs({"One", "Two"}, 0),
      TextField(TextEditingValue{}),
      Select(std::array{"One", "Two"}, 0, [](const char* item) { return Text(item); }),
      ComboBox(TextEditingValue{}, {"One", "Two"}),
      SpinBox(1.0),
      Checkbox(false),
      RadioButton(true),
      Switch(false),
      Button("Small").With(Frame{.height = 26.0F}),
      Button("Tall").With(Padding(12.0F)),
    };
    return material ? View{MaterialTheme {spec, content}} : View{HuxerTheme {spec, content}};
  }, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 720.0F}});
  runtime.BuildFrame();
  const auto& controls = runtime.RootNode()->children.front()->children;
  REQUIRE(controls.size() == 14);
  CHECK(controls[0]->bounds.height == 30.0F);
  CHECK(controls[1]->measured_size == Size{28.0F, 28.0F});
  CHECK(controls[2]->bounds.height == 26.0F);
  CHECK(controls[3]->bounds.height == 30.0F);
  for (std::size_t i = 4; i <= 8; ++i) {
    CAPTURE(i);
    CHECK(controls[i]->bounds.height == 32.0F);
  }
  CHECK(controls[9]->measured_size == Size{24.0F, 24.0F});
  CHECK(controls[10]->measured_size == Size{24.0F, 24.0F});
  CHECK(controls[11]->bounds.height == (material ? 28.0F : 24.0F));
  CHECK(controls[12]->bounds.height == 26.0F);
  CHECK(controls[13]->bounds.height == 44.0F);
}

TEST_CASE("A local style keeps its size when the inherited density changes", "[control-density]") {
  static State<ControlDensity> density;
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    density = UseState(ControlDensity::Standard);
    auto spec = HuxerLightThemeSpec();
    spec.control_density = density;
    auto custom = ButtonStyle::Default();
    custom.minimum_height = 50.0F;
    return Theme {
      ThemeDefinition{spec}.Set(custom),
      Scope([]() -> View {
        return Column {
          Text(UseTheme().control_density == ControlDensity::Compact ? "Compact" : "Standard"),
          Button("Custom"),
          Button("Default").Variant(ButtonVariant::Outlined),
        };
      }),
    };
  }, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 180.0F}});
  const auto check = [&](const char* label, float height) {
    const auto& scene = runtime.BuildFrame();
    REQUIRE(FindText(scene, label) != nullptr);
    const auto& controls = runtime.RootNode()->children.front()->children.front()->children;
    REQUIRE(controls.size() == 3);
    CHECK(controls[1]->bounds.height == 50.0F);
    CHECK(controls[2]->bounds.height == height);
  };
  check("Standard", 40.0F);
  density = ControlDensity::Compact;
  check("Compact", 30.0F);
  density = ControlDensity::Standard;
  check("Standard", 40.0F);
}

TEST_CASE("Built-in themes respect reduced motion for presentation surfaces", "[reduced-motion]") {
  const bool material = GENERATE(false, true);
  const bool dark = GENERATE(false, true);
  CAPTURE(material, dark);
  auto spec = material ? (dark ? MaterialDarkThemeSpec() : MaterialLightThemeSpec())
                       : (dark ? HuxerDarkThemeSpec() : HuxerLightThemeSpec());
  const auto definition = [&] { return material ? MaterialThemeDefinition(spec) : HuxerThemeDefinition(spec); };
  const auto normal = definition();
  CHECK(ThemeDefinitionValue<PopupStyle>(normal).motion);
  CHECK(ThemeDefinitionValue<MenuStyle>(normal).motion == ThemeDefinitionValue<PopupStyle>(normal).motion);
  CHECK(ThemeDefinitionValue<DialogStyle>(normal).motion);
  CHECK(ThemeDefinitionValue<ToastStyle>(normal).motion);
  CHECK(ThemeDefinitionValue<SnackBarStyle>(normal).motion);
  if (material) {
    const auto sheet = ThemeDefinitionValue<BottomSheetStyle>(normal);
    CHECK(std::get<TweenSpec>(sheet.enter).duration == spec.motion.slow);
    CHECK(std::get<TweenSpec>(sheet.exit).duration == spec.motion.normal);
    CHECK_FALSE(sheet.settle_motion);
  }

  spec.motion.reduced_motion = true;
  const auto reduced = definition();
  CHECK_FALSE(ThemeDefinitionValue<PopupStyle>(reduced).motion);
  CHECK_FALSE(ThemeDefinitionValue<MenuStyle>(reduced).motion);
  CHECK_FALSE(ThemeDefinitionValue<DialogStyle>(reduced).motion);
  CHECK_FALSE(ThemeDefinitionValue<ToastStyle>(reduced).motion);
  CHECK_FALSE(ThemeDefinitionValue<SnackBarStyle>(reduced).motion);
  CHECK_FALSE(ThemeDefinitionValue<DrawerStyle>(reduced).motion);
  const auto sheet = ThemeDefinitionValue<BottomSheetStyle>(reduced);
  CHECK(std::holds_alternative<SnapSpec>(sheet.enter));
  CHECK(std::holds_alternative<SnapSpec>(sheet.exit));
  CHECK(sheet.settle_motion.has_value() == !material);
  CHECK(std::holds_alternative<SnapSpec>(sheet.settle_motion.value_or(sheet.enter)));
}

TEST_CASE("Huxer menu, choice and tree rows share interaction feedback") {
  for (const auto& theme : {HuxerThemeDefinition(), HuxerDarkThemeDefinition()}) {
    const auto menu = ThemeDefinitionValue<MenuStyle>(theme);
    const auto select = ThemeDefinitionValue<SelectStyle>(theme);
    const auto combo = ThemeDefinitionValue<ComboBoxStyle>(theme);
    const auto tree = ThemeDefinitionValue<TreeViewStyle>(theme);
    REQUIRE(menu.separator_mode == MenuSeparatorMode::BetweenSections);
    REQUIRE(menu.item_corner_radii == CornerRadii{8.0F});
    REQUIRE(select.item_corner_radii == menu.item_corner_radii);
    REQUIRE(combo.item_corner_radii == menu.item_corner_radii);
    REQUIRE(tree.item_corner_radii == menu.item_corner_radii);
    REQUIRE(select.item_indication == menu.item_indication);
    REQUIRE(combo.item_indication == menu.item_indication);
    REQUIRE(tree.indication == menu.item_indication);
    REQUIRE(select.minimum_item_height == menu.minimum_item_height);
    REQUIRE(combo.minimum_item_height == menu.minimum_item_height);
    REQUIRE(combo.active_item_background == select.active_item_background);
    REQUIRE(tree.active_background == select.active_item_background);
    REQUIRE(tree.selected_background == select.selected_item_background);
  }
  const auto material = MaterialThemeDefinition();
  REQUIRE(ThemeDefinitionValue<MenuStyle>(material).item_corner_radii == CornerRadii{});
  REQUIRE(ThemeDefinitionValue<SelectStyle>(material).item_corner_radii == CornerRadii{});
  REQUIRE(ThemeDefinitionValue<ComboBoxStyle>(material).item_corner_radii == CornerRadii{});
  REQUIRE(ThemeDefinitionValue<TreeViewStyle>(material).item_corner_radii == CornerRadii{});
}

TEST_CASE("Huxer Design filters floating surfaces only and can switch to opaque materials") {
  for (const auto& spec : {HuxerLightThemeSpec(), HuxerDarkThemeSpec()}) {
    for (const bool glass : {true, false}) {
      const auto definition = glass ? HuxerThemeDefinition(spec) : HuxerThemeDefinition(spec, {.glass = false});
      const auto check = [glass](const SurfaceStyle& surface) {
        REQUIRE(surface.backdrop.has_value() == glass);
        REQUIRE(surface.background.has_value());
        const auto* color = SolidFillColor(*surface.background);
        REQUIRE(color != nullptr);
        REQUIRE((color->alpha < 1.0F) == glass);
      };
      check(ThemeDefinitionValue<MenuStyle>(definition).surface);
      check(ThemeDefinitionValue<DialogStyle>(definition).surface);
      check(ThemeDefinitionValue<BottomSheetStyle>(definition).surface);
      check(ThemeDefinitionValue<TooltipStyle>(definition).surface);
      check(ThemeDefinitionValue<ToastStyle>(definition).surface);
      check(ThemeDefinitionValue<SnackBarStyle>(definition).surface);
      check(ThemeDefinitionValue<SelectStyle>(definition).popup_surface);
      check(ThemeDefinitionValue<ComboBoxStyle>(definition).popup_surface);
      check(ThemeDefinitionValue<TopAppBarStyle>(definition).surface);
      check(ThemeDefinitionValue<NavigationBarStyle>(definition).surface);
      REQUIRE_FALSE(ThemeDefinitionValue<ButtonStyle>(definition).normal.backdrop);
      REQUIRE_FALSE(ThemeDefinitionValue<SurfaceStyle>(definition).backdrop);
      const auto dialog = ThemeDefinitionValue<DialogStyle>(definition);
      REQUIRE(dialog.motion.has_value());
      REQUIRE(dialog.positive_action_indication.press.has_value());
      REQUIRE(dialog.negative_action_indication.press.has_value());
      REQUIRE(ThemeDefinitionValue<MenuStyle>(definition).item_indication.press.has_value());
    }
  }
  REQUIRE_FALSE(ThemeDefinitionValue<MenuStyle>(MaterialThemeDefinition()).surface.backdrop);
}

TEST_CASE("TestHuxerThemeHoverAndPressedIndication") {
  const ThemeSpec light = huxerui::HuxerLightThemeSpec();
  const ThemeSpec dark = huxerui::HuxerDarkThemeSpec();
  const Color* light_hover = LayerFillColor(light.interactions.indication.hover);
  const Color* light_press = LayerFillColor(light.interactions.indication.press);
  const Color* dark_hover = LayerFillColor(dark.interactions.indication.hover);
  const Color* dark_press = LayerFillColor(dark.interactions.indication.press);
  REQUIRE(light_hover != nullptr);
  REQUIRE(light_press != nullptr);
  REQUIRE(dark_hover != nullptr);
  REQUIRE(dark_press != nullptr);
  REQUIRE(light_hover->alpha > 0.0F);
  REQUIRE(light_press->alpha > light_hover->alpha);
  REQUIRE(dark_hover->alpha > 0.0F);
  REQUIRE(dark_press->alpha > dark_hover->alpha);
  REQUIRE(light.interactions.focus_ring.width == 2.0F);
  REQUIRE(light.interactions.focus_ring.offset == 2.0F);

  const auto button_style = ThemeDefinitionValue<ButtonStyle>(HuxerThemeDefinition());
  REQUIRE(button_style == ButtonStyle::Default());
  const Color* button_hover = LayerFillColor(button_style.indication->hover);
  const Color* button_press = LayerFillColor(button_style.indication->press);
  REQUIRE(button_hover != nullptr);
  REQUIRE(button_press != nullptr);

  TestPlatform platform;
  UiWindow runtime{HuxerThemeInteractionApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  const FlattenedScene& initial = runtime.BuildFrame();
  const DrawTextCommand* button = FindText(initial, "huxer interaction");
  REQUIRE(button != nullptr);
  const Point pointer{
      button->rect.x + button->rect.width * 0.5F,
      button->rect.y + button->rect.height * 0.5F,
  };

  runtime.HandlePointerEvent(PointerEvent{
      PointerEventType::Move,
      105,
      pointer,
  });
  runtime.BuildFrame();
  platform.AdvanceTime(light.motion.fast);
  const FlattenedScene& hovered = runtime.BuildFrame();
  REQUIRE(FindRectWithColor(hovered, *button_hover) != nullptr);

  runtime.HandlePointerEvent(PointerEvent{
      PointerEventType::Down,
      105,
      pointer,
  });
  runtime.BuildFrame();
  platform.AdvanceTime(light.motion.fast);
  const FlattenedScene& pressed = runtime.BuildFrame();
  REQUIRE(FindRectWithColor(pressed, *button_press) != nullptr);
}

TEST_CASE("TestMaterialThemeDefinitionsAndIndication") {
  const ThemeSpec light = huxerui::MaterialLightThemeSpec();
  const ThemeSpec dark = huxerui::MaterialDarkThemeSpec();
  REQUIRE(light.colors.primary.red == Color::Rgb(103, 80, 164).red);
  REQUIRE(dark.colors.primary.blue == Color::Rgb(208, 188, 255).blue);
  REQUIRE(light.typography.title_large == 22.0F);
  REQUIRE(light.shapes.extra_large == 28.0F);
  REQUIRE(light.elevation.medium == 3.0F);
  REQUIRE(light.interactions.indication.ripple.has_value());
  REQUIRE(light.interactions.focus_ring.color == light.colors.secondary);
  REQUIRE(light.interactions.focus_ring.width == 3.0F);
  REQUIRE(light.interactions.focus_ring.offset == 2.0F);
  const TweenSpec& ripple_expansion = std::get<TweenSpec>(light.interactions.indication.ripple->expansion);
  const TweenSpec& ripple_fade = std::get<TweenSpec>(light.interactions.indication.ripple->fade_out);
  REQUIRE(std::get<Easing>(ripple_expansion.easing) == Easing::Linear);
  REQUIRE(std::get<Easing>(ripple_fade.easing) == Easing::Linear);

  const ThemeDefinition definition = huxerui::MaterialThemeDefinition();
  const ButtonStyle button_style = ThemeDefinitionValue<ButtonStyle>(definition);
  REQUIRE(button_style.normal.corner_radii == CornerRadii{20.0F});
  REQUIRE(button_style.padding.left == 24.0F);
  REQUIRE(button_style.padding.top == 8.0F);
  REQUIRE(button_style.minimum_width == 58.0F);
  REQUIRE(button_style.minimum_height == 40.0F);
  REQUIRE(button_style.indication.has_value());
  REQUIRE(button_style.indication->ripple.has_value());
  const RippleEffect& button_ripple = *button_style.indication->ripple;
  REQUIRE(button_ripple.color.red == light.colors.on_primary.red);

  const IconButtonStyle icon_button_style = ThemeDefinitionValue<IconButtonStyle>(definition);
  REQUIRE(icon_button_style.normal.foreground == light.colors.on_surface_variant);
  REQUIRE(icon_button_style.icon_size == 24.0F);
  REQUIRE(icon_button_style.minimum_interactive_size == 48.0F);
  REQUIRE(icon_button_style.state_layer_size == 40.0F);
  REQUIRE(icon_button_style.normal.corner_radii == CornerRadii{24.0F});
  REQUIRE(icon_button_style.indication.has_value());
  REQUIRE(icon_button_style.indication->ripple.has_value());
  const RippleEffect& icon_button_ripple = *icon_button_style.indication->ripple;
  REQUIRE(icon_button_ripple.color.red == light.colors.on_surface_variant.red);
  REQUIRE(icon_button_ripple.color.green == light.colors.on_surface_variant.green);
  REQUIRE(icon_button_ripple.color.blue == light.colors.on_surface_variant.blue);
  REQUIRE(icon_button_ripple.color.alpha == light.colors.on_surface_variant.alpha * 0.12F);

  const CheckboxStyle checkbox_style = ThemeDefinitionValue<CheckboxStyle>(definition);
  REQUIRE(checkbox_style.size == 18.0F);
  REQUIRE(checkbox_style.minimum_interactive_size == 48.0F);
  REQUIRE(checkbox_style.corner_radii == CornerRadii{2.0F});
  REQUIRE(SolidFillColor(checkbox_style.checked_background) != nullptr);
  REQUIRE(SolidFillColor(checkbox_style.checked_background)->red == light.colors.primary.red);

  const ChipStyle chip_style = ThemeDefinitionValue<ChipStyle>(definition);
  REQUIRE(SolidFillColor(*chip_style.normal.background) != nullptr);
  REQUIRE(*SolidFillColor(*chip_style.normal.background) == Color::Transparent());
  REQUIRE(SolidFillColor(*chip_style.selected.background) != nullptr);
  REQUIRE(*SolidFillColor(*chip_style.selected.background) == light.colors.secondary_container);
  REQUIRE(chip_style.label_style.foreground == light.colors.on_surface_variant);
  REQUIRE(chip_style.selected.foreground == light.colors.on_secondary_container);
  REQUIRE(chip_style.icon_size == 18.0F);
  REQUIRE(chip_style.icon_spacing == light.spacing.small);
  REQUIRE(chip_style.minimum_height == 32.0F);
  REQUIRE(chip_style.normal.corner_radii == CornerRadii{light.shapes.small});
  REQUIRE(chip_style.normal.border->color == light.colors.outline);
  REQUIRE(chip_style.indication.has_value());
  REQUIRE(chip_style.selected_indication.has_value());
  REQUIRE(chip_style.selected_indication->ripple.has_value());
  REQUIRE(chip_style.selected_indication->ripple->color.red == light.colors.on_secondary_container.red);

  const SegmentedButtonStyle segmented_button_style = ThemeDefinitionValue<SegmentedButtonStyle>(definition);
  REQUIRE(SolidFillColor(segmented_button_style.background) != nullptr);
  REQUIRE(*SolidFillColor(segmented_button_style.background) == Color::Transparent());
  REQUIRE(SolidFillColor(segmented_button_style.selected_background) != nullptr);
  REQUIRE(*SolidFillColor(segmented_button_style.selected_background) == light.colors.secondary_container);
  REQUIRE(segmented_button_style.selected_label == light.colors.on_secondary_container);
  REQUIRE(segmented_button_style.icon_size == 18.0F);
  REQUIRE(segmented_button_style.icon_spacing == light.spacing.small);
  REQUIRE(segmented_button_style.minimum_height == 40.0F);
  REQUIRE(segmented_button_style.corner_radii == CornerRadii{20.0F});
  REQUIRE(segmented_button_style.border.color == light.colors.outline);
  REQUIRE(segmented_button_style.indication.has_value());
  REQUIRE(segmented_button_style.selected_indication.has_value());

  const DividerStyle divider_style = ThemeDefinitionValue<DividerStyle>(definition);
  REQUIRE(divider_style.color.red == light.colors.outline.red);
  REQUIRE(divider_style.color.alpha == light.colors.outline.alpha * 0.4F);
  REQUIRE(divider_style.thickness == 1.0F);

  const RadioButtonStyle radio_button_style = ThemeDefinitionValue<RadioButtonStyle>(definition);
  REQUIRE(radio_button_style.size == 20.0F);
  REQUIRE(radio_button_style.minimum_interactive_size == 48.0F);
  REQUIRE(radio_button_style.state_layer_size == 40.0F);
  REQUIRE(radio_button_style.selected_color.red == light.colors.primary.red);
  REQUIRE(radio_button_style.unselected_color.red == light.colors.on_surface_variant.red);

  const SwitchStyle switch_style = ThemeDefinitionValue<SwitchStyle>(definition);
  REQUIRE(switch_style.width == 52.0F);
  REQUIRE(switch_style.height == 32.0F);
  REQUIRE(switch_style.unchecked_thumb_radius == 8.0F);
  REQUIRE(switch_style.checked_thumb_radius == 12.0F);

  const ProgressCircleStyle progress_circle_style = ThemeDefinitionValue<ProgressCircleStyle>(definition);
  REQUIRE(progress_circle_style.size == 40.0F);
  REQUIRE(progress_circle_style.stroke_width == 4.0F);
  REQUIRE(progress_circle_style.track_color == light.colors.secondary_container);
  REQUIRE(progress_circle_style.indeterminate_track_color == Color::Transparent());
  REQUIRE(progress_circle_style.indicator_color.red == light.colors.primary.red);
  REQUIRE(progress_circle_style.track_gap == 4.0F);
  REQUIRE(progress_circle_style.indeterminate_motion == huxerui::ProgressCircleIndeterminateMotion::PulsingArc);
  REQUIRE(progress_circle_style.minimum_indeterminate_arc_fraction == 0.1F);
  REQUIRE(progress_circle_style.maximum_indeterminate_arc_fraction == 0.87F);
  REQUIRE(progress_circle_style.animation_duration == 6.0);

  const ProgressBarStyle progress_bar_style = ThemeDefinitionValue<ProgressBarStyle>(definition);
  REQUIRE(progress_bar_style.width == 240.0F);
  REQUIRE(progress_bar_style.height == 4.0F);
  REQUIRE(progress_bar_style.track_color == light.colors.secondary_container);
  REQUIRE(progress_bar_style.indicator == light.colors.primary);
  REQUIRE(progress_bar_style.track_gap == 4.0F);
  REQUIRE(progress_bar_style.stop_indicator_size == 4.0F);
  REQUIRE(progress_bar_style.indeterminate_motion == huxerui::ProgressBarIndeterminateMotion::Segmented);
  REQUIRE(progress_bar_style.animation_duration == 1.75);

  const SliderStyle slider_style = ThemeDefinitionValue<SliderStyle>(definition);
  REQUIRE(slider_style.width == 160.0F);
  REQUIRE(slider_style.height == 48.0F);
  REQUIRE(slider_style.track_height == 16.0F);
  REQUIRE(slider_style.thumb_width == 4.0F);
  REQUIRE(slider_style.thumb_height == 44.0F);
  REQUIRE(slider_style.pressed_thumb_width == 2.0F);
  REQUIRE(slider_style.thumb_track_gap == 6.0F);
  REQUIRE(slider_style.stop_indicator_size == 4.0F);
  REQUIRE(slider_style.tick_size == 4.0F);
  REQUIRE(slider_style.active_track == light.colors.primary);
  REQUIRE(slider_style.inactive_track == light.colors.secondary_container);
  REQUIRE(slider_style.disabled_active_track.alpha == 0.38F);
  REQUIRE(slider_style.disabled_inactive_track.alpha == 0.12F);
  REQUIRE(slider_style.disabled_thumb.alpha == 0.38F);
  REQUIRE(slider_style.focus_ring.has_value());
  REQUIRE(slider_style.focus_ring->width == 0.0F);
  const huxerui::ToastStyle toast_style = ThemeDefinitionValue<huxerui::ToastStyle>(definition);
  REQUIRE(SolidFillColor(*toast_style.surface.background) != nullptr);
  REQUIRE(SolidFillColor(*toast_style.surface.background)->red == Color::Rgb(50, 47, 53).red);

  const huxerui::SnackBarStyle snack_bar_style = ThemeDefinitionValue<huxerui::SnackBarStyle>(definition);
  REQUIRE(SolidFillColor(*snack_bar_style.surface.background) != nullptr);
  REQUIRE(*SolidFillColor(*snack_bar_style.surface.background) == light.colors.inverse_surface);
  REQUIRE(snack_bar_style.action_text_style.foreground == light.colors.primary);
  REQUIRE(snack_bar_style.motion.has_value());

  const huxerui::TooltipStyle tooltip_style = ThemeDefinitionValue<huxerui::TooltipStyle>(definition);
  REQUIRE(SolidFillColor(*tooltip_style.surface.background) != nullptr);
  REQUIRE(*SolidFillColor(*tooltip_style.surface.background) == light.colors.inverse_surface);
  REQUIRE(tooltip_style.text_style.foreground == light.colors.inverse_on_surface);
  REQUIRE(tooltip_style.maximum_width == 200.0F);
  REQUIRE(tooltip_style.surface.shadow == Shadow{});

  const huxerui::DialogStyle dialog_style = ThemeDefinitionValue<huxerui::DialogStyle>(definition);
  REQUIRE(dialog_style.scrim.alpha == light.colors.scrim.alpha);
  REQUIRE(dialog_style.surface.shadow->offset == Point{});
  REQUIRE(dialog_style.surface.shadow->blur_radius == light.elevation.medium * 4.0F);
  REQUIRE(dialog_style.minimum_width == 280.0F);
  REQUIRE(dialog_style.surface.shadow->spread == 0.0F);
  REQUIRE(dialog_style.motion.has_value());
  REQUIRE(dialog_style.motion->enter == PresentationEffect{TweenSpec{light.motion.normal}}.Opacity(0.0F).Scale(0.94F));
  REQUIRE(dialog_style.motion->exit == PresentationEffect{TweenSpec{light.motion.fast}}.Opacity(0.0F).Scale(0.94F));
  REQUIRE(dialog_style.positive_action_indication.ripple.has_value());
  REQUIRE(dialog_style.positive_action_indication.ripple->color.red == light.colors.primary.red);
  REQUIRE(dialog_style.positive_action_indication.ripple->color.alpha < light.colors.primary.alpha);

  const huxerui::BottomSheetStyle bottom_sheet_style = ThemeDefinitionValue<huxerui::BottomSheetStyle>(definition);
  REQUIRE(SolidFillColor(*bottom_sheet_style.surface.background) != nullptr);
  REQUIRE(SolidFillColor(*bottom_sheet_style.surface.background)->red == light.colors.surface_container_low.red);

  const huxerui::PopupStyle popup_style = ThemeDefinitionValue<huxerui::PopupStyle>(definition);
  REQUIRE(popup_style.motion.has_value());
  REQUIRE(popup_style.motion->enter == PresentationEffect{TweenSpec{light.motion.fast}}.Opacity(0.0F).Scale(0.96F));
  REQUIRE(popup_style.motion->exit == PresentationEffect{TweenSpec{light.motion.fast}}.Opacity(0.0F).Scale(0.96F));

  const huxerui::MenuStyle menu_style = ThemeDefinitionValue<huxerui::MenuStyle>(definition);
  Color expected_material_shortcut = light.colors.on_surface_variant;
  expected_material_shortcut.alpha *= 0.68F;
  REQUIRE(menu_style.separator_mode == huxerui::MenuSeparatorMode::None);
  REQUIRE(menu_style.shortcut_foreground == expected_material_shortcut);
  REQUIRE(menu_style.shortcut_spacing == light.spacing.large);
  REQUIRE(menu_style.icon_tint == light.colors.on_surface_variant);
  REQUIRE(menu_style.content_padding == EdgeInsets{});
  REQUIRE(menu_style.minimum_width == 112.0F);
  REQUIRE(menu_style.minimum_item_height == 48.0F);
  REQUIRE(menu_style.motion.has_value());
  REQUIRE(menu_style.item_indication.ripple.has_value());

  const huxerui::ScrollBarStyle scroll_bar_style = ThemeDefinitionValue<huxerui::ScrollBarStyle>(definition);
  REQUIRE(scroll_bar_style.thickness == 4.0F);
  REQUIRE(scroll_bar_style.corner_radius == 2.0F);

  ThemeSpec brand = light;
  brand.colors.primary = Color::Rgb(20, 110, 90);
  const ThemeDefinition brand_definition = huxerui::MaterialThemeDefinition(brand);
  const ButtonStyle brand_button_style = ThemeDefinitionValue<ButtonStyle>(brand_definition);
  REQUIRE(SolidFillColor(*brand_button_style.normal.background) != nullptr);
  REQUIRE(SolidFillColor(*brand_button_style.normal.background)->green == brand.colors.primary.green);

  const ThemeDefinition dark_definition = huxerui::MaterialDarkThemeDefinition();
  const DialogStyle dark_dialog_style = ThemeDefinitionValue<DialogStyle>(dark_definition);
  REQUIRE(SolidFillColor(*dark_dialog_style.surface.background) != nullptr);
  REQUIRE(SolidFillColor(*dark_dialog_style.surface.background)->red == dark.colors.surface_container_high.red);

  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{MaterialThemeApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 80.0F}});
  const FlattenedScene& initial = runtime.BuildFrame();
  const DrawTextCommand* button = FindText(initial, "material button");
  REQUIRE(button != nullptr);
  REQUIRE(button->style.foreground.red == light.colors.on_primary.red);
  REQUIRE(button->style.font.Size() == light.typography.label_large);
  const DrawRectCommand* background = FindRect(initial, button->rect);
  REQUIRE(background != nullptr);
  REQUIRE(SolidBrushColor(background->brush) != nullptr);
  REQUIRE(SolidBrushColor(background->brush)->red == light.colors.primary.red);
  REQUIRE(background->corner_radii == 20.0F);

  const Point pointer{
      button->rect.x + button->rect.width * 0.5F,
      button->rect.y + button->rect.height * 0.5F,
  };
  runtime.HandlePointerEvent(PointerEvent{
      PointerEventType::Move,
      110,
      pointer,
  });
  runtime.BuildFrame();
  platform.AdvanceTime(light.motion.fast);
  const FlattenedScene& hovered = runtime.BuildFrame();
  const Color* button_hover = LayerFillColor(button_style.indication->hover);
  REQUIRE(button_hover != nullptr);
  REQUIRE(FindRectWithColor(hovered, *button_hover) != nullptr);

  runtime.HandlePointerEvent(PointerEvent{
      PointerEventType::Down,
      110,
      pointer,
  });
  runtime.BuildFrame();
  platform.AdvanceTime(light.motion.slow * 0.5);
  const FlattenedScene& pressed = runtime.BuildFrame();
  const huxerui::DrawCircleCommand* ripple = nullptr;
  const PushClipCommand* ripple_clip = nullptr;
  for (const auto& command : pressed.Commands()) {
    if (const auto* clip = std::get_if<PushClipCommand>(&command); clip && clip->corner_radii != CornerRadii{}) {
      ripple_clip = clip;
    }
    const auto* circle = std::get_if<huxerui::DrawCircleCommand>(&command);
    if (circle && circle->color.alpha > 0.0F) {
      ripple = circle;
      break;
    }
  }
  REQUIRE(ripple != nullptr);
  REQUIRE(ripple_clip != nullptr);
  REQUIRE(ripple_clip->corner_radii == 20.0F);
  REQUIRE(ripple->radius > 0.0F);
  REQUIRE(ripple->color == button_ripple.color);

  runtime.HandlePointerEvent(PointerEvent{
      PointerEventType::Up,
      110,
      pointer,
  });
  runtime.BuildFrame();
  platform.AdvanceTime(light.motion.normal);
  runtime.BuildFrame();

  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Tab,
  });
  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Space,
  });
  runtime.BuildFrame();
  platform.AdvanceTime(light.motion.slow * 0.5);
  const FlattenedScene& keyboard_pressed = runtime.BuildFrame();
  const huxerui::DrawCircleCommand* keyboard_ripple = nullptr;
  for (const auto& command : keyboard_pressed.Commands()) {
    const auto* circle = std::get_if<huxerui::DrawCircleCommand>(&command);
    if (circle && circle->radius > 0.0F) {
      keyboard_ripple = circle;
      break;
    }
  }
  REQUIRE(keyboard_ripple != nullptr);
  REQUIRE(std::abs(keyboard_ripple->center.x - pointer.x) < 0.01F);
  REQUIRE(std::abs(keyboard_ripple->center.y - pointer.y) < 0.01F);
  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Up,
      .key = Key::Space,
  });

  TestPlatform dark_runtime_platform{platform.platform_resources};
  UiWindow dark_runtime{MaterialDarkThemeApp, dark_runtime_platform};
  dark_runtime.SetWindowMetrics({.viewport = {240.0F, 80.0F}});
  const FlattenedScene& dark_display = dark_runtime.BuildFrame();
  const DrawTextCommand* dark_button = FindText(dark_display, "material dark button");
  REQUIRE(dark_button != nullptr);
  const DrawRectCommand* dark_background = FindRect(dark_display, dark_button->rect);
  REQUIRE(dark_background != nullptr);
  REQUIRE(SolidBrushColor(dark_background->brush) != nullptr);
  REQUIRE(SolidBrushColor(dark_background->brush)->red == dark.colors.primary.red);

  TestPlatform toggle_runtime_platform{platform.platform_resources};
  UiWindow toggle_runtime{MaterialToggleApp, toggle_runtime_platform};
  toggle_runtime.SetWindowMetrics({.viewport = {200.0F, 64.0F}});
  toggle_runtime.BuildFrame();
  const detail::MountedNode* toggle_root = toggle_runtime.RootNode();
  REQUIRE(toggle_root != nullptr);
  const detail::MountedNode* material_checkbox = FindMountedKind(*toggle_root, detail::NodeKind::Checkbox);
  const detail::MountedNode* material_radio = FindMountedKind(*toggle_root, detail::NodeKind::RadioButton);
  const detail::MountedNode* material_switch = FindMountedKind(*toggle_root, detail::NodeKind::Switch);
  REQUIRE(material_checkbox != nullptr);
  REQUIRE(material_radio != nullptr);
  REQUIRE(material_switch != nullptr);
  REQUIRE(material_checkbox->measured_size == Size{48.0F, 48.0F});
  REQUIRE(material_radio->measured_size == Size{48.0F, 48.0F});
  REQUIRE(material_switch->measured_size == Size{52.0F, 48.0F});
}

namespace {
std::function<View()> system_theme_root;
View SystemThemeApp() { return system_theme_root(); }
}

TEST_CASE("System theme reads are window-local composition dependencies without state slots") {
  REQUIRE_THROWS_AS(UseSystemThemeBrightness(), std::logic_error);
  REQUIRE(HuxerLightThemeSpec().brightness == ThemeBrightness::Light);
  REQUIRE(HuxerDarkThemeSpec().brightness == ThemeBrightness::Dark);
  REQUIRE(MaterialLightThemeSpec().brightness == ThemeBrightness::Light);
  REQUIRE(MaterialDarkThemeSpec().brightness == ThemeBrightness::Dark);
  TestPlatform platform;
  platform.system_theme_brightness = ThemeBrightness::Dark;
  State<std::optional<ThemeBrightness>> selection;
  State<int> retained;
  ThemeBrightness observed = ThemeBrightness::Light;
  int dependent = 0;
  int independent = 0;
  system_theme_root = [&] {
    return Column {
      Scope([&] {
        ++dependent;
        selection = UseState(std::optional<ThemeBrightness>{});
        const auto selected = selection.Get();
        observed = selected ? *selected : UseSystemThemeBrightness();
        retained = UseState(42);
        return Text(std::to_string(retained.Get()));
      }),
      Scope([&] { ++independent; return Text("unrelated"); }),
    };
  };
  UiWindow window(SystemThemeApp, platform);
  window.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  window.BuildFrame();
  REQUIRE(observed == ThemeBrightness::Dark);
  REQUIRE(dependent == 1);
  REQUIRE(independent == 1);
  const int frames = platform.requested_frames;
  platform.UpdateSystemThemeBrightness(ThemeBrightness::Dark);
  REQUIRE(platform.requested_frames == frames);
  platform.UpdateSystemThemeBrightness(ThemeBrightness::Light);
  window.BuildFrame();
  REQUIRE(observed == ThemeBrightness::Light);
  REQUIRE(dependent == 2);
  REQUIRE(independent == 1);
  retained = 57;
  selection = ThemeBrightness::Dark;
  window.BuildFrame();
  REQUIRE(retained.Get() == 57);
  const int fixed = dependent;
  platform.UpdateSystemThemeBrightness(ThemeBrightness::Dark);
  window.BuildFrame();
  REQUIRE(dependent == fixed);
  selection = std::nullopt;
  window.BuildFrame();
  REQUIRE(observed == ThemeBrightness::Dark);
  REQUIRE(retained.Get() == 57);
}

TEST_CASE("System brightness stays distinct from nested Theme brightness and other windows") {
  ThemeBrightness system = ThemeBrightness::Light;
  ThemeBrightness inherited = ThemeBrightness::Light;
  int compositions = 0;
  system_theme_root = [&] {
    return HuxerTheme {Scope([&] {
      ++compositions;
      system = UseSystemThemeBrightness();
      inherited = UseTheme().brightness;
      return Text("window theme");
    })};
  };
  TestPlatform first;
  TestPlatform second;
  first.system_theme_brightness = ThemeBrightness::Dark;
  Application application(SystemThemeApp, {.show_debug_overlay = false});
  RuntimeLifetime lifetime(application, first);
  UiWindow first_window(lifetime, first);
  UiWindow second_window(lifetime, second);
  first_window.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  second_window.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  first_window.BuildFrame();
  REQUIRE(system == ThemeBrightness::Dark);
  REQUIRE(inherited == ThemeBrightness::Light);
  second_window.BuildFrame();
  REQUIRE(system == ThemeBrightness::Light);
  first.UpdateSystemThemeBrightness(ThemeBrightness::Light);
  second_window.BuildFrame();
  REQUIRE(compositions == 2);
  first_window.BuildFrame();
  REQUIRE(compositions == 3);
}

TEST_CASE("System brightness updates validate thread lifetime and enum values") {
  TestPlatform platform;
  REQUIRE_THROWS_AS(platform.UpdateSystemThemeBrightness(ThemeBrightness::Dark), std::logic_error);
  system_theme_root = [] { return Text("theme"); };
  {
    UiWindow window(SystemThemeApp, platform);
    REQUIRE_THROWS_AS(platform.UpdateSystemThemeBrightness(static_cast<ThemeBrightness>(99)), std::invalid_argument);
#if !defined(__EMSCRIPTEN__)
    bool rejected = false;
    std::thread worker([&] {
      try { platform.UpdateSystemThemeBrightness(ThemeBrightness::Dark); }
      catch (const std::logic_error&) { rejected = true; }
    });
    worker.join();
    REQUIRE(rejected);
#endif
  }
  REQUIRE_THROWS_AS(platform.UpdateSystemThemeBrightness(ThemeBrightness::Dark), std::logic_error);
  TestPlatform invalid;
  invalid.system_theme_brightness = static_cast<ThemeBrightness>(99);
  REQUIRE_THROWS_AS(UiWindow(SystemThemeApp, invalid), std::invalid_argument);
}

TEST_CASE("Open dialog theme refresh is atomic and preserves state focus and exiting lifetime") {
  TestPlatform platform;
  std::optional<DialogHandle> dialog;
  State<int> content_state;
  const Color light_scrim = Color::Rgb(20, 30, 40, 0.2F);
  const Color dark_scrim = Color::Rgb(80, 20, 100, 0.45F);
  system_theme_root = [&] {
    const bool dark = UseSystemThemeBrightness() == ThemeBrightness::Dark;
    auto theme = dark ? MaterialDarkThemeSpec() : MaterialLightThemeSpec();
    ThemeDefinition definition = MaterialThemeDefinition(theme);
    auto style = ThemeDefinitionValue<DialogStyle>(definition);
    style.scrim = dark ? dark_scrim : light_scrim;
    style.viewport_margin = dark ? 32.0F : 8.0F;
    style.motion = PresentationMotion{
        .enter = PresentationEffect{TweenSpec{0.1}}.Opacity(0.0F),
        .exit = PresentationEffect{TweenSpec{0.5}}.Opacity(0.0F),
    };
    definition.Set(style);
    return Theme {std::move(definition), Scope([&] { dialog = UseDialog(); return Text("root"); })};
  };
  UiWindow window(SystemThemeApp, platform);
  window.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  window.BuildFrame();
  const LayerId id = dialog->Show([&] {
    content_state = UseState(7);
    return Button(std::to_string(content_state.Get())).With(Frame{.width = 500.0F});
  });
  window.BuildFrame();
  platform.AdvanceTime(0.2);
  const auto& initial = window.BuildFrame();
  REQUIRE(FindRectWithColor(initial, light_scrim) != nullptr);
  const auto focus = detail::InternalAccess::FocusedNodeIdentity(platform);
  REQUIRE(focus.has_value());
  const float initial_width = FindText(initial, "7")->rect.width;
  content_state = 9;
  platform.UpdateSystemThemeBrightness(ThemeBrightness::Dark);
  const auto& changed = window.BuildFrame();
  REQUIRE(FindRectWithColor(changed, dark_scrim) != nullptr);
  REQUIRE(FindRectWithColor(changed, light_scrim) == nullptr);
  REQUIRE(FindText(changed, "9") != nullptr);
  REQUIRE(FindText(changed, "9")->style.foreground ==
      ThemeDefinitionValue<ButtonStyle>(MaterialDarkThemeDefinition()).label_style.foreground);
  REQUIRE(FindText(changed, "9")->rect.width < initial_width);
  REQUIRE(detail::InternalAccess::FocusedNodeIdentity(platform) == focus);
  REQUIRE(content_state.Get() == 9);
  REQUIRE(dialog->Dismiss(id));
  window.BuildFrame();
  platform.AdvanceTime(0.1);
  platform.UpdateSystemThemeBrightness(ThemeBrightness::Light);
  REQUIRE(FindText(window.BuildFrame(), "9") != nullptr);
  REQUIRE_FALSE(dialog->Dismiss(id));
  platform.AdvanceTime(0.5);
  REQUIRE(FindText(window.BuildFrame(), "9") == nullptr);
}

TEST_CASE("Theme updates preserve toast deadlines and a detached provider keeps its last palette") {
  TestPlatform platform;
  State<bool> mounted;
  std::optional<ToastHandle> toast;
  system_theme_root = [&] {
    mounted = UseState(true);
    if (!mounted.Get()) return View(Text("provider removed"));
    const bool dark = UseSystemThemeBrightness() == ThemeBrightness::Dark;
    return View(HuxerTheme {
      dark ? HuxerDarkThemeSpec() : HuxerLightThemeSpec(),
      Scope([&] { toast = UseToast(); return Text("provider"); }),
    });
  };
  UiWindow window(SystemThemeApp, platform);
  window.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  window.BuildFrame();
  const auto id = toast->Show("deadline", ToastOptions{0.5});
  window.BuildFrame();
  platform.AdvanceTime(0.3);
  platform.UpdateSystemThemeBrightness(ThemeBrightness::Dark);
  const auto& changed = window.BuildFrame();
  const Color expected = ThemeDefinitionValue<ToastStyle>(HuxerDarkThemeDefinition()).text_style.foreground;
  REQUIRE(FindText(changed, "deadline")->style.foreground == expected);
  mounted = false;
  window.BuildFrame();
  platform.UpdateSystemThemeBrightness(ThemeBrightness::Light);
  REQUIRE(FindText(window.BuildFrame(), "deadline")->style.foreground == expected);
  platform.AdvanceTime(0.3);
  window.BuildFrame();
  REQUIRE_FALSE(toast->Dismiss(id));
  window.BuildFrame();
  platform.AdvanceTime(0.06);
  REQUIRE(FindText(window.BuildFrame(), "deadline") != nullptr);
  SettlePresentation(platform, window, 0.07);
  REQUIRE(FindText(window.BuildFrame(), "deadline") == nullptr);
}

TEST_CASE("Open bottom sheet keeps content state when theme geometry inserts a drag handle") {
  TestPlatform platform;
  std::optional<BottomSheetHandle> sheet;
  State<int> content_state;
  const Color surface_color = Color::Rgb(70, 110, 180);
  system_theme_root = [&] {
    const bool dark = UseSystemThemeBrightness() == ThemeBrightness::Dark;
    BottomSheetStyle style = BottomSheetStyle::Default();
    style.surface.background = surface_color;
    style.maximum_width = dark ? 280.0F : 180.0F;
    style.drag_handle_size = dark ? Size{32.0F, 4.0F} : Size{};
    style.drag_handle = Color::Black();
    style.enter = SnapSpec{};
    style.exit = SnapSpec{};
    ThemeDefinition definition;
    definition.Set(style);
    return Theme {std::move(definition), Scope([&] { sheet = UseBottomSheet(); return Text("root"); })};
  };
  UiWindow window(SystemThemeApp, platform);
  window.SetWindowMetrics({.viewport = {400.0F, 240.0F}});
  window.BuildFrame();
  const auto id = sheet->Show([&] {
    content_state = UseState(7);
    return Text(std::to_string(content_state.Get()));
  }, {.dismiss_on_cancel = false});
  window.BuildFrame();
  const auto initial_surface = FindPresentedRectWithColor(window.BuildFrame(), surface_color);
  REQUIRE(initial_surface.has_value());
  REQUIRE(initial_surface->width == Catch::Approx(180.0F));
  content_state = 9;
  platform.UpdateSystemThemeBrightness(ThemeBrightness::Dark);
  const auto& changed = window.BuildFrame();
  REQUIRE(FindText(changed, "9") != nullptr);
  REQUIRE(content_state.Get() == 9);
  const auto changed_surface = FindPresentedRectWithColor(changed, surface_color);
  REQUIRE(changed_surface.has_value());
  REQUIRE(changed_surface->width == Catch::Approx(280.0F));
  REQUIRE(sheet->Dismiss(id));
}

TEST_CASE("ThemeTypographyFamilyReachesComponentStylesWithoutReplacingExplicitFonts") {
  auto spec = HuxerLightThemeSpec();
  const auto family = TestFontFamily();
  spec.typography.family = family;
  for (const auto role : {TextRole::Body, TextRole::Title, TextRole::Label}) {
    REQUIRE(detail::DefaultTextStyle(spec, role).font.Family() == family);
  }
  REQUIRE(detail::DefaultButtonStyle(spec).label_style.font.Family() == family);
  REQUIRE(detail::DefaultTextFieldStyle(spec).text_style.font.Family() == family);
  REQUIRE(detail::DefaultTextFieldStyle(spec).placeholder_style.font.Family() == family);
  REQUIRE(ThemeDefinitionValue<DialogStyle>(HuxerThemeDefinition(spec)).title_style.font.Family() == family);
  {
    const auto definition = MaterialThemeDefinition(spec);
    REQUIRE(ThemeDefinitionValue<ButtonStyle>(definition).label_style.font.Family() == family);
    REQUIRE(ThemeDefinitionValue<TextFieldStyle>(definition).text_style.font.Family() == family);
    REQUIRE(ThemeDefinitionValue<TextFieldStyle>(definition).placeholder_style.font.Family() == family);
    REQUIRE(ThemeDefinitionValue<DialogStyle>(definition).title_style.font.Family() == family);
    REQUIRE(ThemeDefinitionValue<ChipStyle>(definition).label_style.font.Family() == family);
  }
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    auto spec = HuxerLightThemeSpec();
    spec.typography.family = TestFontFamily();
    return Theme {ThemeDefinition{spec}, Column {
      Text("inherited"),
      Text("explicit").Style(TextStyle{Font::Monospace(13.0F), Color::Black()}),
    }};
  }, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  const auto& frame = runtime.BuildFrame();
  REQUIRE(FindText(frame, "inherited")->style.font.Family() == family);
  REQUIRE(FindText(frame, "explicit")->style.font == Font::Monospace(13.0F));
}

} // namespace huxerui::test
