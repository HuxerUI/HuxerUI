#include "runtime_test_support.h"

#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace huxerui::test {
namespace {

std::optional<DialogHandle> saved_dialogs;
State<bool> first_focus_enabled;
std::vector<std::string> focus_changes;
std::vector<Key> received_keys;
int first_keyboard_clicks = 0;
int third_keyboard_clicks = 0;
int custom_keyboard_clicks = 0;
std::vector<std::string> key_route;
bool consume_root_key = false;
bool consume_focused_intercept = false;
bool consume_focused_key_down = false;
bool consume_focused_key_up = false;
int routed_keyboard_clicks = 0;
int disabled_clicks = 0;
int background_dialog_clicks = 0;
int first_dialog_clicks = 0;
int second_dialog_clicks = 0;

View FocusTestTheme(View content) {
  ThemeSpec spec = huxerui::HuxerLightThemeSpec();
  spec.motion.reduced_motion = true;
  spec.interactions.focus_ring = FocusRing{Color::Rgb(40, 180, 90), 3.0F, 4.0F};
  spec.interactions.disabled_opacity = 0.3F;
  return Theme {ThemeDefinition{spec}, std::move(content)};
}

View HuxerSliderFocusApp() {
  return FocusTestTheme(Slider(0.5F));
}

View FocusContent() {
  HUXERUI_SCOPE({
    first_focus_enabled = UseState(true);
    return Column {
      Button("first")
          .With(Enabled{first_focus_enabled})
          .OnClick([] { ++first_keyboard_clicks; })
          .On<ViewEvents::FocusChanged>([](bool focused) {
            focus_changes.push_back(focused ? "first:on" : "first:off");
          }),
      Button("disabled").With(Enabled{false}).OnClick([] { ++disabled_clicks; }),
      Button("third").OnClick([] { ++third_keyboard_clicks; }).On<ViewEvents::FocusChanged>([](bool focused) {
        focus_changes.push_back(focused ? "third:on" : "third:off");
      }),
      Text("custom focus")
          .With(Focusable{})
          .OnClick([] { ++custom_keyboard_clicks; })
          .On<ViewEvents::KeyDown>([](const KeyEvent& event) {
            received_keys.push_back(event.key);
            return false;
          }),
    };
  });
}

View FocusApp() {
  return FocusTestTheme(FocusContent());
}

View KeyRoutingApp() {
  return Column {
    Text("focused")
        .With(Focusable{})
        .OnClick([] { ++routed_keyboard_clicks; })
        .On<ViewEvents::KeyIntercept>([](const KeyEvent&) {
          key_route.push_back("focused-intercept");
          return consume_focused_intercept;
        })
        .On<ViewEvents::KeyDown>([](const KeyEvent&) {
          key_route.push_back("down");
          return consume_focused_key_down;
        })
        .On<ViewEvents::KeyUp>([](const KeyEvent&) {
          key_route.push_back("up");
          return consume_focused_key_up;
        }),
  }.On<ViewEvents::KeyIntercept>([](const KeyEvent&) {
    key_route.push_back("root-intercept");
    return consume_root_key;
  });
}

View FocusOnlyApp() {
  return FocusTestTheme(Text("focus only").With(Focusable{}));
}

View InvalidFocusRingApp() {
  ThemeSpec spec = HuxerLightThemeSpec();
  spec.interactions.focus_ring.width = -1.0F;
  return Theme {ThemeDefinition{spec}, Text("invalid focus ring").With(Focusable{})};
}

View FocusDialogApp() {
  HUXERUI_SCOPE({
    saved_dialogs = UseDialog();
    return Button("background focus").OnClick([] { ++background_dialog_clicks; });
  });
}

} // namespace

TEST_CASE("TestHuxerSliderRetainsThemeFocusRing") {
  TestPlatform platform;
  UiWindow runtime{HuxerSliderFocusApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 64.0F}});
  runtime.BuildFrame();
  runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::Tab});
  const FlattenedScene& focused = runtime.BuildFrame();

  const bool drew_focus_ring = std::ranges::any_of(focused.Commands(), [](const PaintCommand& command) {
    const auto* border = std::get_if<DrawBorderCommand>(&command);
    return border != nullptr && border->color == Color::Rgb(40, 180, 90) && border->style.width == 3.0F;
  });
  REQUIRE(drew_focus_ring);
}

