#include "runtime_test_support.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace huxerui::test {
namespace {

std::vector<std::string> gesture_events;
std::vector<DragEvent> drag_events;
std::vector<TransformEvent> transform_events;
std::vector<PointerEvent> canceled_pointer_events;
std::vector<PointerEvent> pointer_events;
std::vector<Point> context_menu_positions;
int gesture_clicks = 0;
int pointer_cancels = 0;
State<float> drag_minimum;
State<Point> moving_drag_offset;
State<bool> gesture_target_enabled;
State<bool> gesture_modifier_present;
State<int> pointer_intercept_mode;
State<bool> pointer_intercept_present;
bool throw_on_gesture_cancel = false;
bool throw_on_transform_started = false;

View MultiTapApp() {
  return Button("multi tap")
      .With(huxerui::Frame{120.0F, 60.0F}, MultiTapGesture{})
      .On<ViewEvents::Pointer>([](const PointerEvent& event) {
        if (event.type == PointerEventType::Up) {
          gesture_events.emplace_back("pointer up");
        }
      })
      .On<MultiTapEvents::Recognized>([](const MultiTapEvent& event) {
        gesture_events.emplace_back("multi " + std::to_string(event.count));
      })
      .OnClick([] {
        ++gesture_clicks;
        gesture_events.emplace_back("click");
      });
}

View ExtensionOnlyMultiTapApp() {
  return ScrollView {
    Column {
      Text("multi tap")
          .With(huxerui::Frame{120.0F, 60.0F}, MultiTapGesture{})
          .On<MultiTapEvents::Recognized>([](const MultiTapEvent& event) {
            gesture_events.emplace_back("multi " + std::to_string(event.count));
          }),
    },
  };
}

View NestedTapFallbackApp() {
  return Column {
    Text("child")
        .With(huxerui::Frame{40.0F, 40.0F}, MultiTapGesture{})
        .On<MultiTapEvents::Recognized>([](const MultiTapEvent&) { gesture_events.emplace_back("multi"); }),
  }.With(huxerui::Frame{120.0F, 60.0F})
      .OnClick([] {
        ++gesture_clicks;
        gesture_events.emplace_back("parent click");
      });
}

View LongPressApp() {
  return Button("long press")
      .With(huxerui::Frame{120.0F, 60.0F}, LongPressGesture{})
      .On<ViewEvents::Pointer>([](const PointerEvent& event) {
        if (event.type == PointerEventType::Cancel) {
          ++pointer_cancels;
        }
      })
      .On<LongPressEvents::Started>([](const LongPressEvent&) { gesture_events.emplace_back("started"); })
      .On<LongPressEvents::Ended>([](const LongPressEvent&) { gesture_events.emplace_back("ended"); })
      .On<LongPressEvents::Canceled>([](const LongPressEvent&) { gesture_events.emplace_back("canceled"); })
      .OnClick([] { ++gesture_clicks; });
}

View DragApp() {
  return Button("drag")
      .With(huxerui::Frame{120.0F, 60.0F}, DragGesture{})
      .On<ViewEvents::Pointer>([](const PointerEvent& event) {
        if (event.type == PointerEventType::Cancel) {
          ++pointer_cancels;
        }
      })
      .On<DragEvents::Started>([](const DragEvent& event) {
        gesture_events.emplace_back("started");
        drag_events.push_back(event);
      })
      .On<DragEvents::Changed>([](const DragEvent& event) {
        gesture_events.emplace_back("changed");
        drag_events.push_back(event);
      })
      .On<DragEvents::Ended>([](const DragEvent& event) {
        gesture_events.emplace_back("ended");
        drag_events.push_back(event);
      })
      .On<DragEvents::Canceled>([](const DragEvent& event) {
        gesture_events.emplace_back("canceled");
        drag_events.push_back(event);
      })
      .OnClick([] { ++gesture_clicks; });
}

View TransformApp() {
  return Button("transform")
      .With(huxerui::Frame{160.0F, 100.0F}, TransformGesture{})
      .On<ViewEvents::Pointer>([](const PointerEvent& event) {
        if (event.type == PointerEventType::Cancel) {
          ++pointer_cancels;
          canceled_pointer_events.push_back(event);
        }
      })
      .On<TransformEvents::Started>([](const TransformEvent& event) {
        gesture_events.emplace_back("started");
        transform_events.push_back(event);
        if (throw_on_transform_started) {
          throw std::runtime_error("transform start failed");
        }
      })
      .On<TransformEvents::Changed>([](const TransformEvent& event) {
        gesture_events.emplace_back("changed");
        transform_events.push_back(event);
      })
      .On<TransformEvents::Ended>([](const TransformEvent& event) {
        gesture_events.emplace_back("ended");
        transform_events.push_back(event);
      })
      .On<TransformEvents::Canceled>([](const TransformEvent& event) {
        gesture_events.emplace_back("canceled");
        transform_events.push_back(event);
      })
      .OnClick([] { ++gesture_clicks; });
}

View TransformLifecycleApp() {
  auto enabled = UseState(true);
  gesture_target_enabled = enabled;
  return Text("transform lifecycle")
      .With(huxerui::Frame{160.0F, 100.0F}, Enabled(enabled.Get()), TransformGesture{})
      .On<TransformEvents::Started>([](const TransformEvent&) { gesture_events.emplace_back("started"); })
      .On<TransformEvents::Canceled>([](const TransformEvent&) { gesture_events.emplace_back("canceled"); });
}

State<float> trackpad_offset_x;
State<float> trackpad_offset_y;
State<bool> trackpad_child_enabled;
State<bool> trackpad_keep_child_modifier;
std::vector<std::string> trackpad_targets;

View TrackpadTransformApp() {
  auto offset_x = UseState(40.0F);
  auto offset_y = UseState(20.0F);
  trackpad_offset_x = offset_x;
  trackpad_offset_y = offset_y;
  return Column {
    Text("canvas")
        .With(
            huxerui::Frame{100.0F, 80.0F},
            Offset(Point{offset_x.Get(), offset_y.Get()}),
            TransformGesture{}
        )
        .On<TransformEvents::Started>([](const TransformEvent& event) {
          gesture_events.push_back("started");
          transform_events.push_back(event);
        })
        .On<TransformEvents::Changed>([](const TransformEvent& event) {
          gesture_events.push_back("changed");
          transform_events.push_back(event);
        })
        .On<TransformEvents::Ended>([](const TransformEvent& event) {
          gesture_events.push_back("ended");
          transform_events.push_back(event);
        })
        .On<TransformEvents::Canceled>([](const TransformEvent& event) {
          gesture_events.push_back("canceled");
          transform_events.push_back(event);
        }),
  };
}

View TrackpadNestedTransformApp() {
  auto child_enabled = UseState(true);
  auto keep_child_modifier = UseState(true);
  trackpad_child_enabled = child_enabled;
  trackpad_keep_child_modifier = keep_child_modifier;
  View child = Text("child")
                   .With(huxerui::Frame{80.0F, 60.0F}, Enabled(child_enabled.Get()))
                   .On<TransformEvents::Started>([](const TransformEvent&) { trackpad_targets.push_back("child:start"); })
                   .On<TransformEvents::Changed>([](const TransformEvent&) { trackpad_targets.push_back("child:change"); })
                   .On<TransformEvents::Ended>([](const TransformEvent&) { trackpad_targets.push_back("child:end"); })
                   .On<TransformEvents::Canceled>([](const TransformEvent&) { trackpad_targets.push_back("child:cancel"); });
  if (keep_child_modifier.Get()) {
    child = std::move(child).With(TransformGesture{});
  }
  return Column {
    std::move(child),
  }
      .With(huxerui::Frame{160.0F, 120.0F}, TransformGesture{})
      .On<TransformEvents::Started>([](const TransformEvent&) { trackpad_targets.push_back("parent:start"); })
      .On<TransformEvents::Canceled>([](const TransformEvent&) { trackpad_targets.push_back("parent:cancel"); })
      .On<TransformEvents::Ended>([](const TransformEvent&) { trackpad_targets.push_back("parent:end"); });
}

View DelayedDragApp() {
  return Text("delayed drag")
      .With(
          huxerui::Frame{120.0F, 60.0F},
          DragGesture{.minimum_press_duration = std::chrono::duration<double>{0.4}}
      )
      .On<DragEvents::Started>([](const DragEvent& event) { drag_events.push_back(event); })
      .On<DragEvents::Changed>([](const DragEvent& event) { drag_events.push_back(event); });
}

View ConfigurableDragApp() {
  auto minimum = UseState(10.0F);
  drag_minimum = minimum;
  return Text("configurable drag")
      .With(
          huxerui::Frame{120.0F, 60.0F},
          DragGesture{.minimum_distance = minimum.Get()}
      )
      .On<DragEvents::Started>([](const DragEvent& event) { drag_events.push_back(event); });
}

View MovingDragApp() {
  auto offset = UseState(Point{});
  moving_drag_offset = offset;
  return Text("moving drag")
      .With(
          huxerui::Frame{120.0F, 60.0F},
          Offset(offset.Get()),
          DragGesture{}
      )
      .On<DragEvents::Changed>([offset](const DragEvent& event) {
        drag_events.push_back(event);
        offset = event.translation;
      });
}

View NestedDragApp() {
  return Column {
    Text("child")
        .With(huxerui::Frame{100.0F, 40.0F}, DragGesture{})
        .On<DragEvents::Started>([](const DragEvent&) { gesture_events.emplace_back("child"); }),
  }.With(huxerui::Frame{120.0F, 60.0F}, DragGesture{})
      .On<DragEvents::Started>([](const DragEvent&) { gesture_events.emplace_back("parent"); });
}

View DisabledDragApp() {
  return Text("disabled drag")
      .With(huxerui::Frame{120.0F, 60.0F}, DragGesture{}, Enabled(false))
      .On<DragEvents::Started>([](const DragEvent&) { gesture_events.emplace_back("started"); });
}

View GestureLifecycleApp() {
  auto enabled = UseState(true);
  auto modifier_present = UseState(true);
  gesture_target_enabled = enabled;
  gesture_modifier_present = modifier_present;

  View target = Text("lifecycle drag").With(huxerui::Frame{120.0F, 60.0F}, Enabled(enabled.Get()));
  if (modifier_present.Get()) {
    target = std::move(target).With(DragGesture{});
  }
  return std::move(target)
      .On<DragEvents::Started>([](const DragEvent&) { gesture_events.emplace_back("started"); })
      .On<DragEvents::Canceled>([](const DragEvent&) {
        gesture_events.emplace_back("canceled");
        if (throw_on_gesture_cancel) {
          throw std::runtime_error("gesture cancellation failed");
        }
      })
      .On<DragEvents::Ended>([](const DragEvent&) { gesture_events.emplace_back("ended"); });
}

std::string PointerEventName(PointerEventType type) {
  switch (type) {
  case PointerEventType::Down:
    return "down";
  case PointerEventType::Move:
    return "move";
  case PointerEventType::Up:
    return "up";
  case PointerEventType::Cancel:
    return "cancel";
  }
  throw std::logic_error("HuxerUI test received an unknown pointer event type");
}

View PointerInterceptApp() {
  auto mode = UseState(0);
  auto intercept_present = UseState(true);
  pointer_intercept_mode = mode;
  pointer_intercept_present = intercept_present;

  View content = Column {
    Text("raw target")
        .With(huxerui::Frame{120.0F, 60.0F})
        .On<ViewEvents::Pointer>([](const PointerEvent& event) {
          gesture_events.push_back("raw " + PointerEventName(event.type));
        }),
  }.With(huxerui::Frame{120.0F, 60.0F}, DragGesture{})
      .On<DragEvents::Started>([](const DragEvent&) { gesture_events.emplace_back("drag started"); });
  if (intercept_present.Get()) {
    content = std::move(content).On<ViewEvents::PointerIntercept>(
        [current_mode = mode.Get()](const PointerEvent& event) {
          gesture_events.push_back("intercept " + PointerEventName(event.type));
          if (current_mode == 3 && event.type == PointerEventType::Down) {
            throw std::runtime_error("pointer intercept failed");
          }
          if (current_mode == 0) {
            return event.type == PointerEventType::Down;
          }
          if (current_mode == 1) {
            return event.type == PointerEventType::Move;
          }
          return current_mode == 4 &&
                 event.IsButtonPressed(PointerButton::Primary | PointerButton::Secondary);
        }
    );
  }
  return content;
}

View NestedPointerInterceptApp() {
  return Column {
    Text("child")
        .With(huxerui::Frame{120.0F, 60.0F})
        .On<ViewEvents::PointerIntercept>([](const PointerEvent& event) {
          gesture_events.push_back("child " + PointerEventName(event.type));
          return false;
        })
        .On<ViewEvents::Pointer>([](const PointerEvent& event) {
          if (event.type == PointerEventType::Down) {
            gesture_events.emplace_back("raw down");
          }
        }),
  }.With(huxerui::Frame{120.0F, 60.0F})
      .On<ViewEvents::PointerIntercept>([](const PointerEvent& event) {
        gesture_events.push_back("parent " + PointerEventName(event.type));
        return event.type == PointerEventType::Down;
      });
}

View PointerButtonApp() {
  return Column {
    Button("target")
        .With(huxerui::Frame{60.0F, 60.0F})
        .On<ViewEvents::Pointer>([](const PointerEvent& event) {
          if (event.type == PointerEventType::Move) {
            return;
          }
          gesture_events.push_back("raw " + PointerEventName(event.type));
          pointer_events.push_back(event);
        })
        .On<ViewEvents::ContextMenuRequested>([](Point position) {
          gesture_events.emplace_back("child context");
          context_menu_positions.push_back(position);
        })
        .OnClick([] { ++gesture_clicks; }),
  }.With(huxerui::Frame{120.0F, 60.0F})
      .On<ViewEvents::ContextMenuRequested>([](Point) { gesture_events.emplace_back("parent context"); });
}

void Pointer(UiWindow& runtime, PointerEventType type, std::int64_t pointer_id, Point position,
             PointerDeviceKind device = PointerDeviceKind::Mouse) {
  runtime.HandlePointerEvent({type, pointer_id, position, device});
}

void Pointer(UiWindow& runtime, PointerEventType type, std::int64_t pointer_id, Point position,
             PointerButton changed_button, PointerButton pressed_buttons) {
  runtime.HandlePointerEvent({type, pointer_id, position, PointerDeviceKind::Mouse, changed_button, pressed_buttons});
}

void ResetGestureEvents() {
  gesture_events.clear();
  drag_events.clear();
  transform_events.clear();
  canceled_pointer_events.clear();
  pointer_events.clear();
  context_menu_positions.clear();
  gesture_clicks = 0;
  pointer_cancels = 0;
  throw_on_transform_started = false;
}

} // namespace

