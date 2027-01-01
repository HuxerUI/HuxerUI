#include "runtime_test_support.h"

#include <algorithm>
#include <array>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace huxerui::test {
namespace {

std::vector<PointerEvent> received_pointer_events;
State<bool> show_pointer_target;
int pointer_clicks = 0;
State<bool> include_apply_only_modifier;
State<bool> recompose_activation_button;
State<bool> alternate_default_indication;
State<PointerCursorKind> dynamic_pointer_cursor;
State<bool> wide_hover_target;
int covered_pointer_clicks = 0;
int exceptional_pointer_cancels = 0;
int exceptional_pointer_ups = 0;
std::vector<std::pair<InteractionState, InteractionEvent>> recorded_interactions;
std::vector<std::pair<std::string, HoverEvent>> received_hover_events;
int stable_extension_updates = 0;


struct RecordInteractions;

class RecordInteractionsExtension final : public NodeExtension {
public:
  RecordInteractionsExtension(ViewNode&, const RecordInteractions&) {}

  void Update(ViewNode&, const RecordInteractions&) {}

  void OnInteraction(ViewNode&, const InteractionState& state,
                     const std::optional<InteractionEvent>& event) override {
    if (event.has_value()) {
      recorded_interactions.emplace_back(state, *event);
    }
  }
};

struct RecordInteractions {
  using Extension = RecordInteractionsExtension;

  bool operator==(const RecordInteractions&) const = default;
};

struct CapturePointer;

class CapturePointerExtension final : public NodeExtension {
public:
  CapturePointerExtension(ViewNode&, const CapturePointer&) {}

  void Update(ViewNode&, const CapturePointer&) {}

  bool HitTest(ViewNode& node, Point position) const override {
    return node.Bounds().Contains(position);
  }

  PointerResult OnPointer(ViewNode&, const PointerEvent& event) override {
    return event.type == PointerEventType::Down ? PointerResult::Capture : PointerResult::Handled;
  }
};

struct CapturePointer {
  using Extension = CapturePointerExtension;

  bool operator==(const CapturePointer&) const = default;
};

struct ObservePointer {
  class Extension;
  std::optional<std::int64_t> ignored_pointer;

  bool operator==(const ObservePointer&) const = default;
};

class ObservePointer::Extension final : public NodeExtension {
public:
  Extension(ViewNode&, const ObservePointer& modifier) : ignored_pointer_(modifier.ignored_pointer) {}

  void Update(ViewNode&, const ObservePointer& modifier) {
    ignored_pointer_ = modifier.ignored_pointer;
  }

  bool HitTest(ViewNode& node, Point position) const override {
    return node.Bounds().Contains(position);
  }

  PointerResult OnPointer(ViewNode&, const PointerEvent& event) override {
    received_pointer_events.push_back(event);
    return event.pointer_id == ignored_pointer_ ? PointerResult::Ignored : PointerResult::Observe;
  }

private:
  std::optional<std::int64_t> ignored_pointer_;
};

struct StableExtension;

class StableNodeExtension final : public NodeExtension {
public:
  StableNodeExtension(ViewNode&, const StableExtension&) {}

  void Update(ViewNode&, const StableExtension&) {
    ++stable_extension_updates;
  }
};

struct StableExtension {
  using Extension = StableNodeExtension;

  bool operator==(const StableExtension&) const = default;
};

View PointerInputApp() {
  auto visible = UseState(true);
  show_pointer_target = visible;
  if (!visible.Get()) {
    return Stack{
        Text("Hidden").With(huxerui::Frame{100.0F, 40.0F}),
    };
  }

  return Stack{
      Button("Target")
          .With(huxerui::Frame{100.0F, 40.0F})
          .On<ViewEvents::Pointer>([](const PointerEvent& event) { received_pointer_events.push_back(event); })
          .OnClick([] { ++pointer_clicks; }),
  };
}

View PointerCursorApp() {
  return Column {
    Text("Hand").With(huxerui::Frame{100.0F, 40.0F}, PointerCursor(PointerCursorKind::Hand)),
    Text("Inherited").With(huxerui::Frame{100.0F, 40.0F}),
    Text("Default").With(huxerui::Frame{100.0F, 40.0F}, PointerCursor(PointerCursorKind::Default)),
    Text("Disabled")
        .With(huxerui::Frame{100.0F, 40.0F}, Enabled(false), PointerCursor(PointerCursorKind::NotAllowed)),
  }.With(huxerui::Frame{100.0F, 160.0F}, PointerCursor(PointerCursorKind::Crosshair));
}

View DynamicPointerCursorApp() {
  auto kind = UseState(PointerCursorKind::Hand);
  dynamic_pointer_cursor = kind;
  return Text("Dynamic").With(huxerui::Frame{100.0F, 40.0F}, PointerCursor(kind.Get()));
}

View HoverEventApp() {
  return Column {
    Spacer().With(huxerui::Frame{.height = 20.0F}),
    Text("Hover target")
        .With(huxerui::Frame{.width = 100.0F, .height = 40.0F}, Enabled(false))
        .On<ViewEvents::Hover>([](const HoverEvent& event) {
          received_hover_events.emplace_back("child", event);
        }),
  }.With(huxerui::Frame{.width = 100.0F, .height = 60.0F})
      .On<ViewEvents::Hover>([](const HoverEvent& event) {
        received_hover_events.emplace_back("parent", event);
      });
}

View DynamicHoverEventApp() {
  auto wide = UseState(true);
  wide_hover_target = wide;
  return Row {
    Text("Dynamic hover")
        .With(huxerui::Frame{.width = wide.Get() ? 100.0F : 10.0F, .height = 40.0F})
        .On<ViewEvents::Hover>([](const HoverEvent& event) {
          received_hover_events.emplace_back("dynamic", event);
        }),
  }.With(huxerui::Frame{100.0F, 40.0F});
}

View HoverOverlayPointerTargetApp() {
  return Stack{
      Button("Behind")
          .With(huxerui::Frame{100.0F, 40.0F})
          .OnClick([] { ++covered_pointer_clicks; }),
      Text("Hover overlay")
          .With(huxerui::Frame{100.0F, 40.0F})
          .On<ViewEvents::Hover>([](const HoverEvent& event) {
            received_hover_events.emplace_back("overlay", event);
          }),
  };
}

View ExceptionalPointerInputApp() {
  return Button("exceptional pointer")
      .With(huxerui::Frame{100.0F, 40.0F})
      .On<ViewEvents::Pointer>([](const PointerEvent& event) {
        if (event.type == PointerEventType::Down) {
          throw std::runtime_error("pointer input failed");
        }
        if (event.type == PointerEventType::Cancel) {
          ++exceptional_pointer_cancels;
        } else if (event.type == PointerEventType::Up) {
          ++exceptional_pointer_ups;
        }
      });
}

View ExtensionPointerTargetApp() {
  return Stack{
      Button("Behind")
          .With(huxerui::Frame{100.0F, 40.0F})
          .OnClick([] { ++covered_pointer_clicks; }),
      Text("Overlay").With(
          huxerui::Frame{100.0F, 40.0F},
          huxerui::Indication{
              .hover = huxerui::IndicationLayer{.fill = huxerui::Color::Rgb(0, 0, 0, 0.08F)},
          }
      ),
  };
}

View InteractionEventApp() {
  return Button("Interaction").With(huxerui::Frame{100.0F, 40.0F}, RecordInteractions{});
}

View CapturedInteractionEventApp() {
  return Text("Captured").With(huxerui::Frame{100.0F, 40.0F}, RecordInteractions{}, CapturePointer{});
}

View ObservedInteractionEventApp() {
  return Text("Observed").With(huxerui::Frame{100.0F, 40.0F}, RecordInteractions{}, ObservePointer{});
}

View StableActivationExtensionApp() {
  auto alternate = UseState(false);
  recompose_activation_button = alternate;
  return Column{
      Button("Stable").With(StableExtension{}),
      Text(alternate.Get() ? "alternate" : "initial"),
  };
}

View DynamicDefaultIndicationApp() {
  auto alternate = UseState(false);
  alternate_default_indication = alternate;
  const Color color = alternate.Get() ? Color::Rgb(20, 100, 180) : Color::Rgb(180, 30, 40);
  ButtonStyle style = ButtonStyle::Default();
  style.indication = Indication{
      .hover = IndicationLayer{
          .fill = color,
          .enter = SnapSpec{},
          .exit = SnapSpec{},
      },
  };
  ThemeDefinition definition;
  definition.Set(style);
  return Theme {
    std::move(definition),
    Button("Dynamic indication").With(huxerui::Frame{120.0F, 40.0F}).OnClick([] {}),
  };
}

View ModifierReconciliationApp() {
  auto include_apply_only = UseState(false);
  include_apply_only_modifier = include_apply_only;
  if (include_apply_only.Get()) {
    return ScrollView{
        Text("Tall").With(huxerui::Frame{100.0F, 200.0F}),
    }
        .With(huxerui::Padding{4.0F}, huxerui::ScrollPhysics{}, huxerui::ScrollBar{});
  }
  return ScrollView{
      Text("Tall").With(huxerui::Frame{100.0F, 200.0F}),
  }
      .With(huxerui::ScrollBar{});
}

} // namespace

