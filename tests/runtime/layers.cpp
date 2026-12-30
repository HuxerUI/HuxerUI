#include "runtime_test_support.h"

#include <algorithm>
#include <limits>
#include <type_traits>

#include "graphics/paint_internal.h"
#include "image_test_support.h"

namespace huxerui::test {

namespace {

std::optional<DialogHandle> layer_dialogs;
std::optional<ToastHandle> layer_toast;
std::optional<BottomSheetHandle> layer_bottom_sheet;
std::optional<BottomSheetContext> layer_bottom_sheet_context;
std::optional<PopupHandle> layer_popup;
std::optional<ViewHandle> layer_popup_target;
std::optional<PopupContext> layer_popup_context;
std::optional<MenuHandle> layer_menu;
std::optional<ViewHandle> layer_menu_target;
std::optional<MenuHandle> nested_menu;
std::optional<ViewHandle> nested_menu_target;
std::optional<DialogHandle> retained_environment_dialog;
std::optional<LayerController> raw_layers;
ScrollController debug_layout_scroll;
State<float> layer_anchor_offset;
State<bool> layer_anchor_visible;
State<int> layer_anchor_variant;
State<bool> local_anchor_transform_changed;
State<int> layer_environment_value;
State<bool> layer_environment_provider_visible;
int layer_app_compositions = 0;
int layer_background_clicks = 0;
int popup_focus_clicks = 0;
int local_anchor_content_compositions = 0;
int parent_menu_clicks = 0;
int exiting_layer_clicks = 0;
int exiting_layer_pointer_cancels = 0;
int quarantined_background_pointer_ups = 0;
LayerId reentrant_drag_layer;
std::vector<std::string> reentrant_drag_events;
constexpr Color nested_menu_color = Color::Rgb(40, 150, 90);
constexpr Color section_separator_color = Color::Rgb(210, 70, 40);
constexpr Color bottom_sheet_width_color = Color::Rgb(35, 125, 175);
constexpr Color menu_icon_override = Color::Rgb(30, 130, 210);

VectorAsset MenuTestIcon() {
  static const VectorAsset icon = VectorAsset::Create({16.0F, 16.0F}, [](VectorBuilder& builder) {
    builder.FillPath(Path::RoundedRect({2.0F, 2.0F, 12.0F, 12.0F}, CornerRadii{2.0F}), Color::Black());
  });
  return icon;
}

std::vector<MenuEntry> TestMenu(std::string label, std::function<void()> action = [] {}) {
  return {
      MenuItem(std::move(label), std::move(action)),
  };
}

View ParameterizedLayerContent(std::string label, int value) {
  return Text(label + " " + std::to_string(value));
}

View ParameterizedDialogContent(DialogContext, std::string label, int value) {
  return ParameterizedLayerContent(std::move(label), value);
}

View ParameterizedBottomSheetContent(BottomSheetContext context, std::string label, int value) {
  layer_bottom_sheet_context = context;
  return ParameterizedLayerContent(std::move(label), value);
}

View ParameterizedPopupContent(PopupContext context, std::string label, int value) {
  layer_popup_context = context;
  return ParameterizedLayerContent(std::move(label), value);
}

const FlattenedScene& BuildSettledFrame(TestPlatform& platform, UiWindow& runtime) {
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  return runtime.BuildFrame();
}

View LayerApp() {
  HUXERUI_SCOPE({
    ++layer_app_compositions;
    layer_toast = UseToast();
    layer_dialogs = UseDialog();
    layer_bottom_sheet = UseBottomSheet();
    auto popup = UsePopup();
    auto menu = UseMenu();
    layer_popup = popup;
    layer_popup_target = UseViewHandle();
    layer_menu = menu;
    layer_menu_target = UseViewHandle();
    layer_anchor_offset = UseState(20.0F);
    return Column {
        Button("popup anchor")
            .With(huxerui::Frame{60.0F, 30.0F}, Offset{Point{layer_anchor_offset.Get(), 0.0F}}, *layer_popup_target)
            .OnClick([] { ++layer_background_clicks; }),
        Button("menu anchor").With(huxerui::Frame{60.0F, 30.0F}, *layer_menu_target),
        Text("application content"),
    };
  });
}

View MaterialLayerApp() {
  return huxerui::MaterialTheme {LayerApp()};
}

View LocalAnchorTransformApp() {
  auto popup = UsePopup();
  layer_popup = popup;
  layer_popup_target = UseViewHandle();
  local_anchor_transform_changed = UseState(false);
  const bool transformed = local_anchor_transform_changed.Get();
  return Spacer().With(
      huxerui::Frame{60.0F, 30.0F},
      Scale{transformed ? 2.0F : 1.0F, huxerui::TransformOrigin{0.0F, 0.0F}},
      Rotation{transformed ? 90.0F : 0.0F, huxerui::TransformOrigin{0.0F, 0.0F}},
      Offset{Point{100.0F, 20.0F}},
      *layer_popup_target
  );
}

View SectionMenuLayerApp() {
  MenuStyle style = MenuStyle::Default();
  style.separator_color = section_separator_color;
  ThemeDefinition definition;
  definition.Set(style);
  return Theme {std::move(definition), LayerApp()};
}

View AnimatedPopupLayerApp() {
  PopupStyle style = PopupStyle::Default();
  const auto effect = PresentationEffect{TweenSpec{0.2, Easing::Linear}}
                          .Opacity(0.0F)
                          .Offset({0.0F, -12.0F})
                          .Scale(0.8F);
  style.motion = PresentationMotion{.enter = effect, .exit = effect};
  ThemeDefinition definition;
  definition.Set(std::move(style));
  return Theme {std::move(definition), LayerApp()};
}

View AnimatedMenuLayerApp() {
  MenuStyle style = MenuStyle::Default();
  const auto effect = PresentationEffect{TweenSpec{0.2}}.Opacity(0.0F).Scale(0.9F);
  style.motion = PresentationMotion{.enter = effect, .exit = effect};
  ThemeDefinition definition;
  definition.Set(std::move(style));
  return Theme {std::move(definition), LayerApp()};
}

View ExitingLayerInputContent() {
  return Button("exiting input")
      .With(huxerui::Frame{100.0F, 36.0F})
      .On<ViewEvents::Pointer>([](const PointerEvent& event) {
        if (event.type == PointerEventType::Cancel) {
          ++exiting_layer_pointer_cancels;
        }
      })
      .OnClick([] { ++exiting_layer_clicks; });
}

View LayerPointerQuarantineApp() {
  HUXERUI_SCOPE({
    layer_dialogs = UseDialog();
    return Button("background input")
        .With(huxerui::Frame{240.0F, 160.0F})
        .On<ViewEvents::Pointer>([](const PointerEvent& event) {
          if (event.type == PointerEventType::Up) {
            ++quarantined_background_pointer_ups;
          }
        });
  });
}

View ReentrantDragLayerContent() {
  return Text("reentrant drag")
      .With(huxerui::Frame{100.0F, 40.0F}, DragGesture{})
      .On<DragEvents::Started>([](const DragEvent&) {
        reentrant_drag_events.emplace_back("started");
        raw_layers->Dismiss(reentrant_drag_layer);
      })
      .On<DragEvents::Changed>([](const DragEvent&) { reentrant_drag_events.emplace_back("changed"); })
      .On<DragEvents::Canceled>([](const DragEvent&) { reentrant_drag_events.emplace_back("canceled"); });
}

struct LayerEnvironmentValue {
  int value = 0;

  static LayerEnvironmentValue Default() {
    return {};
  }

  bool operator==(const LayerEnvironmentValue&) const = default;
};

View LayerEnvironmentDialogContent() {
  return Text("dialog environment " + std::to_string(UseEnvironment<LayerEnvironmentValue>().value));
}

View LayerEnvironmentApp() {
  layer_environment_value = UseState(1);
  return ProvideEnvironment(LayerEnvironmentValue{layer_environment_value.Get()}, Scope([] {
    return Text("application")
        .With(Dialog{
            .visible = true,
            .content = LayerEnvironmentDialogContent,
        });
  }));
}

View RetainedLayerEnvironmentOwner() {
  HUXERUI_SCOPE({
    retained_environment_dialog = UseDialog();
    return Text("environment owner");
  });
}

View RetainedLayerEnvironmentApp() {
  layer_environment_provider_visible = UseState(true);
  if (!layer_environment_provider_visible.Get()) {
    return Text("provider removed");
  }
  return ProvideEnvironment(LayerEnvironmentValue{7}, RetainedLayerEnvironmentOwner());
}

View DebugOverlayApp() {
  ++layer_app_compositions;
  return Button("debug application").With(huxerui::Frame{240.0F, 120.0F}).OnClick([] { ++layer_background_clicks; });
}

View DebugLayoutApp() {
  ++layer_app_compositions;
  layer_popup = UsePopup();
  debug_layout_scroll = UseScrollController();
  return Column {
    Row {
      Button("application button").With(Frame{44.0F, 24.0F}).OnClick([] { ++layer_background_clicks; }),
      Spacer(),
      Text("end").With(Frame{30.0F, 24.0F}),
    }.With(Frame{.height = 40.0F}, Padding{8.0F}, Spacing{4.0F}, CrossAlign{CrossAxisAlignment::Center}),
    ScrollView(Column {
      Text("first").With(Frame{72.0F, 30.0F}),
      Text("second").With(Frame{73.0F, 36.0F}),
      Text("third").With(Frame{74.0F, 100.0F}),
    }).Controller(debug_layout_scroll).With(Frame{100.0F, 64.0F}, Padding{5.0F}),
  };
}

View LayerKeyCollisionApp() {
  layer_popup = UsePopup();
  return Text("keyed application").Key("__huxerui_layer_stack");
}

View NestedAnchorContent() {
  MenuStyle style = MenuStyle::Default();
  style.surface.background = nested_menu_color;
  ThemeDefinition definition;
  definition.Set(style);
  return Theme {std::move(definition), Scope([] {
    auto menu = UseMenu();
    nested_menu = menu;
    nested_menu_target = UseViewHandle();
    return Button("nested menu anchor").With(huxerui::Frame{60.0F, 30.0F}, *nested_menu_target);
  })};
}

View NestedAnchorApp() {
  auto popup = UsePopup();
  layer_popup = popup;
  layer_popup_target = UseViewHandle();
  layer_anchor_offset = UseState(20.0F);
  return Button("outer popup anchor")
      .With(huxerui::Frame{60.0F, 30.0F}, Offset{Point{layer_anchor_offset.Get(), 0.0F}}, *layer_popup_target);
}

View RemovableAnchorApp() {
  auto popup = UsePopup();
  layer_popup = popup;
  layer_popup_target = UseViewHandle();
  layer_anchor_visible = UseState(true);
  if (!layer_anchor_visible.Get()) {
    return Text("anchor removed");
  }
  return Button("removable popup anchor").With(huxerui::Frame{60.0F, 30.0F}, *layer_popup_target);
}

View ReplaceableAnchorApp() {
  layer_popup = UsePopup();
  layer_popup_target = UseViewHandle();
  layer_anchor_variant = UseState(0);
  const int variant = layer_anchor_variant;
  if (variant == 2) {
    return Text("replacement anchor").With(
        huxerui::Frame{60.0F, 30.0F}, Offset{Point{40.0F, 0.0F}}, *layer_popup_target);
  }
  if (variant == 1) {
    return Button("original anchor").With(huxerui::Frame{60.0F, 30.0F}, Tooltip("Hint"), *layer_popup_target);
  }
  return Button("original anchor").With(huxerui::Frame{60.0F, 30.0F}, *layer_popup_target);
}

View FocusTrapApp() {
  layer_popup = UsePopup();
  return Button("application focus").With(huxerui::Frame{80.0F, 30.0F}).OnClick([] { ++layer_background_clicks; });
}

View DestructionApp() {
  return Text("application")
      .With(Dialog{
          .visible = true,
          .content = [] { return Button("dialog"); },
      });
}

View BottomSheetThemeContent() {
  layer_bottom_sheet = UseBottomSheet();
  return Text("application");
}

View BottomSheetThemeApp() {
  ThemeSpec spec = HuxerLightThemeSpec();
  spec.colors.scrim = Color::Rgb(20, 80, 160, 0.25F);
  ThemeDefinition definition = HuxerThemeDefinition(spec);
  definition.Set(DialogStyle{.scrim = Color::Rgb(180, 20, 20, 0.75F)});
  return Theme {std::move(definition), Scope(BottomSheetThemeContent)};
}

View BottomSheetWidthApp() {
  BottomSheetStyle style = BottomSheetStyle::Default();
  style.surface.background = bottom_sheet_width_color;
  style.maximum_width = 320.0F;
  ThemeDefinition definition;
  definition.Set(style);
  return Theme {std::move(definition), Scope(BottomSheetThemeContent)};
}

View ReducedMotionLayerApp() {
  ThemeSpec spec = HuxerLightThemeSpec();
  spec.motion.reduced_motion = true;
  return Theme {ThemeDefinition{spec}, LayerApp()};
}

View InvalidMenuShadowApp() {
  MenuStyle style = MenuStyle::Default();
  style.surface.shadow->blur_radius = -1.0F;
  ThemeDefinition definition;
  definition.Set(style);
  return Theme {std::move(definition), LayerApp()};
}

View InvalidBottomSheetShadowApp() {
  BottomSheetStyle style = BottomSheetStyle::Default();
  style.surface.shadow->spread = std::numeric_limits<float>::infinity();
  ThemeDefinition definition;
  definition.Set(style);
  return Theme {std::move(definition), LayerApp()};
}

} // namespace

TEST_CASE("TestLayerMutationsDoNotRecomposeApplicationRoot") {
  layer_app_compositions = 0;
  layer_popup.reset();

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();
  REQUIRE(layer_app_compositions == 1);

  const LayerId popup = layer_popup->ShowAt({80.0F, 40.0F}, [] { return Text("detached popup"); });
  const FlattenedScene& shown = BuildSettledFrame(platform, runtime);
  REQUIRE(ContainsText(shown, "detached popup"));
  REQUIRE(layer_app_compositions == 1);

  REQUIRE(layer_popup->Dismiss(popup));
  const FlattenedScene& dismissed = BuildSettledFrame(platform, runtime);
  REQUIRE(!ContainsText(dismissed, "detached popup"));
  REQUIRE(layer_app_compositions == 1);
}

TEST_CASE("PresentationFactoriesBindTypedArguments") {
  raw_layers.reset();
  AppOptions options;
  options.show_debug_overlay = false;
  options.window_hooks.push_back([](WindowContext& root) { raw_layers = root.Layers(); });

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform, std::move(options)};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  runtime.BuildFrame();

