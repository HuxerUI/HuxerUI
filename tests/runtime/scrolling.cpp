#include "runtime_test_support.h"

#include <numeric>

namespace huxerui::test {

std::string scroll_clicked;
State<bool> show_controlled_scroll;
ScrollController controlled_list_scroll;
ScrollController variable_list_scroll;
ScrollController disabled_estimated_scroll;
ScrollController controlled_grid_scroll;
ScrollController controlled_view_scroll;
ScrollController horizontal_view_scroll;
ScrollController example_scroll;
ScrollController scoped_grow_scroll;
State<bool> scoped_scroll_content_changed;
State<float> scoped_scroll_content_height;
int scroll_observer_compositions = 0;
bool consume_scroll_input = false;
std::optional<ScrollInputEvent> received_scroll_input;
ScrollController scroll_input_controller;
ScrollController cross_axis_outer_scroll;
ScrollController cross_axis_inner_scroll;
ScrollController hook_outer_scroll;
ScrollController hook_inner_scroll;
ScrollController activity_scroll;
ScrollController disabled_rail_scroll;
State<bool> programmatic_rail_enabled;
State<bool> disableable_scroll_enabled;
std::vector<std::string> scroll_hook_calls;
std::vector<ScrollActivity> scroll_activities;

struct ScrollHook {
  class Extension;

  std::string name;
  float pre_consumption = 0.0F;
  float post_consumption = 0.0F;

  bool operator==(const ScrollHook&) const = default;
};

class ScrollHook::Extension final : public NodeExtension {
public:
  Extension(ViewNode& node, const ScrollHook& modifier) {
    Update(node, modifier);
  }

  void Update(ViewNode&, const ScrollHook& modifier) {
    name_ = modifier.name;
    pre_consumption_ = modifier.pre_consumption;
    post_consumption_ = modifier.post_consumption;
  }

  float OnPreScroll(ViewNode&, Axis, float, ScrollSource) override {
    scroll_hook_calls.push_back(name_ + ".pre");
    return pre_consumption_;
  }

  float OnPostScroll(ViewNode&, Axis, float, float, ScrollSource) override {
    scroll_hook_calls.push_back(name_ + ".post");
    return post_consumption_;
  }

private:
  std::string name_;
  float pre_consumption_ = 0.0F;
  float post_consumption_ = 0.0F;
};

struct ScrollActivityProbe {
  class Extension;

  bool operator==(const ScrollActivityProbe&) const = default;
};

class ScrollActivityProbe::Extension final : public NodeExtension {
public:
  Extension(ViewNode&, const ScrollActivityProbe&) {}

  void Update(ViewNode&, const ScrollActivityProbe&) {}