TEST_CASE("InteractionAggregatesPreserveOmittedDefaults") {
  const KeyEvent key{.key = Key::Tab};
  REQUIRE(key.text.empty());
  REQUIRE(key.modifiers == KeyModifiers{});
  REQUIRE_FALSE(key.repeat);

  const NodeExtension::FrameResult frame{.needs_frame = true};
  REQUIRE(frame.needs_frame);
  REQUIRE_FALSE(frame.wake_after.has_value());

  const Indication indication{.hover = IndicationLayer{.fill = Color::Black()}};
  REQUIRE(indication.geometry == IndicationGeometry{});
  REQUIRE_FALSE(indication.focus.has_value());
  REQUIRE_FALSE(indication.press.has_value());
  REQUIRE_FALSE(indication.ripple.has_value());
  REQUIRE_FALSE(indication.hover->border.has_value());
  REQUIRE_FALSE(indication.hover->corner_radii.has_value());

  const LayerOptions layer{.level = LayerLevel::Notification};
  REQUIRE_FALSE(layer.on_dismiss_request);
  REQUIRE_FALSE(layer.barrier_color.has_value());
}

TEST_CASE("TestBuiltInPointerEventsAndClickLifecycle") {
  received_pointer_events.clear();
  pointer_clicks = 0;

  TestPlatform platform;
  UiWindow runtime{PointerInputApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          1,
          {50.0F, 20.0F},
      }
  );
  REQUIRE(received_pointer_events.size() == 1);
  REQUIRE(received_pointer_events[0].type == PointerEventType::Up);
  REQUIRE(pointer_clicks == 0);

  received_pointer_events.clear();
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          7,
          {50.0F, 20.0F},
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Move,
          7,
          {150.0F, 80.0F},
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          7,
          {150.0F, 80.0F},
      }
  );
  REQUIRE(received_pointer_events.size() == 3);
  REQUIRE(received_pointer_events[0].type == PointerEventType::Down);
  REQUIRE(received_pointer_events[1].type == PointerEventType::Move);
  REQUIRE(received_pointer_events[2].type == PointerEventType::Up);
  REQUIRE(received_pointer_events[2].pointer_id == 7);
  REQUIRE(pointer_clicks == 0);

  received_pointer_events.clear();
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          8,
          {50.0F, 20.0F},
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Cancel,
          8,
          {150.0F, 80.0F},
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          8,
          {50.0F, 20.0F},
      }
  );
  REQUIRE(received_pointer_events.size() == 3);
  REQUIRE(received_pointer_events[1].type == PointerEventType::Cancel);
  REQUIRE(pointer_clicks == 0);

  received_pointer_events.clear();
  ClickAt(runtime, {50.0F, 20.0F}, 9);
  REQUIRE(received_pointer_events.size() == 2);
  REQUIRE(pointer_clicks == 1);

  received_pointer_events.clear();
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          11,
          {50.0F, 20.0F},
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          11,
          {50.0F, 20.0F},
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          11,
          {50.0F, 20.0F},
      }
  );
  REQUIRE(received_pointer_events.size() == 4);
  REQUIRE(received_pointer_events[0].type == PointerEventType::Down);
  REQUIRE(received_pointer_events[1].type == PointerEventType::Cancel);
  REQUIRE(received_pointer_events[2].type == PointerEventType::Down);
  REQUIRE(received_pointer_events[3].type == PointerEventType::Up);
  REQUIRE(pointer_clicks == 2);

  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          10,
          {50.0F, 20.0F},
      }
  );
  show_pointer_target = false;
  runtime.BuildFrame();
  const std::size_t events_before_release = received_pointer_events.size();
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          10,
          {50.0F, 20.0F},
      }
  );
  REQUIRE(received_pointer_events.size() == events_before_release);
  REQUIRE(pointer_clicks == 2);
}