TEST_CASE("TestFocusTraversalKeyboardAndThemeVisuals") {
  focus_changes.clear();
  received_keys.clear();
  first_keyboard_clicks = 0;
  third_keyboard_clicks = 0;
  custom_keyboard_clicks = 0;
  disabled_clicks = 0;

  TestPlatform platform;
  UiWindow runtime{FocusApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 180.0F}});
  runtime.BuildFrame();

  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Tab,
  });
  const FlattenedScene& first_focused = runtime.BuildFrame();
  REQUIRE(focus_changes.size() == 1);
  REQUIRE(focus_changes.back() == "first:on");
  const DrawBorderCommand* first_border = FindBorderWithColor(first_focused, Color::Rgb(40, 180, 90));
  REQUIRE(first_border != nullptr);
  REQUIRE(first_border->style.width == 3.0F);
  const detail::MountedNode* focused_first_node = FindMountedText(*runtime.RootNode(), "first");
  REQUIRE(focused_first_node != nullptr);
  const Rect focused_bounds = focused_first_node->PresentationBounds();
  const float focus_ring_outset = 7.0F;
  const Rect expected_focus_ring{
      focused_bounds.x - focus_ring_outset,
      focused_bounds.y - focus_ring_outset,
      focused_bounds.width + focus_ring_outset * 2.0F,
      focused_bounds.height + focus_ring_outset * 2.0F,
  };
  REQUIRE(first_border->rect == expected_focus_ring);
  REQUIRE(first_border->corner_radii == focused_first_node->properties.corner_radii.top_left + focus_ring_outset);

  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Enter,
  });
  REQUIRE(first_keyboard_clicks == 1);
  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Up,
      .key = Key::Enter,
  });

  first_focus_enabled = false;
  const FlattenedScene& disabled_first = runtime.BuildFrame();
  REQUIRE(focus_changes.back() == "first:off");
  const DrawTextCommand* first_text = FindText(disabled_first, "first");
  REQUIRE(first_text != nullptr);
  REQUIRE(std::abs(first_text->style.foreground.alpha - 0.3F) < 0.001F);
  const detail::MountedNode* first_node = FindMountedText(*runtime.RootNode(), "first");
  REQUIRE(first_node != nullptr);
  REQUIRE(first_node->render_node.opacity == 1.0F);

  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Tab,
  });
  runtime.BuildFrame();
  REQUIRE(focus_changes.back() == "third:on");

  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Space,
  });
  REQUIRE(third_keyboard_clicks == 0);
  const FlattenedScene& space_down = runtime.BuildFrame();
  const ThemeSpec light_theme = huxerui::HuxerLightThemeSpec();
  const Color* keyboard_press = LayerFillColor(light_theme.interactions.indication.press);
  REQUIRE(keyboard_press != nullptr);
  REQUIRE(FindRectWithColor(space_down, *keyboard_press) != nullptr);

  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Up,
      .key = Key::Space,
  });
  REQUIRE(third_keyboard_clicks == 1);

  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Tab,
  });
  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::ArrowRight,
  });
  REQUIRE(received_keys.size() == 1);
  REQUIRE(received_keys.front() == Key::ArrowRight);
  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Enter,
  });
  REQUIRE(custom_keyboard_clicks == 1);

  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Tab,
      .modifiers = {
          .shift = true,
      },
  });
  runtime.BuildFrame();
  REQUIRE(focus_changes.back() == "third:on");
}