  void OnScrollActivity(ViewNode&, const ScrollActivity& activity) override {
    scroll_activities.push_back(activity);
  }
};

View ScrollViewApp() {
  return ScrollView{
      Column{
          Button("First").With(huxerui::Frame{100.0F, 40.0F}).OnClick([] { scroll_clicked = "First"; }),
          Button("Second").With(huxerui::Frame{100.0F, 40.0F}).OnClick([] { scroll_clicked = "Second"; }),
          Button("Third").With(huxerui::Frame{100.0F, 40.0F}).OnClick([] { scroll_clicked = "Third"; }),
      },
  };
}

View ScrollObserverItem(int index, ScrollController scroll) {
  HUXERUI_SCOPE({
    if (index == 0) {
      ++scroll_observer_compositions;
    }
    return Text::Format("{}:{}", index, scroll.Offset()).With(huxerui::Frame{100.0F, 20.0F});
  });
}

View ControlledVirtualListApp() {
  auto visible = UseState(true);
  auto scroll = UseScrollController(40.0F);
  show_controlled_scroll = visible;
  controlled_list_scroll = scroll;
  if (!visible.Get()) {
    return Text("Hidden");
  }

  return VirtualList(
             std::size_t{1000},
             [scroll](std::size_t index) { return ScrollObserverItem(static_cast<int>(index), scroll).Key(index); }
  )
      .ItemExtent(20.0F)
      .CacheExtent(40.0F)
      .Controller(scroll);
}

View ScrollControllerToolbar(ScrollController scroll) {
  HUXERUI_SCOPE({
    return Row{
        Button("Top").OnClick([scroll] { scroll.ScrollTo(0.0F); }),
        Button("Item 500").OnClick([scroll] { scroll.ScrollToItem(499, ScrollAlignment::Center); }),
        Spacer(),
        Text::Format("Offset {}", static_cast<int>(scroll.Offset())),
    }
        .With(huxerui::Spacing{12.0F}, huxerui::CrossAlign{CrossAxisAlignment::Center});
  });
}

View VariableExtentScrollApp() {
  auto scroll = UseScrollController();
  variable_list_scroll = scroll;
  return VirtualList(std::size_t{1001}, [](std::size_t index) {
    return Text::Format("Block {}", index).With(Frame{.height = index == 1000 ? 120.0F : 46.0F}).Key(index);
  }).EstimatedItemExtent(84.0F).CacheExtent(100.0F).Controller(scroll);
}

View DisabledEstimatedItemScrollApp() {
  auto scroll = UseScrollController();
  disabled_estimated_scroll = scroll;
  return VirtualList(std::size_t{1001}, [](std::size_t index) {
    return Text::Format("Block {}", index).With(Frame{.height = index == 1000 ? 120.0F : 84.0F}).Key(index);
  }).EstimatedItemExtent(84.0F).CacheExtent(100.0F).Controller(scroll).With(Enabled(false));
}

View ScrollControllerExampleApp() {
  auto scroll = UseScrollController();
  example_scroll = scroll;
  return Column{
      ScrollControllerToolbar(scroll),
      VirtualList(
          std::size_t{1000},
          [](std::size_t index) {
            return Text::Format("Item {}", index + 1).With(huxerui::Frame{100.0F, 40.0F}).Key(index);
          }
      )
          .ItemExtent(48.0F)
          .Controller(scroll)
          .With(huxerui::Spacing{8.0F}, huxerui::Grow{}),
  }
      .With(huxerui::Padding{24.0F}, huxerui::Spacing{12.0F});
}

View ControlledVirtualGridApp() {
  auto scroll = UseScrollController();
  controlled_grid_scroll = scroll;
  return VirtualGrid(
             std::size_t{300},
             [](std::size_t index) {
               return Text(std::to_string(index)).With(huxerui::Frame{100.0F, 20.0F}).Key(index);
             }
  )
      .Columns(GridColumns::Fixed(3))
      .RowExtent(20.0F)
      .RowSpacing(4.0F)
      .Controller(scroll);
}

View ControlledScrollViewApp() {
  auto scroll = UseScrollController(20.0F);
  controlled_view_scroll = scroll;
  std::vector<int> items(20);
  std::iota(items.begin(), items.end(), 0);
  return ScrollView{
      Column{
          ForEach(items, [](int index) { return Text(std::to_string(index)).With(huxerui::Frame{100.0F, 20.0F}); }),
      },
  }
      .Controller(scroll);
}

View HorizontalScrollViewApp() {
  auto scroll = UseScrollController();
  horizontal_view_scroll = scroll;
  return ScrollView{
      Row{
          Button("First").With(huxerui::Frame{60.0F, 40.0F}),
          Button("Second").With(huxerui::Frame{60.0F, 40.0F}),
          Button("Third").With(huxerui::Frame{60.0F, 40.0F}),
      },
  }
      .ScrollAxis(Axis::Horizontal)
      .Controller(scroll)
      .With(huxerui::ScrollBar{});
}

View ScopedScrollContent() {
  HUXERUI_SCOPE({
    auto changed = UseState(false);
    auto content_height = UseState(70.0F);
    scoped_scroll_content_changed = changed;
    scoped_scroll_content_height = content_height;
    return Column {
      Text(changed ? "Changed" : "Initial").With(huxerui::Frame{100.0F, 20.0F}),
      Spacer().With(huxerui::Frame{100.0F, content_height.Get()}),
    };
  });
}

View ScopedScrollViewApp() {
  auto scroll = UseScrollController();
  scoped_grow_scroll = scroll;
  return Column {
    Text("Header").With(huxerui::Frame{100.0F, 40.0F}),
    ScrollView {
      Column {
        ScopedScrollContent(),
      },
    }.Controller(scroll).With(huxerui::Grow{}),
  }.With(huxerui::CrossAlign{CrossAxisAlignment::Stretch});
}

View ScrollInputApp() {
  auto scroll = UseScrollController();
  scroll_input_controller = scroll;
  return ScrollView {
    Spacer().With(huxerui::Frame{100.0F, 300.0F}),
  }.Controller(scroll)
      .On<ViewEvents::ScrollInput>([](const ScrollInputEvent& event) {
        received_scroll_input = event;
        return consume_scroll_input;
      });
}

View CrossAxisNestedScrollApp() {
  auto outer = UseScrollController();
  auto inner = UseScrollController();
  cross_axis_outer_scroll = outer;
  cross_axis_inner_scroll = inner;
  return ScrollView {
    Column {
      ScrollView {
        Spacer().With(huxerui::Frame{200.0F, 40.0F}),
      }.ScrollAxis(Axis::Horizontal).Controller(inner).With(huxerui::Frame{100.0F, 40.0F}),
      Spacer().With(huxerui::Frame{100.0F, 200.0F}),
    },
  }.Controller(outer);
}

View NestedScrollHookApp() {
  auto outer = UseScrollController();
  auto inner = UseScrollController();
  hook_outer_scroll = outer;
  hook_inner_scroll = inner;
  return ScrollView {
    Column {
      Spacer().With(huxerui::Frame{100.0F, 200.0F}),
      ScrollView {
        Spacer().With(huxerui::Frame{100.0F, 200.0F}),
      }.Controller(inner).With(huxerui::Frame{100.0F, 60.0F}, ScrollHook{"inner", 3.0F, 4.0F}),
    },
  }.Controller(outer).With(ScrollHook{"outer", 2.0F, 5.0F});
}

View ScrollActivityApp() {
  auto scroll = UseScrollController();
  activity_scroll = scroll;
  return ScrollView {
    Spacer().With(huxerui::Frame{100.0F, 300.0F}),
  }.Controller(scroll).With(ScrollActivityProbe{}, ScrollPhysics{.fling_enabled = false});
}

View DisableableOverscrollApp() {
  auto enabled = UseState(true);
  disableable_scroll_enabled = enabled;
  return ScrollView {
    Spacer().With(huxerui::Frame{100.0F, 300.0F}),
  }.With(Enabled(enabled.Get()), ScrollPhysics{.fling_enabled = false});
}

View ProgrammaticRailApp() {
  auto enabled = UseState(false);
  programmatic_rail_enabled = enabled;
  auto rail = UseScrollController();
  disabled_rail_scroll = rail;
  // Paint-only rail: the user cannot interact with the viewport, but the application can still move it
  // through its controller to mirror another scroll position.
  return Column {
    ScrollView {
      Spacer().With(huxerui::Frame{60.0F, 160.0F}),
    }.Controller(rail).With(huxerui::Frame{60.0F, 80.0F}, Enabled(enabled.Get())),
  };
}

View ReducedMotionOverscrollApp() {
  ThemeSpec theme = huxerui::FlatLightThemeSpec();
  theme.motion.reduced_motion = true;
  return Theme {ThemeDefinition{theme}, ScrollActivityApp()};
}

TEST_CASE("TestScrollViewLayoutClipAndHitTest") {
  scroll_clicked.clear();

  TestPlatform platform;
  UiWindow runtime{ScrollViewApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 60.0F}});
  const FlattenedScene& initial = runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->measured_size.width == 100.0F);
  REQUIRE(root->measured_size.height == 60.0F);
  REQUIRE(root->scroll_state != nullptr);
  REQUIRE(root->scroll_state->content_height == 120.0F);
  REQUIRE(root->scroll_state->offset_y == 0.0F);
  REQUIRE(root->children[0]->scroll_state == nullptr);
  REQUIRE(root->children[0]->layout_offset.y == 0.0F);

  int push_clips = 0;
  int pop_clips = 0;
  for (const auto& command : initial.Commands()) {
    push_clips += std::holds_alternative<PushClipCommand>(command) ? 1 : 0;
    pop_clips += std::holds_alternative<PopClipCommand>(command) ? 1 : 0;
  }
  REQUIRE(push_clips == 1);
  REQUIRE(pop_clips == 1);
  REQUIRE(ContainsText(initial, "First"));
  REQUIRE(ContainsText(initial, "Second"));
  REQUIRE(!ContainsText(initial, "Third"));
  const std::uint64_t scroll_measure_revision = root->measure_revision;
  const std::uint64_t scroll_layout_revision = root->layout_revision;
  const std::uint64_t content_measure_revision = root->children[0]->measure_revision;
  const std::uint64_t content_layout_revision = root->children[0]->layout_revision;

  const int requested_frames = platform.requested_frames;
  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 30.0F},
          0.0F,
          45.0F,
      }
  );
  REQUIRE(platform.requested_frames == requested_frames + 1);
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_y == 45.0F);
  REQUIRE(root->children[0]->layout_offset.y == 0.0F);
  REQUIRE(root->render_node.children_transform.translate_y == -45.0F);
  REQUIRE(root->measure_revision == scroll_measure_revision);
  REQUIRE(root->layout_revision == scroll_layout_revision);
  REQUIRE(root->children[0]->measure_revision == content_measure_revision);
  REQUIRE(root->children[0]->layout_revision == content_layout_revision);

  ClickAt(runtime, {50.0F, 50.0F});
  REQUIRE(scroll_clicked == "Third");

  runtime.InvalidateRoot();
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_y == 45.0F);

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 30.0F},
          0.0F,
          100.0F,
      }
  );
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_y == 60.0F);

  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_y == 20.0F);
}