  REQUIRE(raw_layers.has_value());
  const LayerId layer = raw_layers->Attach({}, ParameterizedLayerContent, std::string{"Layer"}, 1);
  REQUIRE(ContainsText(runtime.BuildFrame(), "Layer 1"));
  REQUIRE(raw_layers->Update(layer, ParameterizedLayerContent, std::string{"Updated"}, 2));
  REQUIRE(ContainsText(runtime.BuildFrame(), "Updated 2"));
  REQUIRE(raw_layers->Dismiss(layer));

  const LayerId dialog = layer_dialogs->Show(ParameterizedDialogContent, std::string{"Dialog"}, 3);
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  REQUIRE(ContainsText(runtime.BuildFrame(), "Dialog 3"));
  REQUIRE(layer_dialogs->Dismiss(dialog));
  SettlePresentation(platform, runtime);

  const LayerId sheet = layer_bottom_sheet->Show(ParameterizedBottomSheetContent, std::string{"Sheet"}, 4);
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  REQUIRE(ContainsText(runtime.BuildFrame(), "Sheet 4"));
  REQUIRE(layer_bottom_sheet->Dismiss(sheet));
  SettlePresentation(platform, runtime);

  const LayerId popup =
      layer_popup->ShowAt({80.0F, 40.0F}, ParameterizedPopupContent, std::string{"Popup"}, 5);
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  REQUIRE(ContainsText(runtime.BuildFrame(), "Popup 5"));
  REQUIRE(layer_popup->Update(popup, ParameterizedPopupContent, std::string{"Updated popup"}, 6));
  const FlattenedScene& updated_popup = runtime.BuildFrame();
  REQUIRE(!ContainsText(updated_popup, "Popup 5"));
  REQUIRE(ContainsText(updated_popup, "Updated popup 6"));
  REQUIRE(layer_popup_context.has_value());
  REQUIRE(layer_popup_context->Id() == popup);
  REQUIRE(layer_popup->Dismiss(popup));
  REQUIRE_FALSE(layer_popup->Update(popup, [] { return Text("missing popup"); }));
}

TEST_CASE("TestPopupAndMenuHandlesReplaceTheirActiveEntries") {
  layer_popup.reset();
  layer_menu.reset();

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();

  const LayerId first_popup = layer_popup->ShowAt({80.0F, 40.0F}, [] { return Text("first popup"); });
  runtime.BuildFrame();
  const LayerId second_popup = layer_popup->ShowAt({80.0F, 40.0F}, [] { return Text("second popup"); });
  const FlattenedScene& popup_replaced = BuildSettledFrame(platform, runtime);
  REQUIRE(!ContainsText(popup_replaced, "first popup"));
  REQUIRE(ContainsText(popup_replaced, "second popup"));
  REQUIRE(!layer_popup->Dismiss(first_popup));
  REQUIRE(layer_popup->Dismiss(second_popup));
  runtime.BuildFrame();

  const LayerId first_menu = layer_menu->ShowAt({80.0F, 40.0F}, TestMenu("first menu"));
  runtime.BuildFrame();
  const LayerId second_menu = layer_menu->ShowAt({80.0F, 40.0F}, TestMenu("second menu"));
  const FlattenedScene& menu_replaced = BuildSettledFrame(platform, runtime);
  REQUIRE(!ContainsText(menu_replaced, "first menu"));
  REQUIRE(ContainsText(menu_replaced, "second menu"));
  REQUIRE(!layer_menu->Dismiss(first_menu));
  REQUIRE(layer_menu->Dismiss(second_menu));
}

