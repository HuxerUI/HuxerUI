#include "runtime_test_support.h"

#include <deque>
#include <limits>
#include <thread>

#include "application/window_internal.h"
#include "graphics/paint_internal.h"

namespace huxerui::test {

namespace {

class KeyboardTestTextInput final : public PlatformTextInput {
public:
  void Start(TextInputSessionId session_id, const TextInputConfiguration&, const TextInputState&,
             const TextInputGeometry& geometry) override {
    started_sessions.push_back(session_id);
    active_session = session_id;
    latest_geometry = geometry;
  }

  void Update(TextInputSessionId session_id, const TextInputState&, const TextInputGeometry& geometry) override {
    if (active_session == session_id) {
      latest_geometry = geometry;
    }
  }

  void Restart(TextInputSessionId session_id, const TextInputConfiguration&, const TextInputState&,
               const TextInputGeometry& geometry) override {
    restarted_sessions.push_back(session_id);
    active_session = session_id;
    latest_geometry = geometry;
  }

  void Stop(TextInputSessionId session_id) override {
    stopped_sessions.push_back(session_id);
    if (active_session == session_id) {
      active_session.reset();
    }
  }

  std::vector<TextInputSessionId> started_sessions;
  std::vector<TextInputSessionId> restarted_sessions;
  std::vector<TextInputSessionId> stopped_sessions;
  std::optional<TextInputSessionId> active_session;
  TextInputGeometry latest_geometry;
};

constexpr Color status_color = Color::Rgb(18, 24, 32);
constexpr Color navigation_color = Color::Rgb(246, 248, 252);
int window_compositions = 0;
int title_bar_compositions = 0;
bool use_light_status_bar = false;
Color title_bar_background = Color::Rgb(48, 32, 96);
std::optional<WindowHandle> window_handle;
constexpr Color keyboard_toolbar_color = Color::Rgb(231, 26, 115);
constexpr Color keyboard_canvas_color = Color::Rgb(220, 236, 252);
int keyboard_toolbar_clicks = 0;
bool handle_minimize_request = false;
bool handle_close_request = false;
int minimize_requests = 0;
int close_requests = 0;

View WindowContentApp() {
  ++window_compositions;
  return Column {
    Text("window content"),
  }.With(CrossAlign(CrossAxisAlignment::Stretch));
}

View SelectiveSafeAreaApp() {
  return Column {
    Text("selective content").With(huxerui::SafeAreaPadding{}),
  }.With(
      Padding{EdgeInsets{.top = 1.0F, .right = 2.0F, .bottom = 3.0F, .left = 4.0F}},
      huxerui::SafeAreaPadding{.bottom = false},
      CrossAlign(CrossAxisAlignment::Stretch)
  );
}

View WindowAppearanceApp() {
  return Stack {}.With(
      Background(status_color),
      huxerui::SystemBarsAppearance{
          .status_bar_background = status_color,
          .navigation_bar_background = navigation_color,
      }
  );
}

View MutableWindowAppearanceApp() {
  return Stack {}.With(
      Background(status_color),
      huxerui::SystemBarsAppearance{
          .status_bar_background = use_light_status_bar ? Color::White() : status_color,
          .navigation_bar_background = navigation_color,
      }
  );
}

View WindowTitleBarApp() {
  ++title_bar_compositions;
  return Column {
    WindowTitleBar {
      Text("Title").With(Frame{.width = 40.0F, .height = 20.0F}),
      Button("Action").OnClick([] {}).With(Frame{.width = 60.0F, .height = 24.0F}),
    }.With(Padding(4.0F), Spacing(10.0F)),
    Spacer().With(Grow(1.0F)),
  }.With(CrossAlign(CrossAxisAlignment::Stretch));
}

View WindowCommandsApp() {
  window_handle = UseWindow();
  return Spacer();
}

View KeyboardAvoidanceApp() {
  ++window_compositions;
  window_handle = UseWindow();
  return Stack {
    Spacer().With(Frame{.width = 200.0F, .height = 300.0F}, Background(keyboard_canvas_color)),
    Stack {
      Button("Toolbar").OnClick([] { ++keyboard_toolbar_clicks; })
          .With(Frame{.width = 80.0F, .height = 30.0F}, Background(keyboard_toolbar_color), AvoidKeyboard{.gap = 4.0F}),
    }.With(Align(HorizontalAlignment::Start, VerticalAlignment::End)),
  }.With(Align(HorizontalAlignment::Stretch, VerticalAlignment::Stretch));
}

View WindowRequestsApp() {
  window_handle = UseWindow();
  window_handle->OnMinimizeRequest([] {
    ++minimize_requests;
    return handle_minimize_request;
  });
  window_handle->OnCloseRequest([] {
    ++close_requests;
    return handle_close_request;
  });
  return Spacer();
}

View MutableTitleBarBackgroundApp() {
  return Column {
    WindowTitleBar {Text("Title")}.With(Background(title_bar_background)),
    Spacer().With(Grow(1.0F)),
  }.With(CrossAlign(CrossAxisAlignment::Stretch));
}

} // namespace

TEST_CASE("WindowSafeAreaModeConstrainsApplicationContent") {
  window_compositions = 0;
  TestPlatform platform;
  UiWindow runtime(WindowContentApp, platform);
  runtime.SetWindowMetrics({
      .viewport = {200.0F, 120.0F},
      .safe_area = {.top = 20.0F, .right = 12.0F, .bottom = 10.0F, .left = 8.0F},
  });
  runtime.BuildFrame();

  const detail::MountedNode* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->PresentationBounds().x == 8.0F);
  REQUIRE(root->PresentationBounds().y == 20.0F);
  REQUIRE((root->LayoutSize() == Size{180.0F, 90.0F}));
  REQUIRE(window_compositions == 1);

  runtime.SetWindowMetrics({
      .viewport = {200.0F, 120.0F},
      .safe_area = {.top = 24.0F, .right = 12.0F, .bottom = 10.0F, .left = 8.0F},
  });
  runtime.BuildFrame();
  REQUIRE(window_compositions == 1);
  REQUIRE(root->PresentationBounds().y == 24.0F);
  REQUIRE((root->LayoutSize() == Size{180.0F, 86.0F}));
}

TEST_CASE("WindowEdgeToEdgeModeLetsViewsConsumeSelectedInsets") {
  TestPlatform platform;
  AppOptions options;
  options.show_debug_overlay = false;
  options.window.content_mode = WindowContentMode::EdgeToEdge;
  UiWindow runtime(SelectiveSafeAreaApp, platform, options);
  runtime.SetWindowMetrics({
      .viewport = {200.0F, 120.0F},
      .safe_area = {.top = 20.0F, .right = 12.0F, .bottom = 10.0F, .left = 8.0F},
  });
  runtime.BuildFrame();

  const detail::MountedNode* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->LayoutOffset() == Point{});
  REQUIRE((root->LayoutSize() == Size{200.0F, 120.0F}));
  REQUIRE((root->resolved_padding == EdgeInsets{.top = 21.0F, .right = 14.0F, .bottom = 3.0F, .left = 12.0F}));
  REQUIRE((root->ChildAt(0).LayoutOffset() == Point{12.0F, 21.0F}));
  REQUIRE(
      (static_cast<const detail::MountedNode&>(root->ChildAt(0)).resolved_padding ==
       EdgeInsets{.bottom = 10.0F})
  );
}

TEST_CASE("Window keyboard avoidance moves only intersecting views in overlay mode", "[keyboard-avoidance]") {
  const bool overlay = GENERATE(true, false);
  window_handle.reset();
  keyboard_toolbar_clicks = 0;
  window_compositions = 0;
  TestPlatform platform;
  AppOptions options;
  options.show_debug_overlay = false;
  options.window.keyboard_avoidance = overlay ? KeyboardAvoidance::Overlay : KeyboardAvoidance::Resize;
  UiWindow runtime(KeyboardAvoidanceApp, platform, options);
  WindowMetrics metrics{.viewport = {200.0F, 300.0F}, .safe_area = {.bottom = 20.0F}};
  runtime.SetWindowMetrics(metrics);
  const auto& initial_scene = runtime.BuildFrame();
  const auto initial_toolbar = FindPresentedRectWithColor(initial_scene, keyboard_toolbar_color);
  const auto initial_canvas = FindPresentedRectWithColor(initial_scene, keyboard_canvas_color);
  REQUIRE(initial_toolbar.has_value());
  REQUIRE(initial_canvas.has_value());
  REQUIRE(window_handle.has_value());
  CHECK_FALSE(window_handle->KeyboardBounds());

  metrics.keyboard_bounds = Rect{0.0F, 180.0F, 200.0F, 120.0F};
  runtime.SetWindowMetrics(metrics);
  const auto& keyboard_scene = runtime.BuildFrame();
  CHECK(window_handle->KeyboardBounds() == metrics.keyboard_bounds);
  const auto toolbar = FindPresentedRectWithColor(keyboard_scene, keyboard_toolbar_color);
  REQUIRE(toolbar.has_value());
  CHECK(toolbar->height == initial_toolbar->height);
  CHECK(toolbar->y + toolbar->height == (overlay ? 176.0F : initial_toolbar->y + initial_toolbar->height));
  CHECK(FindPresentedRectWithColor(keyboard_scene, keyboard_canvas_color) == initial_canvas);
  CHECK(window_compositions == 1);
  const Point center{toolbar->x + toolbar->width / 2.0F, toolbar->y + toolbar->height / 2.0F};
  runtime.HandlePointerEvent({PointerEventType::Down, 1, center, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 1, center, PointerDeviceKind::Touch});
  CHECK(keyboard_toolbar_clicks == 1);

  metrics.keyboard_bounds = Rect{120.0F, 220.0F, 80.0F, 80.0F};
  runtime.SetWindowMetrics(metrics);
  CHECK(FindPresentedRectWithColor(runtime.BuildFrame(), keyboard_toolbar_color) == initial_toolbar);
  metrics.keyboard_bounds.reset();
  runtime.SetWindowMetrics(metrics);
  CHECK(FindPresentedRectWithColor(runtime.BuildFrame(), keyboard_toolbar_color) == initial_toolbar);
  CHECK_FALSE(window_handle->KeyboardBounds());
}

TEST_CASE("A host-resized viewport keeps full-window keyboard bounds without a second lift", "[keyboard-avoidance]") {
  TestPlatform platform;
  UiWindow runtime(KeyboardAvoidanceApp, platform);
  WindowMetrics metrics{.viewport = {200.0F, 300.0F}, .safe_area = {.bottom = 20.0F}};
  runtime.SetWindowMetrics(metrics);
  const auto initial = FindPresentedRectWithColor(runtime.BuildFrame(), keyboard_toolbar_color);
  REQUIRE(initial.has_value());

  // ArkUI can deliver the avoidance area and the new surface dimensions in separate callbacks.
  metrics.keyboard_bounds = Rect{0.0F, 180.0F, 200.0F, 120.0F};
  runtime.SetWindowMetrics(metrics);
  CHECK(FindPresentedRectWithColor(runtime.BuildFrame(), keyboard_toolbar_color) == initial);
  metrics.viewport.height = 180.0F;
  metrics.safe_area.bottom = 0.0F;
  runtime.SetWindowMetrics(metrics);
  const auto toolbar = FindPresentedRectWithColor(runtime.BuildFrame(), keyboard_toolbar_color);
  REQUIRE(toolbar.has_value());
  CHECK(toolbar->y + toolbar->height == 180.0F);
  CHECK(window_handle->KeyboardBounds() == metrics.keyboard_bounds);
}

TEST_CASE("Window keyboard bounds are observable and clear on retirement", "[keyboard-avoidance]") {
  TestPlatform platform;
  window_handle.reset();
  {
    UiWindow runtime([]() -> View {
      window_handle = UseWindow();
      return Text(window_handle->KeyboardBounds() ? "Obstructed" : "Clear");
    }, platform);
    WindowMetrics metrics{.viewport = {200.0F, 200.0F}};
    runtime.SetWindowMetrics(metrics);
    CHECK(ContainsText(runtime.BuildFrame(), "Clear"));
    metrics.keyboard_bounds = Rect{0.0F, 200.0F, 200.0F, 100.0F};
    runtime.SetWindowMetrics(metrics);
    CHECK(ContainsText(runtime.BuildFrame(), "Obstructed"));
    CHECK(window_handle->KeyboardBounds() == metrics.keyboard_bounds);
  }
  CHECK_FALSE(window_handle->KeyboardBounds());
}

TEST_CASE("ResolveKeyboardWindowMetrics resizes only for bottom-docked keyboards", "[keyboard-avoidance]") {
  constexpr Size host_viewport{1180.0F, 820.0F};
  constexpr EdgeInsets host_safe_area{.top = 24.0F, .right = 0.0F, .bottom = 20.0F, .left = 0.0F};

  SECTION("Bottom-docked keyboard shrinks Resize viewport and clears bottom safe area") {
    const Rect docked{0.0F, 500.0F, 1180.0F, 320.0F};
    CHECK(detail::IsBottomDockedKeyboard(docked, host_viewport));
    const WindowMetrics resized =
        detail::ResolveKeyboardWindowMetrics(host_viewport, host_safe_area, docked, KeyboardAvoidance::Resize);
    CHECK(resized.viewport == Size{1180.0F, 500.0F});
    CHECK(resized.safe_area == EdgeInsets{.top = 24.0F, .bottom = 0.0F});
    CHECK(resized.keyboard_bounds == docked);

    const WindowMetrics overlay =
        detail::ResolveKeyboardWindowMetrics(host_viewport, host_safe_area, docked, KeyboardAvoidance::Overlay);
    CHECK(overlay.viewport == host_viewport);
    CHECK(overlay.safe_area == host_safe_area);
    CHECK(overlay.keyboard_bounds == docked);
  }

  SECTION("Fractional scale rounding within one DIP still counts as bottom-docked") {
    const Rect rounded{0.75F, 500.25F, 1178.5F, 319.0F};
    CHECK(detail::IsBottomDockedKeyboard(rounded, host_viewport));
    const WindowMetrics resized =
        detail::ResolveKeyboardWindowMetrics(host_viewport, host_safe_area, rounded, KeyboardAvoidance::Resize);
    CHECK(resized.viewport == Size{1180.0F, 500.25F});
    CHECK(resized.safe_area.bottom == 0.0F);
  }

  SECTION("Floating and undocked keyboards preserve the full Resize viewport and bottom safe area") {
    const Rect floating_mid{420.0F, 220.0F, 320.0F, 250.0F};
    const Rect floating_bottom{420.0F, 570.0F, 320.0F, 250.0F};
    const Rect undocked_split{0.0F, 360.0F, 1180.0F, 260.0F};
    for (const Rect& keyboard : {floating_mid, floating_bottom, undocked_split}) {
      CHECK_FALSE(detail::IsBottomDockedKeyboard(keyboard, host_viewport));
      const WindowMetrics metrics =
          detail::ResolveKeyboardWindowMetrics(host_viewport, host_safe_area, keyboard, KeyboardAvoidance::Resize);
      CHECK(metrics.viewport == host_viewport);
      CHECK(metrics.safe_area == host_safe_area);
      CHECK(metrics.keyboard_bounds == keyboard);
    }
  }
}