TEST_CASE("TestKeyRoutingConsumptionAndActivation") {
  key_route.clear();
  consume_root_key = false;
  consume_focused_intercept = false;
  consume_focused_key_down = false;
  consume_focused_key_up = false;
  routed_keyboard_clicks = 0;

  TestPlatform platform;
  UiWindow runtime{KeyRoutingApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 80.0F}});
  runtime.BuildFrame();
  const auto send_key = [&runtime](KeyEventType type, Key key) {
    return runtime.HandleKeyEvent({.type = type, .key = key});
  };

  REQUIRE(send_key(KeyEventType::Down, Key::Tab));
  REQUIRE((key_route == std::vector<std::string>{"root-intercept"}));

  key_route.clear();
  REQUIRE_FALSE(send_key(KeyEventType::Down, Key::Unknown));
  REQUIRE((key_route == std::vector<std::string>{"root-intercept", "focused-intercept", "down"}));
  REQUIRE(runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::Tab, .repeat = true}));

  key_route.clear();
  consume_root_key = true;
  REQUIRE(send_key(KeyEventType::Down, Key::B));
  REQUIRE((key_route == std::vector<std::string>{"root-intercept"}));

  key_route.clear();
  consume_root_key = false;
  consume_focused_intercept = true;
  REQUIRE(send_key(KeyEventType::Down, Key::C));
  REQUIRE((key_route == std::vector<std::string>{"root-intercept", "focused-intercept"}));

  key_route.clear();
  consume_focused_intercept = false;
  consume_focused_key_down = true;
  REQUIRE(send_key(KeyEventType::Down, Key::Enter));
  REQUIRE(routed_keyboard_clicks == 0);

  consume_focused_key_down = false;
  REQUIRE(send_key(KeyEventType::Down, Key::Enter));
  REQUIRE(routed_keyboard_clicks == 1);
  REQUIRE(runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::Enter, .repeat = true}));
  REQUIRE(send_key(KeyEventType::Up, Key::Enter));
  REQUIRE(routed_keyboard_clicks == 1);

  REQUIRE(send_key(KeyEventType::Down, Key::Space));
  REQUIRE(runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::Space, .repeat = true}));
  consume_focused_key_up = true;
  REQUIRE(send_key(KeyEventType::Up, Key::Space));
  REQUIRE(routed_keyboard_clicks == 1);
}

TEST_CASE("TestPointerFocusDoesNotPaintFocusRing") {
  focus_changes.clear();

  TestPlatform platform;
  UiWindow runtime{FocusApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 180.0F}});
  const FlattenedScene& initial = runtime.BuildFrame();
  const DrawTextCommand* first = FindText(initial, "first");
  REQUIRE(first != nullptr);
  const Point pointer{
      first->rect.x + first->rect.width * 0.5F,
      first->rect.y + first->rect.height * 0.5F,
  };

  runtime.HandlePointerEvent(PointerEvent{
      PointerEventType::Down,
      104,
      pointer,
  });
  const FlattenedScene& pointer_focused = runtime.BuildFrame();
  REQUIRE(focus_changes.size() == 1);
  REQUIRE(focus_changes.back() == "first:on");
  REQUIRE(FindBorderWithColor(pointer_focused, Color::Rgb(40, 180, 90)) == nullptr);

  runtime.HandlePointerEvent(PointerEvent{
      PointerEventType::Up,
      104,
      pointer,
  });
  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::ControlLeft,
      .modifiers = {
          .control = true,
      },
  });
  const FlattenedScene& modifier_only = runtime.BuildFrame();
  REQUIRE(FindBorderWithColor(modifier_only, Color::Rgb(40, 180, 90)) == nullptr);

  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Unknown,
  });
  const FlattenedScene& unknown_key = runtime.BuildFrame();
  REQUIRE(FindBorderWithColor(unknown_key, Color::Rgb(40, 180, 90)) != nullptr);

  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Tab,
  });
  const FlattenedScene& keyboard_focused = runtime.BuildFrame();
  REQUIRE(focus_changes.back() == "third:on");
  REQUIRE(FindBorderWithColor(keyboard_focused, Color::Rgb(40, 180, 90)) != nullptr);
}

TEST_CASE("TestFocusableViewWithoutClickPaintsFocusRing") {
  TestPlatform platform;
  UiWindow runtime{FocusOnlyApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 180.0F}});
  runtime.BuildFrame();

  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Tab,
  });
  const FlattenedScene& focused = runtime.BuildFrame();
  REQUIRE(FindBorderWithColor(focused, Color::Rgb(40, 180, 90)) != nullptr);
}

TEST_CASE("TestVisualFillIndicationAndFocusRingValidateDuringViewResolution") {
  const auto rejects = [](RootFactory factory) {
    TestPlatform platform;
    UiWindow runtime{factory, platform};
    runtime.SetWindowMetrics({.viewport = {160.0F, 80.0F}});
    REQUIRE_THROWS_AS(runtime.BuildFrame(), std::invalid_argument);
  };

  rejects(+[] { return Spacer().With(Background{LinearGradient{.stops = {{0.0F, Color::Black()}}}}); });
  rejects(+[] {
    return Spacer().With(Background{LinearGradient{
        .stops = {{0.0F, Color::Black()}, {1.0F, Color::White()}},
        .transform = {0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F},
    }});
  });
  rejects(+[] { return Spacer().With(Background{ImageFill{.source = ImageAsset{}}}); });
  rejects(+[]() -> View {
    return Button("invalid indication").With(Indication{.geometry = {.layer_size = Size{-1.0F, 20.0F}}});
  });
  rejects(+[]() -> View {
    return Button("invalid ripple")
        .With(Indication{
            .ripple = RippleEffect{
                .color = {0.0F, 0.0F, 0.0F, std::numeric_limits<float>::quiet_NaN()},
            },
        });
  });

  TestPlatform platform;
  UiWindow runtime{InvalidFocusRingApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 80.0F}});
  REQUIRE_THROWS_AS(runtime.BuildFrame(), std::invalid_argument);
}