TEST_CASE("TestLayerStackIdentityDoesNotCollideWithViewKeys") {
  layer_popup.reset();

  TestPlatform platform;
  UiWindow runtime{LayerKeyCollisionApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  const FlattenedScene& initial = runtime.BuildFrame();
  REQUIRE(ContainsText(initial, "keyed application"));

  layer_popup->ShowAt({80.0F, 40.0F}, [] { return Text("key-safe popup"); });
  const FlattenedScene& shown = BuildSettledFrame(platform, runtime);
  REQUIRE(ContainsText(shown, "keyed application"));
  REQUIRE(ContainsText(shown, "key-safe popup"));
}

TEST_CASE("TestLayerConfigurationValidation") {
  raw_layers.reset();
  AppOptions options;
  options.show_debug_overlay = false;
  options.window_hooks.push_back([](WindowContext& root) { raw_layers = root.Layers(); });

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform, std::move(options)};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();

  REQUIRE(raw_layers.has_value());
  REQUIRE_THROWS_AS(raw_layers->Attach({}, {}), std::invalid_argument);
  REQUIRE_THROWS_AS(
      raw_layers->Attach(
          LayerOptions{
              .pointer_policy = LayerPointerPolicy::Content,
              .dismiss_on_outside_press = true,
          },
          [] { return Text("invalid outside dismissal"); }
      ),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(
      raw_layers->Attach(
          LayerOptions{
              .pointer_policy = LayerPointerPolicy::Content,
              .barrier_color = Color::Black(),
          },
          [] { return Text("invalid barrier color"); }
      ),
      std::invalid_argument
  );
}

TEST_CASE("TestAnchoredPresentationRejectsInvalidGeometry") {
  layer_popup.reset();
  layer_menu.reset();

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();

  const float infinity = std::numeric_limits<float>::infinity();
  REQUIRE_THROWS_AS(layer_popup->ShowAt({infinity, 0.0F}, [] { return Text("popup"); }), std::invalid_argument);
  REQUIRE_THROWS_AS(
      layer_popup->ShowAtAnchor(*layer_popup_target, {infinity, 0.0F, 10.0F, 10.0F}, [] { return Text("popup"); }),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(
      layer_popup->ShowAtAnchor(*layer_popup_target, {0.0F, 0.0F, -1.0F, 10.0F}, [] { return Text("popup"); }),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(layer_menu->ShowAt({0.0F, infinity}, TestMenu("menu")), std::invalid_argument);
  REQUIRE_THROWS_AS(
      layer_popup->ShowAt(
          {0.0F, 0.0F},
          [] { return Text("popup"); },
          PopupOptions{.gap = -1.0F}
      ),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(
      layer_menu->ShowAt({0.0F, 0.0F}, TestMenu("menu"), MenuOptions{.viewport_margin = -1.0F}),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(layer_menu->Show(*layer_menu_target, {}), std::invalid_argument);
  REQUIRE_THROWS_AS(
      layer_menu->Show(*layer_menu_target, {
          MenuSection{},
          MenuItem("invalid", [] {}),
      }),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(
      layer_menu->Show(*layer_menu_target, {MenuItem("invalid", std::function<void()>{})}), std::invalid_argument);
  REQUIRE_THROWS_AS(
      layer_menu->Show(*layer_menu_target, {MenuItem("invalid", std::vector<MenuEntry>{})}), std::invalid_argument);
  REQUIRE_THROWS_AS(
      layer_menu->Show(*layer_menu_target, {MenuItem(VectorAsset{}, "invalid", [] {})}), std::invalid_argument);
  REQUIRE_THROWS_AS(layer_menu->Show(*layer_menu_target, {MenuItem("", [] {})}), std::invalid_argument);
  REQUIRE_THROWS_AS(
      layer_menu->Show(*layer_menu_target, TestMenu("menu"), MenuOptions{.width = 0.0F}), std::invalid_argument);
  REQUIRE_THROWS_AS(
      layer_menu->Show(*layer_menu_target, TestMenu("menu"), MenuOptions{.max_height = 0.0F}), std::invalid_argument);
  REQUIRE_THROWS_AS(
      layer_menu->Show(*layer_menu_target, TestMenu("menu"), MenuOptions{.max_height = -10.0F}), std::invalid_argument);
  REQUIRE_THROWS_AS(
      layer_menu->Show(*layer_menu_target, TestMenu("menu"), MenuOptions{.max_height = infinity}),
      std::invalid_argument);
}

TEST_CASE("TestPresentationStylesRejectInvalidShadowsBeforeAttachingLayers") {
  {
    layer_menu.reset();
    TestPlatform platform;
    UiWindow runtime{InvalidMenuShadowApp, platform};
    runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
    runtime.BuildFrame();
    REQUIRE_THROWS_AS(layer_menu->Show(*layer_menu_target, TestMenu("menu")), std::invalid_argument);
  }

  {
    layer_bottom_sheet.reset();
    TestPlatform platform;
    UiWindow runtime{InvalidBottomSheetShadowApp, platform};
    runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
    runtime.BuildFrame();
    REQUIRE_THROWS_AS(layer_bottom_sheet->Show([] { return Text("sheet"); }), std::invalid_argument);
  }

  REQUIRE_THROWS_AS(PresentationEffect{}.Scale(0.0F), std::invalid_argument);
  REQUIRE_THROWS_AS(PresentationEffect{}.Opacity(1.1F), std::invalid_argument);
  REQUIRE_THROWS_AS(PresentationEffect{}.Rotation(5.0F, TweenSpec{-1.0}), std::invalid_argument);
  REQUIRE_THROWS_AS(PresentationEffect{SpringSpec{.damping_ratio = 0.0F}}, std::invalid_argument);
}

TEST_CASE("TestAnchoredPresentationClampsOversizedViewportMargin") {
  layer_popup.reset();

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {10.0F, 10.0F}});
  runtime.BuildFrame();

  layer_popup->ShowAt(
      {5.0F, 5.0F},
      [] { return Text("tiny popup"); },
      PopupOptions{.viewport_margin = 100.0F}
  );
  REQUIRE_NOTHROW(runtime.BuildFrame());
}

TEST_CASE("TestAnchoredPresentationAlignsAndOffsetsFromAnchor") {
  layer_popup.reset();

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();

  constexpr Color popup_color = Color::Rgb(190, 70, 40);
  const LayerId popup = layer_popup->Show(
      *layer_popup_target,
      [popup_color] {
        return Spacer().With(huxerui::Frame{20.0F, 10.0F}, huxerui::Background{popup_color});
      },
      PopupOptions{
          .placement =
              AnchorPlacement{
                  .side = AnchorSide::Below,
                  .alignment = AnchorAlignment::End,
              },
          .offset = {5.0F, 3.0F},
      }
  );
  const std::optional<Rect> bounds = FindPresentedRectWithColor(BuildSettledFrame(platform, runtime), popup_color);
  REQUIRE(bounds.has_value());
  REQUIRE(*bounds == Rect{65.0F, 37.0F, 20.0F, 10.0F});
  REQUIRE(layer_popup->Dismiss(popup));
}

TEST_CASE("TestAnchoredPresentationKeepsHostCoordinatesInsideSafeArea") {
  layer_popup.reset();

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({
      .viewport = {200.0F, 120.0F},
      .safe_area = {.top = 20.0F, .right = 10.0F, .bottom = 10.0F, .left = 10.0F},
  });
  runtime.BuildFrame();

  constexpr Color popup_color = Color::Rgb(180, 80, 30);
  layer_popup->Show(
      *layer_popup_target,
      [popup_color] { return Spacer().With(huxerui::Frame{20.0F, 10.0F}, huxerui::Background{popup_color}); },
      PopupOptions{
          .placement = AnchorPlacement{.side = AnchorSide::Below, .alignment = AnchorAlignment::End},
          .offset = {5.0F, 3.0F},
      }
  );
  const std::optional<Rect> bounds = FindPresentedRectWithColor(BuildSettledFrame(platform, runtime), popup_color);
  REQUIRE(bounds.has_value());
  REQUIRE(*bounds == Rect{75.0F, 57.0F, 20.0F, 10.0F});
}

TEST_CASE("TestMenuSectionsAndSubmenusUseSemanticEntries") {
  layer_menu.reset();
  popup_focus_clicks = 0;

  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  runtime.BuildFrame();

  layer_menu->Show(*layer_menu_target, {
      MenuItem("Rename", [] {}),
      MenuSection{},
      MenuItem(
          "Move to",
          {
              MenuItem("Archive", [] { ++popup_focus_clicks; }),
          }
      ),
  });
  const FlattenedScene& root_menu = BuildSettledFrame(platform, runtime);
  REQUIRE(ContainsText(root_menu, "Rename"));
  const DrawRectCommand* separator = nullptr;
  for (const PaintCommand& command : root_menu.Commands()) {
    const auto* rect = std::get_if<DrawRectCommand>(&command);
    if (rect && BrushIsColor(rect->brush, MenuStyle::Default().separator_color) && rect->rect.height == 1.0F) {
      separator = rect;
      break;
    }
  }
  REQUIRE(separator != nullptr);
  const std::optional<Rect> submenu_item = FindPresentedTextRect(root_menu, "Move to");
  REQUIRE(submenu_item.has_value());
  const std::optional<Rect> first_item = FindPresentedTextRect(root_menu, "Rename");
  REQUIRE(first_item.has_value());
  REQUIRE(submenu_item->y - first_item->y < 80.0F);

  ClickAt(runtime, {submenu_item->x + submenu_item->width * 0.5F, submenu_item->y + submenu_item->height * 0.5F}, 131);
  const FlattenedScene& submenu = BuildSettledFrame(platform, runtime);
  std::optional<Rect> archive = FindPresentedTextRect(submenu, "Archive");
  REQUIRE(archive.has_value());

  REQUIRE(runtime.HandleBack());
  const FlattenedScene& root_after_back = BuildSettledFrame(platform, runtime);
  REQUIRE(ContainsText(root_after_back, "Rename"));
  REQUIRE(!ContainsText(root_after_back, "Archive"));

  ClickAt(runtime, {submenu_item->x + submenu_item->width * 0.5F, submenu_item->y + submenu_item->height * 0.5F}, 132);
  archive = FindPresentedTextRect(BuildSettledFrame(platform, runtime), "Archive");
  REQUIRE(archive.has_value());

  ClickAt(runtime, {archive->x + archive->width * 0.5F, archive->y + archive->height * 0.5F}, 133);
  const FlattenedScene& dismissed = BuildSettledFrame(platform, runtime);
  REQUIRE(popup_focus_clicks == 1);
  REQUIRE(!ContainsText(dismissed, "Rename"));
  REQUIRE(!ContainsText(dismissed, "Archive"));
}

TEST_CASE("TestSubmenuLeavesItsParentInteractiveAndOutsideDismissesTheCascade") {
  layer_menu.reset();
  parent_menu_clicks = 0;

  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  runtime.BuildFrame();

  const auto show_menu = [] {
    layer_menu->Show(*layer_menu_target, {
        MenuItem("Close chain", [] { ++parent_menu_clicks; }),
        MenuItem(
            "More",
            {
                MenuItem("Child action", [] {}),
            }
        ),
    });
  };
  show_menu();
  const std::optional<Rect> more = FindPresentedTextRect(BuildSettledFrame(platform, runtime), "More");
  REQUIRE(more.has_value());
  ClickAt(runtime, {more->x + more->width * 0.5F, more->y + more->height * 0.5F}, 134);
  const FlattenedScene& submenu = BuildSettledFrame(platform, runtime);
  REQUIRE(ContainsText(submenu, "Child action"));

  const std::optional<Rect> parent_action = FindPresentedTextRect(submenu, "Close chain");
  REQUIRE(parent_action.has_value());
  ClickAt(
      runtime,
      {parent_action->x + parent_action->width * 0.5F, parent_action->y + parent_action->height * 0.5F},
      135
  );
  const FlattenedScene& parent_dismissed = BuildSettledFrame(platform, runtime);
  REQUIRE(parent_menu_clicks == 1);
  REQUIRE(!ContainsText(parent_dismissed, "Close chain"));
  REQUIRE(!ContainsText(parent_dismissed, "Child action"));

  show_menu();
  const std::optional<Rect> reopened_more = FindPresentedTextRect(BuildSettledFrame(platform, runtime), "More");
  REQUIRE(reopened_more.has_value());
  ClickAt(
      runtime,
      {reopened_more->x + reopened_more->width * 0.5F, reopened_more->y + reopened_more->height * 0.5F},
      136
  );
  REQUIRE(ContainsText(BuildSettledFrame(platform, runtime), "Child action"));
  ClickAt(runtime, {1.0F, 1.0F}, 137);
  const FlattenedScene& outside_dismissed = BuildSettledFrame(platform, runtime);
  REQUIRE(!ContainsText(outside_dismissed, "Close chain"));
  REQUIRE(!ContainsText(outside_dismissed, "Child action"));
}

TEST_CASE("TestMenuCheckedAndDisabledItemsKeepTheirSemantics") {
  layer_menu.reset();
  parent_menu_clicks = 0;

  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  runtime.BuildFrame();

  layer_menu->Show(*layer_menu_target, {
      MenuItem("Checked", [] {}).Checked(true),
      MenuItem("Disabled", [] { ++parent_menu_clicks; }).Enabled(false),
  });
  const FlattenedScene& shown = BuildSettledFrame(platform, runtime);
  REQUIRE(ContainsText(shown, "Checked"));
  REQUIRE_FALSE(ContainsText(shown, "\xE2\x9C\x93"));
  REQUIRE(FindPresentedStrokePathRect(shown, MenuStyle::Default().icon_tint).has_value());
  const std::optional<Rect> disabled = FindPresentedTextRect(shown, "Disabled");
  REQUIRE(disabled.has_value());

  ClickAt(runtime, {disabled->x + disabled->width * 0.5F, disabled->y + disabled->height * 0.5F}, 138);
  const FlattenedScene& still_open = runtime.BuildFrame();
  REQUIRE(parent_menu_clicks == 0);
  REQUIRE(ContainsText(still_open, "Checked"));
}

TEST_CASE("TestMenuSeparatorPolicyComesFromTheme") {
  layer_menu.reset();

  TestPlatform platform;
  UiWindow runtime{MaterialLayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  runtime.BuildFrame();

  layer_menu->Show(*layer_menu_target, {
      MenuItem("First", [] {}),
      MenuItem("Second", [] {}),
      MenuSection{},
      MenuItem("Third", [] {}),
  });
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  const FlattenedScene& menu = runtime.BuildFrame();
  REQUIRE(ContainsText(menu, "First"));

  Color separator = huxerui::MaterialLightThemeSpec().colors.on_surface;
  separator.alpha = 0.12F;
  REQUIRE(FindRectWithColor(menu, separator) == nullptr);
}

TEST_CASE("TestMenuSectionMarksThemedSeparatorBoundaries") {
  layer_menu.reset();

  TestPlatform platform;
  UiWindow runtime{SectionMenuLayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  runtime.BuildFrame();

  layer_menu->Show(*layer_menu_target, {
      MenuItem("First", [] {}),
      MenuItem("Second", [] {}),
  });
  REQUIRE(FindRectWithColor(BuildSettledFrame(platform, runtime), section_separator_color) == nullptr);

  layer_menu->Show(*layer_menu_target, {
      MenuItem("First", [] {}),
      MenuSection{},
      MenuItem("Second", [] {}),
  });
  REQUIRE(FindRectWithColor(BuildSettledFrame(platform, runtime), section_separator_color) != nullptr);
}

TEST_CASE("TestThemedPopupMotionAnimatesEnterExitAndPreservesOpenStateOnUpdate") {
  static constexpr Color popup_color = Color::Rgb(38, 132, 214);
  layer_popup.reset();

  SECTION("Custom PopupStyle animates enter and exit and keeps open progress across Update") {
    TestPlatform platform;
    UiWindow runtime{AnimatedPopupLayerApp, platform};
    runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
    runtime.BuildFrame();

    int popup_clicks = 0;
    const LayerId popup = layer_popup->Show(*layer_popup_target, [&popup_clicks] {
      return Column {
        Text("Animated popup"),
        Button("Popup action").OnClick([&popup_clicks] { ++popup_clicks; }),
      }.With(
          Frame{.width = 120.0F, .height = 60.0F},
          Background{popup_color}
      );
    });
    const FlattenedScene& entering_start = runtime.BuildFrame();
    CHECK_FALSE(FindPresentedRectWithColor(entering_start, popup_color).has_value());

    platform.AdvanceTime(0.1);
    const FlattenedScene& entering_mid = runtime.BuildFrame();
    const std::optional<Rect> mid_rect = FindPresentedRectWithColor(entering_mid, popup_color);
    REQUIRE(mid_rect.has_value());
    CHECK(mid_rect->width == Catch::Approx(108.0F));
    CHECK(mid_rect->height == Catch::Approx(54.0F));

    SettlePresentation(platform, runtime);
    const FlattenedScene& settled = runtime.BuildFrame();
    const std::optional<Rect> settled_rect = FindPresentedRectWithColor(settled, popup_color);
    REQUIRE(settled_rect.has_value());
    CHECK(settled_rect->width == Catch::Approx(120.0F));
    CHECK(settled_rect->height == Catch::Approx(60.0F));
    CHECK(mid_rect->y == Catch::Approx(settled_rect->y - 6.0F));
    CHECK(ContainsText(settled, "Animated popup"));

    // Updating an open popup swaps content in place without replaying the enter scale/slide transition.
    REQUIRE(layer_popup->Update(popup, [&popup_clicks] {
      return Column {
        Text("Updated popup"),
        Button("Popup action").OnClick([&popup_clicks] { ++popup_clicks; }),
      }.With(
          Frame{.width = 120.0F, .height = 60.0F},
          Background{popup_color}
      );
    }));
    const FlattenedScene& updated = runtime.BuildFrame();
    const std::optional<Rect> updated_rect = FindPresentedRectWithColor(updated, popup_color);
    REQUIRE(updated_rect.has_value());
    CHECK(*updated_rect == *settled_rect);
    CHECK(ContainsText(updated, "Updated popup"));

    // Dismissing retains the exiting layer while disabling its controls until exit completes.
    REQUIRE(layer_popup->Dismiss(popup));
    const FlattenedScene& exiting_start = runtime.BuildFrame();
    REQUIRE(ContainsText(exiting_start, "Updated popup"));
    if (const auto button_text = FindPresentedTextRect(exiting_start, "Popup action")) {
      ClickAt(runtime, {button_text->x + button_text->width * 0.5F, button_text->y + button_text->height * 0.5F});
      CHECK(popup_clicks == 0);
    }

    platform.AdvanceTime(0.1);
    const FlattenedScene& exiting_mid = runtime.BuildFrame();
    const std::optional<Rect> exiting_rect = FindPresentedRectWithColor(exiting_mid, popup_color);
    REQUIRE(exiting_rect.has_value());
    CHECK(exiting_rect->width == Catch::Approx(108.0F));

    SettlePresentation(platform, runtime);
    CHECK_FALSE(ContainsText(runtime.BuildFrame(), "Updated popup"));
  }

  SECTION("MaterialTheme enables Popup enter and exit motion by default") {
    TestPlatform platform;
    UiWindow runtime{MaterialLayerApp, platform};
    runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
    runtime.BuildFrame();

    const LayerId popup = layer_popup->Show(*layer_popup_target, [] {
      return Text("Material popup").With(Frame{.width = 100.0F, .height = 40.0F}, Background{popup_color});
    });
    CHECK_FALSE(FindPresentedRectWithColor(runtime.BuildFrame(), popup_color).has_value());
    platform.AdvanceTime(MaterialLightThemeSpec().motion.fast * 0.5);
    const std::optional<Rect> enter_rect = FindPresentedRectWithColor(runtime.BuildFrame(), popup_color);
    REQUIRE(enter_rect.has_value());
    CHECK(enter_rect->width < 100.0F);
    CHECK(enter_rect->width > 96.0F);

    SettlePresentation(platform, runtime);
    const std::optional<Rect> open_rect = FindPresentedRectWithColor(runtime.BuildFrame(), popup_color);
    REQUIRE(open_rect.has_value());
    CHECK(open_rect->width == Catch::Approx(100.0F));

    REQUIRE(layer_popup->Dismiss(popup));
    CHECK(ContainsText(runtime.BuildFrame(), "Material popup"));
    SettlePresentation(platform, runtime);
    CHECK_FALSE(ContainsText(runtime.BuildFrame(), "Material popup"));
  }
}

TEST_CASE("TestThemedMenuMotionRetainsTheLayerThroughExit") {
  layer_menu.reset();

  TestPlatform platform;
  UiWindow runtime{AnimatedMenuLayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  runtime.BuildFrame();

  const LayerId menu = layer_menu->Show(*layer_menu_target, {MenuItem("Animated item", [] {})});
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  REQUIRE(ContainsText(runtime.BuildFrame(), "Animated item"));

  REQUIRE(layer_menu->Dismiss(menu));
  REQUIRE(ContainsText(runtime.BuildFrame(), "Animated item"));
  SettlePresentation(platform, runtime);
  REQUIRE(!ContainsText(runtime.BuildFrame(), "Animated item"));
}

TEST_CASE("TestMenuUsesNaturalOrExplicitSurfaceWidthAndOptionalImages") {
  STATIC_REQUIRE(std::is_constructible_v<MenuItem, ImageResource, StringResource, std::function<void()>>);
  STATIC_REQUIRE(std::is_constructible_v<MenuItem, VectorAsset, StringResource, std::function<void()>>);

  layer_menu.reset();
  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  runtime.BuildFrame();

  const ImageAsset icon = ImageAsset::FromEncoded(MakeTestPng(16, 16));
  layer_menu->Show(*layer_menu_target, {
      MenuItem(icon, "With icon", [] {}),
      MenuItem("No icon", [] {}),
  });
  const FlattenedScene& natural = BuildSettledFrame(platform, runtime);
  const auto natural_surface = FindPresentedRectWithColor(natural, *MenuStyle::Default().surface.background);
  REQUIRE(natural_surface.has_value());
  REQUIRE(natural_surface->width >= MenuStyle::Default().minimum_width);
  REQUIRE(natural_surface->width < 300.0F);

  const auto menu_clip = std::ranges::find_if(natural.Commands(), [](const PaintCommand& command) {
    const auto* clip = std::get_if<PushClipCommand>(&command);
    return clip && clip->corner_radii == *MenuStyle::Default().surface.corner_radii;
  });
  REQUIRE(menu_clip != natural.Commands().end());

  const std::optional<Rect> icon_label = FindPresentedTextRect(natural, "With icon");
  const std::optional<Rect> plain_label = FindPresentedTextRect(natural, "No icon");
  REQUIRE(icon_label.has_value());
  REQUIRE(plain_label.has_value());
  REQUIRE(plain_label->x == Catch::Approx(icon_label->x));
  REQUIRE(std::ranges::any_of(natural.Commands(), [](const PaintCommand& command) {
    return std::holds_alternative<huxerui::DrawImageCommand>(command);
  }));

  layer_menu->Show(*layer_menu_target, TestMenu("Fixed width"), MenuOptions{.width = 240.0F});
  const std::optional<Rect> fixed_surface =
      FindPresentedRectWithColor(BuildSettledFrame(platform, runtime), *MenuStyle::Default().surface.background);
  REQUIRE(fixed_surface.has_value());
  REQUIRE(fixed_surface->width == Catch::Approx(240.0F));

  layer_menu->Show(
      *layer_menu_target,
      {MenuItem("Fixed submenu", std::vector<MenuEntry>{MenuItem("Child", [] {})})},
      MenuOptions{.width = 240.0F}
  );
  const FlattenedScene& fixed_submenu = BuildSettledFrame(platform, runtime);
  const std::optional<Rect> submenu_label = FindPresentedTextRect(fixed_submenu, "Fixed submenu");
  const std::optional<Rect> submenu_arrow =
      FindPresentedStrokePathRect(fixed_submenu, MenuStyle::Default().icon_tint);
  REQUIRE(submenu_label.has_value());
  REQUIRE(submenu_arrow.has_value());
  REQUIRE(submenu_arrow->x > fixed_surface->x + fixed_surface->width * 0.75F);

  layer_menu->Show(*layer_menu_target, {MenuItem("Natural submenu", std::vector<MenuEntry>{MenuItem("Child", [] {})})});
  const FlattenedScene& natural_submenu = BuildSettledFrame(platform, runtime);
  const std::optional<Rect> natural_submenu_surface =
      FindPresentedRectWithColor(natural_submenu, *MenuStyle::Default().surface.background);
  const std::optional<Rect> natural_submenu_arrow =
      FindPresentedStrokePathRect(natural_submenu, MenuStyle::Default().icon_tint);
  REQUIRE(natural_submenu_surface.has_value());
  REQUIRE(natural_submenu_surface->width < 300.0F);
  REQUIRE(natural_submenu_arrow.has_value());
  REQUIRE(natural_submenu_arrow->x > natural_submenu_surface->x + natural_submenu_surface->width * 0.75F);
}

TEST_CASE("TestMenuAlignsIconsLabelsAndTrailingChecksAcrossSections") {
  layer_menu.reset();
  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {520.0F, 360.0F}});
  runtime.BuildFrame();

  const MenuStyle style = MenuStyle::Default();
  const auto show = [&](bool checked, MenuOptions options = {}) -> const FlattenedScene& {
    layer_menu->Show(*layer_menu_target, {
        MenuItem("Plain", [] {}).Shortcut(Key::P, {.control = true}),
        MenuSection{},
        MenuItem(MenuTestIcon(), "Show toolbar", [] {}).Checked(checked).Shortcut(Key::T, {.control = true}),
        MenuItem(MenuTestIcon(), "Other", [] {}).IconTint(menu_icon_override).Checked(false),
    }, options);
    return BuildSettledFrame(platform, runtime);
  };

  const auto& off = show(false);
  const auto off_surface = FindPresentedRectWithColor(off, *style.surface.background);
  const auto off_shortcut = FindPresentedTextRect(off, "Ctrl+T");
  REQUIRE(off_surface);
  REQUIRE(off_shortcut);
  CHECK_FALSE(FindPresentedStrokePathRect(off, style.icon_tint));

  const auto& on = show(true);
  const auto surface = FindPresentedRectWithColor(on, *style.surface.background);
  const auto icon = FindPresentedRectWithColor(on, style.icon_tint);
  const auto other_icon = FindPresentedRectWithColor(on, menu_icon_override);
  const auto plain = FindPresentedTextRect(on, "Plain");
  const auto label = FindPresentedTextRect(on, "Show toolbar");
  const auto other = FindPresentedTextRect(on, "Other");
  const auto shortcut = FindPresentedTextRect(on, "Ctrl+T");
  const auto plain_shortcut = FindPresentedTextRect(on, "Ctrl+P");
  const auto check = FindPresentedStrokePathRect(on, style.icon_tint);
  REQUIRE(surface);
  REQUIRE(icon);
  REQUIRE(other_icon);
  REQUIRE(plain);
  REQUIRE(label);
  REQUIRE(other);
  REQUIRE(shortcut);
  REQUIRE(plain_shortcut);
  REQUIRE(check);
  CHECK(surface->width == Catch::Approx(off_surface->width));
  CHECK(icon->x == Catch::Approx(other_icon->x));
  CHECK(label->x == Catch::Approx(plain->x));
  CHECK(label->x == Catch::Approx(other->x));
  CHECK(shortcut->x == Catch::Approx(off_shortcut->x));
  CHECK(shortcut->x + shortcut->width == Catch::Approx(plain_shortcut->x + plain_shortcut->width));
  CHECK(check->x > shortcut->x + shortcut->width);

  const auto& narrow = show(true, {.width = 240.0F});
  const auto narrow_label = FindPresentedTextRect(narrow, "Show toolbar");
  const auto narrow_shortcut = FindPresentedTextRect(narrow, "Ctrl+T");
  REQUIRE(narrow_label);
  REQUIRE(narrow_shortcut);
  CHECK(narrow_label->x + narrow_label->width + style.shortcut_spacing <= narrow_shortcut->x);
}

TEST_CASE("TestMenuCheckedSubmenuKeepsItsTrailingArrow") {
  layer_menu.reset();
  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {520.0F, 240.0F}});
  runtime.BuildFrame();

  layer_menu->Show(*layer_menu_target, {MenuItem("More", TestMenu("Child")).Checked(true)});
  const auto& scene = BuildSettledFrame(platform, runtime);
  const auto label = FindPresentedTextRect(scene, "More");
  const auto tint = MenuStyle::Default().icon_tint;
  const auto check = FindPresentedStrokePathRect(scene, tint);
  REQUIRE(label);
  REQUIRE(check);
  CHECK(check->x > label->x + label->width);
  CHECK(std::ranges::count_if(scene.Commands(), [tint](const PaintCommand& command) {
    const auto* path = std::get_if<StrokePathCommand>(&command);
    return path && BrushIsColor(path->brush, tint);
  }) == 2);
  ClickAt(runtime, {label->x + label->width * 0.5F, label->y + label->height * 0.5F}, 139);
  CHECK(ContainsText(BuildSettledFrame(platform, runtime), "Child"));
}

TEST_CASE("TestMenuVectorIconsUseThemedAndItemTint") {
  layer_menu.reset();

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  runtime.BuildFrame();

  layer_menu->Show(*layer_menu_target, {
      MenuItem(MenuTestIcon(), "Themed icon", [] {}),
      MenuItem(MenuTestIcon(), "Override icon", [] {}).IconTint(menu_icon_override),
  });
  const FlattenedScene& shown = BuildSettledFrame(platform, runtime);
  REQUIRE(FindPresentedRectWithColor(shown, MenuStyle::Default().icon_tint).has_value());
  REQUIRE(FindPresentedRectWithColor(shown, menu_icon_override).has_value());

  const ImageAsset raster = ImageAsset::FromEncoded(MakeTestPng(16, 16));
  layer_menu->Show(*layer_menu_target, {MenuItem(raster, "Raster icon", [] {}).IconTint(menu_icon_override)});
  REQUIRE_THROWS_AS(runtime.BuildFrame(), std::invalid_argument);
}

TEST_CASE("TestMenuCapsToViewportAndScrollsVerticallyWithoutAffectingShortMenus") {
  layer_menu.reset();

  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({
      .viewport = {320.0F, 200.0F},
      .safe_area = {.top = 12.0F, .right = 0.0F, .bottom = 16.0F, .left = 0.0F},
  });
  runtime.BuildFrame();

  layer_menu->Show(*layer_menu_target, {
      MenuItem("Short A", [] {}),
      MenuItem("Short B", [] {}),
  }, MenuOptions{.viewport_margin = 10.0F});
  const FlattenedScene& short_scene = BuildSettledFrame(platform, runtime);
  const std::optional<Rect> short_surface =
      FindPresentedRectWithColor(short_scene, *MenuStyle::Default().surface.background);
  REQUIRE(short_surface.has_value());
  CHECK(short_surface->height < 110.0F);

  int activated = -1;
  std::vector<MenuEntry> tall_entries;
  for (int i = 0; i < 12; ++i) {
    tall_entries.emplace_back(MenuItem("Entry " + std::to_string(i), [&, i] { activated = i; }));
  }
  layer_menu->Show(*layer_menu_target, std::move(tall_entries), MenuOptions{.viewport_margin = 10.0F});
  const FlattenedScene& initial_tall = BuildSettledFrame(platform, runtime);
  const std::optional<Rect> tall_surface =
      FindPresentedRectWithColor(initial_tall, *MenuStyle::Default().surface.background);
  REQUIRE(tall_surface.has_value());
  CHECK(tall_surface->y == Catch::Approx(22.0F));
  CHECK(tall_surface->height == Catch::Approx(152.0F));

  // Wheel input outside the menu hits the root barrier and does not scroll the menu.
  CHECK(runtime.HandleScrollInput({.position = {300.0F, 180.0F}, .delta_y = 120.0F}) == Point{});

  const Point menu_center{
      tall_surface->x + tall_surface->width * 0.5F,
      tall_surface->y + tall_surface->height * 0.5F,
  };
  // Pointer press on a partially visible item does not auto-scroll the item away before release.
  CHECK(runtime.HandleScrollInput({.position = menu_center, .delta_y = 20.0F}).y == Catch::Approx(20.0F));
  const FlattenedScene& partially_scrolled = BuildSettledFrame(platform, runtime);
  const std::optional<Rect> partial_item = FindPresentedTextRect(partially_scrolled, "Entry 4");
  REQUIRE(partial_item.has_value());
  const Point partial_press{menu_center.x, tall_surface->y + tall_surface->height - 6.0F};
  runtime.HandlePointerEvent({
      PointerEventType::Down, 239, partial_press, PointerDeviceKind::Mouse, PointerButton::Primary,
      PointerButton::Primary,
  });
  const FlattenedScene& during_press = runtime.BuildFrame();
  const std::optional<Rect> partial_during_press = FindPresentedTextRect(during_press, "Entry 4");
  REQUIRE(partial_during_press.has_value());
  CHECK(partial_during_press->y == Catch::Approx(partial_item->y));
  runtime.HandlePointerEvent({PointerEventType::Cancel, 239, partial_press, PointerDeviceKind::Mouse});

  CHECK(runtime.HandleScrollInput({.position = menu_center, .delta_y = 500.0F}).y > 0.0F);
  const FlattenedScene& scrolled = BuildSettledFrame(platform, runtime);
  const std::optional<Rect> last_item = FindPresentedTextRect(scrolled, "Entry 11");
  REQUIRE(last_item.has_value());
  CHECK(last_item->y >= tall_surface->y);
  CHECK(last_item->y + last_item->height <= tall_surface->y + tall_surface->height);

  ClickAt(runtime, {last_item->x + last_item->width * 0.5F, last_item->y + last_item->height * 0.5F}, 240);
  const FlattenedScene& after_click = BuildSettledFrame(platform, runtime);
  CHECK(activated == 11);
  CHECK_FALSE(ContainsText(after_click, "Entry 11"));
}

TEST_CASE("TestMenuMaxHeightKeyboardNavigationAndSubmenuScrollDismissal") {
  static std::optional<MenuHandle> themed_menu;
  static std::optional<ViewHandle> themed_target;
  static State<std::optional<float>> style_max_height;
  themed_menu.reset();
  themed_target.reset();

  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime([]() -> View {
    style_max_height = UseState<std::optional<float>>(110.0F);
    MenuStyle style = MenuStyle::Default();
    style.maximum_height = style_max_height.Get();
    style.motion = std::nullopt;
    return Theme {
      ThemeDefinition{}.Set(style),
      Scope([]() -> View {
        themed_menu = UseMenu();
        themed_target = UseViewHandle();
        return Button("Menu trigger").With(Frame{80.0F, 28.0F}, *themed_target);
      }),
    };
  }, platform);
  runtime.SetWindowMetrics({.viewport = {420.0F, 300.0F}});
  runtime.BuildFrame();

  int activated = -1;
  const auto make_entries = [&] {
    std::vector<MenuEntry> sub_items;
    for (int j = 0; j < 8; ++j) {
      sub_items.emplace_back(MenuItem("Sub " + std::to_string(j), [&, j] { activated = 100 + j; }));
    }
    std::vector<MenuEntry> entries;
    entries.emplace_back(MenuItem("Submenu", std::move(sub_items)));
    for (int i = 1; i < 9; ++i) {
      entries.emplace_back(MenuItem("Action " + std::to_string(i), [&, i] { activated = i; }));
    }
    return entries;
  };

  // Theme MenuStyle::maximum_height caps the surface when MenuOptions::max_height is unset.
  themed_menu->Show(*themed_target, make_entries());
  const std::optional<Rect> style_capped =
      FindPresentedRectWithColor(runtime.BuildFrame(), *MenuStyle::Default().surface.background);
  REQUIRE(style_capped.has_value());
  CHECK(style_capped->height == Catch::Approx(110.0F));

  // MenuOptions::max_height overrides MenuStyle::maximum_height for that request.
  themed_menu->Show(*themed_target, make_entries(), MenuOptions{.max_height = 132.0F});
  const FlattenedScene& options_scene = runtime.BuildFrame();
  const std::optional<Rect> options_capped =
      FindPresentedRectWithColor(options_scene, *MenuStyle::Default().surface.background);
  REQUIRE(options_capped.has_value());
  CHECK(options_capped->height == Catch::Approx(132.0F));

  // ArrowRight opens the submenu; ArrowLeft closes the submenu without closing the root menu.
  REQUIRE(runtime.HandleKeyEvent({KeyEventType::Down, Key::ArrowRight}));
  const FlattenedScene& submenu_open = runtime.BuildFrame();
  REQUIRE(ContainsText(submenu_open, "Sub 0"));
  REQUIRE(runtime.HandleKeyEvent({KeyEventType::Down, Key::ArrowLeft}));
  const FlattenedScene& submenu_closed = runtime.BuildFrame();
  CHECK_FALSE(ContainsText(submenu_closed, "Sub 0"));
  REQUIRE(ContainsText(submenu_closed, "Submenu"));

  // Reopen the submenu, verify scrolling inside the submenu keeps it open, and scrolling the parent closes it.
  REQUIRE(runtime.HandleKeyEvent({KeyEventType::Down, Key::ArrowRight}));
  const FlattenedScene& submenu_reopened = runtime.BuildFrame();
  const std::optional<Rect> sub_zero = FindPresentedTextRect(submenu_reopened, "Sub 0");
  REQUIRE(sub_zero.has_value());
  CHECK(runtime.HandleScrollInput({.position = {sub_zero->x + 10.0F, sub_zero->y + 10.0F}, .delta_y = 300.0F}).y >
        0.0F);
  CHECK(ContainsText(runtime.BuildFrame(), "Sub 7"));

  const Point parent_point{options_capped->x + 16.0F, options_capped->y + options_capped->height - 16.0F};
  CHECK(runtime.HandleScrollInput({.position = parent_point, .delta_y = 80.0F}).y > 0.0F);
  const FlattenedScene& after_parent_scroll = runtime.BuildFrame();
  CHECK_FALSE(ContainsText(after_parent_scroll, "Sub 7"));
  CHECK(ContainsText(after_parent_scroll, "Action 3"));

  // ArrowDown navigates to the offscreen bottom action, reveals it into view, and Enter activates it.
  for (int step = 0; step < 8; ++step) {
    REQUIRE(runtime.HandleKeyEvent({KeyEventType::Down, Key::ArrowDown}));
  }
  const FlattenedScene& revealed = runtime.BuildFrame();
  const std::optional<Rect> action_eight = FindPresentedTextRect(revealed, "Action 8");
  REQUIRE(action_eight.has_value());
  CHECK(action_eight->y >= options_capped->y);
  CHECK(action_eight->y + action_eight->height <= options_capped->y + options_capped->height);

  REQUIRE(runtime.HandleKeyEvent({KeyEventType::Down, Key::Enter}));
  runtime.BuildFrame();
  CHECK(activated == 8);

  // Invalid MenuStyle::maximum_height throws std::invalid_argument.
  style_max_height = 0.0F;
  runtime.BuildFrame();
  REQUIRE_THROWS_AS(themed_menu->Show(*themed_target, TestMenu("Invalid style max height")), std::invalid_argument);
}

TEST_CASE("TestBottomSheetPlacementContextAndBackDismissal") {
  layer_app_compositions = 0;
  layer_bottom_sheet.reset();
  layer_bottom_sheet_context.reset();

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();

  constexpr Color sheet_color = Color::Rgb(30, 110, 190);
  const LayerId sheet = layer_bottom_sheet->Show([sheet_color](BottomSheetContext context) {
    layer_bottom_sheet_context = context;
    return Text("bottom sheet").With(huxerui::Frame{80.0F, 30.0F}, huxerui::Background{sheet_color});
  });
  runtime.BuildFrame();
  SettlePresentation(platform, runtime, 1.0);
  const FlattenedScene& shown = runtime.BuildFrame();
  REQUIRE(layer_bottom_sheet_context.has_value());
  REQUIRE(layer_bottom_sheet_context->Id() == sheet);
  REQUIRE(ContainsText(shown, "bottom sheet"));
  const Rect expected_bounds{0.0F, 90.0F, 200.0F, 30.0F};
  const std::optional<Rect> sheet_bounds = FindPresentedRectWithColor(shown, sheet_color);
  REQUIRE(sheet_bounds.has_value());
  CAPTURE(sheet_bounds->x, sheet_bounds->y, sheet_bounds->width, sheet_bounds->height);
  REQUIRE(*sheet_bounds == expected_bounds);

  REQUIRE(runtime.HandleBack());
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  const FlattenedScene& dismissed = runtime.BuildFrame();
  REQUIRE(!ContainsText(dismissed, "bottom sheet"));
  REQUIRE(!runtime.HandleBack());
}

TEST_CASE("TestBottomSheetFillsCompactViewportsAndHonorsItsDesktopWidthLimit") {
  layer_bottom_sheet.reset();

  TestPlatform platform;
  UiWindow runtime{BottomSheetWidthApp, platform};
  runtime.SetWindowMetrics({.viewport = {800.0F, 480.0F}});
  runtime.BuildFrame();

  layer_bottom_sheet->Show([] { return Text("limited sheet").With(huxerui::Frame{.height = 80.0F}); });
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  const std::optional<Rect> surface = FindPresentedRectWithColor(runtime.BuildFrame(), bottom_sheet_width_color);
  REQUIRE(surface.has_value());
  REQUIRE(surface->width == Catch::Approx(320.0F));
  REQUIRE(surface->x == Catch::Approx(240.0F));
}

TEST_CASE("TestMaterialBottomSheetPlacesItsDragHandleWithVerticalPadding") {
  layer_bottom_sheet.reset();
  TestPlatform platform;
  UiWindow runtime{MaterialLayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  runtime.BuildFrame();

  constexpr Color content_color = Color::Rgb(16, 96, 176);
  layer_bottom_sheet->Show([content_color] {
    return Spacer().With(Frame{.height = 40.0F}, Background{content_color});
  });
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  const FlattenedScene& scene = runtime.BuildFrame();
  const BottomSheetStyle style = ThemeDefinitionValue<BottomSheetStyle>(MaterialThemeDefinition());
  const std::optional<Rect> surface = FindPresentedRectWithColor(scene, *style.surface.background);
  const std::optional<Rect> handle = FindPresentedRectWithColor(scene, style.drag_handle, style.drag_handle_size);
  const std::optional<Rect> content = FindPresentedRectWithColor(scene, content_color);
  REQUIRE(surface.has_value());
  REQUIRE(handle.has_value());
  REQUIRE(content.has_value());
  REQUIRE(handle->width == style.drag_handle_size.width);
  REQUIRE(handle->height == style.drag_handle_size.height);
  REQUIRE(handle->y - surface->y == style.drag_handle_padding.top);
  REQUIRE(content->y - (handle->y + handle->height) == style.drag_handle_padding.bottom);
}

TEST_CASE("Bottom sheet drag return can animate independently of entry") {
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    auto style = BottomSheetStyle::Default();
    style.enter = SnapSpec{};
    style.settle_motion = TweenSpec{.duration = 0.2, .easing = Easing::Linear};
    return Theme {ThemeDefinition{}.Set(style), Scope(BottomSheetThemeContent)};
  }, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 180.0F}});
  runtime.BuildFrame();
  layer_bottom_sheet->Show([] { return Spacer().With(Frame{.height = 80.0F}); });
  const auto style = BottomSheetStyle::Default();
  const auto handle = [&] {
    return FindPresentedRectWithColor(runtime.BuildFrame(), style.drag_handle, style.drag_handle_size).value();
  };
  const Rect initial = handle();
  const Point start{initial.x + initial.width * 0.5F, initial.y + initial.height * 0.5F};
  const Point end{start.x, start.y + 24.0F};
  runtime.HandlePointerEvent({PointerEventType::Down, 1, start, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 1, end, PointerDeviceKind::Touch});
  REQUIRE(handle().y == Catch::Approx(initial.y + 24.0F));
  runtime.HandlePointerEvent({PointerEventType::Up, 1, end, PointerDeviceKind::Touch});
  runtime.BuildFrame();
  platform.AdvanceTime(0.1);
  REQUIRE(handle().y == Catch::Approx(initial.y + 12.0F));
  platform.AdvanceTime(0.1);
  REQUIRE(handle().y == Catch::Approx(initial.y));
}