TEST_CASE("Scroll input may consume the complete platform update before default scrolling") {
  consume_scroll_input = true;
  received_scroll_input.reset();

  TestPlatform platform;
  UiWindow runtime{ScrollInputApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  const ScrollInputEvent input{
      .position = {50.0F, 40.0F},
      .delta_x = 12.0F,
      .delta_y = 30.0F,
      .modifiers = {.control = true},
  };
  REQUIRE(runtime.HandleScrollInput(input) == Point{12.0F, 30.0F});
  REQUIRE(received_scroll_input == input);
  REQUIRE(scroll_input_controller.Offset() == 0.0F);

  consume_scroll_input = false;
  REQUIRE(runtime.HandleScrollInput(input) == Point{0.0F, 30.0F});
  REQUIRE(scroll_input_controller.Offset() == 30.0F);

  REQUIRE(scroll_input_controller.ScrollTo(0.0F));
  runtime.BuildFrame();
  const Point boundary_consumption = runtime.HandleScrollInput({{50.0F, 40.0F}, 0.0F, -20.0F});
  REQUIRE(boundary_consumption == Point{});
  REQUIRE(runtime.RootNode()->scroll_state->Motion(Axis::Vertical).overscroll_offset == 0.0F);
}

TEST_CASE("Diagonal scroll input coordinates each axis independently") {
  TestPlatform platform;
  UiWindow runtime{CrossAxisNestedScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  REQUIRE(runtime.HandleScrollInput({{50.0F, 20.0F}, 25.0F, 30.0F}) == Point{25.0F, 30.0F});
  REQUIRE(cross_axis_inner_scroll.Offset() == 25.0F);
  REQUIRE(cross_axis_outer_scroll.Offset() == 30.0F);
}

TEST_CASE("A two-axis ScrollView keeps moving when one axis reaches its boundary", "[scroll2d]") {
  static ScrollController horizontal;
  static ScrollController vertical;
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    horizontal = UseScrollController();
    vertical = UseScrollController();
    return ScrollView(Spacer().With(huxerui::Frame{500.0F, 600.0F}))
        .ScrollBothAxes()
        .Controller(Axis::Horizontal, horizontal)
        .Controller(Axis::Vertical, vertical)
        .With(ScrollBar(), ScrollPhysics{.overscroll_enabled = true});
  }, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 100.0F}});
  runtime.BuildFrame();

  REQUIRE(runtime.HandleScrollInput({{60.0F, 50.0F}, 24.0F, 30.0F}) == Point{24.0F, 30.0F});
  REQUIRE(horizontal.Offset() == 24.0F);
  REQUIRE(vertical.Offset() == 30.0F);
  REQUIRE(horizontal.ScrollTo(horizontal.MaxOffset() - 10.0F));
  runtime.BuildFrame();

  platform.current_time = 1.0;
  runtime.HandlePointerEvent({PointerEventType::Down, 88, {85.0F, 70.0F}, PointerDeviceKind::Touch});
  platform.current_time = 1.02;
  runtime.HandlePointerEvent({PointerEventType::Move, 88, {65.0F, 50.0F}, PointerDeviceKind::Touch});
  REQUIRE(horizontal.Offset() == horizontal.MaxOffset());
  REQUIRE(vertical.Offset() == 50.0F);
  platform.current_time = 1.04;
  runtime.HandlePointerEvent({PointerEventType::Move, 88, {45.0F, 30.0F}, PointerDeviceKind::Touch});
  REQUIRE(horizontal.Offset() == horizontal.MaxOffset());
  REQUIRE(vertical.Offset() == 70.0F);
  platform.current_time = 1.05;
  runtime.HandlePointerEvent({PointerEventType::Up, 88, {45.0F, 30.0F}, PointerDeviceKind::Touch});
  runtime.BuildFrame();
  platform.current_time = 1.09;
  runtime.BuildFrame();
  REQUIRE(horizontal.Offset() == horizontal.MaxOffset());
  REQUIRE(vertical.Offset() > 70.0F);

  const auto* root = runtime.RootNode();
  const auto x_bar = detail::ResolveScrollBarGeometry(*root, Axis::Horizontal);
  const auto y_bar = detail::ResolveScrollBarGeometry(*root, Axis::Vertical);
  REQUIRE(x_bar);
  REQUIRE(y_bar);
  REQUIRE_FALSE(x_bar->track.Intersects(y_bar->track));
  const Point thumb{x_bar->thumb.x + x_bar->thumb.width * 0.5F, x_bar->thumb.y + x_bar->thumb.height * 0.5F};
  const float previous_y = vertical.Offset();
  runtime.HandlePointerEvent({PointerEventType::Down, 89, thumb, PointerDeviceKind::Mouse});
  runtime.HandlePointerEvent({PointerEventType::Move, 89, {thumb.x - 12.0F, thumb.y}, PointerDeviceKind::Mouse});
  runtime.HandlePointerEvent({PointerEventType::Up, 89, {thumb.x - 12.0F, thumb.y}, PointerDeviceKind::Mouse});
  REQUIRE(horizontal.Offset() < horizontal.MaxOffset());
  REQUIRE(vertical.Offset() == previous_y);
}

TEST_CASE("Focusing mounted content reveals it in both axes of its ScrollView", "[scroll2d]") {
  static std::optional<ViewHandle> target;
  static ScrollController horizontal;
  static ScrollController vertical;
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    target = UseViewHandle();
    horizontal = UseScrollController();
    vertical = UseScrollController();
    return ScrollView(Column {
      Spacer().With(huxerui::Frame{1.0F, 180.0F}),
      Row {
        Spacer().With(huxerui::Frame{220.0F, 1.0F}),
        Button("Reveal").With(*target),
      },
    }).ScrollBothAxes()
        .Controller(Axis::Horizontal, horizontal)
        .Controller(Axis::Vertical, vertical);
  }, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 100.0F}});
  runtime.BuildFrame();

  REQUIRE(target->RequestFocus());
  const auto& frame = *runtime.BuildCommit().semantic_frame;
  REQUIRE(horizontal.Offset() > 0.0F);
  REQUIRE(vertical.Offset() > 0.0F);
  const auto focused = std::ranges::find(frame.nodes, true, &SemanticNode::focused);
  REQUIRE(focused != frame.nodes.end());
  REQUIRE(focused->label == "Reveal");
  REQUIRE(focused->bounds.Intersection({0.0F, 0.0F, 120.0F, 100.0F}) == focused->bounds);
}

TEST_CASE("Focusing oversized content in a two-axis ScrollView uses the nearest offset", "[scroll2d]") {
  static std::optional<ViewHandle> target;
  static ScrollController horizontal;
  static ScrollController vertical;
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    target = UseViewHandle();
    horizontal = UseScrollController();
    vertical = UseScrollController();
    return ScrollView(Column {
      Spacer().With(huxerui::Frame{1.0F, 40.0F}),
      Row {
        Spacer().With(huxerui::Frame{50.0F, 1.0F}),
        Button("Oversized").With(huxerui::Frame{500.0F, 600.0F}, *target),
        Spacer().With(huxerui::Frame{50.0F, 1.0F}),
      },
      Spacer().With(huxerui::Frame{1.0F, 40.0F}),
    }).ScrollBothAxes()
        .Controller(Axis::Horizontal, horizontal)
        .Controller(Axis::Vertical, vertical);
  }, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 100.0F}});
  runtime.BuildFrame();

  const auto check = [&](Point initial, Point expected) {
    REQUIRE(horizontal.ScrollTo(initial.x));
    REQUIRE(vertical.ScrollTo(initial.y));
    runtime.BuildFrame();
    REQUIRE(target->RequestFocus());
    runtime.BuildFrame();
    REQUIRE(Point{horizontal.Offset(), vertical.Offset()} == expected);
  };

  SECTION("The target already covers the viewport") {
    check({60.0F, 80.0F}, {60.0F, 80.0F});
  }
  SECTION("The target starts inside the viewport") {
    check({0.0F, 0.0F}, {50.0F, 40.0F});
  }
  SECTION("The target ends inside the viewport") {
    check({480.0F, 570.0F}, {430.0F, 540.0F});
  }
}