TEST_CASE("Overlay docked keyboard constrains presentation layers without recomposing the root",
          "[keyboard-avoidance]") {
  static constexpr Color popup_surface_color = Color::Rgb(84, 56, 196);
  static constexpr Color dialog_surface_color = Color::Rgb(198, 92, 24);
  static constexpr Color sheet_surface_color = Color::Rgb(24, 128, 178);

  static int compositions;
  static int snack_clicks;
  static std::optional<SnackBarHandle> snack_bar;
  static std::optional<PopupHandle> popup;
  static std::optional<DialogHandle> dialog;
  static std::optional<BottomSheetHandle> bottom_sheet;
  static std::optional<ViewHandle> mid_anchor;
  static std::optional<ViewHandle> bottom_toolbar_anchor;
  compositions = 0;
  snack_clicks = 0;
  snack_bar.reset();
  popup.reset();
  dialog.reset();
  bottom_sheet.reset();
  mid_anchor.reset();
  bottom_toolbar_anchor.reset();

  TestPlatform platform;
  AppOptions options;
  options.show_debug_overlay = false;
  options.window.keyboard_avoidance = KeyboardAvoidance::Overlay;
  UiWindow runtime([]() -> View {
    ++compositions;
    SnackBarStyle custom_snack = SnackBarStyle::Default();
    custom_snack.motion = std::nullopt;
    DialogStyle custom_dialog = DialogStyle::Default();
    custom_dialog.motion = std::nullopt;
    BottomSheetStyle custom_sheet = BottomSheetStyle::Default();
    custom_sheet.enter = SnapSpec{};
    custom_sheet.exit = SnapSpec{};
    ThemeDefinition theme = HuxerThemeDefinition();
    theme.Set(custom_snack);
    theme.Set(PopupStyle{});
    theme.Set(custom_dialog);
    theme.Set(custom_sheet);

    return Theme {
      std::move(theme),
      Scope([]() -> View {
        snack_bar = UseSnackBar();
        popup = UsePopup();
        dialog = UseDialog();
        bottom_sheet = UseBottomSheet();
        mid_anchor = UseViewHandle();
        bottom_toolbar_anchor = UseViewHandle();
        return Stack {
          Column {
            Stack {}.With(Frame{.width = 60.0F, .height = 80.0F}),
            Stack {}.With(Frame{.width = 60.0F, .height = 30.0F}, *mid_anchor),
          },
          Stack {
            Stack {}.With(
                Frame{.width = 80.0F, .height = 30.0F},
                *bottom_toolbar_anchor,
                AvoidKeyboard{.gap = 4.0F}
            ),
          }.With(Align(HorizontalAlignment::Start, VerticalAlignment::End)),
        }.With(Align(HorizontalAlignment::Stretch, VerticalAlignment::Stretch));
      }),
    };
  }, platform, options);

  WindowMetrics metrics{
      .viewport = {200.0F, 300.0F},
      .safe_area = {.top = 20.0F, .bottom = 20.0F},
  };
  runtime.SetWindowMetrics(metrics);
  runtime.BuildFrame();
  REQUIRE(compositions == 1);

  SECTION("SnackBar follows docked keyboard height changes and ignores floating keyboards") {
    snack_bar->Show("Saved", "Undo", [] { ++snack_clicks; });
    const auto initial_action = FindPresentedTextRect(runtime.BuildFrame(), "Undo");
    REQUIRE(initial_action.has_value());
    CHECK(initial_action->y + initial_action->height > 200.0F);

    metrics.keyboard_bounds = Rect{0.0F, 180.0F, 200.0F, 120.0F};
    runtime.SetWindowMetrics(metrics);
    const auto lifted_action = FindPresentedTextRect(runtime.BuildFrame(), "Undo");
    REQUIRE(lifted_action.has_value());
    CHECK(lifted_action->y + lifted_action->height <= 180.0F);
    CHECK(compositions == 1);

    ClickAt(runtime, {lifted_action->x + lifted_action->width * 0.5F, lifted_action->y + lifted_action->height * 0.5F});
    CHECK(snack_clicks == 1);

    snack_bar->Show("Saved", "Undo", [] { ++snack_clicks; });
    runtime.BuildFrame();

    metrics.keyboard_bounds = Rect{0.0F, 150.0F, 200.0F, 150.0F};
    runtime.SetWindowMetrics(metrics);
    const auto higher_action = FindPresentedTextRect(runtime.BuildFrame(), "Undo");
    REQUIRE(higher_action.has_value());
    CHECK(higher_action->y + higher_action->height <= 150.0F);
    CHECK(higher_action->y < lifted_action->y);

    metrics.keyboard_bounds = Rect{110.0F, 160.0F, 80.0F, 80.0F};
    runtime.SetWindowMetrics(metrics);
    const auto floating_action = FindPresentedTextRect(runtime.BuildFrame(), "Undo");
    REQUIRE(floating_action.has_value());
    CHECK(*floating_action == *initial_action);

    metrics.keyboard_bounds.reset();
    runtime.SetWindowMetrics(metrics);
    const auto restored_action = FindPresentedTextRect(runtime.BuildFrame(), "Undo");
    REQUIRE(restored_action.has_value());
    CHECK(*restored_action == *initial_action);
    CHECK(compositions == 1);
  }

  SECTION("Dialog centers above a docked keyboard while keeping a full-window barrier") {
    dialog->Show([](DialogContext) -> View {
      return Stack {}.With(Frame{.width = 100.0F, .height = 60.0F}, Background(dialog_surface_color));
    });
    const auto initial_dialog = FindPresentedRectWithColor(runtime.BuildFrame(), dialog_surface_color);
    REQUIRE(initial_dialog.has_value());
    CHECK(initial_dialog->y == Catch::Approx(120.0F));

    metrics.keyboard_bounds = Rect{0.0F, 180.0F, 200.0F, 120.0F};
    runtime.SetWindowMetrics(metrics);
    const FlattenedScene& keyboard_scene = runtime.BuildFrame();
    const auto lifted_dialog = FindPresentedRectWithColor(keyboard_scene, dialog_surface_color);
    REQUIRE(lifted_dialog.has_value());
    // Unobscured content spans [safe_area.top = 20, keyboard.y = 180] (height 160), centering the 60pt surface at 70.
    CHECK(lifted_dialog->y == Catch::Approx(70.0F));
    CHECK(lifted_dialog->y + lifted_dialog->height <= 180.0F);
    CHECK(FindRect(keyboard_scene, Rect{0.0F, 0.0F, 200.0F, 300.0F}) != nullptr);
    CHECK(compositions == 1);
  }

  SECTION("BottomSheet docks above an overlay keyboard") {
    bottom_sheet->Show([](BottomSheetContext) -> View {
      return Stack {}.With(Frame{.width = 120.0F, .height = 50.0F}, Background(sheet_surface_color));
    });
    const auto initial_sheet = FindPresentedRectWithColor(runtime.BuildFrame(), sheet_surface_color);
    REQUIRE(initial_sheet.has_value());
    CHECK(initial_sheet->y + initial_sheet->height > 200.0F);

    metrics.keyboard_bounds = Rect{0.0F, 180.0F, 200.0F, 120.0F};
    runtime.SetWindowMetrics(metrics);
    const auto lifted_sheet = FindPresentedRectWithColor(runtime.BuildFrame(), sheet_surface_color);
    REQUIRE(lifted_sheet.has_value());
    CHECK(lifted_sheet->y + lifted_sheet->height <= 180.0F);
    CHECK(compositions == 1);
  }

  SECTION("Anchored popups flip above stationary and AvoidKeyboard anchors when keyboard reduces space below") {
    // Stationary mid_anchor is at window y = [100, 130] (top safe area 20 + 80 box).
    const LayerId mid_popup_id = popup->Show(*mid_anchor, []() -> View {
      return Stack {}.With(Frame{.width = 70.0F, .height = 70.0F}, Background(popup_surface_color));
    });
    const auto initial_popup = FindPresentedRectWithColor(runtime.BuildFrame(), popup_surface_color);
    REQUIRE(initial_popup.has_value());
    CHECK(initial_popup->y >= 130.0F);

    metrics.keyboard_bounds = Rect{0.0F, 180.0F, 200.0F, 120.0F};
    runtime.SetWindowMetrics(metrics);
    const auto flipped_popup = FindPresentedRectWithColor(runtime.BuildFrame(), popup_surface_color);
    REQUIRE(flipped_popup.has_value());
    CHECK(flipped_popup->y + flipped_popup->height <= 100.0F);

    metrics.keyboard_bounds.reset();
    runtime.SetWindowMetrics(metrics);
    const auto restored_popup = FindPresentedRectWithColor(runtime.BuildFrame(), popup_surface_color);
    REQUIRE(restored_popup.has_value());
    CHECK(*restored_popup == *initial_popup);
    popup->Dismiss(mid_popup_id);
    runtime.BuildFrame();

    // Bottom AvoidKeyboard anchor lifts to y = [146, 176] when keyboard is at y = 180; a 70pt popup must open above it.
    metrics.keyboard_bounds = Rect{0.0F, 180.0F, 200.0F, 120.0F};
    runtime.SetWindowMetrics(metrics);
    runtime.BuildFrame();
    popup->Show(*bottom_toolbar_anchor, []() -> View {
      return Stack {}.With(Frame{.width = 70.0F, .height = 70.0F}, Background(popup_surface_color));
    });
    const auto toolbar_popup = FindPresentedRectWithColor(runtime.BuildFrame(), popup_surface_color);
    REQUIRE(toolbar_popup.has_value());
    CHECK(toolbar_popup->y + toolbar_popup->height <= 146.0F);
    CHECK(compositions == 1);
  }
}

TEST_CASE("Overlay docked keyboard reveals focused text input and ShowOnScreen targets", "[keyboard-avoidance]") {
  KeyboardTestTextInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;

  static int compositions;
  static State<TextEditingValue> middle_value;
  static State<TextEditingValue> tail_value;
  static ScrollController scroll_controller;
  compositions = 0;

  AppOptions options;
  options.show_debug_overlay = false;
  options.window.keyboard_avoidance = KeyboardAvoidance::Overlay;
  UiWindow runtime([]() -> View {
    ++compositions;
    scroll_controller = UseScrollController();
    return ScrollView {
      Column {
        Stack {}.With(Frame{.width = 180.0F, .height = 200.0F}),
        Scope([]() -> View {
          middle_value = UseState(TextEditingValue::FromText("hello"));
          return TextField(middle_value)
              .LineLimits(huxerui::TextFieldLineLimits::MultiLine(1, 6))
              .OnChanged([](const TextEditingValue& next) { middle_value = next; })
              .With(Frame{.width = 180.0F, .height = 48.0F});
        }),
        Button("Reveal Target").OnClick([] {}).With(Frame{.width = 180.0F, .height = 36.0F}),
        Stack {}.With(Frame{.width = 180.0F, .height = 300.0F}),
        Scope([]() -> View {
          tail_value = UseState(TextEditingValue::FromText("tail"));
          return TextField(tail_value)
              .OnChanged([](const TextEditingValue& next) { tail_value = next; })
              .With(Frame{.width = 180.0F, .height = 36.0F});
        }),
      },
    }.Controller(scroll_controller);
  }, platform, options);

  WindowMetrics metrics{.viewport = {200.0F, 300.0F}};
  runtime.SetWindowMetrics(metrics);
  runtime.BuildFrame();
  REQUIRE(compositions == 1);
  REQUIRE(scroll_controller.Offset() == Catch::Approx(0.0F));

  // Focus the middle TextField at y = [200, 248]; without a keyboard it is already visible inside [0, 300].
  ClickAt(runtime, {40.0F, 220.0F});
  runtime.BuildFrame();
  REQUIRE(text_input.active_session.has_value());
  const TextInputSessionId session = *text_input.active_session;
  CHECK(scroll_controller.Offset() == Catch::Approx(0.0F));
  CHECK(text_input.latest_geometry.caret.y >= 200.0F);

  // A floating narrow keyboard does not clip the full-width ScrollView bottom.
  metrics.keyboard_bounds = Rect{110.0F, 160.0F, 80.0F, 80.0F};
  runtime.SetWindowMetrics(metrics);
  runtime.BuildFrame();
  CHECK(scroll_controller.Offset() == Catch::Approx(0.0F));

  // Sliding a bottom-docked keyboard up to y = 180 scrolls the ancestor ScrollView so the caret stays >= 8pt above 180.
  for (float keyboard_top : {240.0F, 210.0F, 180.0F}) {
    metrics.keyboard_bounds = Rect{0.0F, keyboard_top, 200.0F, 300.0F - keyboard_top};
    runtime.SetWindowMetrics(metrics);
    runtime.BuildFrame();
    CHECK(text_input.latest_geometry.caret.y + text_input.latest_geometry.caret.height <= keyboard_top - 8.0F + 0.5F);
  }
  const float revealed_offset = scroll_controller.Offset();
  CHECK(revealed_offset > 30.0F);
  CHECK(compositions == 1);

  // Typing new lines that advance the caret downward scrolls further to keep the caret above the overlay keyboard.
  huxerui::TextInputCommand commit_lines;
  commit_lines.kind = huxerui::TextInputCommandKind::CommitText;
  commit_lines.text = "\nline2\nline3";
  REQUIRE(runtime.HandleTextInputCommands({session, {commit_lines}}).result_code == huxerui::TextInputResultCode::Ok);
  runtime.BuildFrame();
  const float multiline_offset = scroll_controller.Offset();
  CHECK(multiline_offset > revealed_offset);
  CHECK(text_input.latest_geometry.caret.y + text_input.latest_geometry.caret.height <= 180.0F - 8.0F + 0.5F);

  // Manual user scroll disables automatic reveal so subsequent frames do not fight user scrolling.
  runtime.HandleScrollInput(ScrollInputEvent{{60.0F, 80.0F}, 0.0F, -40.0F});
  runtime.BuildFrame();
  const float manual_offset = scroll_controller.Offset();
  CHECK(manual_offset < multiline_offset);
  metrics.keyboard_bounds = Rect{0.0F, 178.0F, 200.0F, 122.0F};
  runtime.SetWindowMetrics(metrics);
  runtime.BuildFrame();
  CHECK(scroll_controller.Offset() == Catch::Approx(manual_offset));

  // Subsequent typing re-enables automatic reveal above the overlay keyboard.
  huxerui::TextInputCommand commit_more;
  commit_more.kind = huxerui::TextInputCommandKind::CommitText;
  commit_more.text = "!";
  REQUIRE(runtime.HandleTextInputCommands({session, {commit_more}}).result_code == huxerui::TextInputResultCode::Ok);
  runtime.BuildFrame();
  CHECK(text_input.latest_geometry.caret.y + text_input.latest_geometry.caret.height <= 178.0F - 8.0F + 0.5F);

  // ShowOnScreen semantics also scrolls an occluded sibling above the docked overlay keyboard.
  scroll_controller.ScrollTo(0.0F);
  const FrameCommit& commit_before_show = runtime.BuildCommit();
  REQUIRE(commit_before_show.semantic_frame != nullptr);
  const SemanticNode* button_node = FindSemanticNode(*commit_before_show.semantic_frame, "Reveal Target");
  REQUIRE(button_node != nullptr);
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(
      button_node->id, huxerui::SemanticAction{.kind = huxerui::SemanticActionKind::ShowOnScreen}));
  runtime.BuildFrame();
  CHECK(scroll_controller.Offset() >= 100.0F);

  // A field at the very bottom clamps cleanly at maximum_offset without scheduling infinite follow-up frames.
  scroll_controller.ScrollTo(scroll_controller.Metrics().maximum_offset);
  runtime.BuildFrame();
  ClickAt(runtime, {40.0F, 280.0F});
  runtime.BuildFrame();
  const int frames_after_clamp = platform.requested_frames;
  runtime.BuildFrame();
  CHECK(platform.requested_frames == frames_after_clamp);
}

TEST_CASE("Overlay docked keyboard reveals focused text input inside VirtualList", "[keyboard-avoidance]") {
  KeyboardTestTextInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;

  static ScrollController scroll_controller;
  static State<TextEditingValue> row_value;

  AppOptions options;
  options.show_debug_overlay = false;
  options.window.keyboard_avoidance = KeyboardAvoidance::Overlay;
  UiWindow runtime([]() -> View {
    scroll_controller = UseScrollController();
    row_value = UseState(TextEditingValue::FromText("virtual"));
    std::vector<int> items(20);
    for (int index = 0; index < 20; ++index) {
      items[static_cast<std::size_t>(index)] = index;
    }
    return VirtualList(std::move(items), [](int index) -> View {
             if (index == 5) {
               return TextField(row_value)
                   .OnChanged([](const TextEditingValue& next) { row_value = next; })
                   .With(Frame{.width = 180.0F, .height = 40.0F})
                   .Key(index);
             }
             return Spacer().With(Frame{.width = 180.0F, .height = 40.0F}).Key(index);
           }).ItemExtent(40.0F).Controller(scroll_controller);
  }, platform, options);

  WindowMetrics metrics{.viewport = {200.0F, 300.0F}};
  runtime.SetWindowMetrics(metrics);
  runtime.BuildFrame();

  // Item 5 sits at y = [200, 240]; focus it before the overlay keyboard opens.
  ClickAt(runtime, {40.0F, 220.0F});
  runtime.BuildFrame();
  REQUIRE(text_input.active_session.has_value());
  CHECK(scroll_controller.Offset() == Catch::Approx(0.0F));

  metrics.keyboard_bounds = Rect{0.0F, 180.0F, 200.0F, 120.0F};
  runtime.SetWindowMetrics(metrics);
  runtime.BuildFrame();
  CHECK(scroll_controller.Offset() > 30.0F);
  CHECK(text_input.latest_geometry.caret.y + text_input.latest_geometry.caret.height <= 180.0F - 8.0F + 0.5F);
}

TEST_CASE("Sibling accessory bar with AvoidKeyboard and PreventFocusChange preserves editor session and panel layout",
          "[keyboard-avoidance]") {
  static constexpr Color panel_color = Color::Rgb(42, 52, 68);
  static constexpr Color bar_color = Color::Rgb(224, 88, 44);

  KeyboardTestTextInput text_input;
  TestPlatform platform;
  platform.platform_text_input = &text_input;

  static int root_compositions;
  static int panel_compositions;
  static int bar_clicks;
  static State<TextEditingValue> editor_value;
  root_compositions = 0;
  panel_compositions = 0;
  bar_clicks = 0;

  AppOptions options;
  options.show_debug_overlay = false;
  options.window.keyboard_avoidance = KeyboardAvoidance::Overlay;
  UiWindow runtime([]() -> View {
    ++root_compositions;
    return Stack {
      Column {
        Spacer().With(Grow(1.0F)),
        Scope([]() -> View {
          ++panel_compositions;
          return Stack {}.With(Frame{.height = 110.0F}, Background(panel_color));
        }),
      }.With(CrossAlign(CrossAxisAlignment::Stretch)),
      Column {
        Spacer().With(Grow(1.0F)),
        Scope([]() -> View {
          editor_value = UseState(TextEditingValue::FromText("clip"));
          return Row {
            TextField(editor_value)
                .OnChanged([](const TextEditingValue& next) { editor_value = next; })
                .With(Grow(1.0F), Frame{.height = 40.0F}),
            Button("Done")
                .OnClick([] { ++bar_clicks; })
                .With(Frame{.width = 56.0F, .height = 40.0F}, PreventFocusChange{}),
          }.With(
              Frame{.height = 40.0F},
              Background(bar_color),
              AvoidKeyboard{.gap = 4.0F}
          );
        }),
        Stack {}.With(Frame{.height = 110.0F}),
      }.With(CrossAlign(CrossAxisAlignment::Stretch)),
    }.With(Align(HorizontalAlignment::Stretch, VerticalAlignment::Stretch));
  }, platform, options);

  WindowMetrics metrics{.viewport = {240.0F, 300.0F}};
  runtime.SetWindowMetrics(metrics);
  const FlattenedScene& initial_scene = runtime.BuildFrame();
  const auto initial_panel = FindPresentedRectWithColor(initial_scene, panel_color);
  const auto initial_bar = FindPresentedRectWithColor(initial_scene, bar_color);
  REQUIRE(initial_panel.has_value());
  REQUIRE(initial_bar.has_value());
  CHECK(initial_panel->y == Catch::Approx(190.0F));
  CHECK(initial_panel->height == Catch::Approx(110.0F));
  CHECK(initial_bar->y == Catch::Approx(150.0F));
  CHECK(initial_bar->height == Catch::Approx(40.0F));

  // Focus the editor and start an IME preedit composition.
  ClickAt(runtime, {40.0F, 170.0F});
  runtime.BuildFrame();
  REQUIRE(text_input.started_sessions == std::vector<TextInputSessionId>{1});
  huxerui::TextInputCommand preedit;
  preedit.kind = huxerui::TextInputCommandKind::UpdateComposition;
  preedit.text = "nihao";
  preedit.selection_after = huxerui::TextSelection{5, 5};
  REQUIRE(runtime.HandleTextInputCommands({1, {preedit}}).result_code == huxerui::TextInputResultCode::Ok);
  runtime.BuildFrame();
  REQUIRE(editor_value.Get().composition.has_value());

  // While the rising keyboard is still below the bar's natural seat (190 + 4 gap = 194), the bar never jumps downward.
  for (float early_keyboard_top : {280.0F, 220.0F, 195.0F}) {
    metrics.keyboard_bounds = Rect{0.0F, early_keyboard_top, 240.0F, 300.0F - early_keyboard_top};
    runtime.SetWindowMetrics(metrics);
    const FlattenedScene& early_scene = runtime.BuildFrame();
    CHECK(FindPresentedRectWithColor(early_scene, bar_color) == initial_bar);
    CHECK(FindPresentedRectWithColor(early_scene, panel_color) == initial_panel);
  }

  // Once the keyboard rises past y = 194 to y = 150, only the bar lifts to bottom = 146; the panel stays fixed.
  metrics.keyboard_bounds = Rect{0.0F, 150.0F, 240.0F, 150.0F};
  runtime.SetWindowMetrics(metrics);
  const FlattenedScene& lifted_scene = runtime.BuildFrame();
  const auto lifted_bar = FindPresentedRectWithColor(lifted_scene, bar_color);
  REQUIRE(lifted_bar.has_value());
  CHECK(lifted_bar->y + lifted_bar->height == Catch::Approx(146.0F));
  CHECK(FindPresentedRectWithColor(lifted_scene, panel_color) == initial_panel);
  CHECK(root_compositions == 1);
  CHECK(panel_compositions == 1);

  // Clicking the lifted PreventFocusChange action fires OnClick while keeping focus, session, and IME composition.
  const Point done_center{212.0F, lifted_bar->y + lifted_bar->height * 0.5F};
  runtime.HandlePointerEvent({PointerEventType::Down, 2, done_center, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 2, done_center, PointerDeviceKind::Touch});
  runtime.BuildFrame();
  CHECK(bar_clicks == 1);
  CHECK(text_input.started_sessions == std::vector<TextInputSessionId>{1});
  CHECK(text_input.restarted_sessions.empty());
  CHECK(text_input.stopped_sessions.empty());
  CHECK(editor_value.Get().composition.has_value());

  // Dismissing the keyboard settles the bar back onto the top of the panel without recomposing the panel.
  metrics.keyboard_bounds.reset();
  runtime.SetWindowMetrics(metrics);
  const FlattenedScene& settled_scene = runtime.BuildFrame();
  CHECK(FindPresentedRectWithColor(settled_scene, bar_color) == initial_bar);
  CHECK(FindPresentedRectWithColor(settled_scene, panel_color) == initial_panel);
  CHECK(panel_compositions == 1);
}

