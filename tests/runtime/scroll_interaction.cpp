#include "runtime_test_support.h"

#include <algorithm>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace huxerui::test {
namespace {

ScrollController drag_scroll;
ScrollController configured_drag_scroll;
ScrollPhysics configured_scroll_physics;
ScrollController horizontal_drag_scroll;
ScrollController nested_outer_scroll;
ScrollController nested_inner_scroll;
State<bool> alternate_scroll_bar_style;
int drag_item_clicks = 0;
int drag_item_cancels = 0;

std::optional<detail::ScrollBarGeometry> FindScrollBarGeometry(const detail::MountedNode& node) {
  if (auto geometry = detail::ResolveScrollBarGeometry(node, detail::ScrollAxis(node))) {
    return geometry;
  }
  for (const auto& child : node.children) {
    if (auto geometry = FindScrollBarGeometry(*child)) {
      return geometry;
    }
  }
  return std::nullopt;
}

View DragScrollApp() {
  auto scroll = UseScrollController();
  drag_scroll = scroll;
  return VirtualList(
             std::size_t{100},
             [](std::size_t index) {
               return Button(std::to_string(index))
                   .With(huxerui::Frame{100.0F, 40.0F})
                   .On<ViewEvents::Pointer>([](const PointerEvent& event) {
                     if (event.type == PointerEventType::Cancel) {
                       ++drag_item_cancels;
                     }
                   })
                   .OnClick([] { ++drag_item_clicks; })
                   .Key(index);
             }
  )
      .ItemExtent(40.0F)
      .Controller(scroll)
      .With(huxerui::ScrollBar{});
}

View ConfiguredDragScrollApp() {
  auto scroll = UseScrollController();
  configured_drag_scroll = scroll;
  return VirtualList(
             std::size_t{100},
             [](std::size_t index) {
               return Text(std::to_string(index)).With(huxerui::Frame{100.0F, 40.0F}).Key(index);
             }
  )
      .ItemExtent(40.0F)
      .Controller(scroll)
      .With(configured_scroll_physics);
}

View ThemedScrollBarApp() {
  ThemeDefinition definition;
  definition.Set(huxerui::ScrollBarStyle{
      .thickness = 9.0F,
      .minimum_thumb_extent = 30.0F,
      .margin = 4.0F,
      .corner_radius = 4.5F,
      .fade_in_duration = 0.1F,
      .fade_out_delay = 0.6F,
      .fade_out_duration = 0.2F,
      .track_color = Color::Transparent(),
      .thumb_color = Color::Rgb(200, 80, 60, 0.75F),
  });
  return Theme {std::move(definition), Scope(DragScrollApp)};
}

View FlatDarkScrollBarApp() {
  return huxerui::FlatDarkTheme {Scope(DragScrollApp)};
}

View DynamicScrollBarApp() {
  auto alternate = UseState(false);
  alternate_scroll_bar_style = alternate;
  ScrollBarStyle style = ScrollBarStyle::Default();
  style.thickness = alternate.Get() ? 11.0F : 7.0F;
  style.corner_radius = style.thickness * 0.5F;
  ThemeDefinition definition;
  definition.Set(style);
  return Theme {std::move(definition), Scope(DragScrollApp)};
}

View HorizontalDragScrollApp() {
  auto scroll = UseScrollController();
  horizontal_drag_scroll = scroll;
  return VirtualList(
             std::size_t{100},
             [](std::size_t index) { return Text(std::to_string(index)).With(huxerui::Frame{40.0F, 40.0F}).Key(index); }
  )
      .ScrollAxis(Axis::Horizontal)
      .ItemExtent(40.0F)
      .Controller(scroll)
      .With(huxerui::ScrollBar{});
}

View NestedDragScrollApp() {
  auto outer = UseScrollController();
  auto inner = UseScrollController();
  nested_outer_scroll = outer;
  nested_inner_scroll = inner;

  return ScrollView{
      Column{
          Text("Header").With(huxerui::Frame{100.0F, 40.0F}),
          ScrollView{
              Column{
                  Text("0").With(huxerui::Frame{100.0F, 20.0F}),
                  Text("1").With(huxerui::Frame{100.0F, 20.0F}),
                  Text("2").With(huxerui::Frame{100.0F, 20.0F}),
                  Text("3").With(huxerui::Frame{100.0F, 20.0F}),
                  Text("4").With(huxerui::Frame{100.0F, 20.0F}),
                  Text("5").With(huxerui::Frame{100.0F, 20.0F}),
                  Text("6").With(huxerui::Frame{100.0F, 20.0F}),
                  Text("7").With(huxerui::Frame{100.0F, 20.0F}),
                  Text("8").With(huxerui::Frame{100.0F, 20.0F}),
                  Text("9").With(huxerui::Frame{100.0F, 20.0F}),
              },
          }
              .Controller(inner)
              .With(huxerui::Frame{100.0F, 60.0F}, huxerui::ScrollBar{}),
          Text("Footer").With(huxerui::Frame{100.0F, 200.0F}),
      },
  }
      .Controller(outer);
}

View ShortScrollBarApp() {
  return ScrollView{
      Text("Short").With(huxerui::Frame{100.0F, 40.0F}),
  }
      .With(huxerui::ScrollBar{});
}

void Fling(UiWindow& runtime, TestPlatform& platform, Point from, Point to) {
  const Point middle{(from.x + to.x) * 0.5F, (from.y + to.y) * 0.5F};
  runtime.HandlePointerEvent({PointerEventType::Down, 60, from, PointerDeviceKind::Touch});
  platform.AdvanceTime(0.016);
  runtime.HandlePointerEvent({PointerEventType::Move, 60, middle, PointerDeviceKind::Touch});
  platform.AdvanceTime(0.016);
  runtime.HandlePointerEvent({PointerEventType::Move, 60, to, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 60, to, PointerDeviceKind::Touch});
  runtime.BuildFrame();
  platform.AdvanceTime(0.016);
  runtime.BuildFrame();
}

} // namespace