TEST_CASE("PointerButton masks report changed and pressed buttons") {
  const PointerButton chord = PointerButton::Primary | PointerButton::Secondary;
  REQUIRE((chord & PointerButton::Primary) == PointerButton::Primary);
  REQUIRE((chord & PointerButton::Middle) == PointerButton::None);

  const PointerEvent event{
      PointerEventType::Move,
      1,
      {10.0F, 20.0F},
      PointerDeviceKind::Mouse,
      PointerButton::None,
      chord,
  };
  REQUIRE(event.IsButtonPressed(PointerButton::Primary));
  REQUIRE(event.IsButtonPressed(chord));
  REQUIRE_FALSE(event.IsButtonPressed(PointerButton::Middle));
  REQUIRE_FALSE(event.IsButtonPressed(PointerButton::None));
}

TEST_CASE("Secondary pointer requests the deepest context menu after raw Up") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{PointerButtonApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  REQUIRE(runtime.HasContextMenuHandler({20.0F, 30.0F}));
  Pointer(runtime, PointerEventType::Down, 50, {20.0F, 30.0F}, PointerButton::Secondary,
          PointerButton::Secondary);
  Pointer(runtime, PointerEventType::Up, 50, {24.0F, 32.0F}, PointerButton::Secondary, PointerButton::None);

  REQUIRE(gesture_events == std::vector<std::string>{"raw down", "raw up", "child context"});
  REQUIRE(gesture_clicks == 0);
  REQUIRE(context_menu_positions == std::vector<Point>{{24.0F, 32.0F}});
  REQUIRE(pointer_events.size() == 2);
  REQUIRE(pointer_events[0].changed_button == PointerButton::Secondary);
  REQUIRE(pointer_events[0].IsButtonPressed(PointerButton::Secondary));
  REQUIRE(pointer_events[1].changed_button == PointerButton::Secondary);
  REQUIRE(pointer_events[1].pressed_buttons == PointerButton::None);
}