View CursorOverlayPointerTargetApp() {
  return Stack{
      Button("Behind")
          .With(huxerui::Frame{100.0F, 40.0F})
          .OnClick([] { ++covered_pointer_clicks; }),
      Text("Cursor overlay")
          .With(huxerui::Frame{100.0F, 40.0F}, PointerCursor(PointerCursorKind::Crosshair)),
  };
}

TEST_CASE("HoverEventReportsNestedEnterMoveAndLeaveForMouseAndPenOnly") {
  received_hover_events.clear();
  TestPlatform platform;
  UiWindow runtime{HoverEventApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 60.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Move, 30, {50.0F, 40.0F}});
  REQUIRE(received_hover_events.size() == 2);
  REQUIRE(received_hover_events[0].first == "parent");
  REQUIRE(received_hover_events[0].second == HoverEvent{
                                                  HoverEventType::Enter,
                                                  30,
                                                  PointerDeviceKind::Mouse,
                                                  {50.0F, 40.0F},
                                                  {50.0F, 40.0F},
                                              });
  REQUIRE(received_hover_events[1].first == "child");
  REQUIRE(received_hover_events[1].second == HoverEvent{
                                                  HoverEventType::Enter,
                                                  30,
                                                  PointerDeviceKind::Mouse,
                                                  {50.0F, 20.0F},
                                                  {50.0F, 40.0F},
                                              });

  runtime.HandlePointerEvent({PointerEventType::Move, 30, {60.0F, 45.0F}});
  REQUIRE(received_hover_events.size() == 4);
  REQUIRE(received_hover_events[2].first == "parent");
  REQUIRE(received_hover_events[2].second.type == HoverEventType::Move);
  REQUIRE(received_hover_events[3].first == "child");
  REQUIRE(received_hover_events[3].second.type == HoverEventType::Move);

  runtime.HandlePointerEvent({PointerEventType::Move, 30, {60.0F, 45.0F}});
  runtime.HandlePointerEvent({PointerEventType::Move, 31, {60.0F, 45.0F}, PointerDeviceKind::Touch});
  REQUIRE(received_hover_events.size() == 4);

  runtime.HandlePointerEvent({PointerEventType::Cancel, 30, {60.0F, 45.0F}});
  REQUIRE(received_hover_events.size() == 6);
  REQUIRE(received_hover_events[4].first == "child");
  REQUIRE(received_hover_events[4].second.type == HoverEventType::Leave);
  REQUIRE(received_hover_events[5].first == "parent");
  REQUIRE(received_hover_events[5].second.type == HoverEventType::Leave);

  received_hover_events.clear();
  runtime.HandlePointerEvent({PointerEventType::Move, 34, {50.0F, 40.0F}, PointerDeviceKind::Pen});
  REQUIRE(received_hover_events.size() == 2);
  REQUIRE(received_hover_events[0].second.device_kind == PointerDeviceKind::Pen);
  REQUIRE(received_hover_events[1].second.device_kind == PointerDeviceKind::Pen);
  runtime.HandlePointerEvent({PointerEventType::Cancel, 34, {50.0F, 40.0F}, PointerDeviceKind::Pen});
}

TEST_CASE("HoverEventTracksGeometryChangesUnderAStationaryPointer") {
  received_hover_events.clear();
  TestPlatform platform;
  UiWindow runtime{DynamicHoverEventApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  runtime.BuildFrame();
  runtime.HandlePointerEvent({PointerEventType::Move, 32, {50.0F, 20.0F}});
  REQUIRE(received_hover_events.size() == 1);
  REQUIRE(received_hover_events.back().second.type == HoverEventType::Enter);

  received_hover_events.clear();
  wide_hover_target = false;
  runtime.BuildFrame();
  REQUIRE(received_hover_events.size() == 1);
  REQUIRE(received_hover_events.back().second.type == HoverEventType::Leave);

  received_hover_events.clear();
  wide_hover_target = true;
  runtime.BuildFrame();
  REQUIRE(received_hover_events.size() == 1);
  REQUIRE(received_hover_events.back().second.type == HoverEventType::Enter);
}

TEST_CASE("HoverEventDoesNotTurnAVisualOverlayIntoAnInputTarget") {
  covered_pointer_clicks = 0;
  received_hover_events.clear();
  TestPlatform platform;
  UiWindow runtime{HoverOverlayPointerTargetApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Move, 33, {50.0F, 20.0F}});
  REQUIRE(received_hover_events.size() == 1);
  REQUIRE(received_hover_events.back().second.type == HoverEventType::Enter);
  ClickAt(runtime, {50.0F, 20.0F}, 33);
  REQUIRE(covered_pointer_clicks == 1);
}

TEST_CASE("PointerCursorResolvesTheDeepestExplicitDeclaration") {
  TestPlatform platform;
  UiWindow runtime{PointerCursorApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 200.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Move, 1, {50.0F, 20.0F}});
  REQUIRE(platform.pointer_cursors.back() == PointerCursorKind::Hand);

  runtime.HandlePointerEvent({PointerEventType::Move, 1, {50.0F, 60.0F}});
  REQUIRE(platform.pointer_cursors.back() == PointerCursorKind::Crosshair);

  runtime.HandlePointerEvent({PointerEventType::Move, 1, {50.0F, 100.0F}});
  REQUIRE(platform.pointer_cursors.back() == PointerCursorKind::Default);

  runtime.HandlePointerEvent({PointerEventType::Move, 1, {50.0F, 140.0F}});
  REQUIRE(platform.pointer_cursors.back() == PointerCursorKind::NotAllowed);

  runtime.HandlePointerEvent({
      .type = PointerEventType::Move,
      .pointer_id = 2,
      .position = {50.0F, 20.0F},
      .device_kind = PointerDeviceKind::Touch,
  });
  REQUIRE(platform.pointer_cursors.back() == PointerCursorKind::NotAllowed);

  runtime.HandlePointerEvent({PointerEventType::Cancel, 1, {50.0F, 140.0F}});
  REQUIRE(platform.pointer_cursors.back() == PointerCursorKind::Default);
}

TEST_CASE("Canceling a touch preserves the cursor until pen hover ends") {
  TestPlatform platform;
  UiWindow runtime{PointerCursorApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 200.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Move, 7, {50.0F, 20.0F}, PointerDeviceKind::Pen});
  REQUIRE(platform.pointer_cursors.back() == PointerCursorKind::Hand);
  runtime.HandlePointerEvent({PointerEventType::Down, 12, {50.0F, 60.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Cancel, 12, {50.0F, 60.0F}, PointerDeviceKind::Touch});
  REQUIRE(platform.pointer_cursors.back() == PointerCursorKind::Hand);
  runtime.HandlePointerEvent({PointerEventType::Cancel, 7, {50.0F, 20.0F}, PointerDeviceKind::Pen});
  REQUIRE(platform.pointer_cursors.back() == PointerCursorKind::Default);
}