TEST_CASE("TestPointerDragScrollingAndClickArbitration") {
  drag_item_clicks = 0;
  drag_item_cancels = 0;

  TestPlatform platform;
  UiWindow runtime{DragScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          20,
          {50.0F, 20.0F},
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Move,
          20,
          {50.0F, 16.0F},
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          20,
          {50.0F, 16.0F},
      }
  );
  REQUIRE(drag_item_clicks == 1);
  REQUIRE(drag_item_cancels == 0);
  REQUIRE(drag_scroll.Offset() == 0.0F);

  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          21,
          {50.0F, 20.0F},
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Move,
          21,
          {50.0F, 30.0F},
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          21,
          {50.0F, 30.0F},
      }
  );
  REQUIRE(drag_item_clicks == 2);
  REQUIRE(drag_item_cancels == 0);
  REQUIRE(drag_scroll.Offset() == 0.0F);

  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          22,
          {50.0F, 20.0F},
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Move,
          22,
          {50.0F, 10.0F},
      }
  );
  REQUIRE(drag_scroll.Offset() == 10.0F);
  REQUIRE(drag_item_cancels == 1);
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Move,
          22,
          {50.0F, 0.0F},
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          22,
          {50.0F, 0.0F},
      }
  );
  REQUIRE(drag_scroll.Offset() == 20.0F);
  REQUIRE(drag_item_clicks == 2);

  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->scroll_state->offset_y == 20.0F);
}

TEST_CASE("TestTouchDragContinuesWithMomentumAndCancelsOnPress") {
  const auto device = GENERATE(PointerDeviceKind::Touch, PointerDeviceKind::Mouse, PointerDeviceKind::Pen);
  TestPlatform platform;
  UiWindow runtime{DragScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100, 100}});
  runtime.BuildFrame();
  Fling(runtime, platform, {50, 30}, {50, 10});
  const float moving_offset = drag_scroll.Offset();
  REQUIRE(moving_offset > 20);

  drag_item_clicks = 0;
  drag_item_cancels = 0;
  runtime.HandlePointerEvent({PointerEventType::Down, 61, {50, 30}, device});
  platform.AdvanceTime(0.05);
  runtime.BuildFrame();
  REQUIRE(drag_scroll.Offset() == moving_offset);
  REQUIRE(drag_item_cancels == 0);

  SECTION("Only a touch release consumes the stopping tap") {
    runtime.HandlePointerEvent({PointerEventType::Up, 61, {50, 30}, device});
    REQUIRE(drag_item_cancels == (device == PointerDeviceKind::Touch ? 1 : 0));
    REQUIRE(drag_item_clicks == (device == PointerDeviceKind::Touch ? 0 : 1));
  }
  SECTION("A host cancellation is delivered once") {
    runtime.HandlePointerEvent({PointerEventType::Cancel, 61, {50, 30}, device});
    REQUIRE(drag_item_cancels == 1);
    REQUIRE(drag_item_clicks == 0);
  }

  const int clicks = drag_item_clicks;
  runtime.HandlePointerEvent({PointerEventType::Down, 61, {50, 30}, device});
  runtime.HandlePointerEvent({PointerEventType::Up, 61, {50, 30}, device});
  REQUIRE(drag_item_clicks == clicks + 1);
}

TEST_CASE("Stopping momentum leaves touch gestures free to take ownership") {
  static std::vector<std::string> events;
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    drag_scroll = UseScrollController();
    return ScrollView {
      Button("Item")
          .With(huxerui::Frame{100, 600}, MultiTapGesture{}, LongPressGesture{}, TransformGesture{})
          .OnClick([] { events.emplace_back("click"); })
          .On<MultiTapEvents::Recognized>([](const MultiTapEvent&) { events.emplace_back("double"); })
          .On<LongPressEvents::Started>([](const LongPressEvent&) { events.emplace_back("long press"); })
          .On<LongPressEvents::Ended>([](const LongPressEvent&) { events.emplace_back("released"); })
          .On<TransformEvents::Started>([](const TransformEvent&) { events.emplace_back("transform"); })
          .On<TransformEvents::Ended>([](const TransformEvent&) { events.emplace_back("ended"); }),
    }.Controller(drag_scroll);
  }, platform};
  runtime.SetWindowMetrics({.viewport = {100, 100}});
  runtime.BuildFrame();
  Fling(runtime, platform, {50, 70}, {50, 50});
  const float offset = drag_scroll.Offset();
  REQUIRE(offset > 20);
  events.clear();

  const auto touch = [&](PointerEventType type, std::int64_t id, Point point) {
    runtime.HandlePointerEvent({type, id, point, PointerDeviceKind::Touch});
  };
  touch(PointerEventType::Down, 1, {20, 50});
  SECTION("The stopping tap does not count toward a double tap") {
    touch(PointerEventType::Up, 1, {20, 50});
    REQUIRE(events.empty());
    touch(PointerEventType::Down, 1, {20, 50});
    touch(PointerEventType::Up, 1, {20, 50});
    REQUIRE(events == std::vector<std::string>{"click"});
    touch(PointerEventType::Down, 1, {20, 50});
    touch(PointerEventType::Up, 1, {20, 50});
    REQUIRE(events == std::vector<std::string>{"click", "double", "click"});
  }
  SECTION("The same finger can resume dragging") {
    touch(PointerEventType::Move, 1, {20, 30});
    touch(PointerEventType::Up, 1, {20, 30});
    REQUIRE(drag_scroll.Offset() == offset + 20);
    REQUIRE(events.empty());
  }
  SECTION("A long press completes normally") {
    platform.AdvanceTime(0.6);
    runtime.BuildFrame();
    touch(PointerEventType::Up, 1, {20, 50});
    REQUIRE(events == std::vector<std::string>{"long press", "released"});
  }
  SECTION("A second finger can start a transform") {
    touch(PointerEventType::Down, 2, {60, 50});
    touch(PointerEventType::Move, 2, {80, 50});
    touch(PointerEventType::Up, 2, {80, 50});
    touch(PointerEventType::Up, 1, {20, 50});
    REQUIRE(events == std::vector<std::string>{"transform", "ended"});
  }
}