TEST_CASE("TestMaterialBottomSheetDragHandleMovesSettlesCancelsAndDismisses") {
  layer_bottom_sheet.reset();
  TestPlatform platform;
  UiWindow runtime{MaterialLayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 180.0F}});
  runtime.BuildFrame();

  constexpr Color content_color = Color::Rgb(18, 100, 180);
  layer_bottom_sheet->Show([content_color] {
    return Spacer().With(Frame{.height = 80.0F}, Background{content_color});
  });
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);

  const BottomSheetStyle style = ThemeDefinitionValue<BottomSheetStyle>(MaterialThemeDefinition());
  const std::optional<Rect> initial_surface =
      FindPresentedRectWithColor(runtime.BuildFrame(), *style.surface.background);
  const std::optional<Rect> initial_handle =
      FindPresentedRectWithColor(runtime.BuildFrame(), style.drag_handle, style.drag_handle_size);
  REQUIRE(initial_surface.has_value());
  REQUIRE(initial_handle.has_value());
  const Point handle_center{
      initial_handle->x + initial_handle->width * 0.5F,
      initial_handle->y + initial_handle->height * 0.5F,
  };

  runtime.HandlePointerEvent({PointerEventType::Down, 901, handle_center, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent(
      {PointerEventType::Move, 901, {handle_center.x, handle_center.y + 24.0F}, PointerDeviceKind::Touch}
  );
  const std::optional<Rect> dragged_surface =
      FindPresentedRectWithColor(runtime.BuildFrame(), *style.surface.background);
  REQUIRE(dragged_surface.has_value());
  REQUIRE(dragged_surface->y == Catch::Approx(initial_surface->y + 24.0F));

  runtime.HandlePointerEvent(
      {PointerEventType::Up, 901, {handle_center.x, handle_center.y + 24.0F}, PointerDeviceKind::Touch}
  );
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  const std::optional<Rect> settled_surface =
      FindPresentedRectWithColor(runtime.BuildFrame(), *style.surface.background);
  REQUIRE(settled_surface.has_value());
  REQUIRE(settled_surface->y == Catch::Approx(initial_surface->y));

  const std::optional<Rect> settled_handle =
      FindPresentedRectWithColor(runtime.BuildFrame(), style.drag_handle, style.drag_handle_size);
  REQUIRE(settled_handle.has_value());
  const Point settled_handle_center{
      settled_handle->x + settled_handle->width * 0.5F,
      settled_handle->y + settled_handle->height * 0.5F,
  };
  runtime.HandlePointerEvent({PointerEventType::Down, 902, settled_handle_center, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({
      PointerEventType::Move,
      902,
      {settled_handle_center.x, settled_handle_center.y + 24.0F},
      PointerDeviceKind::Touch,
  });
  runtime.BuildFrame();
  runtime.HandlePointerEvent({
      PointerEventType::Cancel,
      902,
      {settled_handle_center.x, settled_handle_center.y + 24.0F},
      PointerDeviceKind::Touch,
  });
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  const std::optional<Rect> cancelled_surface =
      FindPresentedRectWithColor(runtime.BuildFrame(), *style.surface.background);
  REQUIRE(cancelled_surface.has_value());
  REQUIRE(cancelled_surface->y == Catch::Approx(initial_surface->y));

  runtime.HandlePointerEvent({PointerEventType::Down, 903, settled_handle_center, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({
      PointerEventType::Move,
      903,
      {settled_handle_center.x, settled_handle_center.y + 80.0F},
      PointerDeviceKind::Touch,
  });
  runtime.BuildFrame();
  runtime.HandlePointerEvent({
      PointerEventType::Up,
      903,
      {settled_handle_center.x, settled_handle_center.y + 80.0F},
      PointerDeviceKind::Touch,
  });
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  REQUIRE(FindPresentedRectWithColor(runtime.BuildFrame(), content_color) == std::nullopt);
}

TEST_CASE("TestBottomSheetDragUsesDismissRequestCallback") {
  layer_bottom_sheet.reset();
  TestPlatform platform;
  UiWindow runtime{MaterialLayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 180.0F}});
  runtime.BuildFrame();

  int dismiss_requests = 0;
  layer_bottom_sheet->Show(
      [] { return Spacer().With(Frame{.height = 80.0F}); },
      BottomSheetOptions{
          .on_dismiss_request = [&dismiss_requests] { ++dismiss_requests; },
      }
  );
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);

  const BottomSheetStyle style = ThemeDefinitionValue<BottomSheetStyle>(MaterialThemeDefinition());
  const std::optional<Rect> initial_surface =
      FindPresentedRectWithColor(runtime.BuildFrame(), *style.surface.background);
  const std::optional<Rect> handle =
      FindPresentedRectWithColor(runtime.BuildFrame(), style.drag_handle, style.drag_handle_size);
  REQUIRE(initial_surface.has_value());
  REQUIRE(handle.has_value());
  const Point handle_center{
      handle->x + handle->width * 0.5F,
      handle->y + handle->height * 0.5F,
  };

  runtime.HandlePointerEvent({PointerEventType::Down, 904, handle_center, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent(
      {PointerEventType::Move, 904, {handle_center.x, handle_center.y + 80.0F}, PointerDeviceKind::Touch}
  );
  runtime.BuildFrame();
  runtime.HandlePointerEvent(
      {PointerEventType::Up, 904, {handle_center.x, handle_center.y + 80.0F}, PointerDeviceKind::Touch}
  );
  runtime.BuildFrame();
  REQUIRE(dismiss_requests == 1);

  SettlePresentation(platform, runtime);
  const std::optional<Rect> settled_surface =
      FindPresentedRectWithColor(runtime.BuildFrame(), *style.surface.background);
  REQUIRE(settled_surface.has_value());
  REQUIRE(settled_surface->y == Catch::Approx(initial_surface->y));
}

TEST_CASE("Dialog tracks reverse without jumping and keep the barrier until the scrim settles", "[layers]") {
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    DialogStyle style;
    style.scrim = Color::Rgb(0, 0, 0, 0.8F);
    style.motion = PresentationMotion{
        .enter = PresentationEffect{TweenSpec{0.4, Easing::Linear}}
                     .Opacity(0.0F, TweenSpec{0.2, Easing::Linear})
                     .Offset({0.0F, 20.0F}),
        .exit = PresentationEffect{TweenSpec{0.15, Easing::Linear}}.Opacity(0.0F).Offset({0.0F, -10.0F}),
    };
    style.scrim_motion = ScrimMotion{TweenSpec{0.4, Easing::Linear}, TweenSpec{0.5, Easing::Linear}};
    ThemeDefinition definition;
    definition.Set(std::move(style));
    return Theme {std::move(definition), LayerApp()};
  }, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  runtime.BuildFrame();

  const auto content = [] { return Text("timed"); };
  const LayerId dialog = layer_dialogs->Show(content);
  runtime.BuildFrame();
  platform.AdvanceTime(0.1);
  const auto& entering = runtime.BuildFrame();
  const auto* label = FindMountedText(*detail::InternalAccess::MountedRoot(runtime.CoreRuntime()), "timed");
  REQUIRE(label != nullptr);
  const Rect before = label->PresentationBounds();
  CHECK(label->PresentationOpacity() == Catch::Approx(0.5F));
  CHECK(RectAlpha(entering, {0.0F, 0.0F, 320.0F, 240.0F}).value() == Catch::Approx(0.2F));
  REQUIRE(layer_dialogs->Dismiss(dialog));
  runtime.BuildFrame();
  label = FindMountedText(*detail::InternalAccess::MountedRoot(runtime.CoreRuntime()), "timed");
  REQUIRE(label != nullptr);
  CHECK(label->PresentationBounds() == before);
  CHECK(label->PresentationOpacity() == Catch::Approx(0.5F));

  platform.AdvanceTime(0.08);
  runtime.BuildFrame();
  REQUIRE(layer_dialogs->Update(dialog, content));
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  const auto* reopened = FindMountedText(*detail::InternalAccess::MountedRoot(runtime.CoreRuntime()), "timed");
  REQUIRE(reopened != nullptr);
  CHECK(reopened->PresentationOpacity() == 1.0F);
  REQUIRE(layer_dialogs->Dismiss(dialog));
  runtime.BuildFrame();
  platform.AdvanceTime(0.25);
  const auto& closing = runtime.BuildFrame();
  CHECK(RectAlpha(closing, {0.0F, 0.0F, 320.0F, 240.0F}).value() == Catch::Approx(0.4F));
  const int clicks = layer_background_clicks;
  ClickAt(runtime, {30.0F, 15.0F});
  CHECK(layer_background_clicks == clicks);
  SettlePresentation(platform, runtime);
  CHECK_FALSE(layer_dialogs->Update(dialog, content));
}

TEST_CASE("TestCapturedReducedMotionSettlesBothLayerAndPresentationMotionImmediately") {
  layer_dialogs.reset();

  TestPlatform platform;
  UiWindow runtime{ReducedMotionLayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();

  layer_dialogs->Show([] { return Text("reduced dialog"); });
  const int requests_after_show = platform.requested_frames;
  const FlattenedScene& shown = runtime.BuildFrame();
  REQUIRE(ContainsText(shown, "reduced dialog"));
  REQUIRE(platform.requested_frames == requests_after_show);
  REQUIRE_FALSE(runtime.LastCommit().next_frame_deadline.has_value());
}

TEST_CASE("Reduced motion shows Material layers at full opacity and removes them on dismissal", "[reduced-motion]") {
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    auto spec = MaterialLightThemeSpec();
    spec.motion.reduced_motion = true;
    return MaterialTheme {spec, LayerApp()};
  }, platform};
  runtime.SetWindowMetrics({.viewport = {360.0F, 240.0F}});
  runtime.BuildFrame();

  const auto content = [] { return Text("Instant layer"); };
  const bool popup = GENERATE(false, true);
  CAPTURE(popup);
  const LayerId id = popup ? layer_popup->Show(*layer_popup_target, content) : layer_dialogs->Show(content);
  REQUIRE(ContainsText(runtime.BuildFrame(), "Instant layer"));
  const auto* label = FindMountedText(*detail::InternalAccess::MountedRoot(runtime.CoreRuntime()), "Instant layer");
  REQUIRE(label != nullptr);
  CHECK(label->PresentationOpacity() == 1.0F);
  CHECK_FALSE(runtime.LastCommit().next_frame_deadline);
  REQUIRE((popup ? layer_popup->Dismiss(id) : layer_dialogs->Dismiss(id)));
  CHECK_FALSE(ContainsText(runtime.BuildFrame(), "Instant layer"));
  CHECK_FALSE(runtime.LastCommit().next_frame_deadline);
}

TEST_CASE("TestBackStopsAtTopmostConsumingLayer") {
  layer_dialogs.reset();

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();

  const LayerId lower = layer_dialogs->Show([] { return Text("dismissible dialog"); });
  const LayerId upper = layer_dialogs->Show(
      [] { return Text("consuming dialog"); },
      DialogOptions{
          .dismiss_on_cancel = false,
      }
  );
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  const FlattenedScene& shown = runtime.BuildFrame();
  REQUIRE(ContainsText(shown, "dismissible dialog"));
  REQUIRE(ContainsText(shown, "consuming dialog"));

  REQUIRE(runtime.HandleBack());
  const FlattenedScene& consumed = runtime.BuildFrame();
  REQUIRE(ContainsText(consumed, "dismissible dialog"));
  REQUIRE(ContainsText(consumed, "consuming dialog"));

  REQUIRE(layer_dialogs->Dismiss(upper));
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  REQUIRE(runtime.HandleBack());
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  const FlattenedScene& dismissed = runtime.BuildFrame();
  REQUIRE(!ContainsText(dismissed, "dismissible dialog"));
  REQUIRE(!ContainsText(dismissed, "consuming dialog"));
  REQUIRE(!layer_dialogs->Dismiss(lower));
}

TEST_CASE("TestBackPassesThroughNotificationLayers") {
  layer_dialogs.reset();
  layer_toast.reset();

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();

  layer_dialogs->Show([] { return Text("dialog below toast"); });
  layer_toast->Show("toast above dialog", ToastOptions{10.0});
  runtime.BuildFrame();

  REQUIRE(runtime.HandleBack());
  const FlattenedScene& dismissed = BuildSettledFrame(platform, runtime);
  REQUIRE(!ContainsText(dismissed, "dialog below toast"));
  REQUIRE(ContainsText(dismissed, "toast above dialog"));
}

TEST_CASE("TestDeclarativeDialogUpdatesCapturedEnvironment") {
  TestPlatform platform;
  UiWindow runtime{LayerEnvironmentApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  REQUIRE(ContainsText(runtime.BuildFrame(), "dialog environment 1"));

  layer_environment_value = 2;
  REQUIRE(ContainsText(runtime.BuildFrame(), "dialog environment 2"));
}

TEST_CASE("LayerRetainsTheLastCommittedEnvironmentAfterProviderUnmount") {
  retained_environment_dialog.reset();

  TestPlatform platform;
  UiWindow runtime{RetainedLayerEnvironmentApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();
  REQUIRE(retained_environment_dialog.has_value());

  const LayerId dialog = retained_environment_dialog->Show(LayerEnvironmentDialogContent);
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  REQUIRE(ContainsText(runtime.BuildFrame(), "dialog environment 7"));

  layer_environment_provider_visible = false;
  runtime.BuildFrame();
  REQUIRE(retained_environment_dialog->Update(dialog, LayerEnvironmentDialogContent));
  REQUIRE(ContainsText(runtime.BuildFrame(), "dialog environment 7"));
  REQUIRE(retained_environment_dialog->Dismiss(dialog));
}

TEST_CASE("TestPopupContextAndMenuActionDismissTheirOwnLayers") {
  layer_app_compositions = 0;
  popup_focus_clicks = 0;
  layer_popup_context.reset();

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();

  const LayerId popup = layer_popup->Show(*layer_popup_target, [](PopupContext context) {
    layer_popup_context = context;
    return Text("context popup");
  });
  REQUIRE(ContainsText(BuildSettledFrame(platform, runtime), "context popup"));
  REQUIRE(layer_popup_context->Id() == popup);
  REQUIRE(layer_popup_context->Dismiss());
  REQUIRE(!ContainsText(BuildSettledFrame(platform, runtime), "context popup"));

  const LayerId menu = layer_menu->Show(*layer_menu_target, TestMenu("context menu", [] { ++popup_focus_clicks; }));
  REQUIRE(ContainsText(BuildSettledFrame(platform, runtime), "context menu"));
  runtime.HandleKeyEvent({KeyEventType::Down, Key::Enter});
  REQUIRE(popup_focus_clicks == 1);
  REQUIRE(!ContainsText(BuildSettledFrame(platform, runtime), "context menu"));
  REQUIRE(!layer_menu->Dismiss(menu));
  REQUIRE(layer_app_compositions == 1);
}

TEST_CASE("TestAnchoredPopupTracksPresentationBounds") {
  layer_app_compositions = 0;
  layer_popup.reset();

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();

  constexpr Color popup_color = Color::Rgb(180, 60, 90);
  layer_popup->Show(*layer_popup_target, [popup_color] {
    return Text("anchored popup").With(huxerui::Frame{50.0F, 20.0F}, huxerui::Background{popup_color});
  });
  const auto initial_bounds = FindPresentedRectWithColor(BuildSettledFrame(platform, runtime), popup_color);
  REQUIRE(initial_bounds.has_value());

  layer_anchor_offset = 50.0F;
  const std::optional<Rect> moved_bounds = FindPresentedRectWithColor(runtime.BuildFrame(), popup_color);
  REQUIRE(moved_bounds.has_value());
  REQUIRE(moved_bounds->x == initial_bounds->x + 30.0F);

  ClickAt(runtime, {190.0F, 110.0F}, 121);
  REQUIRE(!ContainsText(BuildSettledFrame(platform, runtime), "anchored popup"));
}

TEST_CASE("TestPopupTracksAndUpdatesNodeLocalAnchorBoundsWithoutReplacingContent") {
  layer_app_compositions = 0;
  local_anchor_content_compositions = 0;
  layer_popup.reset();

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();

  constexpr Color popup_color = Color::Rgb(80, 120, 210);
  const LayerId popup = layer_popup->ShowAtAnchor(
      *layer_popup_target,
      {10.0F, 5.0F, 20.0F, 10.0F},
      [popup_color] {
        ++local_anchor_content_compositions;
        return Spacer().With(huxerui::Frame{20.0F, 10.0F}, huxerui::Background{popup_color});
      },
      PopupOptions{
          .placement = AnchorPlacement{.side = AnchorSide::Below, .alignment = AnchorAlignment::Start},
          .viewport_margin = 0.0F,
      }
  );
  const auto initial_bounds = FindPresentedRectWithColor(BuildSettledFrame(platform, runtime), popup_color);
  REQUIRE(initial_bounds == Rect{30.0F, 19.0F, 20.0F, 10.0F});
  REQUIRE(local_anchor_content_compositions == 1);

  REQUIRE(layer_popup->UpdateAnchor(popup, {30.0F, 15.0F, 10.0F, 5.0F}));
  const std::optional<Rect> updated_bounds = FindPresentedRectWithColor(runtime.BuildFrame(), popup_color);
  REQUIRE(updated_bounds == Rect{50.0F, 24.0F, 20.0F, 10.0F});
  REQUIRE(local_anchor_content_compositions == 1);
  REQUIRE(layer_app_compositions == 1);

  layer_anchor_offset = 50.0F;
  const std::optional<Rect> moved_bounds = FindPresentedRectWithColor(runtime.BuildFrame(), popup_color);
  REQUIRE(moved_bounds == Rect{80.0F, 24.0F, 20.0F, 10.0F});
  REQUIRE(local_anchor_content_compositions == 1);
  REQUIRE_FALSE(layer_popup->UpdateAnchor(popup + 1000, {0.0F, 0.0F, 1.0F, 1.0F}));

  REQUIRE(layer_popup->Dismiss(popup));
  const LayerId full_anchor = layer_popup->Show(*layer_popup_target, [] { return Text("full anchor"); });
  REQUIRE_FALSE(layer_popup->UpdateAnchor(full_anchor, {0.0F, 0.0F, 1.0F, 1.0F}));
  REQUIRE(layer_popup->Dismiss(full_anchor));
  const LayerId fixed_anchor = layer_popup->ShowAt({40.0F, 20.0F}, [] { return Text("fixed anchor"); });
  REQUIRE_FALSE(layer_popup->UpdateAnchor(fixed_anchor, {0.0F, 0.0F, 1.0F, 1.0F}));
  REQUIRE(layer_popup->Dismiss(fixed_anchor));

  const LayerId bound_factory = layer_popup->ShowAtAnchor(
      *layer_popup_target,
      {0.0F, 0.0F, 1.0F, 1.0F},
      ParameterizedPopupContent,
      std::string{"local popup"},
      7
  );
  REQUIRE(ContainsText(BuildSettledFrame(platform, runtime), "local popup 7"));
  REQUIRE(layer_popup->Dismiss(bound_factory));
}

TEST_CASE("TestPopupLocalAnchorFollowsTheCurrentResolvedTransform") {
  layer_popup.reset();

  TestPlatform platform;
  UiWindow runtime{LocalAnchorTransformApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  runtime.BuildFrame();

  constexpr Rect local_anchor{10.0F, 5.0F, 20.0F, 10.0F};
  constexpr Color popup_color = Color::Rgb(120, 80, 210);
  layer_popup->ShowAtAnchor(
      *layer_popup_target,
      local_anchor,
      [popup_color] {
        return Spacer().With(huxerui::Frame{10.0F, 10.0F}, huxerui::Background{popup_color});
      },
      PopupOptions{
          .placement = AnchorPlacement{.side = AnchorSide::Below, .alignment = AnchorAlignment::Start},
          .gap = 0.0F,
          .viewport_margin = 0.0F,
      }
  );
  const auto initial_popup = FindPresentedRectWithColor(BuildSettledFrame(platform, runtime), popup_color);
  const detail::MountedNode* mounted_anchor = runtime.RootNode();
  REQUIRE(mounted_anchor != nullptr);
  const Rect initial_anchor = mounted_anchor->LocalToWindowBounds(local_anchor);
  REQUIRE(initial_popup == Rect{initial_anchor.x, initial_anchor.y + initial_anchor.height, 10.0F, 10.0F});

  local_anchor_transform_changed = true;
  const std::optional<Rect> transformed_popup = FindPresentedRectWithColor(runtime.BuildFrame(), popup_color);
  const Rect transformed_anchor = mounted_anchor->LocalToWindowBounds(local_anchor);
  REQUIRE(transformed_anchor != initial_anchor);
  REQUIRE(
      transformed_popup ==
      Rect{transformed_anchor.x, transformed_anchor.y + transformed_anchor.height, 10.0F, 10.0F}
  );
}

TEST_CASE("TestAnchoredPresentationDismissesWhenAnchorUnmounts") {
  layer_popup.reset();

  TestPlatform platform;
  UiWindow runtime{RemovableAnchorApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();

  const LayerId popup = layer_popup->Show(*layer_popup_target, [] { return Text("attached popup"); });
  REQUIRE(ContainsText(BuildSettledFrame(platform, runtime), "attached popup"));

  layer_anchor_visible = false;
  runtime.BuildFrame();
  REQUIRE(!layer_popup->Dismiss(popup));
  REQUIRE(!ContainsText(BuildSettledFrame(platform, runtime), "attached popup"));
}

TEST_CASE("TestLocalAnchoredPresentationDismissesWhenAnchorUnmounts") {
  layer_popup.reset();

  TestPlatform platform;
  UiWindow runtime{RemovableAnchorApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();

  const LayerId popup = layer_popup->ShowAtAnchor(
      *layer_popup_target, {5.0F, 5.0F, 20.0F, 10.0F}, [] { return Text("local attached popup"); });
  REQUIRE(ContainsText(BuildSettledFrame(platform, runtime), "local attached popup"));

  layer_anchor_visible = false;
  runtime.BuildFrame();
  REQUIRE(!layer_popup->Dismiss(popup));
  REQUIRE(!ContainsText(BuildSettledFrame(platform, runtime), "local attached popup"));
}

TEST_CASE("TestAnchoredPresentationFollowsViewHandleAcrossReplacement") {
  TestPlatform platform;
  UiWindow runtime{ReplaceableAnchorApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 120.0F}});
  runtime.BuildFrame();

  const LayerId popup = layer_popup->Show(
      *layer_popup_target, [] { return Text("attached popup"); }, PopupOptions{.viewport_margin = 0.0F});
  const auto initial = FindPresentedTextRect(BuildSettledFrame(platform, runtime), "attached popup");
  REQUIRE(initial);

  layer_anchor_variant = 1;
  REQUIRE(FindPresentedTextRect(runtime.BuildFrame(), "attached popup") == initial);

  layer_anchor_variant = 2;
  const auto moved = FindPresentedTextRect(runtime.BuildFrame(), "attached popup");
  REQUIRE(moved);
  REQUIRE(moved->x == Catch::Approx(initial->x + 40.0F));
  REQUIRE(layer_popup->Dismiss(popup));
}

TEST_CASE("TestNestedAnchorsSettleInOneFrame") {
  layer_popup.reset();
  nested_menu.reset();

  TestPlatform platform;
  UiWindow runtime{NestedAnchorApp, platform};
  runtime.SetWindowMetrics({.viewport = {400.0F, 240.0F}});
  runtime.BuildFrame();

  layer_popup->Show(*layer_popup_target, NestedAnchorContent);
  runtime.BuildFrame();
  REQUIRE(nested_menu.has_value());
  nested_menu->Show(*nested_menu_target, TestMenu("nested menu"));
  const auto initial_bounds = FindPresentedRectWithColor(BuildSettledFrame(platform, runtime), nested_menu_color);
  REQUIRE(initial_bounds.has_value());

  layer_anchor_offset = 50.0F;
  const std::optional<Rect> moved_bounds = FindPresentedRectWithColor(runtime.BuildFrame(), nested_menu_color);
  REQUIRE(moved_bounds.has_value());
  REQUIRE(moved_bounds->x == initial_bounds->x + 30.0F);
}

TEST_CASE("TestPopupAndMenuShareAViewHandle") {
  TestPlatform platform;
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  runtime.BuildFrame();

  const auto popup = layer_popup->Show(*layer_popup_target, [] { return Text("shared target popup"); });
  const auto menu = layer_menu->Show(*layer_popup_target, TestMenu("shared target menu"));
  REQUIRE(ContainsText(BuildSettledFrame(platform, runtime), "shared target popup"));
  REQUIRE(ContainsText(runtime.BuildFrame(), "shared target menu"));

  REQUIRE(layer_popup->Dismiss(popup));
  const auto& frame = BuildSettledFrame(platform, runtime);
  REQUIRE_FALSE(ContainsText(frame, "shared target popup"));
  REQUIRE(ContainsText(frame, "shared target menu"));
  REQUIRE(layer_menu->Dismiss(menu));
}

TEST_CASE("TestMenuTrapsFocusAndDismissesOnBack") {
  layer_menu.reset();
  popup_focus_clicks = 0;

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();

  layer_menu->Show(*layer_menu_target, {
      MenuItem("first menu item", [] { ++popup_focus_clicks; }),
      MenuItem("second menu item", [] {}),
  });
  REQUIRE(ContainsText(BuildSettledFrame(platform, runtime), "first menu item"));

  runtime.HandleKeyEvent({KeyEventType::Down, Key::Enter});
  REQUIRE(popup_focus_clicks == 1);

  runtime.HandleKeyEvent({KeyEventType::Down, Key::Escape});
  REQUIRE(!ContainsText(BuildSettledFrame(platform, runtime), "first menu item"));
}

TEST_CASE("TestPopupRetainsAnchorFocusOnlyForNonFocusableContent") {
  layer_popup.reset();

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 120.0F}});
  const std::optional<Rect> anchor = FindPresentedTextRect(runtime.BuildFrame(), "popup anchor");
  REQUIRE(anchor.has_value());
  ClickAt(runtime, {anchor->x + anchor->width * 0.5F, anchor->y + anchor->height * 0.5F}, 140);

  const auto find_semantic = [](const SemanticFrame& frame, std::string_view label) -> const SemanticNode& {
    const auto found = std::ranges::find(frame.nodes, label, &SemanticNode::label);
    REQUIRE(found != frame.nodes.end());
    return *found;
  };
  REQUIRE(find_semantic(*runtime.BuildCommit().semantic_frame, "popup anchor").focused);

  const LayerId popup = layer_popup->Show(
      *layer_popup_target,
      [] {
        return Text("retained popup")
            .With(huxerui::Frame{80.0F, 30.0F})
            .On<ViewEvents::Pointer>([](const PointerEvent&) {});
      },
      PopupOptions{
          .dismiss_on_outside_press = false,
          .retain_anchor_focus = true,
      }
  );
  const std::optional<Rect> retained = FindPresentedTextRect(BuildSettledFrame(platform, runtime), "retained popup");
  REQUIRE(retained.has_value());
  ClickAt(runtime, {retained->x + retained->width * 0.5F, retained->y + retained->height * 0.5F}, 141);
  REQUIRE(find_semantic(*runtime.BuildCommit().semantic_frame, "popup anchor").focused);

  REQUIRE(layer_popup->Update(popup, [] {
    return Button("popup focus").With(huxerui::Frame{80.0F, 30.0F});
  }));
  const std::optional<Rect> focusable = FindPresentedTextRect(runtime.BuildFrame(), "popup focus");
  REQUIRE(focusable.has_value());
  ClickAt(runtime, {focusable->x + focusable->width * 0.5F, focusable->y + focusable->height * 0.5F}, 142);
  const std::shared_ptr<const SemanticFrame> focused = runtime.BuildCommit().semantic_frame;
  REQUIRE_FALSE(find_semantic(*focused, "popup anchor").focused);
  REQUIRE(find_semantic(*focused, "popup focus").focused);
}

TEST_CASE("TestPointerFocusDoesNotEscapeTrappedLayer") {
  layer_background_clicks = 0;
  popup_focus_clicks = 0;
  layer_popup.reset();

  TestPlatform platform;
  UiWindow runtime{FocusTrapApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 120.0F}});
  runtime.BuildFrame();

  layer_popup->ShowAt(
      {120.0F, 40.0F},
      [] {
        return Button("popup focus").With(huxerui::Frame{80.0F, 30.0F}).OnClick([] { ++popup_focus_clicks; });
      },
      PopupOptions{
          .dismiss_on_outside_press = false,
          .trap_focus = true,
      }
  );
  runtime.BuildFrame();

  ClickAt(runtime, {20.0F, 15.0F}, 122);
  REQUIRE(layer_background_clicks == 1);
  runtime.HandleKeyEvent({KeyEventType::Down, Key::Enter});
  REQUIRE(layer_background_clicks == 1);
  REQUIRE(popup_focus_clicks == 1);
}