TEST_CASE("PointerCursorTracksRecompositionUnderAStationaryPointer") {
  TestPlatform platform;
  UiWindow runtime{DynamicPointerCursorApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  runtime.BuildFrame();
  runtime.HandlePointerEvent({PointerEventType::Move, 3, {50.0F, 20.0F}});
  REQUIRE(platform.pointer_cursors.back() == PointerCursorKind::Hand);

  dynamic_pointer_cursor = PointerCursorKind::Grabbing;
  runtime.BuildFrame();
  REQUIRE(platform.pointer_cursors.back() == PointerCursorKind::Grabbing);

  const std::size_t update_count = platform.pointer_cursors.size();
  dynamic_pointer_cursor = PointerCursorKind::Grabbing;
  runtime.BuildFrame();
  REQUIRE(platform.pointer_cursors.size() == update_count);
}

TEST_CASE("PointerCursorDoesNotTurnAVisualOverlayIntoAnInputTarget") {
  covered_pointer_clicks = 0;
  TestPlatform platform;
  UiWindow runtime{CursorOverlayPointerTargetApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Move, 4, {50.0F, 20.0F}});
  REQUIRE(platform.pointer_cursors.back() == PointerCursorKind::Crosshair);
  ClickAt(runtime, {50.0F, 20.0F}, 5);
  REQUIRE(covered_pointer_clicks == 1);
}

TEST_CASE("TestNodeExtensionHitOwnsTopmostPointerBranch") {
  covered_pointer_clicks = 0;

  TestPlatform platform;
  UiWindow runtime{ExtensionPointerTargetApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  runtime.BuildFrame();

  ClickAt(runtime, {50.0F, 20.0F}, 122);
  REQUIRE(covered_pointer_clicks == 0);
}

TEST_CASE("TestPointerExceptionQuarantinesThePhysicalSequence") {
  exceptional_pointer_cancels = 0;
  exceptional_pointer_ups = 0;

  TestPlatform platform;
  UiWindow runtime{ExceptionalPointerInputApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  runtime.BuildFrame();

  REQUIRE_THROWS_AS(runtime.HandlePointerEvent({PointerEventType::Down, 123, {50.0F, 20.0F}}), std::runtime_error);
  REQUIRE(exceptional_pointer_cancels == 1);

  runtime.HandlePointerEvent({PointerEventType::Up, 123, {50.0F, 20.0F}});
  REQUIRE(exceptional_pointer_ups == 0);
}

TEST_CASE("TestRuntimePublishesOrderedInteractionEvents") {
  recorded_interactions.clear();
  TestPlatform platform;
  UiWindow runtime{InteractionEventApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 124, {25.0F, 20.0F}});
  runtime.HandlePointerEvent({PointerEventType::Up, 124, {30.0F, 20.0F}});
  REQUIRE(recorded_interactions.size() == 2);
  REQUIRE(recorded_interactions[0].first.pressed);
  REQUIRE_FALSE(recorded_interactions[1].first.pressed);
  REQUIRE(recorded_interactions[0].second.type == InteractionEvent::Type::Press);
  REQUIRE(recorded_interactions[1].second.type == InteractionEvent::Type::Release);
  REQUIRE(recorded_interactions[0].second.source == InteractionEvent::Source::Pointer);
  REQUIRE(recorded_interactions[0].second.press_id == recorded_interactions[1].second.press_id);
  REQUIRE(recorded_interactions[0].second.press_id != 0);
  REQUIRE(recorded_interactions[0].second.position == Point{25.0F, 20.0F});

  recorded_interactions.clear();
  runtime.HandlePointerEvent({PointerEventType::Down, 125, {25.0F, 20.0F}});
  runtime.HandlePointerEvent({PointerEventType::Cancel, 125, {120.0F, 20.0F}});
  REQUIRE(recorded_interactions.size() == 2);
  REQUIRE(recorded_interactions[1].second.type == InteractionEvent::Type::Cancel);
  REQUIRE(recorded_interactions[0].second.press_id == recorded_interactions[1].second.press_id);
}

TEST_CASE("TestMultiplePointersRetainPressedStateUntilTheLastRelease") {
  recorded_interactions.clear();
  TestPlatform platform;
  UiWindow runtime{InteractionEventApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 129, {20.0F, 20.0F}});
  runtime.HandlePointerEvent({PointerEventType::Down, 130, {40.0F, 20.0F}});
  runtime.HandlePointerEvent({PointerEventType::Up, 129, {20.0F, 20.0F}});
  runtime.HandlePointerEvent({PointerEventType::Up, 130, {40.0F, 20.0F}});

  REQUIRE(recorded_interactions.size() == 4);
  REQUIRE(recorded_interactions[0].first.pressed);
  REQUIRE(recorded_interactions[1].first.pressed);
  REQUIRE(recorded_interactions[2].first.pressed);
  REQUIRE_FALSE(recorded_interactions[3].first.pressed);
  REQUIRE(recorded_interactions[0].second.press_id != recorded_interactions[1].second.press_id);
  REQUIRE(recorded_interactions[0].second.press_id == recorded_interactions[2].second.press_id);
  REQUIRE(recorded_interactions[1].second.press_id == recorded_interactions[3].second.press_id);
}

TEST_CASE("TestCapturedPointerPublishesInteractionRelease") {
  recorded_interactions.clear();
  TestPlatform platform;
  UiWindow runtime{CapturedInteractionEventApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 126, {25.0F, 20.0F}});
  runtime.HandlePointerEvent({PointerEventType::Up, 126, {30.0F, 20.0F}});
  REQUIRE(recorded_interactions.size() == 2);
  REQUIRE(recorded_interactions[0].second.type == InteractionEvent::Type::Press);
  REQUIRE(recorded_interactions[1].second.type == InteractionEvent::Type::Release);
  REQUIRE_FALSE(recorded_interactions[1].first.pressed);
}

TEST_CASE("TestCapturedPointerPublishesInteractionCancel") {
  recorded_interactions.clear();
  TestPlatform platform;
  UiWindow runtime{CapturedInteractionEventApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 127, {25.0F, 20.0F}});
  runtime.HandlePointerEvent({PointerEventType::Cancel, 127, {30.0F, 20.0F}});
  REQUIRE(recorded_interactions.size() == 2);
  REQUIRE(recorded_interactions[0].second.type == InteractionEvent::Type::Press);
  REQUIRE(recorded_interactions[1].second.type == InteractionEvent::Type::Cancel);
  REQUIRE(recorded_interactions[0].second.press_id == recorded_interactions[1].second.press_id);
  REQUIRE_FALSE(recorded_interactions[1].first.pressed);
}