TEST_CASE("Nested scroll hooks preserve pre offset post order and actual consumption") {
  scroll_hook_calls.clear();

  TestPlatform platform;
  UiWindow runtime{NestedScrollHookApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();
  REQUIRE(hook_inner_scroll.ScrollTo(1000.0F));
  REQUIRE(hook_outer_scroll.ScrollTo(1000.0F));
  runtime.BuildFrame();
  scroll_hook_calls.clear();

  const Point consumed = runtime.HandleScrollInput({{50.0F, 50.0F}, 0.0F, 30.0F});
  REQUIRE(consumed.x == 0.0F);
  REQUIRE(consumed.y == 14.0F);
  REQUIRE(scroll_hook_calls == std::vector<std::string>{"outer.pre", "inner.pre", "inner.post", "outer.post"});

  TestPlatform invalid_platform{platform.platform_resources};
  UiWindow invalid{
      +[]() -> View {
        return ScrollView {
          Spacer().With(huxerui::Frame{100.0F, 200.0F}),
        }.With(ScrollHook{"invalid", 20.0F, 0.0F});
      },
      invalid_platform,
  };
  invalid.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  invalid.BuildFrame();
  REQUIRE_THROWS_AS(invalid.HandleScrollInput({{50.0F, 30.0F}, 0.0F, 10.0F}), std::logic_error);
}

TEST_CASE("Scroll activity unifies indirect programmatic and direct changes") {
  scroll_activities.clear();

  TestPlatform platform;
  UiWindow runtime{ScrollActivityApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  runtime.HandleScrollInput({{50.0F, 40.0F}, 0.0F, 20.0F});
  REQUIRE(scroll_activities.back().source == ScrollSource::Wheel);
  REQUIRE(scroll_activities.back().phase == ScrollPhase::Update);
  REQUIRE(scroll_activities.back().delta == 20.0F);
  REQUIRE(scroll_activities.back().metrics.offset == 20.0F);

  REQUIRE(activity_scroll.ScrollBy(10.0F));
  REQUIRE(scroll_activities.back().source == ScrollSource::Programmatic);
  REQUIRE(scroll_activities.back().phase == ScrollPhase::Update);
  REQUIRE(scroll_activities.back().metrics.offset == 30.0F);

  scroll_activities.clear();
  runtime.HandlePointerEvent({PointerEventType::Down, 100, {50.0F, 60.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 100, {50.0F, 30.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 100, {50.0F, 30.0F}, PointerDeviceKind::Touch});
  REQUIRE(scroll_activities.size() >= 3);
  REQUIRE(scroll_activities.front().source == ScrollSource::Drag);
  REQUIRE(scroll_activities.front().phase == ScrollPhase::Begin);
  REQUIRE(scroll_activities[1].phase == ScrollPhase::Update);
  REQUIRE(scroll_activities.back().phase == ScrollPhase::End);
}

TEST_CASE("Direct touch overscroll keeps metrics clamped and settles its presentation displacement") {
  scroll_activities.clear();

  TestPlatform platform;
  UiWindow runtime{ScrollActivityApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 101, {50.0F, 30.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 101, {50.0F, 60.0F}, PointerDeviceKind::Touch});
  REQUIRE(activity_scroll.Offset() == 0.0F);
  REQUIRE(runtime.RootNode()->scroll_state->Motion(Axis::Vertical).overscroll_offset < 0.0F);
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->render_node.children_transform.translate_y > 0.0F);

  runtime.HandlePointerEvent({PointerEventType::Up, 101, {50.0F, 60.0F}, PointerDeviceKind::Touch});
  const auto& motion = runtime.RootNode()->scroll_state->Motion(Axis::Vertical);
  for (int frame = 0; frame < 10 && motion.overscroll_offset != 0.0F; ++frame) {
    platform.AdvanceTime(0.05);
    runtime.BuildFrame();
  }
  REQUIRE(runtime.RootNode()->scroll_state->Motion(Axis::Vertical).overscroll_offset == 0.0F);
  REQUIRE(activity_scroll.Offset() == 0.0F);
  const auto settlement = std::ranges::find_if(scroll_activities, [](const ScrollActivity& activity) {
    return activity.source == ScrollSource::Overscroll && activity.phase == ScrollPhase::Begin;
  });
  REQUIRE(settlement != scroll_activities.end());
  REQUIRE(scroll_activities.back().source == ScrollSource::Overscroll);
  REQUIRE(scroll_activities.back().phase == ScrollPhase::End);
}

TEST_CASE("Disabling an active scroll clears overscroll and cancels direct activity") {
  TestPlatform platform;
  UiWindow runtime{DisableableOverscrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 103, {50.0F, 30.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 103, {50.0F, 60.0F}, PointerDeviceKind::Touch});
  REQUIRE(runtime.RootNode()->scroll_state->Motion(Axis::Vertical).overscroll_offset < 0.0F);

  disableable_scroll_enabled = false;
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->scroll_state->Motion(Axis::Vertical).overscroll_offset == 0.0F);
  REQUIRE_FALSE(runtime.RootNode()->interaction.enabled);
}

TEST_CASE("Disabled scroll containers reject input but keep programmatic controller scrolls") {
  TestPlatform platform;
  UiWindow runtime{ProgrammaticRailApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 300.0F}});
  runtime.BuildFrame();

  const auto rail_node = [&]() -> const detail::MountedNode* {
    const detail::MountedNode* root = runtime.RootNode();
    return root != nullptr && !root->children.empty() ? root->children.front().get() : nullptr;
  };
  const detail::MountedNode* rail = rail_node();
  REQUIRE(rail != nullptr);
  REQUIRE(rail->scroll_state != nullptr);
  REQUIRE_FALSE(rail->interaction.enabled);
  REQUIRE(rail->scroll_state->Offset(Axis::Vertical) == 0.0F);

  // Control: an upward drag from offset zero must move the container while it is enabled.
  programmatic_rail_enabled = true;
  runtime.BuildFrame();
  rail = rail_node();
  REQUIRE(rail->interaction.enabled);
  runtime.HandlePointerEvent({PointerEventType::Down, 201, {30.0F, 40.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 201, {30.0F, 10.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 201, {30.0F, 10.0F}, PointerDeviceKind::Touch});
  REQUIRE(rail->scroll_state->Offset(Axis::Vertical) > 0.0F);

  // The same upward drag from zero must be rejected while the container is disabled.
  programmatic_rail_enabled = false;
  runtime.BuildFrame();
  rail = rail_node();
  REQUIRE_FALSE(rail->interaction.enabled);
  REQUIRE(disabled_rail_scroll.ScrollTo(0.0F));
  runtime.BuildFrame();
  rail = rail_node();
  REQUIRE(rail->scroll_state->Offset(Axis::Vertical) == 0.0F);

  runtime.HandlePointerEvent({PointerEventType::Down, 202, {30.0F, 40.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 202, {30.0F, 10.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 202, {30.0F, 10.0F}, PointerDeviceKind::Touch});
  REQUIRE(rail->scroll_state->Offset(Axis::Vertical) == 0.0F);
  REQUIRE(disabled_rail_scroll.Offset() == 0.0F);

  REQUIRE(disabled_rail_scroll.ScrollTo(30.0F));
  REQUIRE(disabled_rail_scroll.Offset() == 30.0F);
  runtime.BuildFrame();
  REQUIRE(rail->scroll_state->Offset(Axis::Vertical) == 30.0F);
}

TEST_CASE("Reduced motion clears released overscroll without retained settlement") {
  TestPlatform platform;
  UiWindow runtime{ReducedMotionOverscrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 104, {50.0F, 30.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 104, {50.0F, 60.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 104, {50.0F, 60.0F}, PointerDeviceKind::Touch});
  REQUIRE(runtime.RootNode()->children.front()->scroll_state->Motion(Axis::Vertical).overscroll_offset < 0.0F);

  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->children.front()->scroll_state->Motion(Axis::Vertical).overscroll_offset == 0.0F);
}

TEST_CASE("Platform scroll defaults apply when a container has no explicit physics") {
  TestPlatform platform;
  ScrollPhysics defaults;
  defaults.overscroll_enabled = false;
  platform.scroll_defaults = defaults;
  UiWindow runtime{ScrollInputApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();
  REQUIRE_FALSE(runtime.RootNode()->layout_values.contains(typeid(ScrollPhysics)));
  REQUIRE_FALSE(detail::ResolveScrollPhysics(*runtime.RootNode()).overscroll_enabled);

  runtime.HandlePointerEvent({PointerEventType::Down, 102, {50.0F, 30.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 102, {50.0F, 60.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 102, {50.0F, 60.0F}, PointerDeviceKind::Touch});
  REQUIRE(runtime.RootNode()->scroll_state->Motion(Axis::Vertical).overscroll_offset == 0.0F);
}

TEST_CASE("TestHorizontalScrollViewLayoutAndState") {
  TestPlatform platform;
  UiWindow runtime{HorizontalScrollViewApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->scroll_state->axis == Axis::Horizontal);
  REQUIRE(root->scroll_state->content_width == 180.0F);
  REQUIRE(root->scroll_state->content_height == 40.0F);
  REQUIRE(horizontal_view_scroll.Metrics().axis == Axis::Horizontal);
  REQUIRE(horizontal_view_scroll.ViewportExtent() == 100.0F);
  REQUIRE(horizontal_view_scroll.ContentExtent() == 180.0F);
  REQUIRE(horizontal_view_scroll.MaxOffset() == 80.0F);
  const auto scroll_bar = huxerui::detail::ResolveScrollBarGeometry(*root, huxerui::detail::ScrollAxis(*root));
  REQUIRE(scroll_bar.has_value());
  REQUIRE(scroll_bar->axis == Axis::Horizontal);

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 20.0F},
          45.0F,
          0.0F,
      }
  );
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_x == 45.0F);
  REQUIRE(root->scroll_state->offset_y == 0.0F);
  REQUIRE(root->children[0]->layout_offset.x == 0.0F);
  REQUIRE(root->render_node.children_transform.translate_x == -45.0F);
  REQUIRE(horizontal_view_scroll.Offset() == 45.0F);
}

TEST_CASE("TestScrollControllerControlsVirtualListAndDisconnects") {
  scroll_observer_compositions = 0;

  TestPlatform platform;
  UiWindow runtime{ControlledVirtualListApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(controlled_list_scroll.IsConnected());
  REQUIRE(root->scroll_state->offset_y == 40.0F);
  REQUIRE(controlled_list_scroll.Offset() == 40.0F);
  REQUIRE(controlled_list_scroll.MaxOffset() == 19900.0F);
  REQUIRE(controlled_list_scroll.ViewportExtent() == 100.0F);
  REQUIRE(controlled_list_scroll.ContentExtent() == 20000.0F);

  const int compositions_before_scroll = scroll_observer_compositions;
  REQUIRE(controlled_list_scroll.ScrollBy(20.0F));
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_y == 60.0F);
  REQUIRE(controlled_list_scroll.Offset() == 60.0F);
  REQUIRE(scroll_observer_compositions > compositions_before_scroll);

  REQUIRE(controlled_list_scroll.ScrollToItem(std::size_t{50}, ScrollAlignment::Center));
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_y == 960.0F);
  const auto centered =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), std::size_t{50});
  REQUIRE(centered != root->virtual_state->realized_indices.end());
  const std::size_t centered_position = static_cast<std::size_t>(centered - root->virtual_state->realized_indices.begin());
  REQUIRE(root->children[centered_position]->layout_offset.y == 40.0F);

  REQUIRE(controlled_list_scroll.ScrollTo(0.0F));
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->scroll_state->offset_y == 0.0F);

  show_controlled_scroll = false;
  runtime.BuildFrame();
  REQUIRE(!controlled_list_scroll.IsConnected());
  REQUIRE(!controlled_list_scroll.ScrollTo(100.0F));
}