TEST_CASE("Middle button and mouse chords remain raw pointer input") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{PointerButtonApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 51, {20.0F, 30.0F}, PointerButton::Middle,
          PointerButton::Middle);
  Pointer(runtime, PointerEventType::Up, 51, {20.0F, 30.0F}, PointerButton::Middle, PointerButton::None);
  REQUIRE(gesture_events == std::vector<std::string>{"raw down", "raw up"});
  REQUIRE(gesture_clicks == 0);
  REQUIRE(context_menu_positions.empty());

  ResetGestureEvents();
  Pointer(runtime, PointerEventType::Down, 52, {20.0F, 30.0F}, PointerButton::Primary,
          PointerButton::Primary);
  Pointer(runtime, PointerEventType::Down, 52, {20.0F, 30.0F}, PointerButton::Secondary,
          PointerButton::Primary | PointerButton::Secondary);
  Pointer(runtime, PointerEventType::Up, 52, {20.0F, 30.0F}, PointerButton::Secondary,
          PointerButton::Primary);
  Pointer(runtime, PointerEventType::Up, 52, {20.0F, 30.0F}, PointerButton::Primary, PointerButton::None);

  REQUIRE(gesture_events ==
          std::vector<std::string>{"raw down", "raw down", "raw up", "raw up"});
  REQUIRE(gesture_clicks == 0);
  REQUIRE(context_menu_positions.empty());
}

TEST_CASE("Context menu candidate does not transfer to an ancestor") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{PointerButtonApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 54, {20.0F, 30.0F}, PointerButton::Secondary,
          PointerButton::Secondary);
  Pointer(runtime, PointerEventType::Up, 54, {90.0F, 30.0F}, PointerButton::Secondary, PointerButton::None);

  REQUIRE(gesture_events == std::vector<std::string>{"raw down", "raw up"});
  REQUIRE(context_menu_positions.empty());
}

TEST_CASE("Plain view with only ContextMenuRequested receives right click without stealing left click") {
  ResetGestureEvents();
  View (*app)() = []() -> View {
    return Column {
      Row {
        Text("cell"),
      }.With(huxerui::Frame{60.0F, 60.0F})
          .On<ViewEvents::ContextMenuRequested>([](Point position) {
            gesture_events.emplace_back("plain child context");
            context_menu_positions.push_back(position);
          }),
    }.With(huxerui::Frame{120.0F, 60.0F})
        .OnClick([] {
          ++gesture_clicks;
          gesture_events.emplace_back("parent click");
        });
  };

  TestPlatform platform;
  UiWindow runtime{app, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  REQUIRE(runtime.HasContextMenuHandler({20.0F, 30.0F}));

  Pointer(runtime, PointerEventType::Down, 60, {20.0F, 30.0F}, PointerButton::Primary, PointerButton::Primary);
  Pointer(runtime, PointerEventType::Up, 60, {20.0F, 30.0F}, PointerButton::Primary, PointerButton::None);
  REQUIRE(gesture_events == std::vector<std::string>{"parent click"});
  REQUIRE(gesture_clicks == 1);

  Pointer(runtime, PointerEventType::Down, 61, {20.0F, 30.0F}, PointerButton::Secondary, PointerButton::Secondary);
  Pointer(runtime, PointerEventType::Up, 61, {22.0F, 32.0F}, PointerButton::Secondary, PointerButton::None);
  REQUIRE(gesture_events == std::vector<std::string>{"parent click", "plain child context"});
  REQUIRE(gesture_clicks == 1);
  REQUIRE(context_menu_positions == std::vector<Point>{{22.0F, 32.0F}});
}

TEST_CASE("A context menu overlay passes primary clicks and wheel input to the sibling behind it") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    return Stack {
      Row {}.With(huxerui::Frame{100.0F, 100.0F})
          .OnClick([] { ++gesture_clicks; })
          .On<ViewEvents::ScrollInput>([](const ScrollInputEvent&) { return true; }),
      Row {}.With(huxerui::Frame{100.0F, 100.0F})
          .On<ViewEvents::ContextMenuRequested>([](Point position) { context_menu_positions.push_back(position); }),
    };
  }, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  const Point point{30.0F, 30.0F};
  REQUIRE(runtime.HasContextMenuHandler(point));
  Pointer(runtime, PointerEventType::Down, 1, point, PointerButton::Primary, PointerButton::Primary);
  Pointer(runtime, PointerEventType::Up, 1, point, PointerButton::Primary, PointerButton::None);
  CHECK(gesture_clicks == 1);
  CHECK(runtime.HandleScrollInput({.position = point, .delta_y = 40.0F}) == Point{0.0F, 40.0F});

  Pointer(runtime, PointerEventType::Down, 2, point, PointerButton::Secondary, PointerButton::Secondary);
  REQUIRE(context_menu_positions.empty());
  Pointer(runtime, PointerEventType::Up, 2, point, PointerButton::Secondary, PointerButton::None);
  REQUIRE(context_menu_positions == std::vector<Point>{point});
  REQUIRE(gesture_clicks == 1);
}