TEST_CASE("A touch stops all moving axes on its route without consuming unrelated taps") {
  const auto end = GENERATE(Point{50, 70}, Point{70, 50}, Point{50, 50});
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    drag_scroll = UseScrollController();
    horizontal_drag_scroll = UseScrollController();
    return Row {
      ScrollView {
        Text("Content").With(huxerui::Frame{500, 500}).OnClick([] { ++drag_item_clicks; }),
      }.ScrollBothAxes()
          .Controller(Axis::Horizontal, horizontal_drag_scroll)
          .Controller(Axis::Vertical, drag_scroll)
          .With(huxerui::Frame{100, 100}),
      Button("Other").With(huxerui::Frame{100, 100}).OnClick([] { ++drag_item_clicks; }),
    };
  }, platform};
  runtime.SetWindowMetrics({.viewport = {200, 100}});
  runtime.BuildFrame();
  Fling(runtime, platform, {70, 70}, end);
  const float x = horizontal_drag_scroll.Offset();
  const float y = drag_scroll.Offset();
  REQUIRE((x > 20) == (end.x == 50));
  REQUIRE((y > 20) == (end.y == 50));

  drag_item_clicks = 0;
  for (const Point position : {Point{150, 50}, Point{50, 50}}) {
    runtime.HandlePointerEvent({PointerEventType::Down, 1, position, PointerDeviceKind::Touch});
    runtime.HandlePointerEvent({PointerEventType::Up, 1, position, PointerDeviceKind::Touch});
    REQUIRE(drag_item_clicks == 1);
  }
  platform.AdvanceTime(0.016);
  runtime.BuildFrame();
  REQUIRE(horizontal_drag_scroll.Offset() == x);
  REQUIRE(drag_scroll.Offset() == y);
}

TEST_CASE("Interrupting an inner or outer scroll suppresses the nested tap") {
  const bool outer = GENERATE(false, true);
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    nested_outer_scroll = UseScrollController();
    nested_inner_scroll = UseScrollController();
    return ScrollView {
      Column {
        ScrollView {
          Text("Item").With(huxerui::Frame{100, 500}).OnClick([] { ++drag_item_clicks; }),
        }.Controller(nested_inner_scroll).With(huxerui::Frame{100, 200}),
      },
    }.Controller(nested_outer_scroll);
  }, platform};
  runtime.SetWindowMetrics({.viewport = {100, 100}});
  runtime.BuildFrame();
  REQUIRE(nested_outer_scroll.MaxOffset() == 100);
  REQUIRE(nested_inner_scroll.MaxOffset() == 300);
  if (outer) {
    REQUIRE(nested_inner_scroll.ScrollTo(nested_inner_scroll.MaxOffset()));
    runtime.BuildFrame();
  }
  Fling(runtime, platform, {50, 70}, {50, 50});
  const auto& moving = outer ? nested_outer_scroll : nested_inner_scroll;
  const float offset = moving.Offset();
  REQUIRE(offset > 20);
  drag_item_clicks = 0;
  runtime.HandlePointerEvent({PointerEventType::Down, 1, {50, 50}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 1, {50, 50}, PointerDeviceKind::Touch});
  platform.AdvanceTime(0.016);
  runtime.BuildFrame();
  REQUIRE(moving.Offset() == offset);
  REQUIRE(drag_item_clicks == 0);
}

TEST_CASE("A touch tap is delivered when there is no momentum left to stop") {
  TestPlatform platform;
  UiWindow runtime{DragScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100, 100}});
  runtime.BuildFrame();
  SECTION("Momentum ended at a boundary") {
    REQUIRE(drag_scroll.ScrollTo(drag_scroll.MaxOffset() - 22));
    runtime.BuildFrame();
    Fling(runtime, platform, {50, 70}, {50, 50});
    REQUIRE(drag_scroll.Offset() == drag_scroll.MaxOffset());
  }
  SECTION("A programmatic scroll already stopped momentum") {
    Fling(runtime, platform, {50, 70}, {50, 50});
    REQUIRE(drag_scroll.ScrollTo(60));
    runtime.BuildFrame();
  }
  SECTION("Only overscroll settlement is active") {
    Fling(runtime, platform, {50, 50}, {50, 70});
    REQUIRE(runtime.RootNode()->scroll_state->Motion(Axis::Vertical).overscroll_offset != 0);
  }
  drag_item_clicks = 0;
  runtime.HandlePointerEvent({PointerEventType::Down, 1, {50, 50}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 1, {50, 50}, PointerDeviceKind::Touch});
  REQUIRE(drag_item_clicks == 1);
}