TEST_CASE("WindowAppearanceResolvesAutomaticSystemBarBrightnessOnce") {
  TestPlatform platform;
  UiWindow runtime(WindowAppearanceApp, platform);
  runtime.SetWindowMetrics({
      .viewport = {200.0F, 120.0F},
      .safe_area = {.top = 20.0F, .bottom = 10.0F},
  });
  const FlattenedScene& scene = runtime.BuildFrame();

  REQUIRE(platform.system_bars_updates == 1);
  REQUIRE(
      (platform.system_bar_brightness == std::pair{
                                             SystemBarContentBrightness::Light,
                                             SystemBarContentBrightness::Dark,
                                         })
  );
  REQUIRE(FindRect(scene, Rect{0.0F, 0.0F, 200.0F, 20.0F}) != nullptr);
  REQUIRE(FindRect(scene, Rect{0.0F, 110.0F, 200.0F, 10.0F}) != nullptr);

  runtime.BuildFrame();
  REQUIRE(platform.system_bars_updates == 1);
}

TEST_CASE("WindowAppearanceChangesDoNotRerecordApplicationPaint") {
  use_light_status_bar = false;
  TestPlatform platform;
  UiWindow runtime(MutableWindowAppearanceApp, platform);
  runtime.SetWindowMetrics({
      .viewport = {200.0F, 120.0F},
      .safe_area = {.top = 20.0F, .bottom = 10.0F},
  });
  runtime.BuildFrame();

  const detail::MountedNode* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  const std::uint64_t content_revision = root->render_node.content.Revision();

  use_light_status_bar = true;
  runtime.InvalidateRoot();
  runtime.BuildFrame();

  REQUIRE(runtime.RootNode() == root);
  REQUIRE(root->render_node.content.Revision() == content_revision);
  REQUIRE(platform.system_bars_updates == 2);
  REQUIRE(platform.system_bar_brightness->first == SystemBarContentBrightness::Dark);
}

TEST_CASE("WindowTitleBarReservesSystemControlsWithoutRecomposition") {
  title_bar_compositions = 0;
  TestPlatform platform;
  UiWindow runtime(WindowTitleBarApp, platform);
  runtime.SetWindowMetrics({
      .viewport = {300.0F, 100.0F},
      .title_bar = WindowTitleBarMetrics{.height = 40.0F, .left_inset = 20.0F, .right_inset = 60.0F},
  });
  runtime.BuildFrame();

  const detail::MountedNode* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  const auto& title_bar = static_cast<const detail::MountedNode&>(root->ChildAt(0));
  REQUIRE((title_bar.LayoutSize() == Size{300.0F, 40.0F}));
  REQUIRE((title_bar.ChildAt(0).LayoutOffset() == Point{24.0F, 10.0F}));
  REQUIRE((title_bar.ChildAt(1).LayoutOffset() == Point{74.0F, 8.0F}));
  REQUIRE(title_bar_compositions == 1);

  runtime.SetWindowMetrics({
      .viewport = {300.0F, 100.0F},
      .title_bar = WindowTitleBarMetrics{.height = 48.0F, .left_inset = 30.0F, .right_inset = 60.0F},
  });
  runtime.BuildFrame();

  REQUIRE(runtime.RootNode() == root);
  REQUIRE((title_bar.LayoutSize() == Size{300.0F, 48.0F}));
  REQUIRE((title_bar.ChildAt(0).LayoutOffset() == Point{34.0F, 14.0F}));
  REQUIRE(title_bar_compositions == 1);
}

TEST_CASE("WindowTitleBar preserves stretched child sizes when reserving system controls", "[placement]") {
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    return Column {
      WindowTitleBar {
        Text("Title").With(Frame{.height = 12.0F}),
        Spacer(),
      }.With(CrossAlign(CrossAxisAlignment::Stretch), Padding(3.0F)),
      Spacer(),
    }.With(CrossAlign(CrossAxisAlignment::Stretch));
  }, platform};

  for (const float height : {43.0F, 51.0F}) {
    CAPTURE(height);
    runtime.SetWindowMetrics({
        .viewport = {320.0F, 180.0F},
        .title_bar = WindowTitleBarMetrics{.height = height, .left_inset = 24.0F, .right_inset = 40.0F},
    });
    runtime.BuildFrame();
    const auto& bar = runtime.RootNode()->ChildAt(0);
    CHECK(bar.LayoutSize() == Size{320.0F, height});
    CHECK(bar.ChildAt(0).LayoutOffset() == Point{27.0F, 3.0F});
    CHECK(bar.ChildAt(0).LayoutSize().height == height - 6.0F);
    CHECK(bar.ChildAt(1).LayoutOffset().x + bar.ChildAt(1).LayoutSize().width == 277.0F);
  }
}

TEST_CASE("WindowTitleBarDragRegionDefersToInteractiveChildren") {
  TestPlatform platform;
  UiWindow runtime(WindowTitleBarApp, platform);
  runtime.SetWindowMetrics({
      .viewport = {300.0F, 100.0F},
      .title_bar = WindowTitleBarMetrics{.height = 40.0F, .left_inset = 20.0F, .right_inset = 60.0F},
  });
  runtime.BuildFrame();

  REQUIRE(runtime.IsWindowDragRegion({30.0F, 20.0F}));
  REQUIRE_FALSE(runtime.IsWindowDragRegion({90.0F, 20.0F}));
  REQUIRE(runtime.IsWindowDragRegion({180.0F, 20.0F}));

  runtime.SetWindowMetrics({.viewport = {300.0F, 100.0F}});
  runtime.BuildFrame();
  REQUIRE_FALSE(runtime.IsWindowDragRegion({30.0F, 20.0F}));
}

TEST_CASE("WindowMetricsRejectInvalidValues") {
  TestPlatform platform;
  UiWindow runtime(WindowContentApp, platform);
  REQUIRE_THROWS_AS(runtime.SetWindowMetrics({.viewport = {-1.0F, 100.0F}}), std::invalid_argument);
  REQUIRE_THROWS_AS(
      runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}, .safe_area = {.top = -1.0F}}),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(
      runtime.SetWindowMetrics({
          .viewport = {100.0F, 100.0F},
          .title_bar = WindowTitleBarMetrics{.height = 101.0F},
      }),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(
      runtime.SetWindowMetrics({
          .viewport = {100.0F, 100.0F},
          .title_bar = WindowTitleBarMetrics{.left_inset = 60.0F, .right_inset = 50.0F},
      }),
      std::invalid_argument
  );

  AppOptions invalid_options;
  const auto construct_window = [&] {
    TestPlatform invalid_platform;
    UiWindow window(WindowContentApp, invalid_platform, invalid_options);
  };
  invalid_options.show_debug_overlay = false;
  invalid_options.window.content_mode = static_cast<WindowContentMode>(99);
  REQUIRE_THROWS_AS(construct_window(), std::invalid_argument);
  invalid_options.window.content_mode = WindowContentMode::SafeArea;
  invalid_options.window.chrome_mode = static_cast<WindowChromeMode>(99);
  REQUIRE_THROWS_AS(construct_window(), std::invalid_argument);
  invalid_options.window.chrome_mode = WindowChromeMode::System;
  invalid_options.window.title_bar_height = 0.0F;
  REQUIRE_THROWS_AS(construct_window(), std::invalid_argument);
  invalid_options.window.title_bar_height = 40.0F;
  invalid_options.window.initial_size.width = 0.0F;
  REQUIRE_THROWS_AS(construct_window(), std::invalid_argument);
  invalid_options.window.initial_size = {520.0F, std::numeric_limits<float>::infinity()};
  REQUIRE_THROWS_AS(construct_window(), std::invalid_argument);
  invalid_options.window.initial_size = {520.0F, 360.0F};
  invalid_options.window.minimum_size = Size{0.0F, 240.0F};
  REQUIRE_THROWS_AS(construct_window(), std::invalid_argument);
  invalid_options.window.minimum_size = Size{320.0F, -1.0F};
  REQUIRE_THROWS_AS(construct_window(), std::invalid_argument);
  invalid_options.window.minimum_size = Size{std::numeric_limits<float>::quiet_NaN(), 240.0F};
  REQUIRE_THROWS_AS(construct_window(), std::invalid_argument);
  invalid_options.window.minimum_size = Size{320.0F, std::numeric_limits<float>::infinity()};
  REQUIRE_THROWS_AS(construct_window(), std::invalid_argument);
  invalid_options.window.minimum_size = Size{640.0F, 480.0F};
  REQUIRE_NOTHROW(construct_window());
  TestPlatform invalid_appearance_platform;
  UiWindow invalid_appearance{
      +[]() -> View {
        return Stack {}.With(huxerui::SystemBarsAppearance{
            .status_bar_content = static_cast<SystemBarContentBrightness>(99),
        });
      },
      invalid_appearance_platform,
  };
  invalid_appearance.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  REQUIRE_THROWS_AS(invalid_appearance.BuildFrame(), std::invalid_argument);
}

TEST_CASE("Borderless windows honor drag regions without title-bar metrics") {
  TestPlatform platform;
  AppOptions options;
  options.window.chrome_mode = WindowChromeMode::None;
  options.show_debug_overlay = false;
  UiWindow runtime(WindowTitleBarApp, platform, options);
  runtime.SetWindowMetrics({.viewport = {300.0F, 100.0F}});
  runtime.BuildFrame();

  REQUIRE(runtime.IsWindowDragRegion({30.0F, 14.0F}));
  REQUIRE_FALSE(runtime.IsWindowDragRegion({90.0F, 14.0F}));
}

TEST_CASE("WindowHandleForwardsCommandsToThePlatform") {
  window_handle.reset();
  TestPlatform platform;
  UiWindow runtime(WindowCommandsApp, platform);
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  REQUIRE(window_handle.has_value());
  window_handle->Show();
  window_handle->Hide();
  window_handle->Activate();
  window_handle->Minimize();
  window_handle->Maximize();
  window_handle->Restore();
  window_handle->ToggleMaximize();
  window_handle->Close();

  const std::vector expected{
      WindowCommand::Show,
      WindowCommand::Hide,
      WindowCommand::Activate,
      WindowCommand::Minimize,
      WindowCommand::Maximize,
      WindowCommand::Restore,
      WindowCommand::ToggleMaximize,
      WindowCommand::Close,
  };
  REQUIRE(platform.window_commands == expected);
}

namespace {

class FullscreenTestPlatform final : public TestPlatform {
public:
  using huxerui::UiWindow::UpdateFullscreen;

  bool Press(const KeyEvent& event) {
    return HandleKeyEvent(event) || HandleFullscreenShortcut(event);
  }

  void RequestFullscreen(bool fullscreen) override {
    fullscreen_requests.push_back(fullscreen);
  }

  std::vector<bool> fullscreen_requests;
};

} // namespace

TEST_CASE("Window fullscreen is observable only after host confirmation") {
  FullscreenTestPlatform platform;
  window_handle.reset();
  {
    UiWindow ui([]() -> View {
      window_handle = UseWindow();
      return Text(window_handle->IsFullscreen() ? "Fullscreen" : "Windowed");
    }, platform);
    ui.SetWindowMetrics({.viewport = {200, 120}});
    REQUIRE(ContainsText(ui.BuildFrame(), "Windowed"));
    REQUIRE_FALSE(window_handle->IsFullscreen());

    window_handle->SetFullscreen(true);
    REQUIRE(platform.fullscreen_requests == std::vector<bool>{true});
    REQUIRE_FALSE(window_handle->IsFullscreen());
    platform.UpdateFullscreen(true);
    REQUIRE(window_handle->IsFullscreen());
    REQUIRE(ContainsText(ui.BuildFrame(), "Fullscreen"));

    window_handle->SetFullscreen(false);
    REQUIRE(platform.fullscreen_requests == std::vector<bool>{true, false});
    REQUIRE(window_handle->IsFullscreen());
    platform.UpdateFullscreen(false);
    REQUIRE_FALSE(window_handle->IsFullscreen());
    platform.UpdateFullscreen(true);
  }
  REQUIRE_FALSE(window_handle->IsFullscreen());
  window_handle->SetFullscreen(false);
  REQUIRE(platform.fullscreen_requests == std::vector<bool>{true, false});
}

namespace {

std::optional<LayerController> shortcut_layers;
int shortcut_calls;
int button_clicks;
bool consume_shortcut;
State<int> shortcut_choice;

View ShortcutPriorityApp() {
  const auto window = UseWindow();
  const auto shortcut = [] {
    ++shortcut_calls;
    return consume_shortcut;
  };
  window.OnShortcut(Key::Enter, {}, shortcut);
  window.OnShortcut(Key::Space, {}, shortcut);
  window.OnShortcut(Key::Escape, {}, shortcut);
  window.OnShortcut(Key::F11, {}, shortcut);
  return Button("Focus").OnClick([] { ++button_clicks; })
      .On<ViewEvents::KeyIntercept>([](const KeyEvent& event) { return event.key == Key::F11; });
}

View ShortcutLifetimeApp() {
  shortcut_choice = UseState(1);
  const int choice = shortcut_choice.Get();
  if (choice == 0) return Spacer();
  return huxerui::Scope([choice]() -> View {
    UseWindow().OnShortcut(choice <= 2 ? Key::A : Key::B, {.control = true}, [choice] {
      shortcut_calls += choice;
      return true;
    }, choice >= 2);
    return Spacer();
  });
}

} // namespace

TEST_CASE("Primary shortcuts match only the host's exact modifier combination") {
  const auto primary = KeyModifiers::Primary();
#if defined(__APPLE__)
  static_assert(KeyModifiers::Primary() == KeyModifiers{.meta = true});
#elif !defined(__EMSCRIPTEN__)
  static_assert(KeyModifiers::Primary() == KeyModifiers{.control = true});
#endif
  TestPlatform platform;
  UiWindow ui{[]() -> View {
    UseWindow().OnShortcut(Key::S, KeyModifiers::Primary(), [] { return true; });
    return Spacer();
  }, platform};
  ui.BuildFrame();
  const auto press = [&](KeyModifiers modifiers) {
    return ui.HandleKeyEvent({.key = Key::S, .modifiers = modifiers});
  };
  CHECK(press(primary));
  CHECK_FALSE(press({}));
  CHECK_FALSE(press({.control = primary.meta, .meta = primary.control}));
  CHECK_FALSE(press({.control = true, .meta = true}));
  auto shifted = primary;
  shifted.shift = true;
  CHECK_FALSE(press(shifted));
}