TEST_CASE("Keyboard context menu uses the focused View center") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{PointerButtonApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 53, {10.0F, 10.0F}, PointerButton::Primary,
          PointerButton::Primary);
  Pointer(runtime, PointerEventType::Up, 53, {10.0F, 10.0F}, PointerButton::Primary, PointerButton::None);
  ResetGestureEvents();
  runtime.HandleKeyEvent({KeyEventType::Down, Key::F10, {}, {.shift = true}});

  REQUIRE(gesture_events == std::vector<std::string>{"child context"});
  REQUIRE(context_menu_positions == std::vector<Point>{{30.0F, 30.0F}});

  ResetGestureEvents();
  runtime.HandleKeyEvent({KeyEventType::Down, Key::ContextMenu});

  REQUIRE(gesture_events == std::vector<std::string>{"child context"});
  REQUIRE(context_menu_positions == std::vector<Point>{{30.0F, 30.0F}});
}

TEST_CASE("PointerIntercept alone receives presses and follows the pointer outside the View") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    return Text("surface").With(huxerui::Frame{100, 40}).On<ViewEvents::PointerIntercept>(
        [](const PointerEvent& event) {
          gesture_events.push_back(PointerEventName(event.type));
          return event.type == PointerEventType::Down;
        }
    );
  }, platform};
  runtime.SetWindowMetrics({.viewport = {100, 40}});
  runtime.BuildFrame();

  SECTION("Primary press") {
    const auto device = GENERATE(PointerDeviceKind::Touch, PointerDeviceKind::Mouse, PointerDeviceKind::Pen);
    Pointer(runtime, PointerEventType::Down, 1, {10, 20}, device);
    Pointer(runtime, PointerEventType::Move, 1, {120, 20}, device);
    Pointer(runtime, PointerEventType::Up, 1, {120, 20}, device);
    REQUIRE(gesture_events == std::vector<std::string>{"down", "move", "up"});
  }
  SECTION("Secondary press") {
    Pointer(runtime, PointerEventType::Down, 1, {10, 20}, PointerButton::Secondary, PointerButton::Secondary);
    Pointer(runtime, PointerEventType::Up, 1, {10, 20}, PointerButton::Secondary, PointerButton::None);
    REQUIRE(gesture_events == std::vector<std::string>{"down", "up"});
  }
}

TEST_CASE("PointerIntercept on a child leaves the parent's raw target and click intact until accepted") {
  ResetGestureEvents();
  static bool accept;
  accept = GENERATE(false, true);
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    return Column {
      Canvas([](PaintContext&, Size) {})
          .With(huxerui::Frame{100, 40})
          .On<ViewEvents::PointerIntercept>([](const PointerEvent& event) {
            gesture_events.push_back(PointerEventName(event.type));
            return accept;
          }),
    }.On<ViewEvents::Pointer>([](const PointerEvent& event) {
      gesture_events.push_back("raw " + PointerEventName(event.type));
    }).OnClick([] { gesture_events.emplace_back("click"); });
  }, platform};
  runtime.SetWindowMetrics({.viewport = {100, 40}});
  runtime.BuildFrame();
  ClickAt(runtime, {20, 20});
  if (accept) {
    REQUIRE(gesture_events == std::vector<std::string>{"down", "up"});
  } else {
    REQUIRE(gesture_events == std::vector<std::string>{"down", "raw down", "up", "raw up", "click"});
  }
}

TEST_CASE("PointerIntercept only affects enabled press targets and leaves wheel input alone") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    gesture_target_enabled = UseState(true);
    return Stack {
      Button("Behind")
          .With(huxerui::Frame{100, 40})
          .OnClick([] { ++gesture_clicks; })
          .On<ViewEvents::ScrollInput>([](const ScrollInputEvent&) { return true; }),
      Row {}.With(huxerui::Frame{100, 40}, Enabled(gesture_target_enabled))
          .On<ViewEvents::PointerIntercept>([](const PointerEvent& event) {
            gesture_events.push_back(PointerEventName(event.type));
            return true;
          }),
    };
  }, platform};
  runtime.SetWindowMetrics({.viewport = {100, 40}});
  runtime.BuildFrame();
  const Point point{20, 20};
  REQUIRE(runtime.HandleScrollInput({.position = point, .delta_y = 40}) == Point{0, 40});
  ClickAt(runtime, point);
  REQUIRE(gesture_events == std::vector<std::string>{"down", "up"});
  REQUIRE(gesture_clicks == 0);

  gesture_target_enabled = false;
  runtime.BuildFrame();
  ClickAt(runtime, point);
  REQUIRE(gesture_clicks == 1);
  REQUIRE(gesture_events.size() == 2);
}

TEST_CASE("PointerIntercept can own Down before raw delivery and retained recognizers") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{PointerInterceptApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 30, {10.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 30, {30.0F, 30.0F});
  Pointer(runtime, PointerEventType::Up, 30, {40.0F, 30.0F});

  REQUIRE((gesture_events ==
           std::vector<std::string>{"intercept down", "intercept move", "intercept up"}));
}

TEST_CASE("An accepted PointerIntercept continues receiving mouse chords") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{PointerInterceptApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 55, {10.0F, 30.0F}, PointerButton::Primary,
          PointerButton::Primary);
  Pointer(runtime, PointerEventType::Down, 55, {10.0F, 30.0F}, PointerButton::Secondary,
          PointerButton::Primary | PointerButton::Secondary);
  Pointer(runtime, PointerEventType::Move, 55, {20.0F, 30.0F}, PointerButton::None,
          PointerButton::Primary | PointerButton::Secondary);
  Pointer(runtime, PointerEventType::Up, 55, {20.0F, 30.0F}, PointerButton::Secondary,
          PointerButton::Primary);
  Pointer(runtime, PointerEventType::Up, 55, {20.0F, 30.0F}, PointerButton::Primary, PointerButton::None);

  REQUIRE((gesture_events == std::vector<std::string>{
                                 "intercept down",
                                 "intercept down",
                                 "intercept move",
                                 "intercept up",
                                 "intercept up",
                             }));
}