TEST_CASE("TestModalDialogTrapsAndRestoresFocusTraversal") {
  saved_dialogs.reset();
  background_dialog_clicks = 0;
  first_dialog_clicks = 0;
  second_dialog_clicks = 0;

  TestPlatform platform;
  UiWindow runtime{FocusDialogApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  runtime.BuildFrame();

  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Tab,
  });
  runtime.BuildFrame();

  const LayerId dialog = saved_dialogs->Show(
      [] {
        return Column {
          Button("first dialog focus").OnClick([] { ++first_dialog_clicks; }),
          Button("second dialog focus").OnClick([] { ++second_dialog_clicks; }),
        };
      },
      huxerui::DialogOptions{.dismiss_on_outside_press = false}
  );
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);

  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Enter,
  });
  REQUIRE(first_dialog_clicks == 1);
  REQUIRE(background_dialog_clicks == 0);

  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Tab,
  });
  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Enter,
  });
  REQUIRE(second_dialog_clicks == 1);
  REQUIRE(background_dialog_clicks == 0);

  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Tab,
  });
  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Enter,
  });
  REQUIRE(first_dialog_clicks == 2);

  REQUIRE(saved_dialogs->Dismiss(dialog));
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  runtime.HandleKeyEvent(KeyEvent{
      .type = KeyEventType::Down,
      .key = Key::Enter,
  });
  REQUIRE(background_dialog_clicks == 1);
}

namespace {

std::array<std::optional<ViewHandle>, 3> programmatic_focus;
State<bool> programmatic_first_enabled;
State<bool> programmatic_first_visible;
State<bool> programmatic_first_is_text;
State<bool> programmatic_reverse;
std::vector<std::pair<std::string, bool>> programmatic_focus_events;
std::vector<bool> programmatic_redirect_results;
bool programmatic_redirect = false;

View ProgrammaticFocusApp() {
  programmatic_first_enabled = UseState(true);
  programmatic_first_visible = UseState(true);
  programmatic_first_is_text = UseState(false);
  const auto first = UseViewHandle();
  const auto second = UseViewHandle();
  const auto plain = UseViewHandle();
  programmatic_focus = {first, second, plain};
  View first_control = programmatic_first_is_text
      ? View(Text("request first").With(Focusable{})) : View(Button("request first"));
  first_control = std::move(first_control)
      .With(Enabled{programmatic_first_enabled}, first)
      .On<ViewEvents::FocusChanged>([](bool focused) {
        programmatic_focus_events.emplace_back("first", focused);
        if (programmatic_redirect) programmatic_redirect_results.push_back(programmatic_focus[1]->RequestFocus());
      });
  return Column {
    programmatic_first_visible ? std::move(first_control) : View(Spacer()),
    Button("request second").With(second).On<ViewEvents::FocusChanged>([](bool focused) {
      programmatic_focus_events.emplace_back("second", focused);
    }),
    Text("not focusable").With(plain),
  };
}

View KeyedProgrammaticFocusApp() {
  programmatic_reverse = UseState(false);
  std::vector<View> rows;
  const auto order = programmatic_reverse ? std::array{1, 0} : std::array{0, 1};
  for (const int id : order) {
    rows.push_back(Scope([id] {
      const auto requester = UseViewHandle();
      programmatic_focus[id] = requester;
      return Button(id == 0 ? "keyed first" : "keyed second").With(requester);
    }).Key(id));
  }
  return Column(std::move(rows));
}

bool ProgrammaticNodeFocused(UiWindow& runtime, std::string_view label) {
  const auto frame = runtime.BuildCommit().semantic_frame;
  const auto found = std::ranges::find(frame->nodes, label, &SemanticNode::label);
  return found != frame->nodes.end() && found->focused;
}

} // namespace