TEST_CASE("Window shortcuts run between focused controls and default actions") {
  shortcut_calls = 0;
  button_clicks = 0;
  consume_shortcut = true;
  FullscreenTestPlatform platform;
  AppOptions options{.show_debug_overlay = false};
  options.window_hooks.push_back([](WindowContext& root) { shortcut_layers = root.Layers(); });
  UiWindow ui(ShortcutPriorityApp, platform, options);
  ui.SetWindowMetrics({.viewport = {240, 120}});
  ui.BuildFrame();
  REQUIRE(platform.Press({KeyEventType::Down, Key::Tab}));
  REQUIRE(platform.Press({KeyEventType::Down, Key::Enter}));
  REQUIRE(platform.Press({KeyEventType::Down, Key::Space}));
  REQUIRE(platform.Press({KeyEventType::Up, Key::Space}));
  REQUIRE(platform.Press({KeyEventType::Down, Key::F11}));
  REQUIRE(button_clicks == 2);
  REQUIRE(shortcut_calls == 0);

  REQUIRE(shortcut_layers.has_value());
  const auto modal = shortcut_layers->Attach(
      {.trap_focus = true, .cancel_policy = LayerCancelPolicy::Dismiss}, [] { return Button("Modal"); });
  REQUIRE(ContainsText(ui.BuildFrame(), "Modal"));
  REQUIRE(platform.Press({KeyEventType::Down, Key::Escape}));
  REQUIRE(shortcut_calls == 1);
  REQUIRE(ContainsText(ui.BuildFrame(), "Modal"));
  REQUIRE(platform.Press({KeyEventType::Down, Key::F11}));
  REQUIRE(shortcut_calls == 2);
  REQUIRE(platform.fullscreen_requests.empty());

  consume_shortcut = false;
  REQUIRE_FALSE(platform.Press({.key = Key::F11, .modifiers = {.shift = true}}));
  REQUIRE_FALSE(platform.Press({.key = Key::F11, .repeat = true}));
  REQUIRE_FALSE(platform.Press({KeyEventType::Up, Key::F11}));
  REQUIRE(platform.Press({KeyEventType::Down, Key::F11}));
  REQUIRE(shortcut_calls == 3);
  REQUIRE(platform.fullscreen_requests == std::vector<bool>{true});
  platform.UpdateFullscreen(true);
  REQUIRE(platform.Press({KeyEventType::Down, Key::F11}));
  REQUIRE(platform.fullscreen_requests == std::vector<bool>{true, false});
  REQUIRE(platform.Press({KeyEventType::Down, Key::Escape}));
  REQUIRE_FALSE(ContainsText(ui.BuildFrame(), "Modal"));
  REQUIRE_FALSE(shortcut_layers->Dismiss(modal));
}

TEST_CASE("Window shortcut bindings follow composition and stay local to the window") {
  shortcut_calls = 0;
  TestPlatform application_platform;
  TestPlatform first_platform;
  TestPlatform second_platform;
  const Application application(ShortcutLifetimeApp, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, application_platform);
  UiWindow first(runtime, first_platform);
  UiWindow second(runtime, second_platform);
  first.BuildFrame();
  const auto first_choice = shortcut_choice;
  second.BuildFrame();
  const KeyEvent first_key{.key = Key::A, .modifiers = {.control = true}};
  const KeyEvent second_key{.key = Key::B, .modifiers = {.control = true}};
  REQUIRE(first.HandleKeyEvent(first_key));
  REQUIRE(second.HandleKeyEvent(first_key));
  REQUIRE(shortcut_calls == 2);
  first_choice = 2;
  first.BuildFrame();
  REQUIRE(first.HandleKeyEvent(first_key));
  REQUIRE(shortcut_calls == 4);
  first_choice = 3;
  first.BuildFrame();
  REQUIRE_FALSE(first.HandleKeyEvent(first_key));
  REQUIRE(first.HandleKeyEvent(second_key));
  REQUIRE(shortcut_calls == 7);
  first_choice = 0;
  first.BuildFrame();
  REQUIRE_FALSE(first.HandleKeyEvent(second_key));
  REQUIRE(second.HandleKeyEvent(first_key));
  REQUIRE(shortcut_calls == 8);
}

TEST_CASE("A window rejects duplicate shortcut bindings") {
  TestPlatform platform;
  UiWindow ui([]() -> View {
    const auto window = UseWindow();
    window.OnShortcut(Key::A, {}, [] { return true; });
    window.OnShortcut(Key::A, {}, [] { return false; });
    return Spacer();
  }, platform);
  REQUIRE_THROWS_AS(ui.BuildFrame(), std::logic_error);
}

TEST_CASE("Window shortcut dispatch preserves mutable callback state") {
  TestPlatform platform;
  UiWindow ui([]() -> View {
    UseWindow().OnShortcut(Key::F8, {}, [presses = 0]() mutable { return ++presses == 1; });
    return Spacer();
  }, platform);
  ui.BuildFrame();

  REQUIRE(ui.HandleKeyEvent({KeyEventType::Down, Key::F8}));
  REQUIRE_FALSE(ui.HandleKeyEvent({KeyEventType::Down, Key::F8}));
}

TEST_CASE("WindowInitialSizeRespectsEachConfiguredMinimumDimension") {
  WindowOptions options;
  options.initial_size = {800.0F, 360.0F};
  options.minimum_size = Size{640.0F, 480.0F};
  REQUIRE((detail::ResolveInitialWindowSize(options) == Size{800.0F, 480.0F}));

  options.minimum_size.reset();
  REQUIRE(detail::ResolveInitialWindowSize(options) == options.initial_size);
}

TEST_CASE("Window request handlers independently suppress platform and public defaults") {
  window_handle.reset();
  handle_minimize_request = true;
  handle_close_request = false;
  minimize_requests = 0;
  close_requests = 0;
  TestPlatform platform;
  UiWindow runtime(WindowRequestsApp, platform);
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  REQUIRE(runtime.HandleWindowRequest(WindowCommand::Minimize));
  REQUIRE_FALSE(runtime.HandleWindowRequest(WindowCommand::Close));
  REQUIRE(minimize_requests == 1);
  REQUIRE(close_requests == 1);

  window_handle->Minimize();
  window_handle->Close();
  REQUIRE(minimize_requests == 2);
  REQUIRE(close_requests == 2);
  REQUIRE(platform.window_commands == std::vector<WindowCommand>{WindowCommand::Close});
}

TEST_CASE("CustomWindowChromeProvidesStandardCaptionControls") {
  TestPlatform platform;
  AppOptions options;
  options.show_debug_overlay = false;
  options.window.chrome_mode = WindowChromeMode::Custom;
  options.window.caption_labels = {"Minimize", "Maximize or restore", "Close"};
  UiWindow runtime(WindowCommandsApp, platform, options);
  runtime.SetWindowMetrics({
      .viewport = {300.0F, 100.0F},
      .title_bar = WindowTitleBarMetrics{.height = 32.0F, .right_inset = 138.0F},
  });
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 0, {277.0F, 16.0F}, huxerui::PointerDeviceKind::Mouse});
  runtime.HandlePointerEvent({PointerEventType::Up, 0, {277.0F, 16.0F}, huxerui::PointerDeviceKind::Mouse});

  REQUIRE(platform.window_commands == std::vector<WindowCommand>{WindowCommand::Close});
  REQUIRE_FALSE(runtime.IsWindowDragRegion({277.0F, 16.0F}));
}

TEST_CASE("CustomWindowChromeCollapsesControlsWhenPlatformMetricsDisappear") {
  TestPlatform platform;
  AppOptions options;
  options.show_debug_overlay = false;
  options.window.chrome_mode = WindowChromeMode::Custom;
  options.window.caption_labels = {"Minimize", "Maximize or restore", "Close"};
  UiWindow runtime(WindowCommandsApp, platform, options);
  runtime.SetWindowMetrics({
      .viewport = {300.0F, 100.0F},
      .title_bar = WindowTitleBarMetrics{.height = 32.0F, .right_inset = 138.0F},
  });
  runtime.BuildFrame();

  runtime.SetWindowMetrics({.viewport = {300.0F, 100.0F}});
  const FlattenedScene& collapsed = runtime.BuildFrame();
  runtime.HandlePointerEvent({PointerEventType::Down, 0, {277.0F, 16.0F}, PointerDeviceKind::Mouse});
  runtime.HandlePointerEvent({PointerEventType::Up, 0, {277.0F, 16.0F}, PointerDeviceKind::Mouse});

  REQUIRE(platform.window_commands.empty());
  REQUIRE(std::ranges::none_of(collapsed.Commands(), [](const PaintCommand& command) {
    return std::holds_alternative<StrokePathCommand>(command);
  }));
  REQUIRE(std::ranges::none_of(runtime.LastCommit().semantic_frame->nodes, [](const SemanticNode& node) {
    return node.label == "Minimize" || node.label == "Maximize or restore" || node.label == "Close";
  }));
}

TEST_CASE("CustomWindowChromeRerecordsCaptionGlyphsWhenTitleBarBackgroundChanges") {
  title_bar_background = Color::Rgb(48, 32, 96);
  TestPlatform platform;
  AppOptions options;
  options.show_debug_overlay = false;
  options.window.chrome_mode = WindowChromeMode::Custom;
  options.window.caption_labels = {"Minimize", "Maximize or restore", "Close"};
  UiWindow runtime(MutableTitleBarBackgroundApp, platform, options);
  runtime.SetWindowMetrics({
      .viewport = {300.0F, 100.0F},
      .title_bar = WindowTitleBarMetrics{.height = 32.0F, .right_inset = 138.0F},
  });
  const FlattenedScene& dark = runtime.BuildFrame();
  REQUIRE(std::ranges::count_if(dark.Commands(), [](const PaintCommand& command) {
            const auto* path = std::get_if<StrokePathCommand>(&command);
            return path != nullptr && BrushIsColor(path->brush, Color::Rgb(245, 245, 245));
          }) == 3);

  title_bar_background = Color::White();
  runtime.InvalidateRoot();
  const FlattenedScene& light = runtime.BuildFrame();
  REQUIRE(std::ranges::count_if(light.Commands(), [](const PaintCommand& command) {
            const auto* path = std::get_if<StrokePathCommand>(&command);
            return path != nullptr && BrushIsColor(path->brush, Color::Rgb(32, 32, 32));
          }) == 3);
}

TEST_CASE("CustomWindowChromeUpdatesTheMaximizeGlyphFromPlatformState") {
  TestPlatform platform;
  AppOptions options;
  options.show_debug_overlay = false;
  options.window.chrome_mode = WindowChromeMode::Custom;
  options.window.caption_labels = {"Minimize", "Maximize or restore", "Close"};
  UiWindow runtime(WindowCommandsApp, platform, options);
  runtime.SetWindowMetrics({
      .viewport = {300.0F, 100.0F},
      .title_bar = WindowTitleBarMetrics{.height = 32.0F, .right_inset = 138.0F},
  });
  const FlattenedScene& restored = runtime.BuildFrame();
  Path maximize_path;
  maximize_path.MoveTo({18.0F, 11.0F})
      .LineTo({28.0F, 11.0F})
      .LineTo({28.0F, 21.0F})
      .LineTo({18.0F, 21.0F})
      .Close();
  REQUIRE(std::ranges::any_of(restored.Commands(), [&maximize_path](const PaintCommand& command) {
    const auto* path = std::get_if<StrokePathCommand>(&command);
    return path != nullptr && path->path == maximize_path;
  }));

  runtime.SetWindowMetrics({
      .viewport = {300.0F, 100.0F},
      .title_bar = WindowTitleBarMetrics{.height = 32.0F, .right_inset = 138.0F, .maximized = true},
  });
  const FlattenedScene& maximized = runtime.BuildFrame();
  Path restore_path;
  restore_path.MoveTo({20.0F, 11.0F})
      .LineTo({28.0F, 11.0F})
      .LineTo({28.0F, 19.0F})
      .MoveTo({18.0F, 13.0F})
      .LineTo({26.0F, 13.0F})
      .LineTo({26.0F, 21.0F})
      .LineTo({18.0F, 21.0F})
      .Close();
  REQUIRE(std::ranges::any_of(maximized.Commands(), [&restore_path](const PaintCommand& command) {
    const auto* path = std::get_if<StrokePathCommand>(&command);
    return path != nullptr && path->path == restore_path;
  }));
}

TEST_CASE("CustomWindowChromeUsesConfiguredCaptionLabels") {
  TestPlatform platform;
  AppOptions options;
  options.show_debug_overlay = false;
  options.window.chrome_mode = WindowChromeMode::Custom;
  options.window.caption_labels = {
      .minimize = "Minimize window",
      .toggle_maximize = "Toggle window size",
      .close = "Close window",
  };
  UiWindow runtime(WindowCommandsApp, platform, options);
  runtime.SetWindowMetrics({
      .viewport = {300.0F, 100.0F},
      .title_bar = WindowTitleBarMetrics{.height = 32.0F, .right_inset = 138.0F},
  });
  const FrameCommit& frame = runtime.BuildCommit();
  REQUIRE(frame.semantic_frame != nullptr);

  REQUIRE(std::ranges::any_of(frame.semantic_frame->nodes, [](const SemanticNode& node) {
    return node.label == "Minimize window";
  }));
  REQUIRE(std::ranges::any_of(frame.semantic_frame->nodes, [](const SemanticNode& node) {
    return node.label == "Toggle window size";
  }));
  REQUIRE(std::ranges::any_of(frame.semantic_frame->nodes, [](const SemanticNode& node) {
    return node.label == "Close window";
  }));
}

TEST_CASE("CustomWindowChromePaintsStateLayerBehindCaptionGlyph") {
  TestPlatform platform;
  AppOptions options;
  options.show_debug_overlay = false;
  options.window.chrome_mode = WindowChromeMode::Custom;
  options.window.caption_labels = {"Minimize", "Maximize or restore", "Close"};
  UiWindow runtime(WindowCommandsApp, platform, options);
  runtime.SetWindowMetrics({
      .viewport = {300.0F, 100.0F},
      .title_bar = WindowTitleBarMetrics{.height = 32.0F, .right_inset = 138.0F},
  });
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Move, 0, {277.0F, 16.0F}, huxerui::PointerDeviceKind::Mouse});
  runtime.BuildFrame();
  platform.AdvanceTime(0.1);
  const FlattenedScene& hovered = runtime.BuildFrame();

  const auto state_layer = std::find_if(hovered.Commands().begin(), hovered.Commands().end(), [](const auto& command) {
    const auto* rect = std::get_if<DrawRectCommand>(&command);
    return rect != nullptr && BrushIsColor(rect->brush, Color::Rgb(196, 43, 28, 0.9F));
  });
  REQUIRE(state_layer != hovered.Commands().end());
  REQUIRE(std::find_if(std::next(state_layer), hovered.Commands().end(), [](const auto& command) {
            return std::holds_alternative<StrokePathCommand>(command);
          }) != hovered.Commands().end());
}

TEST_CASE("WindowHandleBecomesInactiveAfterRuntimeDestruction") {
  window_handle.reset();
  TestPlatform platform;
  {
    UiWindow runtime(WindowCommandsApp, platform);
    runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
    runtime.BuildFrame();
  }

  REQUIRE(window_handle.has_value());
  window_handle->Close();
  REQUIRE(platform.window_commands.empty());
}

namespace {
std::size_t lifecycle_window_slot = 0;
std::vector<WindowHandle> lifecycle_windows;
std::vector<std::vector<WindowLifecycleState>> lifecycle_transitions;
int lifecycle_secondary_calls = 0;

View WindowLifecycleApp() {
  const auto window = UseWindow();
  const auto slot = lifecycle_window_slot;
  lifecycle_windows.push_back(window);
  window.OnLifecycleChanged([slot](WindowLifecycleState state) {
    lifecycle_transitions.at(slot).push_back(state);
    REQUIRE(UseWindow().LifecycleState() == lifecycle_windows.at(slot).LifecycleState());
  });
  window.OnLifecycleChanged([](WindowLifecycleState) { ++lifecycle_secondary_calls; });
  return {};
}
}

TEST_CASE("Window lifecycle remains local and delivers each live observer without frames") {
  lifecycle_windows.clear();
  lifecycle_transitions = {{}, {}};
  lifecycle_secondary_calls = 0;
  TestPlatform application_platform;
  TestPlatform first_platform;
  TestPlatform second_platform;
  Application application(WindowLifecycleApp, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, application_platform, LaunchActivation{}, ApplicationLifecycleState::Active);
  UiWindow first(runtime, first_platform);
  auto second = std::make_unique<UiWindow>(runtime, second_platform);
  first.SetWindowMetrics({.viewport = {320, 240}});
  second->SetWindowMetrics({.viewport = {320, 240}});
  lifecycle_window_slot = 0;
  first.BuildFrame();
  lifecycle_window_slot = 1;
  second->BuildFrame();
  application_platform.RunPlatformModuleTasks();
  REQUIRE(lifecycle_secondary_calls == 0);
  first.UpdateWindowLifecycleState(WindowLifecycleState::Active);
  first.UpdateWindowLifecycleState(WindowLifecycleState::Inactive);
  first.UpdateWindowLifecycleState(WindowLifecycleState::Background);
  first.UpdateWindowLifecycleState(WindowLifecycleState::Background);
  second->UpdateWindowLifecycleState(WindowLifecycleState::Active);
  REQUIRE(lifecycle_windows[0].LifecycleState() == WindowLifecycleState::Background);
  REQUIRE(lifecycle_windows[1].LifecycleState() == WindowLifecycleState::Active);
  REQUIRE(UseApplication().LifecycleState() == ApplicationLifecycleState::Active);
  REQUIRE(lifecycle_secondary_calls == 0);
  application_platform.RunPlatformModuleTasks();
  REQUIRE(lifecycle_transitions[0] == std::vector<WindowLifecycleState>{WindowLifecycleState::Active,
      WindowLifecycleState::Inactive, WindowLifecycleState::Background});
  REQUIRE(lifecycle_transitions[1] == std::vector<WindowLifecycleState>{WindowLifecycleState::Active});
  REQUIRE(lifecycle_secondary_calls == 4);
  second->UpdateWindowLifecycleState(WindowLifecycleState::Background);
  second.reset();
  application_platform.RunPlatformModuleTasks();
  REQUIRE(lifecycle_secondary_calls == 4);
}

namespace {

class OwnedTestWindow final : public TestPlatform {
public:
  explicit OwnedTestWindow(int& destroyed) : destroyed_(destroyed) {}
  ~OwnedTestWindow() override {
    huxerui::UiWindow::Retire();
    ++destroyed_;
  }

  void Initialize(huxerui::Runtime& runtime, ViewFactory content, const WindowOptions& options,
                  std::shared_ptr<detail::WindowService> service = {}) {
    InitializeWindow(runtime, std::move(content), options,
                     ResourceConfiguration{Locale::FromLanguageTag("fr-FR"), 2.0F},
                     WindowLifecycleState::Background, std::move(service));
    SetWindowMetrics({.viewport = options.initial_size});
  }