TEST_CASE("A pending PointerIntercept can accept a mouse chord") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{PointerInterceptApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();
  pointer_intercept_mode = 4;
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 56, {10.0F, 30.0F}, PointerButton::Primary,
          PointerButton::Primary);
  Pointer(runtime, PointerEventType::Down, 56, {10.0F, 30.0F}, PointerButton::Secondary,
          PointerButton::Primary | PointerButton::Secondary);
  Pointer(runtime, PointerEventType::Up, 56, {20.0F, 30.0F}, PointerButton::Secondary,
          PointerButton::Primary);
  Pointer(runtime, PointerEventType::Up, 56, {20.0F, 30.0F}, PointerButton::Primary, PointerButton::None);

  REQUIRE((gesture_events == std::vector<std::string>{
                                 "intercept down",
                                 "raw down",
                                 "intercept down",
                                 "raw cancel",
                                 "intercept up",
                                 "intercept up",
                             }));
}

TEST_CASE("PointerIntercept can take a pending sequence and cancel its raw target once") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{PointerInterceptApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();
  pointer_intercept_mode = 1;
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 31, {10.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 31, {30.0F, 30.0F});
  Pointer(runtime, PointerEventType::Up, 31, {40.0F, 30.0F});

  REQUIRE((gesture_events == std::vector<std::string>{
                                 "intercept down",
                                 "raw down",
                                 "intercept move",
                                 "raw cancel",
                                 "intercept up",
                             }));
}

TEST_CASE("PointerIntercept false keeps ordinary raw delivery active") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{PointerInterceptApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();
  pointer_intercept_mode = 2;
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 32, {10.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 32, {11.0F, 30.0F});
  Pointer(runtime, PointerEventType::Up, 32, {11.0F, 30.0F});

  REQUIRE((gesture_events == std::vector<std::string>{
                                 "intercept down",
                                 "raw down",
                                 "intercept move",
                                 "raw move",
                                 "intercept up",
                                 "raw up",
                             }));
}

TEST_CASE("PointerIntercept candidates resolve deepest first and cancel pending competitors") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{NestedPointerInterceptApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 33, {10.0F, 30.0F});
  Pointer(runtime, PointerEventType::Up, 33, {10.0F, 30.0F});

  REQUIRE((gesture_events == std::vector<std::string>{
                                 "child down",
                                 "parent down",
                                 "child cancel",
                                 "parent up",
                             }));
}

TEST_CASE("Removing a pending PointerIntercept cancels the raw sequence without calling the removed handler") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{PointerInterceptApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();
  pointer_intercept_mode = 2;
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 34, {10.0F, 30.0F});
  pointer_intercept_present = false;
  runtime.BuildFrame();
  Pointer(runtime, PointerEventType::Up, 34, {10.0F, 30.0F});

  REQUIRE((gesture_events == std::vector<std::string>{"intercept down", "raw down", "raw cancel"}));
}

TEST_CASE("A throwing PointerIntercept quarantines its sequence") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{PointerInterceptApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();
  pointer_intercept_mode = 3;
  runtime.BuildFrame();

  REQUIRE_THROWS_AS(Pointer(runtime, PointerEventType::Down, 35, {10.0F, 30.0F}), std::runtime_error);
  Pointer(runtime, PointerEventType::Move, 35, {20.0F, 30.0F});
  Pointer(runtime, PointerEventType::Up, 35, {20.0F, 30.0F});

  REQUIRE((gesture_events == std::vector<std::string>{"intercept down", "intercept cancel"}));
}

TEST_CASE("MultiTap shares successful taps with Click and preserves output order") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{MultiTapApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 1, {30.0F, 30.0F});
  Pointer(runtime, PointerEventType::Up, 1, {30.0F, 30.0F});
  platform.AdvanceTime(0.2);
  Pointer(runtime, PointerEventType::Down, 2, {32.0F, 30.0F});
  Pointer(runtime, PointerEventType::Up, 2, {32.0F, 30.0F});

  REQUIRE(gesture_clicks == 2);
  REQUIRE(gesture_events == std::vector<std::string>{"pointer up", "click", "pointer up", "multi 2", "click"});
}

TEST_CASE("MultiTap resets an incomplete sequence after movement cancellation") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{MultiTapApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 3, {30.0F, 30.0F});
  Pointer(runtime, PointerEventType::Up, 3, {30.0F, 30.0F});
  Pointer(runtime, PointerEventType::Down, 4, {30.0F, 30.0F});
  Pointer(runtime, PointerEventType::Up, 4, {150.0F, 30.0F});
  Pointer(runtime, PointerEventType::Down, 5, {30.0F, 30.0F});
  Pointer(runtime, PointerEventType::Up, 5, {30.0F, 30.0F});

  REQUIRE(std::ranges::none_of(gesture_events, [](const std::string& event) { return event == "multi 2"; }));
}

TEST_CASE("MultiTap recognizes an extension-only target inside a scroll view") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{ExtensionOnlyMultiTapApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 6, {30.0F, 30.0F});
  Pointer(runtime, PointerEventType::Up, 6, {30.0F, 30.0F});
  platform.AdvanceTime(0.2);
  Pointer(runtime, PointerEventType::Down, 7, {32.0F, 30.0F});
  Pointer(runtime, PointerEventType::Up, 7, {32.0F, 30.0F});

  REQUIRE(gesture_events == std::vector<std::string>{"multi 2"});
  REQUIRE(gesture_clicks == 0);
}

TEST_CASE("A rejected descendant tap falls back to an eligible ancestor") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{NestedTapFallbackApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 17, {20.0F, 20.0F});
  Pointer(runtime, PointerEventType::Up, 17, {80.0F, 20.0F});

  REQUIRE(gesture_clicks == 1);
  REQUIRE(gesture_events == std::vector<std::string>{"parent click"});
}

TEST_CASE("LongPress accepts at its deadline and owns the terminal event") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{LongPressApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 6, {30.0F, 30.0F}, PointerDeviceKind::Touch);
  platform.AdvanceTime(0.49);
  runtime.BuildFrame();
  REQUIRE(gesture_events.empty());

  platform.AdvanceTime(0.02);
  runtime.BuildFrame();
  REQUIRE(gesture_events == std::vector<std::string>{"started"});
  REQUIRE(pointer_cancels == 1);

  Pointer(runtime, PointerEventType::Up, 6, {160.0F, 30.0F}, PointerDeviceKind::Touch);
  REQUIRE(gesture_events == std::vector<std::string>{"started", "ended"});
  REQUIRE(gesture_clicks == 0);
}

TEST_CASE("LongPress rejects early release and reports cancellation only after acceptance") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{LongPressApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 7, {30.0F, 30.0F}, PointerDeviceKind::Touch);
  platform.AdvanceTime(0.2);
  Pointer(runtime, PointerEventType::Up, 7, {30.0F, 30.0F}, PointerDeviceKind::Touch);
  REQUIRE(gesture_events.empty());
  REQUIRE(gesture_clicks == 1);

  Pointer(runtime, PointerEventType::Down, 8, {30.0F, 30.0F}, PointerDeviceKind::Touch);
  platform.AdvanceTime(0.51);
  runtime.BuildFrame();
  Pointer(runtime, PointerEventType::Cancel, 8, {30.0F, 30.0F}, PointerDeviceKind::Touch);
  REQUIRE(gesture_events == std::vector<std::string>{"started", "canceled"});
}