TEST_CASE("TestObservedPointerPublishesOneInteractionLifecycle") {
  received_pointer_events.clear();
  recorded_interactions.clear();
  TestPlatform platform;
  UiWindow runtime{ObservedInteractionEventApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 128, {25.0F, 20.0F}});
  runtime.HandlePointerEvent({PointerEventType::Up, 128, {30.0F, 20.0F}});
  REQUIRE(recorded_interactions.size() == 2);
  REQUIRE(recorded_interactions[0].second.type == InteractionEvent::Type::Press);
  REQUIRE(recorded_interactions[1].second.type == InteractionEvent::Type::Release);
  REQUIRE(recorded_interactions[0].second.press_id == recorded_interactions[1].second.press_id);
}

TEST_CASE("Transform cancels each observed touch once and leaves ignored touches alone") {
  received_pointer_events.clear();
  pointer_clicks = 0;
  static bool ignore_second;
  ignore_second = GENERATE(false, true);
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    return Column {
      Text("Editor")
          .With(huxerui::Frame{160, 100}, ObservePointer{ignore_second ? std::optional{2} : std::nullopt})
          .OnClick([] { ++pointer_clicks; }),
    }.With(TransformGesture{});
  }, platform};
  runtime.SetWindowMetrics({.viewport = {160, 100}});
  runtime.BuildFrame();
  const auto touch = [&](PointerEventType type, std::int64_t id, float x) {
    runtime.HandlePointerEvent({type, id, {x, 30}, PointerDeviceKind::Touch});
  };
  const auto events_for = [](std::int64_t id) {
    std::vector<PointerEventType> types;
    for (const auto& event : received_pointer_events) {
      if (event.pointer_id == id) types.push_back(event.type);
    }
    return types;
  };

  touch(PointerEventType::Down, 1, 20);
  touch(PointerEventType::Down, 2, 60);
  touch(PointerEventType::Move, 2, 80);
  touch(PointerEventType::Up, 2, 80);
  touch(PointerEventType::Up, 1, 20);
  const std::vector observed{PointerEventType::Down, PointerEventType::Cancel};
  REQUIRE(events_for(1) == observed);
  REQUIRE(events_for(2) == (ignore_second ? std::vector{PointerEventType::Down} : observed));
  REQUIRE(pointer_clicks == 0);

  received_pointer_events.clear();
  touch(PointerEventType::Down, 1, 20);
  touch(PointerEventType::Up, 1, 20);
  REQUIRE(events_for(1) == std::vector{PointerEventType::Down, PointerEventType::Up});
  REQUIRE(pointer_clicks == 1);
}

TEST_CASE("TestActivationImplementationDoesNotInvalidateEqualExtensions") {
  stable_extension_updates = 0;
  TestPlatform platform;
  UiWindow runtime{StableActivationExtensionApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 80.0F}});
  runtime.BuildFrame();

  recompose_activation_button = true;
  runtime.BuildFrame();

  REQUIRE(stable_extension_updates == 0);
}

TEST_CASE("TestConsecutivePointerClicksDoNotSuppressActivation") {
  received_pointer_events.clear();
  pointer_clicks = 0;

  TestPlatform platform;
  UiWindow runtime{PointerInputApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  runtime.BuildFrame();

  ClickAt(runtime, {50.0F, 20.0F}, 12);
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          12,
          {50.0F, 20.0F},
          PointerDeviceKind::Mouse,
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          12,
          {50.0F, 20.0F},
          PointerDeviceKind::Mouse,
      }
  );

  REQUIRE(pointer_clicks == 2);
}

TEST_CASE("TestApplyOnlyModifiersDoNotReplaceNodeExtensions") {
  TestPlatform platform;
  UiWindow runtime{ModifierReconciliationApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->extensions.size() == 1);
  REQUIRE(root->extensions.front().extension != nullptr);
  const NodeExtension* extension = root->extensions.front().extension.get();

  include_apply_only_modifier = true;
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->properties.padding.top == 4.0F);
  REQUIRE(root->layout_values.contains(typeid(ScrollPhysics)));
  REQUIRE(root->extensions.size() == 1);
  REQUIRE(root->extensions.front().extension.get() == extension);
}

TEST_CASE("TestDefaultIndicationConsumesCompiledThemeValue") {
  alternate_default_indication = State<bool>{};
  TestPlatform platform;
  UiWindow runtime{DynamicDefaultIndicationApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 80.0F}});
  runtime.BuildFrame();

  const auto* button = runtime.RootNode()->children[0].get();
  REQUIRE(button != nullptr);
  REQUIRE(button->extensions.size() == 1);
  const NodeExtension* extension = button->extensions[0].extension.get();

  runtime.HandlePointerEvent({PointerEventType::Move, 1, {20.0F, 20.0F}, PointerDeviceKind::Mouse});
  REQUIRE(FindRectWithColor(runtime.BuildFrame(), Color::Rgb(180, 30, 40)) != nullptr);

  alternate_default_indication = true;
  REQUIRE(FindRectWithColor(runtime.BuildFrame(), Color::Rgb(20, 100, 180)) != nullptr);
  button = runtime.RootNode()->children[0].get();
  REQUIRE(button->extensions[0].extension.get() == extension);
}

TEST_CASE("TestEaseInTweenStartsSlowlyAndReachesItsTarget") {
  MotionController animated{0.0F};
  animated.AnimateTo(1.0F, TweenSpec{1.0, Easing::EaseIn});

  REQUIRE(animated.Advance({2.0, 0.0}).needs_frame);
  REQUIRE(animated.Advance({2.25, 0.25}).needs_frame);
  REQUIRE(animated.Value() == Catch::Approx(0.015625F));
  REQUIRE(animated.Advance({2.5, 0.25}).needs_frame);
  REQUIRE(animated.Value() == Catch::Approx(0.125F));
  REQUIRE(animated.Advance({2.75, 0.25}).needs_frame);
  REQUIRE(animated.Value() == Catch::Approx(0.421875F));
  REQUIRE_FALSE(animated.Advance({3.0, 0.25}).needs_frame);
  REQUIRE(animated.Value() == 1.0F);
}