TEST_CASE("TestScrollControllerExampleButtonsAndFollowUpFrame") {
  TestPlatform platform;
  UiWindow runtime{ScrollControllerExampleApp, platform};
  runtime.SetWindowMetrics({.viewport = {640.0F, 560.0F}});
  const int frames_before_build = platform.requested_frames;
  runtime.BuildFrame();

  REQUIRE(platform.requested_frames == frames_before_build);
  REQUIRE(runtime.LastCommit().next_frame_deadline == platform.current_time);
  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children.size() == 2);
  REQUIRE(root->children[0]->children.size() == 1);
  const auto* toolbar = root->children[0]->children[0].get();
  REQUIRE(toolbar->children.size() == 4);
  const auto* item_button = toolbar->children[1].get();
  const Rect item_button_bounds = item_button->PresentationBounds();

  ClickAt(
      runtime,
      {
          item_button_bounds.x + item_button_bounds.width * 0.5F,
          item_button_bounds.y + item_button_bounds.height * 0.5F,
      }
  );
  REQUIRE(example_scroll.Offset() > 0.0F);
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->children[1]->scroll_state->offset_y > 0.0F);

  root = runtime.RootNode();
  toolbar = root->children[0]->children[0].get();
  const auto* top_button = toolbar->children[0].get();
  const Rect top_button_bounds = top_button->PresentationBounds();
  ClickAt(
      runtime,
      {
          top_button_bounds.x + top_button_bounds.width * 0.5F,
          top_button_bounds.y + top_button_bounds.height * 0.5F,
      }
  );
  REQUIRE(example_scroll.Offset() == 0.0F);
  REQUIRE(runtime.RootNode()->children[1]->scroll_state->offset_y == 0.0F);
}

const detail::MountedNode* FindTextNode(const detail::MountedNode& node, std::string_view text) {
  if (node.text.PlainText() == text) {
    return &node;
  }
  for (const std::unique_ptr<detail::MountedNode>& child : node.children) {
    if (child) {
      if (const detail::MountedNode* found = FindTextNode(*child, text)) {
        return found;
      }
    }
  }
  return nullptr;
}

TEST_CASE("ScrollView without FillViewport keeps short content at its natural extent") {
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    return ScrollView(Column {
      Text("Short content"),
    }.With(MainAlign(MainAxisAlignment::End)));
  }, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 200.0F}});
  runtime.BuildFrame();
  const detail::MountedNode* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->scroll_state != nullptr);
  REQUIRE(root->scroll_state->content_height == 20.0F);
  const detail::MountedNode* text = FindTextNode(*root, "Short content");
  REQUIRE(text != nullptr);
  REQUIRE(text->PresentationBounds().y == 0.0F);
}

TEST_CASE("ScrollView FillViewport raises short content to the viewport extent") {
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    return ScrollView(Column {
      Text("Short content"),
    }.With(MainAlign(MainAxisAlignment::End))).FillViewport();
  }, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 200.0F}});
  runtime.BuildFrame();
  const detail::MountedNode* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->scroll_state != nullptr);
  REQUIRE(root->scroll_state->content_height == 200.0F);
  const detail::MountedNode* text = FindTextNode(*root, "Short content");
  REQUIRE(text != nullptr);
  REQUIRE(text->PresentationBounds().y == Catch::Approx(180.0F));
}