TEST_CASE("Drag reports frozen local deltas and velocity outside its bounds") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{DragApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 9, {10.0F, 30.0F});
  platform.AdvanceTime(0.02);
  Pointer(runtime, PointerEventType::Move, 9, {30.0F, 30.0F});
  platform.AdvanceTime(0.02);
  Pointer(runtime, PointerEventType::Move, 9, {140.0F, 40.0F});
  platform.AdvanceTime(0.02);
  Pointer(runtime, PointerEventType::Up, 9, {150.0F, 45.0F});

  REQUIRE(gesture_events == std::vector<std::string>{"started", "changed", "changed", "ended"});
  REQUIRE(pointer_cancels == 1);
  REQUIRE(gesture_clicks == 0);
  REQUIRE(drag_events[1].translation == Point{20.0F, 0.0F});
  REQUIRE(drag_events[2].delta == Point{110.0F, 10.0F});
  REQUIRE(drag_events.back().position == Point{150.0F, 45.0F});
  REQUIRE(drag_events.back().velocity.x > 0.0F);
}

TEST_CASE("Delayed Drag starts with a rebased zero translation") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{DelayedDragApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 10, {20.0F, 30.0F}, PointerDeviceKind::Touch);
  Pointer(runtime, PointerEventType::Move, 10, {22.0F, 30.0F}, PointerDeviceKind::Touch);
  platform.AdvanceTime(0.41);
  runtime.BuildFrame();
  REQUIRE(drag_events.size() == 1);
  REQUIRE(drag_events.front().translation == Point{});
  REQUIRE(drag_events.front().origin == Point{22.0F, 30.0F});

  Pointer(runtime, PointerEventType::Move, 10, {32.0F, 30.0F}, PointerDeviceKind::Touch);
  REQUIRE(drag_events.back().delta == Point{10.0F, 0.0F});
}

TEST_CASE("Transform atomically owns both pointers and reports incremental geometry") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{TransformApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 30, {20.0F, 30.0F}, PointerDeviceKind::Touch);
  REQUIRE(transform_events.empty());
  Pointer(runtime, PointerEventType::Down, 31, {60.0F, 30.0F}, PointerDeviceKind::Touch);

  REQUIRE(gesture_events == std::vector<std::string>{"started"});
  REQUIRE(canceled_pointer_events.size() == 1);
  REQUIRE(canceled_pointer_events.front().type == PointerEventType::Cancel);
  REQUIRE(canceled_pointer_events.front().pointer_id == 30);
  REQUIRE(canceled_pointer_events.front().position == Point{20.0F, 30.0F});
  REQUIRE(canceled_pointer_events.front().device_kind == PointerDeviceKind::Touch);
  REQUIRE(canceled_pointer_events.front().changed_button == PointerButton::None);
  REQUIRE(canceled_pointer_events.front().pressed_buttons == PointerButton::None);
  REQUIRE(transform_events.front().pointer_count == 2);
  REQUIRE(transform_events.front().centroid == Point{40.0F, 30.0F});
  REQUIRE(transform_events.front().pan == Point{});
  REQUIRE(transform_events.front().scale == 1.0F);

  Pointer(runtime, PointerEventType::Move, 31, {80.0F, 30.0F}, PointerDeviceKind::Touch);
  REQUIRE(transform_events.back().pan == Point{10.0F, 0.0F});
  REQUIRE(transform_events.back().scale == Catch::Approx(1.5F));
  REQUIRE(transform_events.back().rotation == Catch::Approx(0.0F));

  Pointer(runtime, PointerEventType::Move, 30, {30.0F, 30.0F}, PointerDeviceKind::Touch);
  REQUIRE(transform_events.back().pan == Point{5.0F, 0.0F});
  REQUIRE(transform_events.back().scale == Catch::Approx(5.0F / 6.0F));

  Pointer(runtime, PointerEventType::Move, 31, {55.0F, 55.0F}, PointerDeviceKind::Touch);
  REQUIRE(transform_events.back().pan == Point{-12.5F, 12.5F});
  REQUIRE(transform_events.back().scale == Catch::Approx(std::sqrt(0.5F)));
  REQUIRE(transform_events.back().rotation == Catch::Approx(std::numbers::pi_v<float> / 4.0F));

  Pointer(runtime, PointerEventType::Up, 31, {55.0F, 55.0F}, PointerDeviceKind::Touch);
  REQUIRE(gesture_events ==
          std::vector<std::string>{"started", "changed", "changed", "changed", "ended"});
  REQUIRE(transform_events.back().pointer_count == 1);
  REQUIRE(pointer_cancels == 1);
  REQUIRE(gesture_clicks == 0);

  Pointer(runtime, PointerEventType::Up, 30, {30.0F, 30.0F}, PointerDeviceKind::Touch);
  REQUIRE(gesture_events ==
          std::vector<std::string>{"started", "changed", "changed", "changed", "ended"});
  REQUIRE(gesture_clicks == 0);
}

TEST_CASE("Transform rebases pointer-set changes and cancels the shared recognition once") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{TransformApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 32, {20.0F, 40.0F}, PointerDeviceKind::Touch);
  Pointer(runtime, PointerEventType::Down, 33, {60.0F, 40.0F}, PointerDeviceKind::Touch);
  Pointer(runtime, PointerEventType::Down, 34, {100.0F, 40.0F}, PointerDeviceKind::Touch);

  REQUIRE(gesture_events == std::vector<std::string>{"started", "changed"});
  REQUIRE(transform_events.back().pointer_count == 3);
  REQUIRE(transform_events.back().pan == Point{});
  REQUIRE(transform_events.back().scale == 1.0F);
  REQUIRE(transform_events.back().rotation == 0.0F);

  Pointer(runtime, PointerEventType::Up, 34, {100.0F, 40.0F}, PointerDeviceKind::Touch);
  REQUIRE(gesture_events == std::vector<std::string>{"started", "changed", "changed"});
  REQUIRE(transform_events.back().pointer_count == 2);
  REQUIRE(transform_events.back().pan == Point{});

  Pointer(runtime, PointerEventType::Cancel, 32, {20.0F, 40.0F}, PointerDeviceKind::Touch);
  Pointer(runtime, PointerEventType::Cancel, 33, {60.0F, 40.0F}, PointerDeviceKind::Touch);
  REQUIRE(gesture_events == std::vector<std::string>{"started", "changed", "changed", "canceled"});
  REQUIRE(transform_events.back().pointer_count == 2);
}

TEST_CASE("Transform does not combine pointers from different device kinds") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{TransformApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 35, {20.0F, 40.0F}, PointerDeviceKind::Touch);
  Pointer(runtime, PointerEventType::Down, 36, {60.0F, 40.0F}, PointerDeviceKind::Pen);
  Pointer(runtime, PointerEventType::Up, 36, {60.0F, 40.0F}, PointerDeviceKind::Pen);
  Pointer(runtime, PointerEventType::Up, 35, {20.0F, 40.0F}, PointerDeviceKind::Touch);

  REQUIRE(transform_events.empty());
  REQUIRE(gesture_clicks == 2);
}