TEST_CASE("PreventFocusChange leaves keyboard navigation, activation and explicit focus requests intact") {
  static std::optional<ViewHandle> action;
  static int clicks;
  clicks = 0;
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    action = UseViewHandle();
    return Row {
      Stack {
        Button("First").With(huxerui::Frame{100, 50}),
        Spacer().With(huxerui::Frame{100, 50}, PreventFocusChange{}),
      },
      Button("Action").With(huxerui::Frame{100, 50}, *action, PreventFocusChange{}).OnClick([] { ++clicks; }),
    };
  }, platform};
  runtime.SetWindowMetrics({.viewport = {200, 50}});
  runtime.BuildFrame();

  ClickAt(runtime, {150, 25});
  REQUIRE(clicks == 1);
  REQUIRE_FALSE(ProgrammaticNodeFocused(runtime, "Action"));
  REQUIRE(runtime.HandleKeyEvent({KeyEventType::Down, Key::Tab}));
  REQUIRE(ProgrammaticNodeFocused(runtime, "First"));
  REQUIRE(runtime.HandleKeyEvent({KeyEventType::Down, Key::Tab}));
  REQUIRE(ProgrammaticNodeFocused(runtime, "Action"));
  REQUIRE(runtime.HandleKeyEvent({KeyEventType::Down, Key::Enter}));
  REQUIRE(runtime.HandleKeyEvent({KeyEventType::Up, Key::Enter}));
  REQUIRE(clicks == 2);
  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Tab, .modifiers = {.shift = true}}));
  REQUIRE(ProgrammaticNodeFocused(runtime, "First"));
  REQUIRE(action->RequestFocus());
  REQUIRE(ProgrammaticNodeFocused(runtime, "Action"));
  ClickAt(runtime, {50, 25});
  REQUIRE(ProgrammaticNodeFocused(runtime, "First"));
}

TEST_CASE("PreventFocusChange uses the nearest declaration and the last modifier on the same node") {
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    return Row {
      Button("First").With(huxerui::Frame{80, 50}),
      Row {
        Button("Normal").With(huxerui::Frame{80, 50}),
        Button("Protected").With(huxerui::Frame{80, 50}, PreventFocusChange(false), PreventFocusChange{}),
        Text("Clear").OnClick([] {}).With(huxerui::Frame{80, 50}, Focusable(false)),
      }.With(PreventFocusChange(false)),
      Text("Keep").OnClick([] {}).With(huxerui::Frame{80, 50}, Focusable(false)),
    }.With(PreventFocusChange{});
  }, platform};
  runtime.SetWindowMetrics({.viewport = {400, 50}});
  runtime.BuildFrame();
  ClickAt(runtime, {120, 25});
  REQUIRE(ProgrammaticNodeFocused(runtime, "Normal"));
  ClickAt(runtime, {40, 25});
  REQUIRE(ProgrammaticNodeFocused(runtime, "Normal"));
  ClickAt(runtime, {200, 25});
  REQUIRE(ProgrammaticNodeFocused(runtime, "Normal"));

  // Both hits have no focus target, but releasing just inside the protected sibling must not clear focus.
  runtime.HandlePointerEvent({PointerEventType::Down, 1, {319, 25}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 1, {321, 25}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 1, {321, 25}, PointerDeviceKind::Touch});
  REQUIRE(ProgrammaticNodeFocused(runtime, "Normal"));
  ClickAt(runtime, {280, 25});
  REQUIRE_FALSE(ProgrammaticNodeFocused(runtime, "Normal"));
}

TEST_CASE("PreventFocusChange protects either end of a deferred touch focus change") {
  static State<bool> prevent;
  static int clicks;
  clicks = 0;
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    prevent = UseState(false);
    return Row {
      Button("First").With(huxerui::Frame{100, 50}),
      Button("Second").OnClick([] { ++clicks; }).With(huxerui::Frame{100, 50}, PreventFocusChange(prevent)),
    };
  }, platform};
  runtime.SetWindowMetrics({.viewport = {200, 50}});
  runtime.BuildFrame();
  ClickAt(runtime, {50, 25});
  REQUIRE(ProgrammaticNodeFocused(runtime, "First"));
  const auto touch = [&](PointerEventType type, Point point) {
    runtime.HandlePointerEvent({type, 1, point, PointerDeviceKind::Touch});
  };
  for (bool next : {true, false}) {
    touch(PointerEventType::Down, {150, 25});
    prevent = next;
    runtime.BuildFrame();
    touch(PointerEventType::Up, {150, 25});
    REQUIRE(ProgrammaticNodeFocused(runtime, "First"));
  }
  REQUIRE(clicks == 2);
  touch(PointerEventType::Down, {150, 25});
  touch(PointerEventType::Up, {150, 25});
  REQUIRE(ProgrammaticNodeFocused(runtime, "Second"));
}