TEST_CASE("TestNestedLayerFocusRestoresAcrossRemovedLowerLayer") {
  layer_dialogs.reset();
  layer_menu.reset();
  layer_background_clicks = 0;

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();
  runtime.HandleKeyEvent({KeyEventType::Down, Key::Tab});

  const LayerId dialog = layer_dialogs->Show([] { return Button("dialog focus"); });
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  const LayerId menu = layer_menu->Show(*layer_menu_target, TestMenu("menu focus"));
  runtime.BuildFrame();

  REQUIRE(layer_dialogs->Dismiss(dialog));
  runtime.BuildFrame();
  REQUIRE(layer_menu->Dismiss(menu));
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);

  runtime.HandleKeyEvent({KeyEventType::Down, Key::Enter});
  REQUIRE(layer_background_clicks == 1);
}

TEST_CASE("Exiting dialogs keep the declared appearance during the fade", "[layers]") {
  const bool enabled = GENERATE(true, false);
  TestPlatform platform;
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  runtime.BuildFrame();

  const LayerId dialog = layer_dialogs->Show([enabled] {
    return Text("Dialog surface").With(
        Enabled{enabled},
        SurfaceStyle{.backdrop = BackdropFilter::GaussianBlur(4.0F)}
    );
  });
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  REQUIRE(layer_dialogs->Dismiss(dialog));
  runtime.BuildFrame();
  platform.AdvanceTime(0.04);

  const auto& frame = runtime.BuildRenderFrame();
  const auto batches = detail::PlanBackdropBatches(*frame.scene.root, 0, std::numeric_limits<std::size_t>::max(), 1.0F);
  REQUIRE(batches.size() == 1);
  REQUIRE(batches.front().size() == 1);
  const auto& draw = batches.front().front();
  REQUIRE(draw.opacity_groups.size() == (enabled ? 1 : 2));
  const float fade = draw.opacity_groups.back()->opacity;
  CHECK(fade > 0.0F);
  CHECK(fade < 1.0F);
  CHECK(draw.opacity == Catch::Approx(fade * (enabled ? 1.0F : ThemeSpec::Default().interactions.disabled_opacity)));
  if (enabled) CHECK_FALSE(draw.complex_clip_or_isolated);
}