TEST_CASE("TestDefaultTouchMomentumCarriesReleaseVelocity") {
  TestPlatform platform;
  UiWindow runtime{DragScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          67,
          {50.0F, 30.0F},
          PointerDeviceKind::Touch,
      }
  );
  platform.AdvanceTime(0.016);
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Move,
          67,
          {50.0F, 20.0F},
          PointerDeviceKind::Touch,
      }
  );
  platform.AdvanceTime(0.016);
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Move,
          67,
          {50.0F, 10.0F},
          PointerDeviceKind::Touch,
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          67,
          {50.0F, 10.0F},
          PointerDeviceKind::Touch,
      }
  );

  const float released_offset = drag_scroll.Offset();
  for (int frame = 0; frame < 100; ++frame) {
    platform.AdvanceTime(0.016);
    runtime.BuildFrame();
  }
  REQUIRE(drag_scroll.Offset() > released_offset + 190.0F);
  REQUIRE(drag_scroll.Offset() < released_offset + 220.0F);
}

TEST_CASE("TestTouchMomentumUsesRecentMovementInsteadOfOnlyTheFinalDelta") {
  TestPlatform platform;
  UiWindow runtime{DragScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 68, {50.0F, 95.0F}, PointerDeviceKind::Touch});
  for (float y : {82.0F, 69.0F, 56.0F, 43.0F, 30.0F, 17.0F}) {
    platform.AdvanceTime(0.016);
    runtime.HandlePointerEvent({PointerEventType::Move, 68, {50.0F, y}, PointerDeviceKind::Touch});
  }
  platform.AdvanceTime(0.016);
  runtime.HandlePointerEvent({PointerEventType::Move, 68, {50.0F, 16.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 68, {50.0F, 16.0F}, PointerDeviceKind::Touch});

  const float released_offset = drag_scroll.Offset();
  for (int frame = 0; frame < 100; ++frame) {
    platform.AdvanceTime(0.016);
    runtime.BuildFrame();
  }
  REQUIRE(drag_scroll.Offset() > released_offset + 130.0F);
}

TEST_CASE("TestTouchMomentumTracksReleaseAcceleration") {
  TestPlatform platform;
  UiWindow runtime{DragScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 71, {50.0F, 95.0F}, PointerDeviceKind::Touch});
  for (float y : {92.0F, 87.0F, 79.0F, 68.0F, 52.0F, 30.0F, 3.0F}) {
    platform.AdvanceTime(0.016);
    runtime.HandlePointerEvent({PointerEventType::Move, 71, {50.0F, y}, PointerDeviceKind::Touch});
  }
  runtime.HandlePointerEvent({PointerEventType::Up, 71, {50.0F, 3.0F}, PointerDeviceKind::Touch});

  const float released_offset = drag_scroll.Offset();
  for (int frame = 0; frame < 100; ++frame) {
    platform.AdvanceTime(0.016);
    runtime.BuildFrame();
  }
  REQUIRE(drag_scroll.Offset() > released_offset + 500.0F);
}

TEST_CASE("TestTouchMomentumDoesNotReverseAfterMonotonicDeceleration") {
  TestPlatform platform;
  UiWindow runtime{DragScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 72, {50.0F, 95.0F}, PointerDeviceKind::Touch});
  for (float y : {85.0F, 75.0F, 65.0F, 55.0F, 54.0F, 53.0F, 52.0F}) {
    platform.AdvanceTime(0.016);
    runtime.HandlePointerEvent({PointerEventType::Move, 72, {50.0F, y}, PointerDeviceKind::Touch});
  }
  runtime.HandlePointerEvent({PointerEventType::Up, 72, {50.0F, 52.0F}, PointerDeviceKind::Touch});

  const float released_offset = drag_scroll.Offset();
  for (int frame = 0; frame < 100; ++frame) {
    platform.AdvanceTime(0.016);
    runtime.BuildFrame();
  }
  REQUIRE(drag_scroll.Offset() >= released_offset);
}

TEST_CASE("TestTouchMomentumDoesNotStartAfterReleasePause") {
  TestPlatform platform;
  UiWindow runtime{DragScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 69, {50.0F, 40.0F}, PointerDeviceKind::Touch});
  platform.AdvanceTime(0.016);
  runtime.HandlePointerEvent({PointerEventType::Move, 69, {50.0F, 10.0F}, PointerDeviceKind::Touch});
  platform.AdvanceTime(0.11);
  runtime.HandlePointerEvent({PointerEventType::Up, 69, {50.0F, 10.0F}, PointerDeviceKind::Touch});

  const float released_offset = drag_scroll.Offset();
  platform.AdvanceTime(0.05);
  runtime.BuildFrame();
  REQUIRE(drag_scroll.Offset() == released_offset);
}

TEST_CASE("TestTouchMomentumIgnoresStaleMovementSamples") {
  TestPlatform platform;
  UiWindow runtime{DragScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 70, {50.0F, 40.0F}, PointerDeviceKind::Touch});
  platform.AdvanceTime(0.2);
  runtime.HandlePointerEvent({PointerEventType::Move, 70, {50.0F, 10.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 70, {50.0F, 10.0F}, PointerDeviceKind::Touch});

  const float released_offset = drag_scroll.Offset();
  platform.AdvanceTime(0.05);
  runtime.BuildFrame();
  REQUIRE(drag_scroll.Offset() == released_offset);
}