TEST_CASE("Disabling an active Transform cancels its shared recognition once") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{TransformLifecycleApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 37, {20.0F, 40.0F}, PointerDeviceKind::Touch);
  Pointer(runtime, PointerEventType::Down, 38, {60.0F, 40.0F}, PointerDeviceKind::Touch);
  REQUIRE(gesture_events == std::vector<std::string>{"started"});

  gesture_target_enabled = false;
  runtime.BuildFrame();
  REQUIRE(gesture_events == std::vector<std::string>{"started", "canceled"});

  Pointer(runtime, PointerEventType::Move, 37, {30.0F, 40.0F}, PointerDeviceKind::Touch);
  Pointer(runtime, PointerEventType::Cancel, 37, {30.0F, 40.0F}, PointerDeviceKind::Touch);
  Pointer(runtime, PointerEventType::Cancel, 38, {60.0F, 40.0F}, PointerDeviceKind::Touch);
  REQUIRE(gesture_events == std::vector<std::string>{"started", "canceled"});
}

TEST_CASE("A throwing Transform handler quarantines every owned pointer") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{TransformApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 39, {20.0F, 40.0F}, PointerDeviceKind::Touch);
  throw_on_transform_started = true;
  REQUIRE_THROWS_AS(
      Pointer(runtime, PointerEventType::Down, 40, {60.0F, 40.0F}, PointerDeviceKind::Touch),
      std::runtime_error
  );
  throw_on_transform_started = false;

  REQUIRE(gesture_events == std::vector<std::string>{"started", "canceled"});
  Pointer(runtime, PointerEventType::Move, 39, {30.0F, 40.0F}, PointerDeviceKind::Touch);
  Pointer(runtime, PointerEventType::Move, 40, {70.0F, 40.0F}, PointerDeviceKind::Touch);
  Pointer(runtime, PointerEventType::Cancel, 39, {30.0F, 40.0F}, PointerDeviceKind::Touch);
  Pointer(runtime, PointerEventType::Cancel, 40, {70.0F, 40.0F}, PointerDeviceKind::Touch);
  REQUIRE(gesture_events == std::vector<std::string>{"started", "canceled"});
}