namespace {

State<bool> alternate_disabled_button_style;
int disabled_clicks = 0;
int underlying_clicks = 0;

View InteractionTestTheme(View content) {
  ThemeSpec spec = huxerui::HuxerLightThemeSpec();
  spec.motion.reduced_motion = true;
  spec.interactions.indication.hover = IndicationLayer{.fill = Color::Rgb(20, 80, 160, 0.2F)};
  spec.interactions.indication.press = IndicationLayer{.fill = Color::Rgb(200, 40, 60, 0.3F)};
  return Theme {ThemeDefinition{spec}, std::move(content)};
}

View ThemedIndicationApp() {
  return InteractionTestTheme(Button("themed indication").OnClick([] {}));
}

View FallbackIndicationApp() {
  ThemeSpec spec = huxerui::HuxerLightThemeSpec();
  spec.motion.reduced_motion = true;
  spec.interactions.indication.hover = IndicationLayer{.fill = Color::Rgb(20, 80, 160, 0.2F)};
  spec.interactions.indication.press.reset();
  return Theme {ThemeDefinition{spec}, Button("fallback indication").OnClick([] {})};
}

View SurfaceIndicationApp() {
  const Color normal_border = Color::Rgb(160, 40, 60);
  const Color pressed_border = Color::Rgb(20, 100, 200);
  return Button("surface indication")
      .OnClick([] {})
      .With(
          Frame{160.0F, 48.0F},
          Border{normal_border, 2.0F},
          CornerRadius{8.0F},
          Indication{
              .press = IndicationLayer{
                  .border = Border{pressed_border, 4.0F},
                  .corner_radii = CornerRadii{20.0F},
                  .enter = SnapSpec{},
                  .exit = SnapSpec{},
              },
          }
      );
}

constexpr Color normal_action_foreground = Color::Rgb(20, 40, 80);
constexpr Color pressed_action_foreground = Color::Rgb(120, 40, 60);

View ButtonSurfaceApp() {
  return Button("Preview")
      .OnClick([] {})
      .With(
          SurfaceStyle{
              .background = Color::Rgb(255, 255, 255, 0.72F),
              .foreground = normal_action_foreground,
              .shadow = Shadow{Color::Black(), {}, 3.0F},
              .backdrop = BackdropFilter::GaussianBlur(4.0F),
          },
          Indication{
              .press = IndicationLayer{
                  .foreground = pressed_action_foreground,
                  .shadow = Shadow{Color::Black(), {}, 8.0F},
                  .backdrop = BackdropFilter::GaussianBlur(10.0F),
                  .enter = SnapSpec{},
                  .exit = SnapSpec{},
              },
          }
      );
}

View TextForegroundIndicationApp() {
  return Text("Back")
      .With(Frame{100.0F, 40.0F}, Foreground(normal_action_foreground),
            Indication{.press = IndicationLayer{.foreground = pressed_action_foreground}})
      .OnClick([] {});
}

View RowForegroundIndicationApp() {
  const auto icon = VectorAsset::Create({16.0F, 16.0F}, [](VectorBuilder& builder) {
    builder.FillPath(Path{}.MoveTo({0.0F, 8.0F}).LineTo({12.0F, 0.0F}).LineTo({12.0F, 16.0F}).Close(),
                     Color::Black());
  });
  return Column {
    Row {
      Image(icon).With(InheritForeground{}),
      Column {
        Text("Back").With(InheritForeground{}),
      },
      Row {
        Text("Independent").With(InheritForeground{}),
      }.OnClick([] {}),
      Text("Own color").With(Foreground(Color::Black())),
    }.With(
        Frame{300.0F, 40.0F},
        Indication{.press = IndicationLayer{.foreground = pressed_action_foreground}}
    ).OnClick([] {}),
  }.With(Foreground(normal_action_foreground));
}

View DisabledHitTestApp() {
  return Stack {
    Button("underlying").OnClick([] { ++underlying_clicks; }),
    Button("disabled overlay").With(Enabled{false}).OnClick([] { ++disabled_clicks; }),
  };
}

View DisabledSubtreeApp() {
  return Column {
    Button("disabled child").With(Enabled{true}).OnClick([] { ++disabled_clicks; }),
  }.With(Enabled{false});
}

State<bool> chip_parent_enabled;

View DisabledSelectedChipApp() {
  chip_parent_enabled = UseState(true);
  ChipStyle style = ChipStyle::Default();
  style.selected.corner_radii = CornerRadii{12.0F};
  style.disabled.corner_radii = CornerRadii{6.0F};
  style.disabled_selected.background = Color::Rgb(30, 80, 170);
  ThemeDefinition definition;
  definition.Set(style);
  return Theme {
    std::move(definition),
    Row {
      Chip("Filter", true).With(Enabled{false}),
    }.With(Enabled{chip_parent_enabled}),
  };
}

View DisabledButtonStyleUpdateApp() {
  auto alternate = UseState(false);
  alternate_disabled_button_style = alternate;
  ButtonStyle style = ButtonStyle::Default();
  style.disabled.background = alternate ? Color::Rgb(180, 40, 60) : Color::Rgb(30, 80, 170);
  ThemeDefinition definition;
  definition.Set(style);
  return Theme {std::move(definition), Button("disabled style").With(Enabled{false})};
}

int reentrant_cancel_clicks = 0;
int reentrant_cancel_events = 0;
int reentrant_cancel_ups = 0;
UiWindow* reentrant_cancel_window = nullptr;

View ReentrantCancelButtonApp() {
  return Button("Hide").OnClick([] {
    ++reentrant_cancel_clicks;
    if (reentrant_cancel_window != nullptr) {
      reentrant_cancel_window->HandlePointerEvent({
          PointerEventType::Cancel,
          201,
          {40.0F, 20.0F},
          PointerDeviceKind::Mouse,
          PointerButton::None,
          PointerButton::None,
      });
    }
  });
}

View ReentrantCancelPointerApp() {
  return Button("Target")
      .With(Frame{120.0F, 60.0F})
      .On<ViewEvents::Pointer>([](const PointerEvent& event) {
        if (event.type == PointerEventType::Cancel) {
          ++reentrant_cancel_events;
          if (reentrant_cancel_events == 1 && reentrant_cancel_window != nullptr) {
            reentrant_cancel_window->HandlePointerEvent(event);
          }
        } else if (event.type == PointerEventType::Up) {
          ++reentrant_cancel_ups;
        }
      });
}

} // namespace