TEST_CASE("TestMomentumStopsAtBoundaryAndDoesNotStartForMouse") {
  TestPlatform platform;
  UiWindow touch{DragScrollApp, platform};
  touch.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  touch.BuildFrame();
  REQUIRE(drag_scroll.ScrollTo(drag_scroll.MaxOffset() - 5.0F));
  touch.BuildFrame();

  touch.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          62,
          {50.0F, 30.0F},
          PointerDeviceKind::Touch,
      }
  );
  platform.AdvanceTime(0.016);
  touch.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Move,
          62,
          {50.0F, 10.0F},
          PointerDeviceKind::Touch,
      }
  );
  touch.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          62,
          {50.0F, 10.0F},
          PointerDeviceKind::Touch,
      }
  );
  touch.BuildFrame();
  platform.AdvanceTime(0.05);
  touch.BuildFrame();
  REQUIRE(drag_scroll.Offset() == drag_scroll.MaxOffset());

  TestPlatform mouse_platform;
  UiWindow mouse{DragScrollApp, mouse_platform};
  mouse.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  mouse.BuildFrame();
  mouse.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          63,
          {50.0F, 30.0F},
          PointerDeviceKind::Mouse,
      }
  );
  mouse_platform.AdvanceTime(0.016);
  mouse.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Move,
          63,
          {50.0F, 10.0F},
          PointerDeviceKind::Mouse,
      }
  );
  mouse.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          63,
          {50.0F, 10.0F},
          PointerDeviceKind::Mouse,
      }
  );
  const float mouse_offset = drag_scroll.Offset();
  mouse.BuildFrame();
  mouse_platform.AdvanceTime(0.05);
  mouse.BuildFrame();
  REQUIRE(drag_scroll.Offset() == mouse_offset);

  TestPlatform horizontal_platform;
  UiWindow horizontal{HorizontalDragScrollApp, horizontal_platform};
  horizontal.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  horizontal.BuildFrame();
  horizontal.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          64,
          {30.0F, 20.0F},
          PointerDeviceKind::Touch,
      }
  );
  horizontal_platform.AdvanceTime(0.016);
  horizontal.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Move,
          64,
          {10.0F, 20.0F},
          PointerDeviceKind::Touch,
      }
  );
  horizontal.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          64,
          {10.0F, 20.0F},
          PointerDeviceKind::Touch,
      }
  );
  const float horizontal_offset = horizontal_drag_scroll.Offset();
  horizontal.BuildFrame();
  horizontal_platform.AdvanceTime(0.016);
  horizontal.BuildFrame();
  REQUIRE(horizontal_drag_scroll.Offset() > horizontal_offset);
}

TEST_CASE("TestScrollPhysicsConfiguresAndValidatesMomentum") {
  configured_scroll_physics = ScrollPhysics{
      .fling_enabled = false,
  };
  TestPlatform platform;
  UiWindow runtime{ConfiguredDragScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          65,
          {50.0F, 30.0F},
          PointerDeviceKind::Touch,
      }
  );
  platform.AdvanceTime(0.016);
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Move,
          65,
          {50.0F, 10.0F},
          PointerDeviceKind::Touch,
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          65,
          {50.0F, 10.0F},
          PointerDeviceKind::Touch,
      }
  );
  const float released_offset = configured_drag_scroll.Offset();
  runtime.BuildFrame();
  platform.AdvanceTime(0.05);
  runtime.BuildFrame();
  REQUIRE(configured_drag_scroll.Offset() == released_offset);

  TestPlatform invalid_platform;
  UiWindow invalid{
      +[]() -> View {
        return VirtualList(std::size_t{1}, [](std::size_t) { return Text("Item"); })
            .With(ScrollPhysics{
                .minimum_fling_velocity = 100.0F,
                .maximum_fling_velocity = 50.0F,
            });
      },
      invalid_platform,
  };
  invalid.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  REQUIRE_THROWS_AS(invalid.BuildFrame(), std::invalid_argument);
}

TEST_CASE("TestHorizontalPointerDragUsesDominantAxis") {
  TestPlatform platform;
  UiWindow runtime{HorizontalDragScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          30,
          {50.0F, 20.0F},
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Move,
          30,
          {50.0F, 5.0F},
      }
  );
  REQUIRE(horizontal_drag_scroll.Offset() == 0.0F);

  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Move,
          30,
          {20.0F, 18.0F},
      }
  );
  REQUIRE(horizontal_drag_scroll.Offset() == 30.0F);
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          30,
          {20.0F, 18.0F},
      }
  );

  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->scroll_state->offset_x == 30.0F);
}

TEST_CASE("TestNestedPointerDragPassesRemainingDelta") {
  TestPlatform platform;
  UiWindow runtime{NestedDragScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  REQUIRE(nested_inner_scroll.ScrollTo(130.0F));
  runtime.BuildFrame();
  REQUIRE(nested_inner_scroll.MaxOffset() == 140.0F);
  REQUIRE(nested_outer_scroll.Offset() == 0.0F);

  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          40,
          {50.0F, 50.0F},
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Move,
          40,
          {50.0F, 20.0F},
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          40,
          {50.0F, 20.0F},
      }
  );

  REQUIRE(nested_inner_scroll.Offset() == 140.0F);
  REQUIRE(nested_outer_scroll.Offset() == 20.0F);
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->scroll_state->offset_y == 20.0F);
}

TEST_CASE("TestNestedScrollInputPassesRemainingDelta") {
  TestPlatform platform;
  UiWindow runtime{NestedDragScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  REQUIRE(nested_inner_scroll.ScrollTo(130.0F));
  runtime.BuildFrame();
  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          0.0F,
          30.0F,
      }
  );
  REQUIRE(nested_inner_scroll.Offset() == 140.0F);
  REQUIRE(nested_outer_scroll.Offset() == 20.0F);

  REQUIRE(nested_inner_scroll.ScrollTo(10.0F));
  REQUIRE(nested_outer_scroll.ScrollTo(20.0F));
  runtime.BuildFrame();
  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          0.0F,
          -40.0F,
      }
  );
  REQUIRE(nested_inner_scroll.Offset() == 0.0F);
  REQUIRE(nested_outer_scroll.Offset() == 0.0F);
}