TEST_CASE("Gesture defaults are snapshotted from UiWindow") {
  ResetGestureEvents();
  TestPlatform platform;
  GestureSettings settings;
  settings.pointer_slop = 20.0F;
  platform.gesture_defaults = settings;
  UiWindow runtime{DragApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 11, {10.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 11, {25.0F, 30.0F});
  REQUIRE(drag_events.empty());
  Pointer(runtime, PointerEventType::Move, 11, {35.0F, 30.0F});
  REQUIRE_FALSE(drag_events.empty());
}

TEST_CASE("An active Drag snapshots its modifier configuration across compatible reconciliation") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{ConfigurableDragApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 12, {10.0F, 30.0F});
  drag_minimum = 100.0F;
  runtime.BuildFrame();
  Pointer(runtime, PointerEventType::Move, 12, {25.0F, 30.0F});
  REQUIRE(drag_events.size() == 1);
  Pointer(runtime, PointerEventType::Up, 12, {25.0F, 30.0F});

  drag_events.clear();
  Pointer(runtime, PointerEventType::Down, 13, {10.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 13, {25.0F, 30.0F});
  REQUIRE(drag_events.empty());
}

TEST_CASE("Drag keeps its frozen local coordinates while its target moves") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{MovingDragApp, platform};
  runtime.SetWindowMetrics({.viewport = {180.0F, 80.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 14, {10.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 14, {30.0F, 30.0F});
  runtime.BuildFrame();
  REQUIRE(moving_drag_offset.Get() == Point{20.0F, 0.0F});
  Pointer(runtime, PointerEventType::Move, 14, {50.0F, 30.0F});
  REQUIRE(drag_events.back().translation == Point{40.0F, 0.0F});
}

TEST_CASE("Nested gestures resolve in deterministic deepest-node order") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{NestedDragApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 15, {10.0F, 20.0F});
  Pointer(runtime, PointerEventType::Move, 15, {30.0F, 20.0F});

  REQUIRE(gesture_events == std::vector<std::string>{"child"});
}

TEST_CASE("Disabled nodes do not create gesture recognizers") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{DisabledDragApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 16, {10.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 16, {30.0F, 30.0F});

  REQUIRE(gesture_events.empty());
}

TEST_CASE("Disabling an active gesture cancels it before later pointer delivery") {
  ResetGestureEvents();
  throw_on_gesture_cancel = false;
  TestPlatform platform;
  UiWindow runtime{GestureLifecycleApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 18, {10.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 18, {30.0F, 30.0F});
  gesture_target_enabled = false;
  runtime.BuildFrame();
  Pointer(runtime, PointerEventType::Up, 18, {40.0F, 30.0F});

  REQUIRE(gesture_events == std::vector<std::string>{"started", "canceled"});
}

TEST_CASE("Removing an active gesture quarantines the sequence without calling an unmounted handler") {
  ResetGestureEvents();
  throw_on_gesture_cancel = false;
  TestPlatform platform;
  UiWindow runtime{GestureLifecycleApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 19, {10.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 19, {30.0F, 30.0F});
  gesture_modifier_present = false;
  runtime.BuildFrame();
  Pointer(runtime, PointerEventType::Up, 19, {40.0F, 30.0F});

  REQUIRE(gesture_events == std::vector<std::string>{"started"});
}

TEST_CASE("A throwing cancellation handler cannot keep gesture ownership live") {
  ResetGestureEvents();
  throw_on_gesture_cancel = false;
  TestPlatform platform;
  UiWindow runtime{GestureLifecycleApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  runtime.BuildFrame();

  Pointer(runtime, PointerEventType::Down, 20, {10.0F, 30.0F});
  Pointer(runtime, PointerEventType::Move, 20, {30.0F, 30.0F});
  throw_on_gesture_cancel = true;
  REQUIRE_THROWS_AS(runtime.HandlePointerEvent({PointerEventType::Cancel, 20, {30.0F, 30.0F}}), std::runtime_error);
  throw_on_gesture_cancel = false;
  Pointer(runtime, PointerEventType::Up, 20, {40.0F, 30.0F});

  REQUIRE(gesture_events == std::vector<std::string>{"started", "canceled"});
}

TEST_CASE("Gesture declarations and platform defaults reject invalid values") {
  TestPlatform platform;
  UiWindow invalid_multi_tap{
      [] { return Text("invalid").With(MultiTapGesture{.count = 1}); },
      platform,
  };
  invalid_multi_tap.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  REQUIRE_THROWS_AS(invalid_multi_tap.BuildFrame(), std::invalid_argument);

  TestPlatform invalid_platform;
  GestureSettings invalid_settings;
  invalid_settings.pointer_slop = std::numeric_limits<float>::quiet_NaN();
  invalid_platform.gesture_defaults = invalid_settings;
  REQUIRE_THROWS_AS(UiWindow(DragApp, invalid_platform), std::logic_error);
}

TEST_CASE("Trackpad TransformInput drives TransformGesture with frozen local coordinates") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{TrackpadTransformApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 180.0F}});
  runtime.BuildFrame();

  // Misses the translated canvas.
  REQUIRE_FALSE(runtime.HandleTransformInput({
      TransformInputPhase::Begin, {10.0F, 10.0F}, {}, 1.0F, 0.0F, PointerDeviceKind::Trackpad, {},
  }));
  REQUIRE(gesture_events.empty());

  // Begin with an initial non-identity scale emits Started (identity) followed by Changed (delta).
  REQUIRE(runtime.HandleTransformInput({
      TransformInputPhase::Begin, {90.0F, 60.0F}, {}, 1.25F, 0.0F, PointerDeviceKind::Trackpad, {},
  }));
  REQUIRE(gesture_events == std::vector<std::string>{"started", "changed"});
  REQUIRE(transform_events[0].device_kind == PointerDeviceKind::Trackpad);
  REQUIRE(transform_events[0].pointer_count == 0U);
  REQUIRE(transform_events[0].centroid == Point{50.0F, 40.0F});
  REQUIRE(transform_events[0].window_centroid == Point{90.0F, 60.0F});
  REQUIRE(transform_events[0].scale == Catch::Approx(1.0F));
  REQUIRE(transform_events[1].scale == Catch::Approx(1.25F));

  // Moving the node mid-gesture keeps the frozen node-to-window transform from Begin.
  trackpad_offset_x = 120.0F;
  trackpad_offset_y = 70.0F;
  runtime.BuildFrame();
  REQUIRE(runtime.HandleTransformInput({
      TransformInputPhase::Update, {95.0F, 65.0F}, {4.0F, -2.0F}, 0.8F, 0.25F, PointerDeviceKind::Trackpad, {},
  }));
  REQUIRE(gesture_events == std::vector<std::string>{"started", "changed", "changed"});
  REQUIRE(transform_events.back().centroid == Point{55.0F, 45.0F});
  REQUIRE(transform_events.back().window_centroid == Point{95.0F, 65.0F});
  REQUIRE(transform_events.back().pan == Point{4.0F, -2.0F});
  REQUIRE(transform_events.back().scale == Catch::Approx(0.8F));
  REQUIRE(transform_events.back().rotation == Catch::Approx(0.25F));

  REQUIRE(runtime.HandleTransformInput({
      TransformInputPhase::End, {95.0F, 65.0F}, {}, 1.0F, 0.0F, PointerDeviceKind::Trackpad, {},
  }));
  REQUIRE(gesture_events == std::vector<std::string>{"started", "changed", "changed", "ended"});
  REQUIRE(transform_events.back().scale == Catch::Approx(1.0F));
  REQUIRE(transform_events.back().rotation == Catch::Approx(0.0F));

  // Further updates without Begin are ignored.
  REQUIRE_FALSE(runtime.HandleTransformInput({
      TransformInputPhase::Update, {95.0F, 65.0F}, {}, 1.5F, 0.0F, PointerDeviceKind::Trackpad, {},
  }));
}

TEST_CASE("Trackpad TransformInput resolves deepest enabled target and handles lifecycle termination") {
  ResetGestureEvents();
  trackpad_targets.clear();
  TestPlatform platform;
  UiWindow runtime{TrackpadNestedTransformApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 120.0F}});
  runtime.BuildFrame();

  // Deepest enabled target wins.
  REQUIRE(runtime.HandleTransformInput({
      TransformInputPhase::Begin, {20.0F, 20.0F}, {}, 1.0F, 0.0F, PointerDeviceKind::Trackpad, {},
  }));
  REQUIRE(trackpad_targets == std::vector<std::string>{"child:start"});

  // Disabling the active target cancels it once during frame reconciliation.
  trackpad_child_enabled = false;
  runtime.BuildFrame();
  REQUIRE(trackpad_targets == std::vector<std::string>{"child:start", "child:cancel"});
  REQUIRE_FALSE(runtime.HandleTransformInput({
      TransformInputPhase::Update, {20.0F, 20.0F}, {}, 1.2F, 0.0F, PointerDeviceKind::Trackpad, {},
  }));

  // While child is disabled, a new Begin falls back to the enabled ancestor.
  REQUIRE(runtime.HandleTransformInput({
      TransformInputPhase::Begin, {20.0F, 20.0F}, {}, 1.0F, 0.0F, PointerDeviceKind::Trackpad, {},
  }));
  REQUIRE(runtime.HandleTransformInput({
      TransformInputPhase::End, {20.0F, 20.0F}, {}, 1.0F, 0.0F, PointerDeviceKind::Trackpad, {},
  }));
  REQUIRE(trackpad_targets == std::vector<std::string>{"child:start", "child:cancel", "parent:start", "parent:end"});

  // Removing TransformGesture from an active target ends it silently without calling the removed handler.
  trackpad_child_enabled = true;
  runtime.BuildFrame();
  REQUIRE(runtime.HandleTransformInput({
      TransformInputPhase::Begin, {20.0F, 20.0F}, {}, 1.0F, 0.0F, PointerDeviceKind::Trackpad, {},
  }));
  trackpad_keep_child_modifier = false;
  runtime.BuildFrame();
  REQUIRE_FALSE(runtime.HandleTransformInput({
      TransformInputPhase::Update, {20.0F, 20.0F}, {}, 1.5F, 0.0F, PointerDeviceKind::Trackpad, {},
  }));
  REQUIRE(trackpad_targets ==
          std::vector<std::string>{"child:start", "child:cancel", "parent:start", "parent:end", "child:start"});
}

TEST_CASE("Trackpad TransformInput rejects invalid payloads and quarantines throwing handlers") {
  ResetGestureEvents();
  TestPlatform platform;
  UiWindow runtime{TransformApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});
  runtime.BuildFrame();

  REQUIRE_THROWS_AS(
      runtime.HandleTransformInput({TransformInputPhase::Begin, {10.0F, 10.0F}, {}, 0.0F, 0.0F}),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(
      runtime.HandleTransformInput({TransformInputPhase::Begin, {10.0F, 10.0F}, {}, -1.0F, 0.0F}),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(
      runtime.HandleTransformInput(
          {TransformInputPhase::Begin, {std::numeric_limits<float>::quiet_NaN(), 10.0F}, {}, 1.0F, 0.0F}
      ),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(
      runtime.HandleTransformInput(
          {static_cast<TransformInputPhase>(99), {10.0F, 10.0F}, {}, 1.0F, 0.0F}
      ),
      std::invalid_argument
  );

  throw_on_transform_started = true;
  REQUIRE_THROWS_AS(
      runtime.HandleTransformInput({TransformInputPhase::Begin, {40.0F, 40.0F}, {}, 1.2F, 0.0F}),
      std::runtime_error
  );
  throw_on_transform_started = false;
  REQUIRE_FALSE(runtime.HandleTransformInput({TransformInputPhase::Update, {40.0F, 40.0F}, {}, 1.3F, 0.0F}));
}

} // namespace huxerui::test