TEST_CASE("TestThemeDrivesHoverAndPressedIndication") {
  TestPlatform platform;
  UiWindow runtime{ThemedIndicationApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();

  const Color hover = Color::Rgb(20, 80, 160, 0.2F);
  const Color pressed = Color::Rgb(200, 40, 60, 0.3F);
  runtime.HandlePointerEvent(PointerEvent{
      PointerEventType::Move,
      101,
      {20.0F, 20.0F},
  });
  const FlattenedScene& hovered = runtime.BuildFrame();
  REQUIRE(FindRectWithColor(hovered, hover) != nullptr);

  runtime.HandlePointerEvent(PointerEvent{
      PointerEventType::Down,
      101,
      {20.0F, 20.0F},
  });
  const FlattenedScene& down = runtime.BuildFrame();
  REQUIRE(FindRectWithColor(down, pressed) != nullptr);

  runtime.HandlePointerEvent(PointerEvent{
      PointerEventType::Up,
      101,
      {20.0F, 20.0F},
  });
  const FlattenedScene& released = runtime.BuildFrame();
  REQUIRE(FindRectWithColor(released, hover) != nullptr);

  runtime.HandlePointerEvent(PointerEvent{
      PointerEventType::Move,
      101,
      {240.0F, 120.0F},
  });
  const FlattenedScene& outside = runtime.BuildFrame();
  REQUIRE(FindRectWithColor(outside, hover) == nullptr);

  runtime.HandlePointerEvent(PointerEvent{
      PointerEventType::Down,
      102,
      {20.0F, 20.0F},
      huxerui::PointerDeviceKind::Touch,
  });
  const FlattenedScene& touch_down = runtime.BuildFrame();
  REQUIRE(FindRectWithColor(touch_down, pressed) != nullptr);

  runtime.HandlePointerEvent(PointerEvent{
      PointerEventType::Up,
      102,
      {20.0F, 20.0F},
      huxerui::PointerDeviceKind::Touch,
  });
  const FlattenedScene& touch_released = runtime.BuildFrame();
  REQUIRE(FindRectWithColor(touch_released, pressed) == nullptr);
  REQUIRE(FindRectWithColor(touch_released, hover) == nullptr);
}

TEST_CASE("TestPressedInteractionFallsBackToAvailableHoverLayer") {
  TestPlatform platform;
  UiWindow runtime{FallbackIndicationApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();

  const Color hover = Color::Rgb(20, 80, 160, 0.2F);
  runtime.HandlePointerEvent(PointerEvent{PointerEventType::Move, 103, {20.0F, 20.0F}});
  REQUIRE(FindRectWithColor(runtime.BuildFrame(), hover) != nullptr);

  runtime.HandlePointerEvent(PointerEvent{PointerEventType::Down, 103, {20.0F, 20.0F}});
  REQUIRE(FindRectWithColor(runtime.BuildFrame(), hover) != nullptr);
}

TEST_CASE("TestTextIndicationForegroundFollowsPressAndCancel") {
  TestPlatform platform;
  UiWindow runtime{TextForegroundIndicationApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  const auto check_color = [&](Color expected) {
    const auto* text = FindText(runtime.BuildFrame(), "Back");
    REQUIRE(text != nullptr);
    CHECK(text->style.foreground == expected);
  };
  check_color(normal_action_foreground);
  runtime.HandlePointerEvent({PointerEventType::Down, 1, {20.0F, 20.0F}, PointerDeviceKind::Touch});
  check_color(pressed_action_foreground);
  runtime.HandlePointerEvent({PointerEventType::Cancel, 1, {20.0F, 20.0F}, PointerDeviceKind::Touch});
  check_color(normal_action_foreground);
}

TEST_CASE("TestRowIndicationForegroundRecolorsOptedInTextAndIconTogether") {
  TestPlatform platform;
  UiWindow runtime{RowForegroundIndicationApp, platform};
  runtime.SetWindowMetrics({.viewport = {300.0F, 40.0F}});
  const auto check_colors = [&](Color expected) {
    const auto& scene = runtime.BuildFrame();
    const auto* text = FindText(scene, "Back");
    const auto* independent = FindText(scene, "Independent");
    const auto* own_color = FindText(scene, "Own color");
    REQUIRE(text != nullptr);
    REQUIRE(independent != nullptr);
    REQUIRE(own_color != nullptr);
    CHECK(text->style.foreground == expected);
    CHECK(independent->style.foreground == normal_action_foreground);
    CHECK(own_color->style.foreground == Color::Black());
    CHECK(std::ranges::any_of(scene.Commands(), [expected](const PaintCommand& command) {
      const auto* fill = std::get_if<FillPathCommand>(&command);
      return fill && BrushIsColor(fill->brush, expected);
    }));
  };
  check_colors(normal_action_foreground);
  runtime.HandlePointerEvent({PointerEventType::Down, 1, {5.0F, 5.0F}, PointerDeviceKind::Touch});
  check_colors(pressed_action_foreground);
  runtime.HandlePointerEvent({PointerEventType::Up, 1, {5.0F, 5.0F}, PointerDeviceKind::Touch});
  check_colors(normal_action_foreground);
}

TEST_CASE("Button feedback replaces a single surface and restores it on cancel") {
  TestPlatform platform;
  UiWindow runtime{ButtonSurfaceApp, platform};
  runtime.SetWindowMetrics({.viewport = {180.0F, 56.0F}});
  const auto check = [&](Color foreground, float shadow_radius, float blur) {
    const auto& scene = runtime.BuildFrame();
    const auto* label = FindText(scene, "Preview");
    REQUIRE(label);
    CHECK(label->style.foreground == foreground);
    int shadows = 0;
    int backdrops = 0;
    for (const auto& command : scene.Commands()) {
      if (const auto* shadow = std::get_if<DrawShadowCommand>(&command)) {
        ++shadows;
        CHECK(shadow->blur_radius == shadow_radius);
      }
      if (const auto* backdrop = std::get_if<DrawBackdropCommand>(&command)) {
        ++backdrops;
        CHECK(backdrop->filter == BackdropFilter::GaussianBlur(blur));
      }
    }
    CHECK(shadows == 1);
    CHECK(backdrops == 1);
  };
  check(normal_action_foreground, 3.0F, 4.0F);
  runtime.HandlePointerEvent({PointerEventType::Down, 1, {20.0F, 20.0F}, PointerDeviceKind::Touch});
  check(pressed_action_foreground, 8.0F, 10.0F);
  runtime.HandlePointerEvent({PointerEventType::Cancel, 1, {20.0F, 20.0F}, PointerDeviceKind::Touch});
  check(normal_action_foreground, 3.0F, 4.0F);
}

TEST_CASE("TestIndicationReplacesResolvedBorderAndCornerRadii") {
  TestPlatform platform;
  UiWindow runtime{SurfaceIndicationApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});

  const Color normal_border = Color::Rgb(160, 40, 60);
  const Color pressed_border = Color::Rgb(20, 100, 200);
  const FlattenedScene& normal = runtime.BuildFrame();
  REQUIRE(FindBorderWithColor(normal, normal_border) != nullptr);
  REQUIRE(FindBorderWithColor(normal, pressed_border) == nullptr);

  runtime.HandlePointerEvent(PointerEvent{PointerEventType::Down, 104, {20.0F, 20.0F}});
  const FlattenedScene& pressed = runtime.BuildFrame();
  const DrawBorderCommand* border = FindBorderWithColor(pressed, pressed_border);
  REQUIRE(border != nullptr);
  REQUIRE(border->style.width == 4.0F);
  REQUIRE(border->corner_radii == 20.0F);
  REQUIRE(FindBorderWithColor(pressed, normal_border) == nullptr);
}

TEST_CASE("TestEnabledInheritanceAndHitTestBlocking") {
  disabled_clicks = 0;
  underlying_clicks = 0;

  TestPlatform platform;
  UiWindow overlay{DisabledHitTestApp, platform};
  overlay.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  const FlattenedScene& scene = overlay.BuildFrame();
  const DrawTextCommand* disabled = FindText(scene, "disabled overlay");
  REQUIRE(disabled != nullptr);
  REQUIRE(std::abs(disabled->style.foreground.alpha - 0.42F) < 0.001F);

  const auto* overlay_root = overlay.RootNode();
  REQUIRE(overlay_root != nullptr);
  REQUIRE(overlay_root->children.size() == 2);
  REQUIRE(!overlay_root->children[1]->IsEnabled());
  REQUIRE(overlay_root->children[1]->render_node.opacity == 1.0F);
  ClickAt(
      overlay,
      {
          disabled->rect.x + disabled->rect.width * 0.5F,
          disabled->rect.y + disabled->rect.height * 0.5F,
      },
      102
  );
  REQUIRE(disabled_clicks == 0);
  REQUIRE(underlying_clicks == 0);

  TestPlatform subtree_platform{platform.platform_resources};
  UiWindow subtree{DisabledSubtreeApp, subtree_platform};
  subtree.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  const FlattenedScene& subtree_display = subtree.BuildFrame();
  const auto* subtree_root = subtree.RootNode();
  REQUIRE(subtree_root != nullptr);
  REQUIRE(!subtree_root->IsEnabled());
  REQUIRE(subtree_root->applies_disabled_appearance);
  REQUIRE(subtree_root->render_node.opacity == Catch::Approx(0.42F));
  REQUIRE(subtree_root->children.size() == 1);
  REQUIRE(!subtree_root->children[0]->IsEnabled());
  REQUIRE_FALSE(subtree_root->children[0]->applies_disabled_appearance);
  REQUIRE(subtree_root->children[0]->render_node.opacity == 1.0F);
  const DrawTextCommand* child = FindText(subtree_display, "disabled child");
  REQUIRE(child != nullptr);
  REQUIRE(child->style.foreground.alpha == 1.0F);
  ClickAt(
      subtree,
      {
          child->rect.x + child->rect.width * 0.5F,
          child->rect.y + child->rect.height * 0.5F,
      },
      103
  );
  REQUIRE(disabled_clicks == 0);
}

TEST_CASE("Selected chip surfaces follow the disabled boundary") {
  TestPlatform platform;
  UiWindow runtime{DisabledSelectedChipApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 64.0F}});

  const ChipStyle style = ChipStyle::Default();
  const auto check = [&](const VisualFill& fill, Color foreground, float radius) {
    const auto& scene = runtime.BuildFrame();
    const auto* surface = FindRectWithColor(scene, fill);
    REQUIRE(surface != nullptr);
    CHECK(surface->corner_radii == radius);
    const auto* label = FindText(scene, "Filter");
    REQUIRE(label != nullptr);
    CHECK(label->style.foreground == foreground);
  };
  check(Color::Rgb(30, 80, 170), *style.disabled.foreground, 6.0F);
  chip_parent_enabled = false;
  check(*style.selected.background, *style.selected.foreground, 12.0F);
  chip_parent_enabled = true;
  check(Color::Rgb(30, 80, 170), *style.disabled.foreground, 6.0F);
}