TEST_CASE("Focus requests preserve existing focus on rejection and notify only actual changes") {
  programmatic_focus_events.clear();
  programmatic_redirect = false;
  TestPlatform platform;
  UiWindow runtime{ProgrammaticFocusApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  runtime.BuildFrame();
  const auto first = *programmatic_focus[0];
  REQUIRE(first.RequestFocus());
  REQUIRE(first.RequestFocus());
  REQUIRE(programmatic_focus_events == std::vector<std::pair<std::string, bool>>{{"first", true}});
  REQUIRE_FALSE(programmatic_focus[2]->RequestFocus());
  REQUIRE(ProgrammaticNodeFocused(runtime, "request first"));
  REQUIRE(programmatic_focus[1]->RequestFocus());
  programmatic_first_enabled = false;
  runtime.BuildFrame();
  REQUIRE_FALSE(first.RequestFocus());
  REQUIRE(ProgrammaticNodeFocused(runtime, "request second"));

  programmatic_first_visible = false;
  runtime.BuildFrame();
  REQUIRE_FALSE(first.RequestFocus());
  programmatic_first_enabled = true;
  programmatic_first_visible = true;
  runtime.BuildFrame();
  REQUIRE(ProgrammaticNodeFocused(runtime, "request second"));
  REQUIRE(first == *programmatic_focus[0]);
  REQUIRE(first.RequestFocus());
  programmatic_first_is_text = true;
  runtime.BuildFrame();
  REQUIRE(first.RequestFocus());
  REQUIRE(ProgrammaticNodeFocused(runtime, "request first"));
}

TEST_CASE("Keyed movement preserves requester identity and its logical target") {
  TestPlatform platform;
  UiWindow runtime{KeyedProgrammaticFocusApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  runtime.BuildFrame();
  const auto first = *programmatic_focus[0];
  const auto second = *programmatic_focus[1];
  REQUIRE(first.RequestFocus());
  programmatic_reverse = true;
  runtime.BuildFrame();
  REQUIRE(first == *programmatic_focus[0]);
  REQUIRE(second == *programmatic_focus[1]);
  REQUIRE(ProgrammaticNodeFocused(runtime, "keyed first"));
  REQUIRE(second.RequestFocus());
  REQUIRE(ProgrammaticNodeFocused(runtime, "keyed second"));
}

TEST_CASE("Programmatic focus without indication preserves text input and modal navigation") {
  const bool explicit_target = GENERATE(false, true);
  static std::optional<ViewHandle> editor;
  static std::optional<ViewHandle> opener;
  static std::optional<ViewHandle> dialog_target;
  static std::optional<DialogHandle> dialogs;
  static State<TextEditingValue> editor_value;

  TestPlatform platform;
  UiWindow runtime{[] {
    return FocusTestTheme(Scope([] {
      editor = UseViewHandle();
      opener = UseViewHandle();
      dialog_target = UseViewHandle();
      dialogs = UseDialog();
      auto editing = UseState(TextEditingValue{});
      editor_value = editing;
      return Column {
        TextField(editing).OnChanged([editing](const TextEditingValue& value) mutable { editing = value; }).With(*editor),
        Button("dialog opener").With(*opener),
      };
    }));
  }, platform};
  runtime.SetWindowMetrics({.viewport = {480.0F, 480.0F}});
  runtime.BuildFrame();
  const auto shows_focus = [&] {
    return FindBorderWithColor(runtime.BuildFrame(), Color::Rgb(40, 180, 90)) != nullptr;
  };

  REQUIRE(opener->RequestFocus(true));
  REQUIRE(shows_focus());
  REQUIRE(opener->RequestFocus());
  REQUIRE_FALSE(shows_focus());

  REQUIRE(editor->RequestFocus(true));
  TextInputCommand preedit;
  preedit.kind = TextInputCommandKind::UpdateComposition;
  preedit.text = "pending";
  REQUIRE(runtime.HandleTextInputCommands({1, {preedit}}).result_code == TextInputResultCode::Ok);
  REQUIRE(editor_value->composition.has_value());
  REQUIRE(opener->RequestFocus(false));
  REQUIRE(editor_value->text == "pending");
  REQUIRE_FALSE(editor_value->composition.has_value());

  const auto dialog = dialogs->Show([target = *dialog_target] {
    return Column {
      Button("first dialog control"),
      Button("second dialog control").With(target),
    };
  }, {.initial_focus = explicit_target ? dialog_target : std::nullopt});
  const auto initial = explicit_target ? "second dialog control" : "first dialog control";
  const auto next = explicit_target ? "first dialog control" : "second dialog control";
  REQUIRE(ProgrammaticNodeFocused(runtime, initial));
  REQUIRE_FALSE(opener->RequestFocus(true));
  REQUIRE_FALSE(shows_focus());

  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Tab}));
  REQUIRE(ProgrammaticNodeFocused(runtime, next));
  REQUIRE(shows_focus());
  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Tab, .modifiers = {.shift = true}}));
  REQUIRE(ProgrammaticNodeFocused(runtime, initial));
  REQUIRE(shows_focus());

  REQUIRE(dialogs->Dismiss(dialog));
  SettlePresentation(platform, runtime);
  REQUIRE(ProgrammaticNodeFocused(runtime, "dialog opener"));
  REQUIRE(shows_focus());
}