  void RequestWindowCommand(WindowCommand command) override {
    TestPlatform::RequestWindowCommand(command);
    if (command == WindowCommand::Close) huxerui::UiWindow::CloseWindow();
  }

  using huxerui::UiWindow::UpdateFullscreen;
  using huxerui::UiWindow::UpdateWindowMaximized;
  using huxerui::UiWindow::UpdateWindowMinimized;
  using huxerui::UiWindow::UpdateWindowPosition;
  using huxerui::UiWindow::UpdateWindowDisplay;

  bool SetWindowAlwaysOnTop(bool enabled) override {
    always_on_top_requests.push_back(enabled);
    return true;
  }

  bool SetWindowPointerPassThrough(bool enabled) override {
    pass_through_requests.push_back(enabled);
    return true;
  }

  bool SetWindowTitle(std::string_view title) override {
    if (!allow_title_change) return false;
    title_requests.emplace_back(title);
    return true;
  }

  bool SetWindowClientSize(Size size) override {
    if (!allow_resize_control) return false;
    client_size_requests.push_back(size);
    SetWindowMetrics({.viewport = size});
    return true;
  }

  bool SetWindowMinimumSize(std::optional<Size> size) override {
    if (!allow_resize_control) return false;
    minimum_size_requests.push_back(size);
    return true;
  }

  bool SetWindowMaximumSize(std::optional<Size> size) override {
    if (!allow_resize_control) return false;
    maximum_size_requests.push_back(size);
    return true;
  }

  bool SetWindowResizable(bool resizable) override {
    if (!allow_resize_control) return false;
    resizable_requests.push_back(resizable);
    return true;
  }

  bool SetWindowPosition(Point position) override {
    if (!allow_position_control) return false;
    position_requests.push_back(position);
    UpdateWindowPosition(position);
    return true;
  }

  bool CenterWindow() override {
    if (!allow_position_control) return false;
    ++center_requests;
    return true;
  }

  bool UsesSystemMenuBar() const noexcept override { return uses_system_menu_bar; }

  void Frame() { huxerui::UiWindow::BuildFrame(); }

  Result<Bitmap, SnapshotError> CaptureClientFrame(const RenderFrame& frame, Size viewport, float scale) override {
    return capture_client_frame ? capture_client_frame(frame, viewport, scale)
                                : huxerui::UiWindow::CaptureClientFrame(frame, viewport, scale);
  }

  std::vector<bool> always_on_top_requests;
  std::vector<bool> pass_through_requests;
  std::vector<std::string> title_requests;
  std::vector<Size> client_size_requests;
  std::vector<std::optional<Size>> minimum_size_requests;
  std::vector<std::optional<Size>> maximum_size_requests;
  std::vector<bool> resizable_requests;
  std::vector<Point> position_requests;
  int center_requests = 0;
  bool allow_title_change = true;
  bool allow_resize_control = true;
  bool allow_position_control = true;
  std::function<Result<Bitmap, SnapshotError>(const RenderFrame&, Size, float)> capture_client_frame;
  bool uses_system_menu_bar = false;

private:
  int& destroyed_;
};

class OwnedWindowPlatform final : public TestPlatform {
public:
  using TestPlatform::TestPlatform;
  using huxerui::Runtime::UpdateDisplays;
  ~OwnedWindowPlatform() override { huxerui::Runtime::Retire(); }

  bool SupportsMultipleWindows() const noexcept override { return true; }

  WindowCapabilities QueryWindowSupport() const noexcept override { return window_support; }

  std::vector<DisplayInfo> QueryDisplays() const override { return displays; }

  std::unique_ptr<huxerui::UiWindow> CreateUiWindow(ViewFactory content, const WindowOptions& options) override {
    ++creations;
    if (before_create) before_create();
    auto window = std::make_unique<OwnedTestWindow>(destroyed);
    window->Initialize(*this, std::move(content), options);
    windows.push_back(window.get());
    return window;
  }
  int creations = 0;
  int destroyed = 0;
  WindowCapabilities window_support;
  std::vector<DisplayInfo> displays;
  std::function<void()> before_create;
  std::vector<OwnedTestWindow*> windows;
};

View EmptyOwnedWindow() { return {}; }

}

TEST_CASE("Owned windows have independent content and local State while sharing application State") {
  OwnedWindowPlatform platform;
  State<int> shared;
  State<int> first_local;
  State<int> second_local;
  int hooks = 0;
  int first_builds = 0;
  int second_builds = 0;
  int first_value = -1;
  int second_value = -1;
  Application application(EmptyOwnedWindow, {
      .show_debug_overlay = false,
      .window_hooks = {[&](WindowContext&) {
        ++hooks;
        REQUIRE(UseService<Resources>()->Configuration().display_scale == 2.0F);
        REQUIRE(UseService<Resources>()->Configuration().locale.LanguageTag() == "fr-FR");
      }},
  });
  RuntimeLifetime runtime(application, platform);
  auto app = UseApplication();
  REQUIRE(app.SupportsMultipleWindows());
  shared = State<int>{0};
  auto first = app.OpenWindow([&] {
    ++first_builds;
    first_local = UseState(10);
    first_value = first_local.Get() + shared.Get();
    return Text(std::to_string(first_value));
  }, {.initial_size = {200, 100}});
  auto second = app.OpenWindow([&] {
    ++second_builds;
    second_local = UseState(20);
    second_value = second_local.Get() + shared.Get();
    return Text(std::to_string(second_value));
  }, {.initial_size = {400, 300}});
  REQUIRE(hooks == 2);
  REQUIRE(first.IsOpen());
  REQUIRE(second.IsOpen());
  REQUIRE(first != second);
  platform.windows[0]->Frame();
  platform.windows[1]->Frame();
  REQUIRE(first_value == 10);
  REQUIRE(second_value == 20);
  first_local = 11;
  platform.windows[0]->Frame();
  platform.windows[1]->Frame();
  REQUIRE(first_builds == 2);
  REQUIRE(second_builds == 1);
  shared = 3;
  platform.windows[0]->Frame();
  platform.windows[1]->Frame();
  REQUIRE(first_value == 14);
  REQUIRE(second_value == 23);
  first.Close();
  REQUIRE_FALSE(first.IsOpen());
  REQUIRE(platform.destroyed == 0);
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.destroyed == 1);
  REQUIRE(second.IsOpen());
  REQUIRE(platform.application_quit_requests == 0);
  second.Hide();
  platform.RunPlatformModuleTasks();
  REQUIRE(second.IsOpen());
  REQUIRE(platform.application_quit_requests == 0);
  second.Close();
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.destroyed == 2);
  REQUIRE(platform.application_quit_requests == 1);
  REQUIRE_FALSE(app.SupportsMultipleWindows());
  REQUIRE(app.WindowSupport() == WindowCapabilities{});
  REQUIRE_THROWS_AS(app.OpenWindow(EmptyOwnedWindow), std::logic_error);
  REQUIRE_NOTHROW(first.Close());
}

TEST_CASE("Menu bars keep shortcuts and editor commands in their own window") {
  class MenuClipboard final : public PlatformClipboard {
  public:
    std::optional<std::string> ReadText() override { return text; }
    bool WriteText(std::string_view value) override { text = value; return true; }
    std::optional<std::string> text;
  } clipboard;

  OwnedWindowPlatform platform;
  platform.platform_clipboard = &clipboard;
  platform.platform_resources = BuiltinTestResources();
  int first_calls = 0;
  int document_calls = 0;
  const KeyModifiers modifiers{.control = true};
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  std::optional<ViewHandle> editor;
  auto enabled = State(true);
  auto app = UseApplication();
  const auto first_document = app.OpenWindow([&] {
    return MenuBar({MenuItem("File", {MenuItem("Save", [&] { ++first_calls; }).Shortcut(Key::S, modifiers)})});
  });
  const auto document = app.OpenWindow([&] {
    editor = UseViewHandle();
    return Column {
      WindowTitleBar {
        MenuBar({
            MenuItem("Edit", {MenuItem(TextEditingAction::Copy)}),
            MenuItem("File", {MenuItem("Save", [&] { ++document_calls; }).Enabled(enabled.Get())
                                  .Shortcut(Key::S, modifiers)}),
        }),
        Spacer(),
      },
      TextField(TextEditingValue{"document", {0, 8}, std::nullopt}).With(*editor),
    };
  }, {.chrome_mode = WindowChromeMode::Custom});
  REQUIRE(first_document.IsOpen());
  REQUIRE(document.IsOpen());
  auto& first = *platform.windows[0];
  auto& second = *platform.windows[1];
  second.SetWindowMetrics({.viewport = {520, 360}, .title_bar = WindowTitleBarMetrics{.height = 40}});
  first.Frame();
  second.Frame();

  const KeyEvent save{.type = KeyEventType::Down, .key = Key::S, .modifiers = modifiers};
  REQUIRE(first.HandleKeyEvent(save));
  REQUIRE(second.HandleKeyEvent(save));
  CHECK(first_calls == 1);
  CHECK(document_calls == 1);
  enabled = false;
  second.Frame();
  CHECK_FALSE(second.HandleKeyEvent(save));
  CHECK(document_calls == 1);

  SECTION("Opening the menu with the keyboard preserves the editing target") {
    REQUIRE(editor->RequestFocus());
    REQUIRE(second.HandleKeyEvent({KeyEventType::Down, Key::F10}));
    second.Frame();
    REQUIRE(second.HandleKeyEvent({KeyEventType::Down, Key::Enter}));
    CHECK(clipboard.text == "document");
  }

  SECTION("Clicking a heading preserves the editing target") {
    REQUIRE(editor->RequestFocus());
    const Point heading{12.0F, 20.0F};
    CHECK_FALSE(second.IsWindowDragRegion(heading));
    CHECK(second.IsWindowDragRegion({440.0F, 20.0F}));
    second.HandlePointerEvent({PointerEventType::Down, 1, heading, PointerDeviceKind::Mouse,
                               PointerButton::Primary, PointerButton::Primary});
    second.HandlePointerEvent({PointerEventType::Up, 1, heading, PointerDeviceKind::Mouse, PointerButton::Primary});
    second.Frame();
    REQUIRE(second.HandleKeyEvent({KeyEventType::Down, Key::Enter}));
    CHECK(clipboard.text == "document");
  }

  SECTION("Arrow keys switch between top-level menus") {
    enabled = true;
    second.Frame();
    REQUIRE(second.HandleKeyEvent({KeyEventType::Down, Key::F10}));
    second.Frame();
    REQUIRE(second.HandleKeyEvent({KeyEventType::Down, Key::ArrowRight}));
    second.Frame();
    REQUIRE(second.HandleKeyEvent({KeyEventType::Down, Key::Enter}));
    CHECK(document_calls == 2);
  }
}

TEST_CASE("A window rejects duplicate menu declarations and shortcut ownership") {
  OwnedWindowPlatform platform;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  auto app = UseApplication();
  SECTION("Two menu bars cannot own the same window") {
    const auto window = app.OpenWindow([] {
      return Row {MenuBar({}), MenuBar({})};
    });
    REQUIRE(window.IsOpen());
    CHECK_THROWS_AS(platform.windows[0]->Frame(), std::logic_error);
  }
  SECTION("A menu item and an explicit window shortcut cannot use the same key") {
    const auto window = app.OpenWindow([] {
      UseWindow().OnShortcut(Key::F8, {}, [] { return true; });
      return MenuBar({MenuItem("File", {MenuItem("Save", [] {}).Shortcut(Key::F8)})});
    });
    REQUIRE(window.IsOpen());
    CHECK_THROWS_AS(platform.windows[0]->Frame(), std::logic_error);
  }
}

TEST_CASE("An in-window menu bar uses F10 after the application shortcut") {
  OwnedWindowPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  bool consume = true;
  int shortcut_calls = 0;
  int menu_calls = 0;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  const auto window = UseApplication().OpenWindow([&] {
    UseWindow().OnShortcut(Key::F10, {}, [&] {
      ++shortcut_calls;
      return consume;
    });
    return MenuBar({MenuItem("File", {MenuItem("Run", [&] { ++menu_calls; })})});
  });
  REQUIRE(window.IsOpen());
  auto& host = *platform.windows[0];
  const KeyEvent f10{KeyEventType::Down, Key::F10};
  const KeyEvent enter{KeyEventType::Down, Key::Enter};
  host.Frame();
  REQUIRE(host.HandleKeyEvent(f10));
  host.Frame();
  CHECK_FALSE(host.HandleKeyEvent(enter));
  CHECK(menu_calls == 0);

  consume = false;
  REQUIRE(host.HandleKeyEvent(f10));
  host.Frame();
  REQUIRE(host.HandleKeyEvent(enter));
  CHECK(shortcut_calls == 2);
  CHECK(menu_calls == 1);
}

TEST_CASE("In-window menu bar headings highlight while hovered or expanded") {
  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  static const Color highlight = Color::Rgb(12, 90, 160, 0.16F);
  static const Color shortcut_color = Color::Rgb(150, 72, 18);
  static int actions = 0;
  actions = 0;
  UiWindow runtime([]() -> View {
    MenuStyle style;
    style.shortcut_foreground = shortcut_color;
    style.shortcut_spacing = 28.0F;
    style.minimum_width = 0.0F;
    style.item_indication.hover = IndicationLayer{.fill = highlight, .enter = SnapSpec{}, .exit = SnapSpec{}};
    return MaterialTheme {
      Theme {
        ThemeDefinition{}.Set(style),
        Column {
          MenuBar({
              MenuItem("File", {MenuItem("Run", [] { ++actions; }).Shortcut(Key::R, {.control = true})}),
              MenuItem("Edit", {MenuItem("Copy", [] {})}),
          }),
          Spacer().With(Grow(1.0F)),
        },
      },
    };
  }, platform);
  runtime.SetWindowMetrics({.viewport = {320.0F, 180.0F}});
  const auto find_fill = [&](Color color) -> std::optional<Rect> {
    return FindPresentedRectWithColor(runtime.BuildFrame(), color);
  };
  const auto expanded_state = [&](std::string_view label) -> std::optional<bool> {
    const auto& frame = runtime.LastCommit().semantic_frame;
    if (!frame) return std::nullopt;
    const SemanticNode* node = FindSemanticNode(*frame, SemanticRole::MenuItem, label);
    return node ? node->expanded : std::nullopt;
  };
  const auto find_mounted_heading_expanded = [&](std::string_view label) -> std::optional<bool> {
    const auto visit = [&](const auto& self, const detail::MountedNode* node) -> std::optional<bool> {
      if (!node) return std::nullopt;
      if (node->author_semantics && node->author_semantics->role == SemanticRole::MenuItem &&
          node->author_semantics->label == label) {
        return node->author_semantics->expanded;
      }
      for (const auto& child : node->children) {
        if (const auto found = self(self, child.get())) return found;
      }
      return std::nullopt;
    };
    return visit(visit, runtime.RootNode());
  };

  CHECK_FALSE(find_fill(MaterialLightThemeSpec().colors.primary).has_value());
  CHECK_FALSE(find_fill(highlight).has_value());
  CHECK(expanded_state("File") == std::optional<bool>{false});
  CHECK(expanded_state("Edit") == std::optional<bool>{false});

  runtime.HandlePointerEvent({PointerEventType::Move, 0, {20.0F, 16.0F}, PointerDeviceKind::Mouse});
  CHECK(find_fill(highlight).has_value());
  runtime.HandlePointerEvent({PointerEventType::Move, 0, {120.0F, 100.0F}, PointerDeviceKind::Mouse});
  CHECK_FALSE(find_fill(highlight).has_value());

  REQUIRE(runtime.HandleKeyEvent({KeyEventType::Down, Key::Tab}));
  {
    const FlattenedScene& focused = runtime.BuildFrame();
    std::vector<Transform2D> transforms{Transform2D{}};
    std::optional<Rect> active_clip;
    std::optional<Rect> focus_ring;
    for (const PaintCommand& command : focused.Commands()) {
      if (const auto* push = std::get_if<PushTransformCommand>(&command)) {
        transforms.push_back(detail::ComposeTransform(transforms.back(), push->transform));
      } else if (std::holds_alternative<PopTransformCommand>(command)) {
        transforms.pop_back();
      } else if (const auto* clip = std::get_if<PushClipCommand>(&command)) {
        active_clip = detail::TransformBounds(transforms.back(), clip->rect);
      } else if (const auto* border = std::get_if<DrawBorderCommand>(&command)) {
        focus_ring = detail::TransformBounds(transforms.back(), border->rect);
        break;
      }
    }
    REQUIRE(focus_ring.has_value());
    REQUIRE(active_clip.has_value());
    CHECK(focus_ring->x >= active_clip->x);
    CHECK(focus_ring->y >= active_clip->y);
    CHECK(focus_ring->x + focus_ring->width <= active_clip->x + active_clip->width);
    CHECK(focus_ring->y + focus_ring->height <= active_clip->y + active_clip->height);
  }

  REQUIRE(runtime.HandleKeyEvent({KeyEventType::Down, Key::F10}));
  const std::optional<Rect> file_highlight = find_fill(highlight);
  REQUIRE(file_highlight.has_value());
  CHECK(find_mounted_heading_expanded("File") == std::optional<bool>{true});
  CHECK(find_mounted_heading_expanded("Edit") == std::optional<bool>{false});
  const FlattenedScene& open_scene = runtime.BuildFrame();
  CHECK(std::ranges::any_of(open_scene.Commands(), [&](const PaintCommand& command) {
    const auto* text = std::get_if<DrawTextCommand>(&command);
    return text && text->text.PlainText() == "Ctrl+R" && text->style.foreground == shortcut_color &&
           text->style.font.Size() == MaterialLightThemeSpec().typography.body_small;
  }));
  const std::optional<Rect> run_rect = FindPresentedTextRect(open_scene, "Run");
  const std::optional<Rect> shortcut_rect = FindPresentedTextRect(open_scene, "Ctrl+R");
  REQUIRE(run_rect.has_value());
  REQUIRE(shortcut_rect.has_value());
  CHECK(shortcut_rect->x - (run_rect->x + run_rect->width) >= 28.0F);

  REQUIRE(runtime.HandleKeyEvent({KeyEventType::Down, Key::ArrowRight}));
  const std::optional<Rect> edit_highlight = find_fill(highlight);
  REQUIRE(edit_highlight.has_value());
  CHECK(edit_highlight->x > file_highlight->x);
  CHECK(find_mounted_heading_expanded("File") == std::optional<bool>{false});
  CHECK(find_mounted_heading_expanded("Edit") == std::optional<bool>{true});

  const Point file_center{file_highlight->x + file_highlight->width * 0.5F,
                          file_highlight->y + file_highlight->height * 0.5F};
  runtime.HandlePointerEvent({PointerEventType::Down, 1, file_center, PointerDeviceKind::Mouse,
                              PointerButton::Primary, PointerButton::Primary});
  runtime.HandlePointerEvent({PointerEventType::Up, 1, file_center, PointerDeviceKind::Mouse,
                              PointerButton::Primary});
  CHECK(find_fill(highlight) == file_highlight);
  CHECK(find_mounted_heading_expanded("File") == std::optional<bool>{true});
  CHECK(find_mounted_heading_expanded("Edit") == std::optional<bool>{false});

  REQUIRE(runtime.HandleKeyEvent({KeyEventType::Down, Key::Enter}));
  CHECK(actions == 1);
  CHECK_FALSE(find_fill(highlight).has_value());
  CHECK(expanded_state("File") == std::optional<bool>{false});

  REQUIRE(runtime.HandleKeyEvent({KeyEventType::Down, Key::F10}));
  CHECK(find_fill(highlight).has_value());
  REQUIRE(runtime.HandleKeyEvent({KeyEventType::Down, Key::Escape}));
  CHECK_FALSE(find_fill(highlight).has_value());

  REQUIRE(runtime.HandleKeyEvent({KeyEventType::Down, Key::F10}));
  CHECK(find_fill(highlight).has_value());
  runtime.HandlePointerEvent({PointerEventType::Down, 2, {300.0F, 160.0F}, PointerDeviceKind::Mouse,
                              PointerButton::Primary, PointerButton::Primary});
  runtime.HandlePointerEvent({PointerEventType::Up, 2, {300.0F, 160.0F}, PointerDeviceKind::Mouse,
                              PointerButton::Primary});
  CHECK_FALSE(find_fill(highlight).has_value());

  TestPlatform invalid_platform;
  invalid_platform.platform_resources = BuiltinTestResources();
  UiWindow invalid_spacing([]() -> View {
    MenuStyle style;
    style.shortcut_spacing = -1.0F;
    return Theme {
      ThemeDefinition{}.Set(style),
      MenuBar({MenuItem("File", {MenuItem("Run", [] {}).Shortcut(Key::R, {.control = true})})}),
    };
  }, invalid_platform);
  invalid_spacing.SetWindowMetrics({.viewport = {320.0F, 180.0F}});
  invalid_spacing.BuildFrame();
  CHECK_THROWS_AS(invalid_spacing.HandleKeyEvent({KeyEventType::Down, Key::F10}), std::invalid_argument);

  TestPlatform short_platform;
  short_platform.platform_resources = BuiltinTestResources();
  static constexpr Color dropdown_surface = Color::Rgb(242, 246, 250);
  static int short_invoked = -1;
  short_invoked = -1;
  UiWindow short_menubar([]() -> View {
    MenuStyle style = MenuStyle::Default();
    style.surface.background = dropdown_surface;
    style.motion = std::nullopt;
    std::vector<MenuEntry> commands;
    for (int i = 0; i < 10; ++i) {
      commands.emplace_back(MenuItem("Cmd " + std::to_string(i), [i] { short_invoked = i; }));
    }
    return Theme {
      ThemeDefinition{}.Set(style),
      Column {
        MenuBar({MenuItem("File", std::move(commands))}),
        Spacer().With(Grow(1.0F)),
      },
    };
  }, short_platform);
  short_menubar.SetWindowMetrics({.viewport = {320.0F, 140.0F}});
  short_menubar.BuildFrame();
  REQUIRE(short_menubar.HandleKeyEvent({KeyEventType::Down, Key::F10}));
  const FlattenedScene& short_open = short_menubar.BuildFrame();
  const std::optional<Rect> file_text = FindPresentedTextRect(short_open, "File");
  const std::optional<Rect> menu_rect = FindPresentedRectWithColor(short_open, dropdown_surface);
  REQUIRE(file_text.has_value());
  REQUIRE(menu_rect.has_value());
  CHECK(menu_rect->y > file_text->y + file_text->height);
  CHECK(menu_rect->y + menu_rect->height <= 132.0F);
  for (int step = 0; step < 9; ++step) {
    REQUIRE(short_menubar.HandleKeyEvent({KeyEventType::Down, Key::ArrowDown}));
  }
  short_menubar.BuildFrame();
  REQUIRE(short_menubar.HandleKeyEvent({KeyEventType::Down, Key::Enter}));
  short_menubar.BuildFrame();
  CHECK(short_invoked == 9);
}