TEST_CASE("ScrollView FillViewport follows the horizontal scroll axis") {
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    return ScrollView(Row {
      Text("Abc"),
    }.With(MainAlign(MainAxisAlignment::End)))
        .ScrollAxis(Axis::Horizontal)
        .FillViewport();
  }, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 40.0F}});
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->scroll_state->content_width == 200.0F);
  const detail::MountedNode* text = FindTextNode(*runtime.RootNode(), "Abc");
  REQUIRE(text != nullptr);
  REQUIRE(text->PresentationBounds().x == Catch::Approx(170.0F));
}

TEST_CASE("ScrollView FillViewport keeps larger content scrollable") {
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    return ScrollView(Column {
      Text("Oversized"),
    }.With(Frame{.height = 400.0F}, MainAlign(MainAxisAlignment::End))).FillViewport();
  }, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 200.0F}});
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->scroll_state->content_height == 400.0F);
  runtime.HandleScrollInput(ScrollInputEvent{{100.0F, 100.0F}, 0.0F, 100.0F});
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->scroll_state->offset_y == 100.0F);
}

TEST_CASE("ScrollView FillViewport raises both enabled axes") {
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    return ScrollView(Column {
      Spacer().With(Frame{40.0F, 30.0F}),
    }).ScrollBothAxes().FillViewport();
  }, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 150.0F}});
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->scroll_state->content_width == 200.0F);
  REQUIRE(runtime.RootNode()->scroll_state->content_height == 150.0F);
}

TEST_CASE("ScrollView FillViewport forwards a minimum on an unbounded axis") {
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    View inner = ScrollView(Text("Short content")).FillViewport().With(Frame{.min_height = 100.0F});
    return ScrollView(std::move(inner));
  }, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 200.0F}});
  runtime.BuildFrame();

  REQUIRE(runtime.RootNode()->children.size() == 1);
  const auto& inner = *runtime.RootNode()->children.front();
  REQUIRE(inner.scroll_state != nullptr);
  REQUIRE(inner.scroll_state->content_height == 100.0F);
}

TEST_CASE("TestScrollControllerRefinesVariableItemAlignmentAfterRealization") {
  TestPlatform platform;
  UiWindow runtime{VariableExtentScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 400.0F}});
  runtime.BuildFrame();
  REQUIRE(variable_list_scroll.ScrollToItem(1000, ScrollAlignment::End));
  for (int frame = 0; frame < 8; ++frame) {
    runtime.BuildFrame();
  }
  REQUIRE(variable_list_scroll.Offset() == variable_list_scroll.MaxOffset());
  const auto* root = runtime.RootNode();
  REQUIRE(root->virtual_state->realized_indices.back() == 1000);
  REQUIRE(root->children.back()->layout_offset.y + root->children.back()->bounds.height == 400.0F);
  const auto settled = variable_list_scroll.Metrics();
  runtime.BuildFrame();
  REQUIRE(variable_list_scroll.Metrics() == settled);
}

TEST_CASE("Disabled virtual list refines item alignment after realization") {
  TestPlatform platform;
  UiWindow runtime{DisabledEstimatedItemScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 400.0F}});
  runtime.BuildFrame();

  REQUIRE(disabled_estimated_scroll.ScrollToItem(1000, ScrollAlignment::End));
  REQUIRE(disabled_estimated_scroll.Offset() == Catch::Approx(83684.0F));

  for (int frame = 0; frame < 8; ++frame) {
    runtime.BuildFrame();
  }
  REQUIRE(disabled_estimated_scroll.MaxOffset() > 83684.0F);
  REQUIRE(disabled_estimated_scroll.Offset() == Catch::Approx(disabled_estimated_scroll.MaxOffset()));
  const auto* root = runtime.RootNode();
  REQUIRE_FALSE(root->interaction.enabled);
  REQUIRE(root->virtual_state->realized_indices.back() == 1000);
  REQUIRE(root->children.back()->layout_offset.y == Catch::Approx(280.0F));
  REQUIRE(root->children.back()->layout_offset.y + root->children.back()->bounds.height ==
          Catch::Approx(400.0F));
}

TEST_CASE("TestScrollControllerDirectScrollingCancelsPendingItemAlignment") {
  TestPlatform platform;
  UiWindow runtime{VariableExtentScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 400.0F}});
  runtime.BuildFrame();
  REQUIRE(variable_list_scroll.ScrollToItem(1000, ScrollAlignment::End));
  runtime.BuildFrame();
  SECTION("New offset") { REQUIRE(variable_list_scroll.ScrollTo(0.0F)); }
  SECTION("Wheel input") {
    runtime.HandleScrollInput({{40.0F, 40.0F}, 0.0F, -500.0F});
  }
  for (int frame = 0; frame < 8; ++frame) {
    runtime.BuildFrame();
  }
  REQUIRE(variable_list_scroll.Offset() < variable_list_scroll.MaxOffset() - 100.0F);
  const auto settled = variable_list_scroll.Metrics();
  runtime.BuildFrame();
  REQUIRE(variable_list_scroll.Metrics() == settled);
}

TEST_CASE("TestScrollControllerDoesNotReplayPendingAlignmentAfterRemount") {
  static ScrollController scroll;
  static bool visible;
  scroll = ScrollController{};
  visible = true;
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    if (!visible) {
      return Text("Hidden");
    }
    return VirtualList(std::size_t{1001}, [](std::size_t index) {
      return Text::Format("Block {}", index).With(Frame{.height = index == 1000 ? 120.0F : 46.0F}).Key(index);
    }).EstimatedItemExtent(84.0F).Controller(scroll);
  }, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 400.0F}});
  runtime.BuildFrame();
  REQUIRE(scroll.ScrollToItem(1000, ScrollAlignment::End));
  visible = false;
  runtime.InvalidateRoot();
  runtime.BuildFrame();
  REQUIRE_FALSE(scroll.IsConnected());
  visible = true;
  runtime.InvalidateRoot();
  for (int frame = 0; frame < 8; ++frame) {
    runtime.BuildFrame();
  }
  REQUIRE(scroll.IsConnected());
  REQUIRE(scroll.Offset() == 0.0F);
}

TEST_CASE("TestScrollControllerControlsVirtualGridItems") {
  TestPlatform platform;
  UiWindow runtime{ControlledVirtualGridApp, platform};
  runtime.SetWindowMetrics({.viewport = {90.0F, 48.0F}});
  runtime.BuildFrame();

  REQUIRE(controlled_grid_scroll.IsConnected());
  REQUIRE(controlled_grid_scroll.ScrollToItem(std::size_t{50}));
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_y == 384.0F);
  const auto item =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), std::size_t{50});
  REQUIRE(item != root->virtual_state->realized_indices.end());
  std::size_t item_position = static_cast<std::size_t>(item - root->virtual_state->realized_indices.begin());
  REQUIRE(root->children[item_position]->layout_offset.y == 0.0F);

  REQUIRE(controlled_grid_scroll.ScrollToItem(std::size_t{50}, ScrollAlignment::Center));
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_y == 370.0F);
  const auto centered =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), std::size_t{50});
  REQUIRE(centered != root->virtual_state->realized_indices.end());
  item_position = static_cast<std::size_t>(centered - root->virtual_state->realized_indices.begin());
  REQUIRE(root->children[item_position]->layout_offset.y == 14.0F);
}