TEST_CASE("TestExitingLayerCancelsInputUntilRemoval") {
  layer_dialogs.reset();
  layer_background_clicks = 0;
  exiting_layer_clicks = 0;
  exiting_layer_pointer_cancels = 0;

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  runtime.BuildFrame();

  const LayerId dialog = layer_dialogs->Show(ExitingLayerInputContent);
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  const std::optional<Rect> button = FindPresentedTextRect(runtime.BuildFrame(), "exiting input");
  REQUIRE(button.has_value());
  const Point pointer{
      button->x + button->width * 0.5F,
      button->y + button->height * 0.5F,
  };

  runtime.HandlePointerEvent(PointerEvent{PointerEventType::Down, 126, pointer});
  REQUIRE(layer_dialogs->Dismiss(dialog));
  REQUIRE(exiting_layer_pointer_cancels == 1);

  runtime.HandlePointerEvent(PointerEvent{PointerEventType::Up, 126, pointer});
  runtime.HandleKeyEvent(KeyEvent{KeyEventType::Down, Key::Enter});
  runtime.BuildFrame();
  runtime.HandleKeyEvent(KeyEvent{KeyEventType::Down, Key::Tab});
  runtime.HandleKeyEvent(KeyEvent{KeyEventType::Down, Key::Enter});
  REQUIRE(exiting_layer_clicks == 0);
  REQUIRE(layer_background_clicks == 0);

  SettlePresentation(platform, runtime);
  runtime.HandleKeyEvent(KeyEvent{KeyEventType::Down, Key::Tab});
  runtime.HandleKeyEvent(KeyEvent{KeyEventType::Down, Key::Enter});
  REQUIRE(layer_background_clicks == 1);
}