TEST_CASE("An open menu bar keeps focus and uses updated commands after recomposition") {
  const bool nested = GENERATE(false, true);
  OwnedWindowPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  int invoked_revision = -1;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  auto revision = State(0);
  const auto window = UseApplication().OpenWindow([&] {
    const int current_revision = revision.Get();
    MenuItem run("Run", [&, current_revision] { invoked_revision = current_revision; });
    return Column {
      MenuBar({MenuItem("File", {nested ? MenuItem("More", {std::move(run)}) : std::move(run)})}),
      Text(std::to_string(current_revision)),
    };
  });
  REQUIRE(window.IsOpen());
  auto& host = *platform.windows[0];
  host.Frame();
  REQUIRE(host.HandleKeyEvent({KeyEventType::Down, Key::F10}));
  host.Frame();
  if (nested) {
    REQUIRE(host.HandleKeyEvent({KeyEventType::Down, Key::ArrowRight}));
    host.Frame();
  }

  revision = 1;
  host.Frame();
  host.Frame();
  REQUIRE(host.HandleKeyEvent({KeyEventType::Down, Key::Enter}));
  CHECK(invoked_revision == 1);
}

#if defined(__APPLE__) && TARGET_OS_OSX
TEST_CASE("macOS application and window menus keep their shortcut ownership") {
  OwnedWindowPlatform platform;
  int application_calls = 0;
  int fallback_calls = 0;
  int window_calls = 0;
  constexpr KeyModifiers command{.meta = true};
  Application application(EmptyOwnedWindow, {
      .show_debug_overlay = false,
      .menu_bar = {
          MenuItem("Application", {MenuItem("Settings", [&] { ++application_calls; }).Shortcut(Key::F8, command)})
              .Role(MenuRole::Application),
          MenuItem("File", {MenuItem("New Window", [&] { ++fallback_calls; }).Shortcut(Key::N, command)}),
      },
  });
  RuntimeLifetime runtime(application, platform);
  auto app = UseApplication();

  SECTION("The fallback shortcut returns when a window removes its menu") {
    auto show_menu = State(true);
    const auto window = app.OpenWindow([&] {
      if (!show_menu.Get()) return View{};
      return MenuBar({MenuItem("File", {MenuItem("New Note", [&] { ++window_calls; }).Shortcut(Key::N, command)})});
    });
    REQUIRE(window.IsOpen());
    auto& host = *platform.windows[0];
    host.uses_system_menu_bar = true;
    host.Frame();

    const KeyEvent new_item{.type = KeyEventType::Down, .key = Key::N, .modifiers = command};
    const KeyEvent settings{.type = KeyEventType::Down, .key = Key::F8, .modifiers = command};
    CHECK(host.HandleKeyEvent(new_item));
    CHECK(host.HandleKeyEvent(settings));
    CHECK(window_calls == 1);
    CHECK(application_calls == 1);
    CHECK(fallback_calls == 0);

    show_menu = false;
    host.Frame();
    CHECK(host.HandleKeyEvent(new_item));
    CHECK(host.HandleKeyEvent(settings));
    CHECK(window_calls == 1);
    CHECK(application_calls == 2);
    CHECK(fallback_calls == 1);
  }

  SECTION("A window menu cannot claim a shared application shortcut") {
    const auto window = app.OpenWindow([command] {
      return MenuBar({MenuItem("File", {MenuItem("Save", [] {}).Shortcut(Key::F8, command)})});
    });
    REQUIRE(window.IsOpen());
    auto& host = *platform.windows[0];
    host.uses_system_menu_bar = true;
    CHECK_THROWS_AS(host.Frame(), std::logic_error);
  }
}
#endif

TEST_CASE("A host window session survives replacing its UI attachment") {
  OwnedWindowPlatform platform;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  std::vector<WindowCommand> commands;
  const auto service = std::make_shared<detail::WindowService>([&](WindowCommand command) {
    commands.push_back(command);
  });
  const auto handle = service->Handle();
  REQUIRE_FALSE(handle.IsOpen());
  REQUIRE(detail::WindowService::AttachedWindow(handle) == nullptr);

  auto attachment = std::make_unique<OwnedTestWindow>(platform.destroyed);
  attachment->Initialize(platform, EmptyOwnedWindow, {}, service);
  attachment->UpdateWindowLifecycleState(WindowLifecycleState::Active);
  REQUIRE(handle.IsOpen());
  REQUIRE(handle.LifecycleState() == WindowLifecycleState::Active);
  REQUIRE(detail::WindowService::AttachedWindow(handle) == attachment.get());
  attachment.reset();

  REQUIRE(handle.IsOpen());
  REQUIRE(handle.LifecycleState() == WindowLifecycleState::Background);
  REQUIRE(detail::WindowService::AttachedWindow(handle) == nullptr);
  REQUIRE_FALSE(handle.SetAlwaysOnTop(true));
  handle.Activate();
  REQUIRE(commands == std::vector{WindowCommand::Activate});

  attachment = std::make_unique<OwnedTestWindow>(platform.destroyed);
  attachment->Initialize(platform, EmptyOwnedWindow, {}, service);
  REQUIRE(service->Handle() == handle);
  REQUIRE(handle.IsOpen());
  REQUIRE(detail::WindowService::AttachedWindow(handle) == attachment.get());
  handle.Close();
  REQUIRE(commands == std::vector{WindowCommand::Activate, WindowCommand::Close});
  REQUIRE(handle.IsOpen());
  service->EndSession();
  REQUIRE(detail::WindowService::AttachedWindow(handle) == nullptr);
  attachment.reset();
  REQUIRE_FALSE(handle.IsOpen());
  handle.Close();
  REQUIRE(commands.size() == 2);
}

TEST_CASE("Optional desktop window behavior uses host capabilities and the addressed window") {
  OwnedWindowPlatform platform;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  const auto app = UseApplication();
  REQUIRE(app.WindowSupport() == WindowCapabilities{});
  REQUIRE_THROWS_WITH(app.OpenWindow(EmptyOwnedWindow, {.transparent_background = true}),
                      "HuxerUI host does not support transparent window backgrounds");
  REQUIRE_THROWS_WITH(app.OpenWindow(EmptyOwnedWindow, {.activatable = false}),
                      "HuxerUI host does not support non-activating windows");
  REQUIRE(platform.creations == 0);

  platform.window_support = {true, true, true, true};
  REQUIRE(app.WindowSupport() == platform.window_support);
  const auto ordinary = app.OpenWindow(EmptyOwnedWindow);
  const auto overlay = app.OpenWindow(EmptyOwnedWindow, {
      .chrome_mode = WindowChromeMode::None,
      .transparent_background = true,
      .always_on_top = true,
      .activatable = false,
      .pointer_pass_through = true,
      .resizable = false,
  });
  overlay.Activate();
  REQUIRE(platform.windows[0]->window_commands == std::vector<WindowCommand>{WindowCommand::Activate});
  REQUIRE(platform.windows[1]->window_commands == std::vector<WindowCommand>{WindowCommand::Show, WindowCommand::Show});
  REQUIRE(overlay.SetAlwaysOnTop(false));
  REQUIRE(overlay.SetPointerPassThrough(false));
  REQUIRE(platform.windows[0]->always_on_top_requests.empty());
  REQUIRE(platform.windows[0]->pass_through_requests.empty());
  REQUIRE(platform.windows[1]->always_on_top_requests == std::vector<bool>{false});
  REQUIRE(platform.windows[1]->pass_through_requests == std::vector<bool>{false});

  overlay.Close();
  REQUIRE_FALSE(overlay.SetAlwaysOnTop(true));
  REQUIRE_FALSE(overlay.SetPointerPassThrough(true));
  REQUIRE(ordinary.IsOpen());
}

TEST_CASE("Owned window closure is observable and waits for the outer UI callback") {
  OwnedWindowPlatform platform;
  bool open = false;
  int builds = 0;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false, .quit_on_last_window_closed = false});
  RuntimeLifetime runtime(application, platform);
  auto app = UseApplication();
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.application_quit_requests == 0);
  auto first = app.OpenWindow(EmptyOwnedWindow);
  auto observer = app.OpenWindow([&] {
    ++builds;
    open = first.IsOpen();
    return Text(open ? "Open" : "Closed");
  });
  REQUIRE(detail::WindowService::AttachedWindow(first) == platform.windows[0]);
  REQUIRE(detail::WindowService::AttachedWindow(observer) == platform.windows[1]);
#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
  bool rejected = false;
  std::thread worker([&] {
    try {
      detail::WindowService::AttachedWindow(first);
    } catch (const std::logic_error&) {
      rejected = true;
    }
  });
  worker.join();
  REQUIRE(rejected);
#endif
  platform.windows[1]->Frame();
  REQUIRE(open);
  {
    detail::ExecutionGuard callback(detail::InternalAccess::WindowExecution(*platform.windows[0]));
    first.Close();
    platform.RunPlatformModuleTasks();
    REQUIRE_FALSE(first.IsOpen());
    REQUIRE(detail::WindowService::AttachedWindow(first) == nullptr);
    REQUIRE(detail::WindowService::AttachedWindow(observer) == platform.windows[1]);
    REQUIRE(platform.destroyed == 0);
  }
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.destroyed == 1);
  platform.windows[1]->Frame();
  REQUIRE_FALSE(open);
  REQUIRE(builds == 2);
  observer.Close();
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.application_quit_requests == 0);
  auto reopened = app.OpenWindow(EmptyOwnedWindow);
  REQUIRE(reopened.IsOpen());
  app.Quit();
  platform.RunPlatformModuleTasks();
  REQUIRE_FALSE(reopened.IsOpen());
  REQUIRE(platform.application_quit_requests == 1);
}

TEST_CASE("Rejected maintenance wakes do not escape UI callback cleanup") {
  std::deque<std::function<void()>> callbacks;
  bool reject_wake = false;
  int rejected = 0;
  OwnedWindowPlatform platform([&](std::function<void()> callback) {
    if (reject_wake) {
      ++rejected;
      throw std::runtime_error("native wake rejected");
    }
    callbacks.push_back(std::move(callback));
  });
  const auto drain = [&] {
    while (!callbacks.empty()) {
      auto callback = std::move(callbacks.front());
      callbacks.pop_front();
      callback();
    }
  };
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  auto window = UseApplication().OpenWindow(EmptyOwnedWindow);
  const auto source = detail::InternalAccess::WindowExecution(*platform.windows.front());
  const auto close_in_callback = [&](bool fail) {
    detail::ExecutionGuard callback(source);
    window.Close();
    drain();
    REQUIRE(platform.destroyed == 0);
    reject_wake = true;
    if (fail) throw std::logic_error("original callback failure");
  };

  SECTION("Normal return") { REQUIRE_NOTHROW(close_in_callback(false)); }
  SECTION("Exception unwinding") { REQUIRE_THROWS_WITH(close_in_callback(true), "original callback failure"); }

  REQUIRE(rejected == 1);
  REQUIRE(callbacks.empty());
  REQUIRE_FALSE(window.IsOpen());
  REQUIRE(platform.destroyed == 0);
  reject_wake = false;
  { detail::ExecutionGuard callback(source); }
  drain();
  REQUIRE(platform.destroyed == 1);
  REQUIRE(platform.application_quit_requests == 1);
}

TEST_CASE("Failed native window creation resumes previously deferred closure") {
  std::deque<std::function<void()>> callbacks;
  bool reject_wake = false;
  bool reject_retry = false;
  OwnedWindowPlatform platform([&](std::function<void()> callback) {
    if (reject_wake) throw std::runtime_error("native wake rejected");
    callbacks.push_back(std::move(callback));
  });
  const auto drain = [&] {
    while (!callbacks.empty()) {
      auto callback = std::move(callbacks.front());
      callbacks.pop_front();
      callback();
    }
  };
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  auto app = UseApplication();
  auto window = app.OpenWindow(EmptyOwnedWindow);
  const auto source = detail::InternalAccess::WindowExecution(*platform.windows.front());
  window.Close();
  platform.before_create = [&] {
    drain();
    REQUIRE(platform.destroyed == 0);
    reject_wake = reject_retry;
    throw std::logic_error("native window creation failed");
  };

  SECTION("Maintenance wake accepted") {}
  SECTION("Maintenance wake rejected") { reject_retry = true; }

  REQUIRE_THROWS_WITH(app.OpenWindow(EmptyOwnedWindow), "native window creation failed");
  REQUIRE_FALSE(window.IsOpen());
  REQUIRE(platform.destroyed == 0);
  if (reject_retry) {
    REQUIRE(callbacks.empty());
    reject_wake = false;
    { detail::ExecutionGuard callback(source); }
  }
  drain();
  REQUIRE(platform.destroyed == 1);
  REQUIRE(platform.application_quit_requests == 1);
}