TEST_CASE("TestScrollControllerControlsScrollView") {
  TestPlatform platform;
  UiWindow runtime{ControlledScrollViewApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(controlled_view_scroll.IsConnected());
  REQUIRE(root->scroll_state->offset_y == 20.0F);
  REQUIRE(controlled_view_scroll.Offset() == 20.0F);
  REQUIRE(controlled_view_scroll.MaxOffset() == 300.0F);
  REQUIRE(controlled_view_scroll.ViewportExtent() == 100.0F);
  REQUIRE(controlled_view_scroll.ContentExtent() == 400.0F);

  REQUIRE(controlled_view_scroll.ScrollBy(30.0F));
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->scroll_state->offset_y == 50.0F);
  REQUIRE(controlled_view_scroll.Offset() == 50.0F);
  REQUIRE(!controlled_view_scroll.ScrollToItem(std::size_t{3}));
}

TEST_CASE("TestGrowScrollViewRetainsOffsetWhenDescendantScopeRecomposes") {
  TestPlatform platform;
  UiWindow runtime{ScopedScrollViewApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();
  auto* scroll = runtime.RootNode()->children[1].get();
  REQUIRE(scroll->scroll_state->content_height - scroll->measured_size.height == 30.0F);
  const ScrollMetrics initial_metrics{
      .axis = Axis::Vertical,
      .offset = 0.0F,
      .maximum_offset = 30.0F,
      .viewport_extent = 60.0F,
      .content_extent = 90.0F,
  };
  REQUIRE(scoped_grow_scroll.Metrics() == initial_metrics);

  runtime.HandleScrollInput({{50.0F, 60.0F}, 0.0F, 20.0F});
  runtime.BuildFrame();
  REQUIRE(scroll->scroll_state->offset_y == 20.0F);
  REQUIRE(scoped_grow_scroll.Offset() == 20.0F);

  scoped_scroll_content_changed = true;
  runtime.BuildFrame();
  REQUIRE(scroll->scroll_state->offset_y == 20.0F);
  REQUIRE(scoped_grow_scroll.Offset() == 20.0F);

  scoped_scroll_content_height = 10.0F;
  runtime.BuildFrame();
  REQUIRE(scroll->scroll_state->offset_y == 0.0F);
  const ScrollMetrics clamped_metrics{
      .axis = Axis::Vertical,
      .offset = 0.0F,
      .maximum_offset = 0.0F,
      .viewport_extent = 60.0F,
      .content_extent = 30.0F,
  };
  REQUIRE(scoped_grow_scroll.Metrics() == clamped_metrics);
}

namespace {

struct ScrollSourceRecorder {
  class Extension;

  std::vector<ScrollSource>* pre_sources = nullptr;
  std::vector<ScrollSource>* post_sources = nullptr;

  bool operator==(const ScrollSourceRecorder&) const = default;
};

class ScrollSourceRecorder::Extension final : public NodeExtension {
public:
  Extension(ViewNode&, const ScrollSourceRecorder& spec) : spec_(spec) {}

  void Update(ViewNode&, const ScrollSourceRecorder& spec) {
    spec_ = spec;
  }

  float OnPreScroll(ViewNode&, Axis, float, ScrollSource source) override {
    if (spec_.pre_sources != nullptr) {
      spec_.pre_sources->push_back(source);
    }
    return 0.0F;
  }

  float OnPostScroll(ViewNode&, Axis, float, float, ScrollSource source) override {
    if (spec_.post_sources != nullptr) {
      spec_.post_sources->push_back(source);
    }
    return 0.0F;
  }

private:
  ScrollSourceRecorder spec_;
};

} // namespace

TEST_CASE("TestTouchpadScrollLocksRouteAcrossCursorMovementAndCancelsOnInterruptions") {
  static ScrollController outer_controller;
  static ScrollController inner_controller;
  static State<bool> show_inner;

  const auto build_app = []() -> View {
    auto outer = UseScrollController();
    auto inner = UseScrollController();
    auto visible = UseState(true);
    outer_controller = outer;
    inner_controller = inner;
    show_inner = visible;

    std::vector<View> children;
    children.push_back(Text("Header").With(Frame{100.0F, 30.0F}));
    if (visible.Get()) {
      children.push_back(
          ScrollView {
            Spacer().With(Frame{100.0F, 240.0F}),
          }
              .Controller(inner)
              .With(
                  Frame{100.0F, 40.0F},
                  ScrollActivityProbe{},
                  ScrollPhysics{.fling_enabled = false}
              )
      );
    }
    children.push_back(Text("Footer").With(Frame{100.0F, 300.0F}));
    return ScrollView {
      Column(std::move(children)),
    }
        .Controller(outer)
        .With(ScrollPhysics{.fling_enabled = false});
  };

  SECTION("Locked route keeps scrolling inner container when cursor drifts onto outer footer") {
    scroll_activities.clear();
    TestPlatform platform;
    UiWindow runtime{build_app, platform};
    runtime.SetWindowMetrics({.viewport = {100.0F, 120.0F}});
    runtime.BuildFrame();

    // Start inside the inner ScrollView (y in [30, 70]), then move the cursor onto Footer (y = 100).
    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Begin,
    });
    REQUIRE(runtime.HandleScrollInput({
                .position = {50.0F, 50.0F},
                .delta_y = 20.0F,
                .kind = ScrollInputKind::Touchpad,
                .phase = ScrollInputPhase::Update,
            }) == Point{0.0F, 20.0F});
    platform.AdvanceTime(0.016);
    REQUIRE(runtime.HandleScrollInput({
                .position = {50.0F, 100.0F},
                .delta_y = 25.0F,
                .kind = ScrollInputKind::Touchpad,
                .phase = ScrollInputPhase::Update,
            }) == Point{0.0F, 25.0F});
    runtime.BuildFrame();
    REQUIRE(inner_controller.Offset() == Catch::Approx(45.0F));
    REQUIRE(outer_controller.Offset() == 0.0F);

    runtime.HandleScrollInput({
        .position = {50.0F, 100.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::End,
    });
    REQUIRE(scroll_activities.size() == 4);
    REQUIRE(scroll_activities[0].source == ScrollSource::Touchpad);
    REQUIRE(scroll_activities[0].phase == ScrollPhase::Begin);
    REQUIRE(scroll_activities[1].source == ScrollSource::Touchpad);
    REQUIRE(scroll_activities[1].phase == ScrollPhase::Update);
    REQUIRE(scroll_activities[1].delta == Catch::Approx(20.0F));
    REQUIRE(scroll_activities[2].source == ScrollSource::Touchpad);
    REQUIRE(scroll_activities[2].phase == ScrollPhase::Update);
    REQUIRE(scroll_activities[2].delta == Catch::Approx(25.0F));
    REQUIRE(scroll_activities[3].source == ScrollSource::Touchpad);
    REQUIRE(scroll_activities[3].phase == ScrollPhase::End);
    REQUIRE(scroll_activities[3].release_velocity > 1000.0F);
  }

  SECTION("Unmounting a locked target cancels the session without jumping to outer scrollable") {
    scroll_activities.clear();
    TestPlatform platform;
    UiWindow runtime{build_app, platform};
    runtime.SetWindowMetrics({.viewport = {100.0F, 120.0F}});
    runtime.BuildFrame();

    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Begin,
    });
    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .delta_y = 15.0F,
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Update,
    });
    REQUIRE(inner_controller.Offset() == Catch::Approx(15.0F));

    show_inner = false;
    runtime.BuildFrame();

    // Trailing Update packets from the canceled finger contact must not retarget the outer ScrollView.
    REQUIRE(runtime.HandleScrollInput({
                .position = {50.0F, 50.0F},
                .delta_y = 30.0F,
                .kind = ScrollInputKind::Touchpad,
                .phase = ScrollInputPhase::Update,
            }) == Point{0.0F, 0.0F});
    REQUIRE(outer_controller.Offset() == 0.0F);

    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::End,
    });

    // A fresh gesture after End locks onto the remaining outer ScrollView normally.
    runtime.HandleScrollInput({
        .position = {50.0F, 50.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Begin,
    });
    REQUIRE(runtime.HandleScrollInput({
                .position = {50.0F, 50.0F},
                .delta_y = 30.0F,
                .kind = ScrollInputKind::Touchpad,
                .phase = ScrollInputPhase::Update,
            }) == Point{0.0F, 30.0F});
    REQUIRE(outer_controller.Offset() == Catch::Approx(30.0F));
  }

  SECTION("Discrete wheel, pointer Down, and window deactivation cancel active touchpad contact") {
    for (int mode = 0; mode < 3; ++mode) {
      CAPTURE(mode);
      scroll_activities.clear();
      TestPlatform platform;
      UiWindow runtime{build_app, platform};
      runtime.SetWindowMetrics({.viewport = {100.0F, 120.0F}});
      runtime.BuildFrame();

      runtime.HandleScrollInput({
          .position = {50.0F, 50.0F},
          .kind = ScrollInputKind::Touchpad,
          .phase = ScrollInputPhase::Begin,
      });
      runtime.HandleScrollInput({
          .position = {50.0F, 50.0F},
          .delta_y = 12.0F,
          .kind = ScrollInputKind::Touchpad,
          .phase = ScrollInputPhase::Update,
      });

      if (mode == 0) {
        runtime.HandleScrollInput({
            .position = {50.0F, 100.0F},
            .delta_y = 20.0F,
            .kind = ScrollInputKind::Wheel,
        });
        REQUIRE(outer_controller.Offset() == Catch::Approx(20.0F));
      } else if (mode == 1) {
        runtime.HandlePointerEvent({PointerEventType::Down, 91, {50.0F, 50.0F}, PointerDeviceKind::Mouse,
                                    PointerButton::Primary, PointerButton::Primary});
        runtime.HandlePointerEvent({PointerEventType::Up, 91, {50.0F, 50.0F}, PointerDeviceKind::Mouse,
                                    PointerButton::Primary, PointerButton::None});
      } else {
        runtime.CoreRuntime().UpdateWindowLifecycleState(WindowLifecycleState::Inactive);
      }

      const auto canceled = std::ranges::find_if(scroll_activities, [](const ScrollActivity& activity) {
        return activity.source == ScrollSource::Touchpad && activity.phase == ScrollPhase::Cancel;
      });
      REQUIRE(canceled != scroll_activities.end());
      REQUIRE(canceled->release_velocity == 0.0F);
    }
  }
}