TEST_CASE("TestNestedMomentumPassesRemainingVelocity") {
  TestPlatform platform;
  UiWindow runtime{NestedDragScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  REQUIRE(nested_inner_scroll.ScrollTo(120.0F));
  runtime.BuildFrame();
  REQUIRE(nested_inner_scroll.MaxOffset() == 140.0F);
  REQUIRE(nested_outer_scroll.Offset() == 0.0F);

  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          66,
          {50.0F, 70.0F},
          PointerDeviceKind::Touch,
      }
  );
  platform.AdvanceTime(0.016);
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Move,
          66,
          {50.0F, 60.0F},
          PointerDeviceKind::Touch,
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          66,
          {50.0F, 60.0F},
          PointerDeviceKind::Touch,
      }
  );
  REQUIRE(nested_inner_scroll.Offset() == 130.0F);

  runtime.BuildFrame();
  platform.AdvanceTime(0.016);
  runtime.BuildFrame();
  platform.AdvanceTime(0.016);
  runtime.BuildFrame();
  platform.AdvanceTime(0.016);
  runtime.BuildFrame();

  REQUIRE(nested_inner_scroll.Offset() == nested_inner_scroll.MaxOffset());
  REQUIRE(nested_outer_scroll.Offset() > 0.0F);
}

TEST_CASE("TestScrollBarGeometryRenderingAndDragging") {
  drag_item_clicks = 0;
  drag_item_cancels = 0;

  TestPlatform platform;
  UiWindow vertical{DragScrollApp, platform};
  vertical.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  const FlattenedScene& vertical_display = vertical.BuildFrame();

  const auto vertical_bar = huxerui::detail::ResolveScrollBarGeometry(*vertical.RootNode(), Axis::Vertical);
  REQUIRE(vertical_bar.has_value());
  REQUIRE(vertical_bar->axis == Axis::Vertical);
  REQUIRE(vertical_bar->track.x == 91.0F);
  REQUIRE(vertical_bar->track.y == 3.0F);
  REQUIRE(vertical_bar->track.width == 6.0F);
  REQUIRE(vertical_bar->track.height == 94.0F);
  REQUIRE(vertical_bar->thumb.x == 91.0F);
  REQUIRE(vertical_bar->thumb.y == 3.0F);
  REQUIRE(vertical_bar->thumb.height == 24.0F);
  REQUIRE(ContainsRect(vertical_display, vertical_bar->thumb));

  vertical.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          49,
          {94.0F, 80.0F},
      }
  );
  vertical.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          49,
          {94.0F, 80.0F},
      }
  );
  REQUIRE(drag_scroll.Offset() == 0.0F);
  REQUIRE(drag_item_clicks == 0);

  vertical.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          50,
          {94.0F, 10.0F},
      }
  );
  vertical.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Move,
          50,
          {94.0F, 40.0F},
      }
  );
  vertical.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          50,
          {94.0F, 40.0F},
      }
  );
  REQUIRE(std::abs(drag_scroll.Offset() - 1671.4286F) < 0.01F);
  REQUIRE(drag_item_clicks == 0);
  REQUIRE(drag_item_cancels == 0);
  vertical.BuildFrame();
  const auto moved_vertical_bar = huxerui::detail::ResolveScrollBarGeometry(*vertical.RootNode(), Axis::Vertical);
  REQUIRE(moved_vertical_bar.has_value());
  REQUIRE(std::abs(moved_vertical_bar->thumb.y - 33.0F) < 0.01F);

  TestPlatform horizontal_platform{platform.platform_resources};
  UiWindow horizontal{HorizontalDragScrollApp, horizontal_platform};
  horizontal.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  const FlattenedScene& horizontal_display = horizontal.BuildFrame();
  const auto horizontal_bar = huxerui::detail::ResolveScrollBarGeometry(*horizontal.RootNode(), Axis::Horizontal);
  REQUIRE(horizontal_bar.has_value());
  REQUIRE(horizontal_bar->axis == Axis::Horizontal);
  REQUIRE(horizontal_bar->track.x == 3.0F);
  REQUIRE(horizontal_bar->track.y == 31.0F);
  REQUIRE(horizontal_bar->track.width == 94.0F);
  REQUIRE(horizontal_bar->track.height == 6.0F);
  REQUIRE(horizontal_bar->thumb.width == 24.0F);
  REQUIRE(ContainsRect(horizontal_display, horizontal_bar->thumb));

  horizontal.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          51,
          {10.0F, 34.0F},
      }
  );
  horizontal.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Move,
          51,
          {40.0F, 34.0F},
      }
  );
  horizontal.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          51,
          {40.0F, 34.0F},
      }
  );
  REQUIRE(std::abs(horizontal_drag_scroll.Offset() - 1671.4286F) < 0.01F);

  TestPlatform short_content_platform{platform.platform_resources};
  UiWindow short_content{ShortScrollBarApp, short_content_platform};
  short_content.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  short_content.BuildFrame();
  REQUIRE(!huxerui::detail::ResolveScrollBarGeometry(*short_content.RootNode(), Axis::Vertical));

  TestPlatform invalid_style_platform;
  UiWindow invalid_style{
      +[]() -> View {
        return VirtualList(std::size_t{1}, [](std::size_t) { return Text("Item"); })
            .With(huxerui::ScrollBar{
                huxerui::ScrollBarStyle{
                    .thickness = 0.0F,
                },
            });
      },
      invalid_style_platform,
  };
  invalid_style.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  REQUIRE_THROWS_AS(invalid_style.BuildFrame(), std::invalid_argument);

  TestPlatform themed_platform{platform.platform_resources};
  UiWindow themed{ThemedScrollBarApp, themed_platform};
  themed.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  themed.BuildFrame();
  const auto* themed_root = themed.RootNode();
  REQUIRE(themed_root != nullptr);
  REQUIRE(themed_root->children.size() == 1);
  const auto themed_bar = FindScrollBarGeometry(*themed_root);
  REQUIRE(themed_bar.has_value());
  REQUIRE(themed_bar->style.thickness == 9.0F);
  REQUIRE(themed_bar->style.minimum_thumb_extent == 30.0F);
  REQUIRE(themed_bar->style.corner_radius == 4.5F);

  TestPlatform dark_platform{platform.platform_resources};
  UiWindow dark{FlatDarkScrollBarApp, dark_platform};
  dark.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  dark.BuildFrame();
  const auto* dark_root = dark.RootNode();
  REQUIRE(dark_root != nullptr);
  REQUIRE(dark_root->children.size() == 1);
  const auto dark_bar = FindScrollBarGeometry(*dark_root);
  REQUIRE(dark_bar.has_value());
  const ThemeSpec dark_theme = huxerui::FlatDarkThemeSpec();
  REQUIRE(dark_bar->style.thumb_color.red == dark_theme.colors.on_surface.red);
  REQUIRE(dark_bar->style.thumb_color.alpha == 0.55F);
  REQUIRE(dark_bar->style.fade_in_duration == static_cast<float>(dark_theme.motion.fast));

  alternate_scroll_bar_style = State<bool>{};
  TestPlatform dynamic_platform{platform.platform_resources};
  UiWindow dynamic{DynamicScrollBarApp, dynamic_platform};
  dynamic.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  dynamic.BuildFrame();
  const auto* dynamic_node = dynamic.RootNode()->children[0]->children[0].get();
  REQUIRE(dynamic_node != nullptr);
  REQUIRE(dynamic_node->extensions.size() == 1);
  const NodeExtension* dynamic_extension = dynamic_node->extensions[0].extension.get();
  REQUIRE(FindScrollBarGeometry(*dynamic.RootNode())->style.thickness == 7.0F);

  alternate_scroll_bar_style = true;
  dynamic.BuildFrame();
  dynamic_node = dynamic.RootNode()->children[0]->children[0].get();
  REQUIRE(dynamic_node->extensions[0].extension.get() == dynamic_extension);
  REQUIRE(FindScrollBarGeometry(*dynamic.RootNode())->style.thickness == 11.0F);
}