TEST_CASE("Focus-change notifications cannot redirect a programmatic request") {
  programmatic_redirect_results.clear();
  programmatic_redirect = true;
  TestPlatform platform;
  UiWindow runtime{ProgrammaticFocusApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  runtime.BuildFrame();
  REQUIRE(programmatic_focus[0]->RequestFocus());
  REQUIRE(ProgrammaticNodeFocused(runtime, "request first"));
  REQUIRE(programmatic_focus[1]->RequestFocus());
  REQUIRE(ProgrammaticNodeFocused(runtime, "request second"));
  REQUIRE(programmatic_redirect_results == std::vector<bool>{false, false});
  programmatic_redirect = false;
}

TEST_CASE("Focus requester lifetime and calling-context errors are explicit") {
  programmatic_redirect = false;
  REQUIRE_THROWS_AS(UseViewHandle(), std::logic_error);
  TestPlatform platform;
  std::optional<ViewHandle> retired;
  {
    UiWindow runtime{ProgrammaticFocusApp, platform};
    runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
    runtime.BuildFrame();
    retired = programmatic_focus[0];
    bool rejected_thread = false;
    std::thread worker([&] {
      try {
        retired->RequestFocus();
      } catch (const std::logic_error&) {
        rejected_thread = true;
      }
    });
    worker.join();
    REQUIRE(rejected_thread);
  }
  REQUIRE_FALSE(retired->RequestFocus());
  TestPlatform replacement_platform;
  UiWindow replacement{ProgrammaticFocusApp, replacement_platform};
  replacement.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  replacement.BuildFrame();
  REQUIRE_FALSE(retired->RequestFocus());
  REQUIRE_FALSE(ProgrammaticNodeFocused(replacement, "request first"));
}

TEST_CASE("Composition, duplicate targets, and cross-window focus bindings are rejected") {
  SECTION("Focus requests cannot mutate composition") {
    TestPlatform platform;
    UiWindow runtime{[]() -> View {
      auto requester = UseViewHandle();
      requester.RequestFocus();
      return Button("invalid focus");
    }, platform};
    runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
    REQUIRE_THROWS_AS(runtime.BuildFrame(), std::logic_error);
  }
  SECTION("One requester cannot bind two controls") {
    TestPlatform platform;
    UiWindow runtime{[]() -> View {
      auto requester = UseViewHandle();
      return Column {
        Button("first binding").With(requester),
        Button("second binding").With(requester),
      };
    }, platform};
    runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
    REQUIRE_THROWS_AS(runtime.BuildFrame(), std::logic_error);
  }
  SECTION("A target cannot migrate to another window") {
    programmatic_redirect = false;
    TestPlatform platform;
    UiWindow original{ProgrammaticFocusApp, platform};
    original.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
    original.BuildFrame();
    TestPlatform other_platform;
    UiWindow other{[]() -> View {
      return Button("foreign target").With(*programmatic_focus[0]);
    }, other_platform};
    other.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
    REQUIRE_THROWS_AS(other.BuildFrame(), std::logic_error);
    REQUIRE(programmatic_focus[0]->RequestFocus());
  }
}

} // namespace huxerui::test