TEST_CASE("TestPreScrollExtensionsDistinguishTouchpadMomentumAndWheelAndPlatformMomentumInterrupts") {
  static ScrollController controller;
  static std::vector<ScrollSource> pre_sources;
  static std::vector<ScrollSource> post_sources;
  static bool refresh_requested = false;

  pre_sources.clear();
  post_sources.clear();
  refresh_requested = false;

  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{[]() -> View {
    auto scroll = UseScrollController();
    controller = scroll;
    return RefreshBox(
               ScrollView {
                 Spacer().With(Frame{100.0F, 150.0F}),
               }
                   .Controller(scroll)
                   .With(ScrollSourceRecorder{&pre_sources, &post_sources}),
               false
    )
        .OnRefresh([] { refresh_requested = true; });
  }, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  // Leading upward touchpad/wheel/momentum overscroll must never arm RefreshBox (Drag only).
  runtime.HandleScrollInput({
      .position = {50.0F, 50.0F},
      .kind = ScrollInputKind::Touchpad,
      .phase = ScrollInputPhase::Begin,
  });
  runtime.HandleScrollInput({
      .position = {50.0F, 50.0F},
      .delta_y = -120.0F,
      .kind = ScrollInputKind::Touchpad,
      .phase = ScrollInputPhase::Update,
  });
  runtime.HandleScrollInput({
      .position = {50.0F, 50.0F},
      .kind = ScrollInputKind::Touchpad,
      .phase = ScrollInputPhase::End,
      .platform_momentum = true,
  });
  runtime.HandleScrollInput({
      .position = {50.0F, 50.0F},
      .delta_y = -80.0F,
      .kind = ScrollInputKind::Touchpad,
      .phase = ScrollInputPhase::Momentum,
  });
  runtime.BuildFrame();
  REQUIRE_FALSE(refresh_requested);
  REQUIRE(post_sources == std::vector<ScrollSource>{
                              ScrollSource::Touchpad,
                              ScrollSource::Momentum,
                          });

  pre_sources.clear();
  post_sources.clear();

  // Active touchpad contact reports ScrollSource::Touchpad; platform momentum reports ScrollSource::Momentum.
  runtime.HandleScrollInput({
      .position = {50.0F, 50.0F},
      .kind = ScrollInputKind::Touchpad,
      .phase = ScrollInputPhase::Begin,
  });
  REQUIRE(runtime.HandleScrollInput({
              .position = {50.0F, 50.0F},
              .delta_y = 20.0F,
              .kind = ScrollInputKind::Touchpad,
              .phase = ScrollInputPhase::Update,
          }) == Point{0.0F, 20.0F});
  runtime.HandleScrollInput({
      .position = {50.0F, 50.0F},
      .kind = ScrollInputKind::Touchpad,
      .phase = ScrollInputPhase::End,
      .platform_momentum = true,
  });
  REQUIRE(runtime.HandleScrollInput({
              .position = {50.0F, 50.0F},
              .delta_y = 15.0F,
              .kind = ScrollInputKind::Touchpad,
              .phase = ScrollInputPhase::Momentum,
          }) == Point{0.0F, 15.0F});
  REQUIRE(controller.Offset() == Catch::Approx(35.0F));

  // Key press interrupts remaining platform momentum frames until the next Touchpad Begin.
  runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::ArrowDown});
  REQUIRE(runtime.HandleScrollInput({
              .position = {50.0F, 50.0F},
              .delta_y = 25.0F,
              .kind = ScrollInputKind::Touchpad,
              .phase = ScrollInputPhase::Momentum,
          }) == Point{0.0F, 0.0F});
  REQUIRE(controller.Offset() == Catch::Approx(35.0F));

  // Discrete wheel reports ScrollSource::Wheel and forwards unconsumed boundary remainder to OnPostScroll.
  REQUIRE(runtime.HandleScrollInput({
              .position = {50.0F, 50.0F},
              .delta_y = 30.0F,
              .kind = ScrollInputKind::Wheel,
          }) == Point{0.0F, 15.0F});
  REQUIRE(controller.Offset() == Catch::Approx(50.0F));

  REQUIRE(pre_sources == std::vector<ScrollSource>{
                             ScrollSource::Touchpad,
                             ScrollSource::Momentum,
                             ScrollSource::Wheel,
                         });
  REQUIRE(post_sources == std::vector<ScrollSource>{
                              ScrollSource::Wheel,
                          });
}

} // namespace huxerui::test