TEST_CASE("TestFrameClockAndScrollBarAutoHide") {
  MotionController animated{0.0F};
  animated.AnimateTo(1.0F, TweenSpec{0.2, Easing::EaseOut});
  REQUIRE(animated.Advance({1.0, 0.0}).needs_frame);
  REQUIRE(animated.IsRunning());
  REQUIRE(animated.Advance({1.1, 0.1}).needs_frame);
  REQUIRE(std::abs(animated.Value() - 0.875F) < 0.001F);
  REQUIRE(!animated.Advance({1.21, 0.11}).needs_frame);
  REQUIRE(animated.Value() == 1.0F);

  drag_item_clicks = 0;
  drag_item_cancels = 0;

  TestPlatform platform;
  UiWindow runtime{DragScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  const FlattenedScene& initial = runtime.BuildFrame();
  const auto geometry = huxerui::detail::ResolveScrollBarGeometry(*runtime.RootNode(), Axis::Vertical);
  REQUIRE(geometry.has_value());
  REQUIRE(ContainsRect(initial, geometry->thumb));
  REQUIRE(runtime.LastCommit().next_frame_deadline.has_value());
  REQUIRE(std::abs(*runtime.LastCommit().next_frame_deadline - 0.7) < 0.001);

  platform.AdvanceTime(0.7);
  runtime.BuildFrame();
  REQUIRE(runtime.LastCommit().next_frame_deadline == platform.current_time);

  platform.AdvanceTime(0.11);
  const FlattenedScene& fading = runtime.BuildFrame();
  const auto fading_alpha = RectAlpha(fading, geometry->thumb);
  REQUIRE(fading_alpha.has_value());
  REQUIRE(*fading_alpha > 0.0F);
  REQUIRE(*fading_alpha < geometry->style.thumb_color.alpha);

  platform.AdvanceTime(0.11);
  const FlattenedScene& hidden = runtime.BuildFrame();
  REQUIRE(!ContainsRect(hidden, geometry->thumb));

  ClickAt(runtime, {94.0F, 80.0F}, 60);
  REQUIRE(drag_item_clicks == 1);

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          0.0F,
          40.0F,
      }
  );
  runtime.BuildFrame();
  platform.AdvanceTime(0.12);
  const FlattenedScene& shown = runtime.BuildFrame();
  const auto shown_geometry = huxerui::detail::ResolveScrollBarGeometry(*runtime.RootNode(), Axis::Vertical);
  REQUIRE(shown_geometry.has_value());
  REQUIRE(ContainsRect(shown, shown_geometry->thumb));

  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Move,
          61,
          {94.0F, 50.0F},
      }
  );
  runtime.BuildFrame();
  platform.AdvanceTime(2.0);
  const FlattenedScene& held = runtime.BuildFrame();
  REQUIRE(ContainsRect(held, shown_geometry->thumb));

  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Cancel,
          61,
          {120.0F, 50.0F},
      }
  );
  runtime.BuildFrame();
  platform.AdvanceTime(0.7);
  runtime.BuildFrame();
  platform.AdvanceTime(0.22);
  const FlattenedScene& hidden_after_exit = runtime.BuildFrame();
  REQUIRE(!ContainsRect(hidden_after_exit, shown_geometry->thumb));
}