TEST_CASE("Failed external window installation resumes previously deferred closure") {
  OwnedWindowPlatform platform;
  bool fail = false;
  Application application(EmptyOwnedWindow, {
      .show_debug_overlay = false,
      .window_hooks = {[&](WindowContext&) {
        if (fail) {
          platform.RunPlatformModuleTasks();
          REQUIRE(platform.destroyed == 0);
          throw std::logic_error("external window installation failed");
        }
      }},
  });
  RuntimeLifetime runtime(application, platform);
  auto window = UseApplication().OpenWindow(EmptyOwnedWindow);
  window.Close();
  fail = true;
  int external_destroyed = 0;
  {
    OwnedTestWindow attachment(external_destroyed);
    REQUIRE_THROWS_WITH(attachment.Initialize(platform, EmptyOwnedWindow, {}), "external window installation failed");
  }
  REQUIRE(external_destroyed == 1);
  REQUIRE_FALSE(window.IsOpen());
  REQUIRE(platform.destroyed == 0);
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.destroyed == 1);
  REQUIRE(platform.application_quit_requests == 1);
}

TEST_CASE("Owned window creation rejects invalid timing and rolls back failed hooks") {
  OwnedWindowPlatform platform;
  bool fail = true;
  std::optional<WindowHandle> failed_handle;
  Application application(EmptyOwnedWindow, {
      .show_debug_overlay = false,
      .application_hooks = {[](ApplicationContext&) {
        REQUIRE_THROWS_AS(UseApplication().OpenWindow(EmptyOwnedWindow), std::logic_error);
      }},
      .window_hooks = {[&](WindowContext&) {
        REQUIRE_THROWS_AS(UseApplication().OpenWindow(EmptyOwnedWindow), std::logic_error);
        REQUIRE_THROWS_AS(UseApplication().Quit(), std::logic_error);
        REQUIRE_THROWS_AS(UseWindow().Close(), std::logic_error);
        if (fail) {
          failed_handle = UseWindow();
          throw std::runtime_error("failed window");
        }
      }},
  });
  RuntimeLifetime runtime(application, platform);
  auto app = UseApplication();
  REQUIRE_THROWS_AS(app.OpenWindow({}), std::invalid_argument);
  REQUIRE_THROWS_AS(app.OpenWindow(EmptyOwnedWindow, {.initial_size = {-1, 100}}), std::invalid_argument);
  REQUIRE(platform.creations == 0);
  REQUIRE_THROWS_AS(app.OpenWindow(EmptyOwnedWindow), std::runtime_error);
  REQUIRE_FALSE(failed_handle->IsOpen());
  REQUIRE(platform.destroyed == 1);
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.application_quit_requests == 0);
  fail = false;
  auto window = app.OpenWindow([&] {
    REQUIRE_THROWS_AS(app.OpenWindow(EmptyOwnedWindow), std::logic_error);
    return View{};
  });
  platform.windows.back()->Frame();
#if !defined(__EMSCRIPTEN__)
  bool rejected = false;
  std::thread worker([&] {
    try { app.OpenWindow(EmptyOwnedWindow); } catch (const std::logic_error&) { rejected = true; }
  });
  worker.join();
  REQUIRE(rejected);
#endif
  REQUIRE(window.IsOpen());
}

#if defined(_WIN32) || defined(__APPLE__) || (defined(__linux__) && !defined(__ANDROID__))
TEST_CASE("An offscreen text-input endpoint follows the focused editor") {
  class Input final : public PlatformTextInput {
  public:
    void Start(TextInputSessionId id, const TextInputConfiguration&, const TextInputState& state,
               const TextInputGeometry& geometry) override {
      started.push_back(id);
      Update(id, state, geometry);
    }
    void Update(TextInputSessionId, const TextInputState& state, const TextInputGeometry& geometry) override {
      current = state;
      caret = geometry;
    }
    void Restart(TextInputSessionId id, const TextInputConfiguration&, const TextInputState& state,
                 const TextInputGeometry& geometry) override {
      Update(id, state, geometry);
    }
    void Stop(TextInputSessionId id) override { stopped.push_back(id); }

    std::vector<TextInputSessionId> started;
    std::vector<TextInputSessionId> stopped;
    TextInputState current;
    TextInputGeometry caret;
  };

  OwnedWindowPlatform platform;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  auto input = std::make_shared<Input>();
  auto editing = State(TextEditingValue{
      std::string(4096, 'a') + "🙂甲乙🙂" + std::string(4096, 'z'), {4098, 4098}, std::nullopt,
  });
  std::optional<ViewHandle> view;
  auto session = UseApplication().CreateOffscreenSession([&] {
    view = UseViewHandle();
    return TextField(editing).OnChanged([editing](TextEditingValue value) mutable {
      editing = std::move(value);
    }).With(*view);
  }, {300.0F, 50.0F});
  session.WithFrame([](const RenderFrame&) {});
  REQUIRE(view->RequestFocus());
  session.SetPlatformTextInput(input);
  REQUIRE(input->started.size() == 1);
  const auto id = input->started.front();
  CHECK(input->caret.result_code == TextInputResultCode::Ok);
  CHECK(input->current.selection == TextSelection{4098, 4098});

  SECTION("Queries bound text while retaining absolute offsets and complete scalars") {
    const auto context = session.QueryTextInputContext(id, 4097, 4);
    REQUIRE(context.result_code == TextInputResultCode::Ok);
    CHECK(context.slice_start == 4096);
    CHECK(context.total_length == 8198);
    CHECK(context.text == "🙂甲乙🙂");
    CHECK(context.selection == TextSelection{4098, 4098});
    CHECK(session.QueryTextInputContext(id, 4097, 0).text.empty());
    CHECK(session.QueryTextInputContext(id, 4098, std::numeric_limits<TextOffset>::max()).slice_start == 4098);
    CHECK(session.QueryTextInputContext(id, -1, 1).result_code == TextInputResultCode::Rejected);
    CHECK(session.QueryTextInputContext(id, 8199, 8).text.empty());

    REQUIRE(session.SendTextInputCommands({
        id, {{.kind = TextInputCommandKind::UpdateComposition, .target = TextRange{4098, 4100}, .text = "ni"}},
    }).result_code == TextInputResultCode::Ok);
    CHECK(input->current.composition == TextRange{4098, 4100});
    REQUIRE(session.SendTextInputCommands({
        id, {{.kind = TextInputCommandKind::CommitText, .text = "你好"}},
    }).result_code == TextInputResultCode::Ok);
    session.WithFrame([](const RenderFrame&) {});
    const auto committed = session.QueryTextInputContext(id, 4096, 6);
    CHECK(committed.text == "🙂你好🙂");
    CHECK(committed.selection == TextSelection{4100, 4100});
    CHECK_FALSE(committed.composition);
  }

  SECTION("Endpoint changes stop the old connection and reject its commands") {
    session.SetPlatformTextInput(input);
    CHECK(input->stopped.empty());
    auto other = std::make_shared<Input>();
    session.SetPlatformTextInput(other);
    CHECK(input->stopped == std::vector<TextInputSessionId>{id});
    REQUIRE(other->started.size() == 1);
    const auto next = other->started.front();
    CHECK(next != id);
    CHECK(session.SendTextInputCommands({id, {{.kind = TextInputCommandKind::CommitText, .text = "late"}}})
              .result_code == TextInputResultCode::SessionMismatch);
    CHECK(session.QueryTextInputContext(id, 0, 4).result_code == TextInputResultCode::SessionMismatch);
    session.SetPlatformTextInput(nullptr);
    CHECK(other->stopped == std::vector<TextInputSessionId>{next});
    CHECK(session.QueryTextInputContext(next, 0, 4).result_code == TextInputResultCode::SessionMismatch);
    session.SetPlatformTextInput(other);
    CHECK(other->started.size() == 2);
    CHECK(other->started.back() != next);
  }

  SECTION("Destroying the offscreen session stops its connection") {
    { auto closing = std::move(session); }
    CHECK(input->stopped == std::vector<TextInputSessionId>{id});
  }
  CHECK(platform.creations == 0);
}

TEST_CASE("An offscreen session routes scroll input and keyboard focus") {
  OwnedWindowPlatform platform;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  ScrollController scroll;
  int activations = 0;
  auto session = UseApplication().CreateOffscreenSession([&] {
    return ScrollView {
      Column {
        Button("Activate").OnClick([&] { ++activations; }).With(Frame{.height = 30.0F}),
        Spacer().With(Frame{.height = 100.0F}),
      }.With(CrossAlign(CrossAxisAlignment::Stretch)),
    }.Controller(scroll);
  }, {100.0F, 60.0F});

  SECTION("Wheel input reports the consumed delta") {
    const Point position{30.0F, 30.0F};
    CHECK(session.SendScrollInput({.position = position, .delta_x = 20.0F, .delta_y = 30.0F}) == Point{0.0F, 30.0F});
    CHECK(scroll.Offset() == 30.0F);
    const float remaining = scroll.MaxOffset() - scroll.Offset();
    REQUIRE(remaining > 0.0F);
    CHECK(session.SendScrollInput({.position = position, .delta_y = 1000.0F}) == Point{0.0F, remaining});
    CHECK(scroll.Offset() == scroll.MaxOffset());
  }

  SECTION("Keyboard input traverses focus and activates the focused button") {
    CHECK_FALSE(session.SendKeyEvent({KeyEventType::Down, Key::F8}));
    REQUIRE(session.SendKeyEvent({KeyEventType::Down, Key::Tab}));
    REQUIRE(session.SendKeyEvent({KeyEventType::Down, Key::Enter}));
    CHECK(activations == 1);
  }

  SECTION("Transform input routes to mounted TransformGesture targets") {
    float zoom = 1.0F;
    auto transform_session = UseApplication().CreateOffscreenSession([&] {
      return Text("Zoomable")
          .With(Frame{80.0F, 40.0F}, TransformGesture{})
          .On<TransformEvents::Changed>([&](const TransformEvent& event) { zoom *= event.scale; });
    }, {100.0F, 60.0F});
    REQUIRE(transform_session.SendTransformInput({
        .phase = TransformInputPhase::Begin,
        .position = {40.0F, 20.0F},
        .scale = 1.5F,
    }));
    REQUIRE(transform_session.SendTransformInput({
        .phase = TransformInputPhase::End,
        .position = {40.0F, 20.0F},
    }));
    CHECK(zoom == Catch::Approx(1.5F));
  }
  CHECK(platform.creations == 0);
}
#endif

#if defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__))
TEST_CASE("An offscreen session preserves state, accepts pointer input, and produces frames on demand") {
  OwnedWindowPlatform platform;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  int clicks = 0;
  auto session = UseApplication().CreateOffscreenSession([&] {
    return Button("Count").OnClick([&] { ++clicks; });
  }, {100, 40});

  std::uint64_t first_revision = 0;
  session.WithFrame([&](const RenderFrame& frame) {
    REQUIRE(frame.scene.root != nullptr);
    first_revision = frame.revision;
  });
  session.WithFrame([&](const RenderFrame& frame) { REQUIRE(frame.revision == first_revision); });

  session.SendPointerEvent({PointerEventType::Down, 7, {20, 20}, PointerDeviceKind::Touch,
                            PointerButton::Primary, PointerButton::Primary});
  session.SendPointerEvent({PointerEventType::Up, 7, {20, 20}, PointerDeviceKind::Touch, PointerButton::Primary});
  REQUIRE(clicks == 1);
  session.SendPointerEvent({PointerEventType::Down, 8, {20, 20}, PointerDeviceKind::Touch,
                            PointerButton::Primary, PointerButton::Primary});
  session.SendPointerEvent({PointerEventType::Cancel, 8, {20, 20}, PointerDeviceKind::Touch});
  REQUIRE(clicks == 1);

  session.Resize({120, 48});
  const auto bitmap = session.RenderBitmap(2.0F);
  REQUIRE(bitmap.Succeeded());
  REQUIRE(bitmap.Value().PixelWidth() == 240);
  REQUIRE(bitmap.Value().PixelHeight() == 96);
  REQUIRE(platform.creations == 0);
}

TEST_CASE("Window view export uses the committed subtree and checks its owner") {
  OwnedWindowPlatform platform;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  auto app = UseApplication();
  std::optional<ViewHandle> view;
  auto first = app.OpenWindow([&] {
    view = UseViewHandle();
    return Column {
      Canvas([](PaintContext& paint, Size) {
        paint.DrawRect({0.0F, 0.0F, 5.0F, 4.0F}, Color::Rgb(255, 0, 0));
      }).With(huxerui::Frame{20.0F, 10.0F}, *view),
    };
  }, {.initial_size = {100, 60}});
  auto second = app.OpenWindow([] { return Text("Other window"); });
  platform.windows[0]->Frame();
  platform.windows[1]->Frame();
  REQUIRE(view.has_value());

  const auto bitmap = first.RenderViewBitmap(*view, 2.0F);
  REQUIRE(bitmap.Succeeded());
  CHECK(bitmap.Value().PixelWidth() == 40);
  CHECK(bitmap.Value().PixelHeight() == 20);
  CHECK(bitmap.Value().Pixels()[0] == std::byte{255});
  CHECK(bitmap.Value().Pixels()[3] == std::byte{255});
  CHECK(bitmap.Value().Pixels().back() == std::byte{0});

  const auto foreign = second.RenderViewBitmap(*view);
  REQUIRE_FALSE(foreign.Succeeded());
  CHECK(foreign.Error() == SnapshotError::Unavailable);
}

TEST_CASE("Window snapshot crops the frame selected when its task runs") {
  OwnedWindowPlatform platform;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  State<float> chart_width{20.0F};
  std::optional<ViewHandle> view;
  const auto window = UseApplication().OpenWindow([&] {
    view = UseViewHandle();
    const float width = chart_width;
    return Column {
      Canvas([](PaintContext& paint, Size size) {
        paint.DrawRect({0.0F, 0.0F, size.width, size.height}, Color::Rgb(255, 0, 0));
      }).With(huxerui::Frame{width, 10.0F}, *view),
    };
  }, {.initial_size = {100, 60}});
  auto& host = *platform.windows.front();
  host.capture_client_frame = [](const RenderFrame& frame, Size viewport, float scale) {
    return detail::OffscreenRenderer::Create()->RenderBitmap(frame, {0, 0, viewport.width, viewport.height}, scale,
                                                            Color::White());
  };
  const auto capture = [&](Task<Result<Bitmap, SnapshotError>> request) {
    std::optional<Result<Bitmap, SnapshotError>> result;
    UseApplicationTaskScope().Launch([&]() -> Task<void> { result = co_await std::move(request); });
    platform.RunPlatformModuleTasks();
    REQUIRE(result.has_value());
    return std::move(*result);
  };

  const auto initial = capture(window.SnapshotAsync());
  REQUIRE_FALSE(initial.Succeeded());
  CHECK(initial.Error() == SnapshotError::Unavailable);
  host.Frame();
  REQUIRE(view.has_value());
  auto requested = window.SnapshotAsync(*view);
  chart_width = 30.0F;
  host.Frame();

  const auto crop = capture(std::move(requested));
  REQUIRE(crop.Succeeded());
  CHECK(crop.Value().PixelWidth() == 60);
  CHECK(crop.Value().PixelHeight() == 20);
  CHECK(crop.Value().Pixels()[0] == std::byte{255});
  CHECK(crop.Value().Pixels()[1] == std::byte{0});

  host.SetWindowMetrics({.viewport = {120, 80}});
  static_cast<huxerui::UiWindow&>(host).UpdateResourceConfiguration({Locale::FromLanguageTag("fr-FR"), 1.0F});
  const auto pending = capture(window.SnapshotAsync());
  REQUIRE_FALSE(pending.Succeeded());
  CHECK(pending.Error() == SnapshotError::Unavailable);
  host.Frame();
  const auto resized = capture(window.SnapshotAsync());
  REQUIRE(resized.Succeeded());
  CHECK(resized.Value().PixelWidth() == 120);
  CHECK(resized.Value().PixelHeight() == 80);
  CHECK(resized.Value().Pixels().back() == std::byte{255});
}
#endif

TEST_CASE("Quit bypasses per-window interception and waits for active UI execution") {
  OwnedWindowPlatform platform;
  int close_requests = 0;
  bool intercept = true;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  auto app = UseApplication();
  auto window = app.OpenWindow([&] {
    UseWindow().OnCloseRequest([&] { ++close_requests; return intercept; });
    return View{};
  });
  platform.windows[0]->Frame();
  window.Close();
  REQUIRE(window.IsOpen());
  REQUIRE(close_requests == 1);
  {
    detail::ExecutionGuard callback(detail::InternalAccess::WindowExecution(*platform.windows[0]));
    app.Quit();
    platform.RunPlatformModuleTasks();
    REQUIRE(platform.destroyed == 0);
    REQUIRE_THROWS_AS(app.OpenWindow(EmptyOwnedWindow), std::logic_error);
  }
  platform.RunPlatformModuleTasks();
  REQUIRE_FALSE(window.IsOpen());
  REQUIRE(platform.destroyed == 1);
  REQUIRE(close_requests == 1);
  REQUIRE(platform.application_quit_requests == 1);
}

TEST_CASE("Window request handlers allow cross-command calls and stop recursive cycles") {
  OwnedWindowPlatform platform;
  int closes = 0;
  int minimizes = 0;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  auto window = UseApplication().OpenWindow([&] {
    const auto current = UseWindow();
    current.OnCloseRequest([&, current] {
      REQUIRE(++closes == 1);
      current.Minimize();
      return true;
    });
    current.OnMinimizeRequest([&, current] {
      REQUIRE(++minimizes == 1);
      current.Close();
      return false;
    });
    return View{};
  });
  auto* native = platform.windows.front();
  native->Frame();
  native->window_commands.clear();

  SECTION("Public close request") { window.Close(); }
  SECTION("Public minimize request") { window.Minimize(); }
  SECTION("Native close request") { REQUIRE(native->HandleWindowRequest(WindowCommand::Close)); }

  REQUIRE(closes == 1);
  REQUIRE(minimizes == 1);
  REQUIRE(native->window_commands == std::vector<WindowCommand>{WindowCommand::Minimize});
  REQUIRE(window.IsOpen());
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.destroyed == 0);
}