TEST_CASE("TestExitingLayerQuarantinesThePhysicalPointerSequence") {
  layer_dialogs.reset();
  exiting_layer_pointer_cancels = 0;
  quarantined_background_pointer_ups = 0;

  TestPlatform platform;
  UiWindow runtime{LayerPointerQuarantineApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  runtime.BuildFrame();

  const LayerId dialog = layer_dialogs->Show(ExitingLayerInputContent);
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  const std::optional<Rect> button = FindPresentedTextRect(runtime.BuildFrame(), "exiting input");
  REQUIRE(button.has_value());
  const Point pointer{
      button->x + button->width * 0.5F,
      button->y + button->height * 0.5F,
  };

  runtime.HandlePointerEvent(PointerEvent{PointerEventType::Down, 127, pointer});
  REQUIRE(layer_dialogs->Dismiss(dialog));
  REQUIRE(exiting_layer_pointer_cancels == 1);

  runtime.HandlePointerEvent(PointerEvent{PointerEventType::Up, 127, pointer});
  REQUIRE(quarantined_background_pointer_ups == 0);
}

TEST_CASE("TestDragStartLayerDismissalDoesNotPublishAfterCancellation") {
  raw_layers.reset();
  reentrant_drag_events.clear();
  AppOptions options;
  options.show_debug_overlay = false;
  options.window_hooks.push_back([](WindowContext& root) { raw_layers = root.Layers(); });

  TestPlatform platform;
  UiWindow runtime{LayerApp, platform, std::move(options)};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  runtime.BuildFrame();

  reentrant_drag_layer = raw_layers->Attach({}, ReentrantDragLayerContent);
  const std::optional<Rect> target = FindPresentedTextRect(runtime.BuildFrame(), "reentrant drag");
  REQUIRE(target.has_value());
  const Point pointer{
      target->x + target->width * 0.5F,
      target->y + target->height * 0.5F,
  };

  runtime.HandlePointerEvent(PointerEvent{PointerEventType::Down, 128, pointer});
  runtime.HandlePointerEvent(PointerEvent{PointerEventType::Move, 128, {pointer.x + 20.0F, pointer.y}});

  REQUIRE(reentrant_drag_events == std::vector<std::string>{"started", "canceled"});
}

TEST_CASE("TestDebugOverlayUsesSystemLayerScope") {
  layer_app_compositions = 0;
  layer_background_clicks = 0;
  AppOptions options;
  options.show_debug_overlay = true;
  options.window.content_mode = WindowContentMode::EdgeToEdge;

  TestPlatform platform;
  platform.process_metrics = ProcessMetrics{
      .cpu_time_seconds = 1.0,
      .memory_usage_bytes = 64ULL * 1024ULL * 1024ULL,
      .processor_count = 4,
  };
  UiWindow runtime{DebugOverlayApp, platform, std::move(options)};
  runtime.SetWindowMetrics({
      .viewport = {360.0F, 280.0F},
      .safe_area = {.top = 72.0F, .right = 40.0F, .bottom = 24.0F, .left = 64.0F},
      .title_bar = WindowTitleBarMetrics{.height = 80.0F, .left_inset = 20.0F, .right_inset = 100.0F},
  });
  const FlattenedScene& initial = runtime.BuildFrame();
  REQUIRE(ContainsText(initial, "DEBUG"));
  REQUIRE(!ContainsText(initial, "HuxerUI Performance"));
  const std::shared_ptr<const SemanticFrame> initial_semantics = runtime.LastCommit().semantic_frame;
  const auto debug_semantics = std::ranges::find(initial_semantics->nodes, std::string("DEBUG"), &SemanticNode::label);
  REQUIRE(debug_semantics != initial_semantics->nodes.end());
  REQUIRE(debug_semantics->role == SemanticRole::Button);
  REQUIRE(debug_semantics->expanded == false);
  REQUIRE(debug_semantics->children.empty());
  REQUIRE(std::ranges::count(initial_semantics->nodes, std::string("DEBUG"), &SemanticNode::label) == 1);
  const std::optional<Rect> banner_text = FindPresentedTextRect(initial, "DEBUG");
  REQUIRE(banner_text.has_value());
  REQUIRE(banner_text->x > 300.0F);
  REQUIRE(banner_text->x + banner_text->width <= 360.0F);
  REQUIRE(banner_text->y < 56.0F);
  REQUIRE(FindRectWithColor(initial, Color::Rgb(155, 38, 52)) != nullptr);
  REQUIRE(std::ranges::any_of(initial.Commands(), [](const PaintCommand& command) {
    const auto* shadow = std::get_if<DrawShadowCommand>(&command);
    return shadow != nullptr && shadow->color == Color::Rgb(0, 0, 0, 0.32F) && shadow->offset == Point{} &&
           shadow->blur_radius == 12.0F;
  }));
  REQUIRE(layer_app_compositions == 1);

  ClickAt(runtime, {20.0F, 220.0F}, 123);
  REQUIRE(layer_background_clicks == 1);

  ClickAt(runtime, {330.0F, 30.0F}, 124);
  const FlattenedScene& expanded = runtime.BuildFrame();
  REQUIRE(ContainsText(expanded, "DEBUG"));
  REQUIRE(ContainsText(expanded, "HuxerUI Performance"));
  REQUIRE(ContainsText(expanded, "FPS"));
  REQUIRE(ContainsText(expanded, "COMMIT"));
  REQUIRE(ContainsText(expanded, "CPU"));
  REQUIRE(ContainsText(expanded, "MEMORY"));
  const std::optional<Rect> panel_title = FindPresentedTextRect(expanded, "HuxerUI Performance");
  REQUIRE(panel_title.has_value());
  REQUIRE(panel_title->x >= 16.0F);
  REQUIRE(panel_title->y >= 16.0F);
  REQUIRE(panel_title->x < 64.0F);
  REQUIRE(panel_title->y < 72.0F);
  REQUIRE(FindRectWithColor(expanded, Color::Rgb(17, 22, 31, 0.97F)) != nullptr);
  REQUIRE(layer_app_compositions == 1);
  REQUIRE(runtime.LastCommit().next_frame_deadline.has_value());
  const auto expanded_debug_semantics = std::ranges::find(
      runtime.LastCommit().semantic_frame->nodes,
      std::string("DEBUG"),
      &SemanticNode::label
  );
  REQUIRE(expanded_debug_semantics != runtime.LastCommit().semantic_frame->nodes.end());
  REQUIRE(expanded_debug_semantics->expanded == true);

  const FlattenedScene& initialized = runtime.BuildFrame();
  REQUIRE(ContainsText(initialized, "64.0 MiB"));
  REQUIRE(ContainsText(initialized, "Damage 0.0%  /  360 x 280"));

  platform.AdvanceTime(1.0);
  platform.process_metrics = ProcessMetrics{
      .cpu_time_seconds = 1.2,
      .memory_usage_bytes = 72ULL * 1024ULL * 1024ULL,
      .processor_count = 4,
  };
  runtime.BuildFrame();
  const FlattenedScene& sampled = runtime.BuildFrame();
  REQUIRE(ContainsText(sampled, "2"));
  REQUIRE(ContainsText(sampled, "5.0%"));
  REQUIRE(ContainsText(sampled, "72.0 MiB"));
  REQUIRE(layer_app_compositions == 1);

  ClickAt(runtime, {330.0F, 30.0F}, 125);
  const FlattenedScene& collapsed = runtime.BuildFrame();
  REQUIRE(ContainsText(collapsed, "DEBUG"));
  REQUIRE(!ContainsText(collapsed, "HuxerUI Performance"));
  REQUIRE(layer_app_compositions == 1);
  REQUIRE(layer_background_clicks == 1);
  platform.AdvanceTime(1.0);
  runtime.BuildFrame();
  REQUIRE(!runtime.LastCommit().next_frame_deadline.has_value());

  platform.process_metrics = ProcessMetrics{
      .cpu_time_seconds = 5.0,
      .memory_usage_bytes = 96ULL * 1024ULL * 1024ULL,
      .processor_count = 4,
  };
  ClickAt(runtime, {330.0F, 30.0F}, 127);
  const FlattenedScene& reopened = runtime.BuildFrame();
  REQUIRE(ContainsText(reopened, "HuxerUI Performance"));
  REQUIRE(!ContainsText(reopened, "72.0 MiB"));
  REQUIRE(!ContainsText(reopened, "5.0%"));

  const FlattenedScene& reset_baseline = runtime.BuildFrame();
  REQUIRE(ContainsText(reset_baseline, "96.0 MiB"));
  REQUIRE(!ContainsText(reset_baseline, "5.0%"));

  platform.AdvanceTime(1.0);
  platform.process_metrics = ProcessMetrics{
      .cpu_time_seconds = 5.4,
      .memory_usage_bytes = 96ULL * 1024ULL * 1024ULL,
      .processor_count = 4,
  };
  runtime.BuildFrame();
  REQUIRE(ContainsText(runtime.BuildFrame(), "10.0%"));
}

TEST_CASE("TestDebugMetricsSamplesPaintedFramesAndProcessUsage") {
  TestPlatform platform;
  platform.process_metrics = ProcessMetrics{
      .cpu_time_seconds = 2.0,
      .memory_usage_bytes = 48ULL * 1024ULL * 1024ULL,
      .processor_count = 4,
  };
  detail::DebugMetricsSampler metrics{platform};
  metrics.Sample(0.0);

  metrics.RecordCommit(0.004, DamageRegion{.full = true}, {200.0F, 100.0F});
  metrics.RecordCommit(0.001, {}, {200.0F, 100.0F});
  platform.process_metrics = ProcessMetrics{
      .cpu_time_seconds = 2.2,
      .memory_usage_bytes = 56ULL * 1024ULL * 1024ULL,
      .processor_count = 4,
  };
  const detail::DebugMetricsSnapshot sampled = metrics.Sample(1.0);
  REQUIRE(sampled.painted_frame_count == 1);
  REQUIRE(sampled.fps == 1.0F);
  REQUIRE(sampled.average_commit_time_ms == 4.0F);
  REQUIRE(sampled.maximum_commit_time_ms == 4.0F);
  REQUIRE(sampled.cpu_percent == 5.0F);
  REQUIRE(sampled.memory_usage_bytes == 56ULL * 1024ULL * 1024ULL);
  REQUIRE(sampled.average_damage_ratio == 1.0F);
  REQUIRE(sampled.viewport == Size{200.0F, 100.0F});

  metrics.RecordCommit(0.003, DamageRegion{.full = true}, {200.0F, 100.0F});
  const detail::DebugMetricsSnapshot next_sample = metrics.Sample(2.0);
  REQUIRE(next_sample.painted_frame_count == 1);
  REQUIRE(next_sample.fps == 1.0F);
  REQUIRE(next_sample.average_commit_time_ms == 3.0F);
}

TEST_CASE("TestDebugOverlayDefaultMatchesBuildConfiguration") {
  const AppOptions options;
#if defined(NDEBUG)
  REQUIRE(!options.show_debug_overlay);
#else
  REQUIRE(options.show_debug_overlay);
#endif
}

TEST_CASE("TestDebugLayoutGuidesFollowScrollClipsAndDoNotRequestFramesOrConsumeClicks", "[layout-guides]") {
  constexpr Color alignment_color = Color::Rgb(74, 222, 128, 0.9F);
  constexpr Color bounds_color = Color::Rgb(45, 212, 191, 0.9F);
  constexpr Color gap_color = Color::Rgb(236, 72, 153, 0.3F);
  constexpr Color padding_color = Color::Rgb(251, 191, 36, 0.28F);
  constexpr Color viewport_color = Color::Rgb(96, 165, 250, 0.95F);
  const auto has_border = [](const FlattenedScene& scene, Rect bounds, Color color) {
    return std::ranges::any_of(scene.Commands(), [&](const PaintCommand& command) {
      const auto* border = std::get_if<DrawBorderCommand>(&command);
      return border != nullptr && border->rect == bounds && border->color == color;
    });
  };
  const auto has_fill = [](const FlattenedScene& scene, Rect bounds, Color color) {
    return std::ranges::any_of(scene.Commands(), [&](const PaintCommand& command) {
      const auto* fill = std::get_if<DrawRectCommand>(&command);
      return fill != nullptr && fill->rect == bounds && BrushIsColor(fill->brush, color);
    });
  };

  layer_app_compositions = 0;
  layer_background_clicks = 0;
  TestPlatform platform;
  UiWindow runtime{DebugLayoutApp, platform, AppOptions{.show_debug_overlay = true}};
  const Point ribbon{450.0F, 30.0F};
  const Rect spacer{56.0F, 8.0F, 382.0F, 24.0F};
  const Rect viewport{5.0F, 45.0F, 90.0F, 54.0F};
  runtime.SetWindowMetrics({.viewport = {480.0F, 300.0F}});
  REQUIRE_FALSE(has_fill(runtime.BuildFrame(), spacer, gap_color));

  const auto toggle_guides = [&](SemanticCheckedState checked) {
    ClickAt(runtime, ribbon);
    runtime.BuildFrame();
    const auto& nodes = runtime.LastCommit().semantic_frame->nodes;
    const auto toggle = std::ranges::find(nodes, "Layout guides", &SemanticNode::label);
    REQUIRE(toggle != nodes.end());
    REQUIRE(toggle->role == SemanticRole::Switch);
    REQUIRE(toggle->checked == checked);
    ClickAt(runtime, {toggle->bounds.x + 8.0F, toggle->bounds.y + toggle->bounds.height * 0.5F});
    runtime.BuildFrame();
    ClickAt(runtime, ribbon);
    runtime.HandlePointerEvent({PointerEventType::Move, 0, {400.0F, 200.0F}});
    SettlePresentation(platform, runtime, 2.0);
    SettlePresentation(platform, runtime);
  };

  toggle_guides(SemanticCheckedState::Unchecked);
  const auto& enabled = runtime.BuildFrame();
  REQUIRE_FALSE(ContainsText(enabled, "HuxerUI Performance"));
  REQUIRE(has_fill(enabled, spacer, gap_color));
  REQUIRE(has_fill(enabled, {52.0F, 8.0F, 4.0F, 24.0F}, gap_color));
  REQUIRE(has_fill(enabled, {0.0F, 0.0F, 480.0F, 8.0F}, padding_color));
  REQUIRE(has_border(enabled, viewport, viewport_color));
  REQUIRE(has_border(enabled, {5.0F, 45.0F, 72.0F, 30.0F}, bounds_color));
  REQUIRE(std::ranges::any_of(enabled.Commands(), [&](const PaintCommand& command) {
    const auto* line = std::get_if<DrawLineCommand>(&command);
    return line != nullptr && line->color == alignment_color &&
           line->start == Point{8.0F, 20.0F} && line->end == Point{472.0F, 20.0F};
  }));

  const int requested_frames = platform.requested_frames;
  platform.AdvanceTime(2.0);
  const auto& idle = runtime.BuildCommit();
  REQUIRE_FALSE(idle.next_frame_deadline.has_value());
  REQUIRE_FALSE(idle.render_frame.damage.full);
  REQUIRE(idle.render_frame.damage.rects.empty());
  REQUIRE(platform.requested_frames == requested_frames);

  REQUIRE(debug_layout_scroll.ScrollTo(40.0F));
  const auto& scrolled = runtime.BuildFrame();
  REQUIRE_FALSE(has_border(scrolled, {5.0F, 5.0F, 72.0F, 30.0F}, bounds_color));
  std::vector<Rect> clips;
  bool found_partial_guide = false;
  for (const auto& command : scrolled.Commands()) {
    if (const auto* clip = std::get_if<PushClipCommand>(&command)) {
      clips.push_back(clip->rect);
    } else if (std::holds_alternative<PopClipCommand>(command)) {
      REQUIRE_FALSE(clips.empty());
      clips.pop_back();
    } else if (const auto* border = std::get_if<DrawBorderCommand>(&command);
               border != nullptr && border->rect == Rect{5.0F, 35.0F, 73.0F, 36.0F} && border->color == bounds_color) {
      REQUIRE_FALSE(clips.empty());
      REQUIRE(clips.back() == viewport);
      found_partial_guide = true;
    }
  }
  REQUIRE(found_partial_guide);

  const auto padding_guides = [&](const FlattenedScene& scene) {
    return std::ranges::count_if(scene.Commands(), [&](const PaintCommand& command) {
      const auto* fill = std::get_if<DrawRectCommand>(&command);
      return fill != nullptr && BrushIsColor(fill->brush, padding_color);
    });
  };
  const auto application_padding = padding_guides(scrolled);
  const LayerId popup_id = layer_popup->ShowAt({350.0F, 250.0F}, [] {
    return Text("popup content").With(Padding{13.0F});
  });
  REQUIRE(popup_id != LayerId{});
  const auto& popup = BuildSettledFrame(platform, runtime);
  REQUIRE(ContainsText(popup, "popup content"));
  REQUIRE(padding_guides(popup) == application_padding);

  REQUIRE(layer_popup->Dismiss(popup_id));
  BuildSettledFrame(platform, runtime);
  ClickAt(runtime, {25.0F, 20.0F});
  REQUIRE(layer_background_clicks == 1);
  REQUIRE(layer_app_compositions == 1);

  toggle_guides(SemanticCheckedState::Checked);
  const auto& disabled = runtime.BuildFrame();
  REQUIRE_FALSE(has_fill(disabled, spacer, gap_color));
  REQUIRE_FALSE(has_border(disabled, viewport, viewport_color));
  REQUIRE(layer_app_compositions == 1);
}

TEST_CASE("TestBottomSheetDoesNotUseDialogStyleScrim") {
  layer_bottom_sheet.reset();

  TestPlatform platform;
  UiWindow runtime{BottomSheetThemeApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime.BuildFrame();

  layer_bottom_sheet->Show([] { return Text("sheet").With(huxerui::Frame{80.0F, 30.0F}); });
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  constexpr Color scrim_color = Color::Rgb(20, 80, 160, 0.25F);
  const DrawRectCommand* scrim = FindRectWithColor(runtime.BuildFrame(), scrim_color);
  REQUIRE(scrim != nullptr);
  constexpr Rect expected_scrim{0.0F, 0.0F, 200.0F, 120.0F};
  REQUIRE(scrim->rect == expected_scrim);
}

TEST_CASE("TestRuntimeDestructionDoesNotScheduleLayerFrames") {
  TestPlatform platform;
  auto runtime = std::make_unique<UiWindow>(DestructionApp, platform);
  runtime->SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  runtime->BuildFrame();
  const int requested_frames = platform.requested_frames;

  runtime.reset();
  REQUIRE(platform.requested_frames == requested_frames);
}

} // namespace huxerui::test