TEST_CASE("TestTouchpadReleaseLaunchesPhysicsMomentumTransfersAcrossBoundariesAndStopsOnTap") {
  SECTION("Estimated and explicit release velocities obey ScrollPhysics threshold and decay") {
    configured_scroll_physics = ScrollPhysics{
        .fling_enabled = true,
        .deceleration_rate = 3.0F,
        .minimum_fling_velocity = 120.0F,
        .maximum_fling_velocity = 4000.0F,
    };
    TestPlatform platform;
    UiWindow runtime{ConfiguredDragScrollApp, platform};
    runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
    runtime.BuildFrame();

    // Slow touchpad movement below minimum_fling_velocity does not start momentum on End.
    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Begin,
    });
    platform.AdvanceTime(0.05);
    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .delta_y = 3.0F,
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Update,
    });
    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::End,
    });
    runtime.BuildFrame();
    REQUIRE_FALSE(runtime.LastCommit().next_frame_deadline.has_value());
    REQUIRE(configured_drag_scroll.Offset() == Catch::Approx(3.0F));

    // Brisk touchpad flick without platform_momentum launches internal ScrollMotion coasting.
    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Begin,
    });
    platform.AdvanceTime(0.016);
    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .delta_y = 24.0F,
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Update,
    });
    platform.AdvanceTime(0.016);
    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .delta_y = 24.0F,
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Update,
    });
    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::End,
    });
    const float release_offset = configured_drag_scroll.Offset();
    runtime.BuildFrame();
    REQUIRE(runtime.LastCommit().next_frame_deadline.has_value());
    platform.AdvanceTime(0.05);
    runtime.BuildFrame();
    const float coasting_offset = configured_drag_scroll.Offset();
    REQUIRE(coasting_offset > release_offset + 40.0F);

    // A new active Touchpad Begin immediately halts coasting momentum.
    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Begin,
    });
    platform.AdvanceTime(0.05);
    runtime.BuildFrame();
    REQUIRE(configured_drag_scroll.Offset() == Catch::Approx(coasting_offset));
    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Cancel,
    });
  }

  SECTION("Platform-owned momentum flag suppresses duplicate internal ScrollMotion launch") {
    configured_scroll_physics = ScrollPhysics{};
    TestPlatform platform;
    UiWindow runtime{ConfiguredDragScrollApp, platform};
    runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
    runtime.BuildFrame();

    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Begin,
        .platform_momentum = true,
    });
    platform.AdvanceTime(0.016);
    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .delta_y = 32.0F,
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Update,
        .platform_momentum = true,
    });
    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::End,
        .platform_momentum = true,
    });
    runtime.BuildFrame();
    platform.AdvanceTime(0.05);
    runtime.BuildFrame();
    REQUIRE(configured_drag_scroll.Offset() == Catch::Approx(32.0F));
  }

  SECTION("Nested boundary transfers remaining touchpad momentum velocity to outer container") {
    TestPlatform platform;
    UiWindow runtime{NestedDragScrollApp, platform};
    runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
    runtime.BuildFrame();

    runtime.HandleScrollInput({
        .position = {50.0F, 60.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Begin,
    });
    runtime.HandleScrollInput({
        .position = {50.0F, 60.0F},
        .delta_y = 80.0F,
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Update,
    });
    // Explicit GTK-style release velocity drives inner ScrollView to its 140-DIP boundary and transfers to outer.
    runtime.HandleScrollInput({
        .position = {50.0F, 60.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::End,
        .release_velocity = Point{0.0F, 1600.0F},
    });

    for (int step = 0; step < 8; ++step) {
      runtime.BuildFrame();
      platform.AdvanceTime(0.016);
    }
    runtime.BuildFrame();
    REQUIRE(nested_inner_scroll.Offset() == Catch::Approx(nested_inner_scroll.MaxOffset()));
    REQUIRE(nested_outer_scroll.Offset() > 0.0F);
  }

  SECTION("Touch tap interrupts touchpad-launched momentum without activating item click") {
    drag_item_clicks = 0;
    drag_item_cancels = 0;
    TestPlatform platform;
    UiWindow runtime{DragScrollApp, platform};
    runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
    runtime.BuildFrame();

    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Begin,
    });
    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .delta_y = 20.0F,
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Update,
    });
    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::End,
        .release_velocity = Point{0.0F, 1200.0F},
    });
    runtime.BuildFrame();
    platform.AdvanceTime(0.016);
    runtime.BuildFrame();
    const float stopped_at = drag_scroll.Offset();
    REQUIRE(stopped_at > 20.0F);

    runtime.HandlePointerEvent({PointerEventType::Down, 77, {50.0F, 20.0F}, PointerDeviceKind::Touch,
                                PointerButton::Primary, PointerButton::Primary});
    runtime.HandlePointerEvent({PointerEventType::Up, 77, {50.0F, 20.0F}, PointerDeviceKind::Touch,
                                PointerButton::Primary, PointerButton::None});
    platform.AdvanceTime(0.05);
    runtime.BuildFrame();
    REQUIRE(drag_item_clicks == 0);
    REQUIRE(drag_scroll.Offset() == Catch::Approx(stopped_at));
  }
}

} // namespace huxerui::test