TEST_CASE("Window request guards recover after exceptions and consume same-command recursion") {
  OwnedWindowPlatform platform;
  int closes = 0;
  int minimizes = 0;
  bool fail = true;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  auto window = UseApplication().OpenWindow([&] {
    const auto current = UseWindow();
    current.OnCloseRequest([&, current] {
      REQUIRE(++closes <= 2);
      current.Close();
      if (fail) throw std::runtime_error("close failed");
      return false;
    });
    current.OnMinimizeRequest([&, current] {
      REQUIRE(++minimizes <= 2);
      current.Minimize();
      if (fail) throw std::runtime_error("minimize failed");
      return false;
    });
    return View{};
  });
  auto* native = platform.windows.front();
  native->Frame();
  native->window_commands.clear();

  REQUIRE_THROWS_AS(window.Close(), std::runtime_error);
  REQUIRE_THROWS_AS(window.Minimize(), std::runtime_error);
  REQUIRE(closes == 1);
  REQUIRE(minimizes == 1);
  REQUIRE(native->window_commands.empty());
  REQUIRE(window.IsOpen());

  fail = false;
  window.Minimize();
  window.Close();
  REQUIRE(closes == 2);
  REQUIRE(minimizes == 2);
  REQUIRE(native->window_commands == std::vector<WindowCommand>{WindowCommand::Minimize, WindowCommand::Close});
  REQUIRE_FALSE(window.IsOpen());
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.destroyed == 1);
}

TEST_CASE("Closing inside a minimize handler suppresses the stale native minimize") {
  OwnedWindowPlatform platform;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  auto window = UseApplication().OpenWindow([&] {
    const auto current = UseWindow();
    current.OnMinimizeRequest([&, current] {
      current.Close();
      REQUIRE_FALSE(current.IsOpen());
      platform.RunPlatformModuleTasks();
      REQUIRE(platform.destroyed == 0);
      return false;
    });
    return View{};
  });
  auto* native = platform.windows.front();
  native->Frame();
  native->window_commands.clear();

  SECTION("Public minimize request") { window.Minimize(); }
  SECTION("Native minimize request") { REQUIRE(native->HandleWindowRequest(WindowCommand::Minimize)); }

  REQUIRE(native->window_commands == std::vector<WindowCommand>{WindowCommand::Close});
  REQUIRE_FALSE(window.IsOpen());
  REQUIRE(platform.destroyed == 0);
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.destroyed == 1);
  REQUIRE(platform.application_quit_requests == 1);
}

TEST_CASE("Replacing a close handler during its callback preserves reentrancy protection") {
  OwnedWindowPlatform platform;
  State<int> revision;
  int replacements = 0;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  auto window = UseApplication().OpenWindow([&] {
    revision = UseState(0);
    const auto generation = revision.Get();
    const auto current = UseWindow();
    current.OnCloseRequest([&, current, generation] {
      if (generation == 0) {
        revision = 1;
        platform.windows.front()->Frame();
        current.Close();
        return true;
      }
      ++replacements;
      return false;
    }, generation);
    return View{};
  });
  auto* native = platform.windows.front();
  native->Frame();
  native->window_commands.clear();

  window.Close();
  REQUIRE(replacements == 0);
  REQUIRE(native->window_commands.empty());
  REQUIRE(window.IsOpen());
  window.Close();
  REQUIRE(replacements == 1);
  REQUIRE(native->window_commands == std::vector<WindowCommand>{WindowCommand::Close});
  REQUIRE_FALSE(window.IsOpen());
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.destroyed == 1);
}

TEST_CASE("Hosts without top-level creation keep externally owned attachments independent") {
  TestPlatform platform;
  TestPlatform attachment;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  auto app = UseApplication();
  REQUIRE_FALSE(app.SupportsMultipleWindows());
  REQUIRE_THROWS_AS(app.OpenWindow(EmptyOwnedWindow), std::runtime_error);
  { UiWindow window(runtime, attachment); }
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.application_quit_requests == 0);
}

TEST_CASE("WindowOptions validates maximum size, initial position, centering, and title") {
  OwnedWindowPlatform platform;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  const auto app = UseApplication();

  REQUIRE_THROWS_AS(app.OpenWindow(EmptyOwnedWindow, {.maximum_size = Size{0.0F, 600.0F}}), std::invalid_argument);
  REQUIRE_THROWS_AS(
      app.OpenWindow(EmptyOwnedWindow, {.maximum_size = Size{800.0F, std::numeric_limits<float>::infinity()}}),
      std::invalid_argument);
  REQUIRE_THROWS_AS(
      app.OpenWindow(EmptyOwnedWindow, {.minimum_size = Size{500.0F, 300.0F}, .maximum_size = Size{400.0F, 600.0F}}),
      std::invalid_argument);
  REQUIRE_THROWS_AS(
      app.OpenWindow(EmptyOwnedWindow, {.initial_position = Point{std::numeric_limits<float>::quiet_NaN(), 10.0F}}),
      std::invalid_argument);
  REQUIRE_THROWS_AS(
      app.OpenWindow(EmptyOwnedWindow, {.initial_position = Point{100.0F, 100.0F}, .center_on_open = true}),
      std::invalid_argument);
  REQUIRE_THROWS_AS(app.OpenWindow(EmptyOwnedWindow, {.title = std::string("bad\0title", 9)}), std::invalid_argument);
  REQUIRE_THROWS_AS(app.OpenWindow(EmptyOwnedWindow, {.title = "\xFF\xFE"}), std::invalid_argument);
  REQUIRE(platform.creations == 0);

  const auto centered = app.OpenWindow(EmptyOwnedWindow, {
      .title = "Centered",
      .initial_size = {640.0F, 480.0F},
      .minimum_size = Size{320.0F, 240.0F},
      .maximum_size = Size{1024.0F, 768.0F},
      .center_on_open = true,
  });
  const auto positioned = app.OpenWindow(EmptyOwnedWindow, {
      .title = "Positioned",
      .initial_size = {640.0F, 480.0F},
      .initial_position = Point{120.0F, 80.0F},
  });
  REQUIRE(centered.IsOpen());
  REQUIRE(positioned.IsOpen());
  REQUIRE(platform.creations == 2);

  REQUIRE((detail::ResolveInitialWindowSize(WindowOptions{
               .initial_size = {1200.0F, 900.0F},
               .minimum_size = Size{320.0F, 240.0F},
               .maximum_size = Size{800.0F, 600.0F},
           }) == Size{800.0F, 600.0F}));
  REQUIRE((detail::ResolveInitialWindowSize(WindowOptions{
               .initial_size = {200.0F, 150.0F},
               .minimum_size = Size{320.0F, 240.0F},
               .maximum_size = Size{800.0F, 600.0F},
           }) == Size{320.0F, 240.0F}));
  REQUIRE((detail::ResolveInitialWindowSize(WindowOptions{
               .initial_size = {500.0F, 400.0F},
               .minimum_size = Size{320.0F, 240.0F},
               .maximum_size = Size{800.0F, 600.0F},
           }) == Size{500.0F, 400.0F}));
}

TEST_CASE("Window runtime properties and geometry control are reactive and validated") {
  OwnedWindowPlatform platform;
  platform.window_support.resize_control = true;
  platform.window_support.position_control = true;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  const auto app = UseApplication();

  int builds = 0;
  std::string observed_title;
  Size observed_size{};
  bool observed_maximized = false;
  bool observed_minimized = false;
  std::optional<Point> observed_position;
  std::optional<DisplayInfo> observed_display;

  const auto window = app.OpenWindow([&] {
    ++builds;
    const auto current = UseWindow();
    observed_title = current.Title();
    observed_size = current.ClientSize();
    observed_maximized = current.IsMaximized();
    observed_minimized = current.IsMinimized();
    observed_position = current.Position();
    observed_display = current.CurrentDisplay();
    return Spacer();
  }, {.title = "Initial Title", .initial_size = {640.0F, 480.0F}});

  auto* host = platform.windows.front();
  host->Frame();
  REQUIRE(builds == 1);
  REQUIRE(observed_title == "Initial Title");
  REQUIRE((observed_size == Size{640.0F, 480.0F}));
  REQUIRE_FALSE(observed_maximized);
  REQUIRE_FALSE(observed_minimized);
  REQUIRE_FALSE(observed_position.has_value());
  REQUIRE_FALSE(observed_display.has_value());

  REQUIRE(window.SetTitle("Updated Title"));
  host->Frame();
  REQUIRE(builds == 2);
  REQUIRE(observed_title == "Updated Title");
  REQUIRE(host->title_requests == std::vector<std::string>{"Updated Title"});
  REQUIRE_THROWS_AS(window.SetTitle(std::string("a\0b", 3)), std::invalid_argument);
  REQUIRE_THROWS_AS(window.SetTitle("\xC3\x28"), std::invalid_argument);

  host->allow_title_change = false;
  REQUIRE_FALSE(window.SetTitle("Rejected Title"));
  REQUIRE(window.Title() == "Updated Title");

  REQUIRE(window.SetClientSize({900.0F, 620.0F}));
  host->Frame();
  REQUIRE(builds == 3);
  REQUIRE((observed_size == Size{900.0F, 620.0F}));
  REQUIRE_THROWS_AS(window.SetClientSize({0.0F, 100.0F}), std::invalid_argument);
  REQUIRE_THROWS_AS(window.SetClientSize({100.0F, std::numeric_limits<float>::quiet_NaN()}), std::invalid_argument);

  REQUIRE(window.SetMinimumSize(Size{400.0F, 300.0F}));
  REQUIRE(window.SetMaximumSize(Size{300.0F, 200.0F}));
  REQUIRE(window.SetMinimumSize(std::nullopt));
  REQUIRE(window.SetMaximumSize(std::nullopt));
  REQUIRE(window.SetResizable(false));
  REQUIRE(window.SetResizable(true));
  REQUIRE_THROWS_AS(window.SetMinimumSize(Size{-1.0F, 100.0F}), std::invalid_argument);
  REQUIRE_THROWS_AS(window.SetMaximumSize(Size{100.0F, 0.0F}), std::invalid_argument);
  REQUIRE(host->minimum_size_requests.size() == 2);
  REQUIRE(host->maximum_size_requests.size() == 2);
  REQUIRE(host->resizable_requests == std::vector<bool>{false, true});

  host->allow_resize_control = false;
  REQUIRE_FALSE(window.SetClientSize({700.0F, 500.0F}));
  REQUIRE_FALSE(window.SetMinimumSize(Size{300.0F, 200.0F}));
  REQUIRE_FALSE(window.SetMaximumSize(Size{900.0F, 700.0F}));
  REQUIRE_FALSE(window.SetResizable(false));
  REQUIRE((window.ClientSize() == Size{900.0F, 620.0F}));
  host->allow_resize_control = true;

  REQUIRE(window.SetPosition({120.0F, 80.0F}));
  host->Frame();
  REQUIRE(builds == 4);
  REQUIRE(observed_position == Point{120.0F, 80.0F});
  REQUIRE_THROWS_AS(window.SetPosition({std::numeric_limits<float>::infinity(), 0.0F}), std::invalid_argument);
  REQUIRE(window.Center());
  REQUIRE(host->center_requests == 1);

  host->allow_position_control = false;
  REQUIRE_FALSE(window.SetPosition({20.0F, 30.0F}));
  REQUIRE_FALSE(window.Center());
  REQUIRE(window.Position() == Point{120.0F, 80.0F});
  host->allow_position_control = true;

  host->UpdateWindowMaximized(true);
  host->Frame();
  REQUIRE(builds == 5);
  REQUIRE(observed_maximized);
  REQUIRE_FALSE(window.SetClientSize({500.0F, 400.0F}));
  REQUIRE_FALSE(window.SetPosition({10.0F, 20.0F}));
  REQUIRE_FALSE(window.Center());

  host->UpdateWindowMaximized(false);
  host->UpdateFullscreen(true);
  host->Frame();
  REQUIRE_FALSE(window.SetClientSize({500.0F, 400.0F}));
  REQUIRE_FALSE(window.SetPosition({10.0F, 20.0F}));
  REQUIRE_FALSE(window.Center());

  host->UpdateFullscreen(false);
  host->UpdateWindowMinimized(true);
  host->Frame();
  REQUIRE(observed_minimized);

  window.Close();
  REQUIRE_FALSE(window.IsOpen());
  REQUIRE_FALSE(window.SetTitle("After Close"));
  REQUIRE_FALSE(window.SetClientSize({400.0F, 300.0F}));
  REQUIRE_FALSE(window.SetMinimumSize(Size{200.0F, 200.0F}));
  REQUIRE_FALSE(window.SetMaximumSize(Size{800.0F, 600.0F}));
  REQUIRE_FALSE(window.SetResizable(false));
  REQUIRE_FALSE(window.SetPosition({0.0F, 0.0F}));
  REQUIRE_FALSE(window.Center());
  REQUIRE_FALSE(window.IsMaximized());
  REQUIRE_FALSE(window.IsMinimized());
  REQUIRE_FALSE(window.Position().has_value());
  REQUIRE_FALSE(window.CurrentDisplay().has_value());
}

TEST_CASE("SetResizable reconciles custom window chrome maximize control") {
  OwnedWindowPlatform platform;
  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  const auto window = UseApplication().OpenWindow(
      WindowCommandsApp,
      {
          .chrome_mode = WindowChromeMode::Custom,
          .caption_labels = {"Minimize", "ToggleMaximize", "Close"},
      });
  auto* host = platform.windows.front();
  host->SetWindowMetrics({
      .viewport = {300.0F, 100.0F},
      .title_bar = WindowTitleBarMetrics{.height = 32.0F, .right_inset = 138.0F},
  });

  const auto maximize_enabled = [&] {
    const FrameCommit& commit = host->BuildFrame();
    REQUIRE(commit.semantic_frame != nullptr);
    const SemanticNode* node = FindSemanticNode(*commit.semantic_frame, "ToggleMaximize");
    REQUIRE(node != nullptr);
    return node->enabled;
  };
  REQUIRE(maximize_enabled());

  host->allow_resize_control = false;
  REQUIRE_FALSE(window.SetResizable(false));
  REQUIRE(maximize_enabled());

  host->allow_resize_control = true;
  REQUIRE(window.SetResizable(false));
  REQUIRE_FALSE(maximize_enabled());

  REQUIRE(window.SetResizable(true));
  REQUIRE(maximize_enabled());
}

TEST_CASE("Multiple windows maintain isolated title, geometry, and display state") {
  OwnedWindowPlatform platform;
  const DisplayInfo primary{
      .id = "display-0",
      .name = "Primary Monitor",
      .bounds = {0.0F, 0.0F, 1920.0F, 1080.0F},
      .work_area = {0.0F, 0.0F, 1920.0F, 1040.0F},
      .scale_factor = 2.0F,
      .is_primary = true,
  };
  const DisplayInfo secondary{
      .id = "display-1",
      .name = "Secondary Monitor",
      .bounds = {1920.0F, 0.0F, 1920.0F, 1080.0F},
      .work_area = {1920.0F, 0.0F, 1920.0F, 1080.0F},
      .scale_factor = 1.0F,
      .is_primary = false,
  };
  platform.displays = {primary, secondary};

  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  const auto app = UseApplication();

  const auto first = app.OpenWindow(EmptyOwnedWindow, {.title = "First", .initial_size = {400.0F, 300.0F}});
  const auto second = app.OpenWindow(EmptyOwnedWindow, {.title = "Second", .initial_size = {800.0F, 600.0F}});
  auto* first_host = platform.windows[0];
  auto* second_host = platform.windows[1];
  first_host->UpdateWindowDisplay(primary);
  second_host->UpdateWindowDisplay(secondary);

  REQUIRE(first.SetTitle("First Updated"));
  REQUIRE(first.SetClientSize({500.0F, 350.0F}));
  REQUIRE(first.SetPosition({40.0F, 50.0F}));
  REQUIRE(second.SetPosition({2000.0F, 100.0F}));

  REQUIRE(first.Title() == "First Updated");
  REQUIRE(second.Title() == "Second");
  REQUIRE((first.ClientSize() == Size{500.0F, 350.0F}));
  REQUIRE((second.ClientSize() == Size{800.0F, 600.0F}));
  REQUIRE(first.Position() == Point{40.0F, 50.0F});
  REQUIRE(second.Position() == Point{2000.0F, 100.0F});
  REQUIRE(first.CurrentDisplay() == primary);
  REQUIRE(second.CurrentDisplay() == secondary);
}

TEST_CASE("Application displays and window current display notify observers reactively") {
  OwnedWindowPlatform platform;
  const DisplayInfo primary{
      .id = "display-0",
      .name = "Primary Monitor",
      .bounds = {0.0F, 0.0F, 1920.0F, 1080.0F},
      .work_area = {0.0F, 0.0F, 1920.0F, 1040.0F},
      .scale_factor = 2.0F,
      .is_primary = true,
  };
  const DisplayInfo secondary{
      .id = "display-1",
      .name = "Secondary Monitor",
      .bounds = {1920.0F, 0.0F, 1920.0F, 1080.0F},
      .work_area = {1920.0F, 0.0F, 1920.0F, 1080.0F},
      .scale_factor = 1.0F,
      .is_primary = false,
  };
  platform.displays = {primary};

  Application application(EmptyOwnedWindow, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);
  const auto app = UseApplication();

  int builds = 0;
  std::vector<DisplayInfo> observed_displays;
  std::optional<DisplayInfo> observed_current;
  const auto window = app.OpenWindow([&] {
    ++builds;
    observed_displays = UseApplication().Displays();
    observed_current = UseWindow().CurrentDisplay();
    return Spacer();
  });

  auto* host = platform.windows.front();
  host->Frame();
  REQUIRE(builds == 1);
  REQUIRE(observed_displays == std::vector<DisplayInfo>{primary});
  REQUIRE_FALSE(observed_current.has_value());

  platform.UpdateDisplays({primary, secondary});
  host->Frame();
  REQUIRE(builds == 2);
  REQUIRE(observed_displays == std::vector<DisplayInfo>{primary, secondary});

  host->UpdateWindowDisplay(secondary);
  host->Frame();
  REQUIRE(builds == 3);
  REQUIRE(observed_current == secondary);
}

} // namespace huxerui::test