TEST_CASE("TestDisabledButtonStyleChangeInvalidatesContentPaint") {
  TestPlatform platform;
  UiWindow runtime{DisabledButtonStyleUpdateApp, platform};
  runtime.SetWindowMetrics({.viewport = {180.0F, 64.0F}});

  const Color initial = Color::Rgb(30, 80, 170);
  REQUIRE(FindRectWithColor(runtime.BuildFrame(), initial) != nullptr);

  alternate_disabled_button_style = true;
  const Color updated = Color::Rgb(180, 40, 60);
  const FlattenedScene& scene = runtime.BuildFrame();
  REQUIRE(FindRectWithColor(scene, initial) == nullptr);
  REQUIRE(FindRectWithColor(scene, updated) != nullptr);
}

TEST_CASE("TestReentrantPointerCancelDuringClickRelease") {
  TestPlatform platform;
  reentrant_cancel_clicks = 0;
  UiWindow runtime{ReentrantCancelButtonApp, platform};
  reentrant_cancel_window = &runtime;
  runtime.SetWindowMetrics({.viewport = {180.0F, 64.0F}});
  static_cast<void>(runtime.BuildFrame());

  ClickAt(runtime, {40.0F, 20.0F}, 201);
  REQUIRE(reentrant_cancel_clicks == 1);

  ClickAt(runtime, {40.0F, 20.0F}, 201);
  REQUIRE(reentrant_cancel_clicks == 2);
  reentrant_cancel_window = nullptr;
}

TEST_CASE("TestReentrantPointerCancelDuringCancelCallback") {
  TestPlatform platform;
  reentrant_cancel_events = 0;
  reentrant_cancel_ups = 0;
  UiWindow runtime{ReentrantCancelPointerApp, platform};
  reentrant_cancel_window = &runtime;
  runtime.SetWindowMetrics({.viewport = {180.0F, 64.0F}});
  static_cast<void>(runtime.BuildFrame());

  runtime.HandlePointerEvent(PointerEvent{PointerEventType::Down, 202, {40.0F, 20.0F}});
  runtime.HandlePointerEvent(PointerEvent{
      PointerEventType::Cancel,
      202,
      {40.0F, 20.0F},
      PointerDeviceKind::Mouse,
      PointerButton::None,
      PointerButton::None,
  });
  REQUIRE(reentrant_cancel_events == 1);

  ClickAt(runtime, {40.0F, 20.0F}, 202);
  REQUIRE(reentrant_cancel_ups == 1);
  reentrant_cancel_window = nullptr;
}

} // namespace huxerui::test
