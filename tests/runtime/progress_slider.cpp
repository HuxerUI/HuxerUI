#include "runtime_test_support.h"

#include <limits>

namespace huxerui::test {
namespace {

int slider_key_events = 0;
State<float> progress_circle_value;
State<float> progress_bar_value;
State<double> progress_bar_animation_duration;
State<float> slider_value;
int slider_changes = 0;

View DeterminateProgressCircleApp() {
  auto progress = UseState(0.25F);
  progress_circle_value = progress;
  return Row {
    ProgressCircle(progress),
  };
}

View IndeterminateProgressCircleApp() {
  return ProgressCircle();
}

View EmptyProgressCircleApp() {
  return ProgressCircle(-1.0F);
}

View FullProgressCircleApp() {
  return ProgressCircle(2.0F);
}

View ReducedMotionProgressTheme(View content) {
  ThemeSpec spec = huxerui::HuxerLightThemeSpec();
  spec.motion.reduced_motion = true;
  return Theme {ThemeDefinition{spec}, std::move(content)};
}

View ReducedMotionProgressCircleApp() {
  return ReducedMotionProgressTheme(ProgressCircle());
}

View MaterialDeterminateProgressCircleApp() {
  return huxerui::MaterialTheme {
    Row {
      ProgressCircle(0.25F),
    },
  };
}

View MaterialIndeterminateProgressCircleApp() {
  return huxerui::MaterialTheme {
    Row {
      ProgressCircle(),
    },
  };
}

View DeterminateProgressBarApp() {
  auto progress = UseState(0.25F);
  progress_bar_value = progress;
  return Row {
    ProgressBar(progress),
  };
}

View IndeterminateProgressBarApp() {
  return Row {
    ProgressBar(),
  };
}

View EmptyProgressBarApp() {
  return Row {
    ProgressBar(-1.0F),
  };
}

View FullProgressBarApp() {
  return Row {
    ProgressBar(2.0F),
  };
}

View ReducedMotionProgressBarApp() {
  return ReducedMotionProgressTheme(Row {ProgressBar()});
}

View MaterialDeterminateProgressBarApp() {
  return huxerui::MaterialTheme {ProgressBar(0.25F)};
}

View MaterialIndeterminateProgressBarApp() {
  return huxerui::MaterialTheme {ProgressBar()};
}

View ReducedMotionMaterialTheme(View content) {
  ThemeSpec spec = huxerui::MaterialLightThemeSpec();
  spec.motion.reduced_motion = true;
  return Theme {huxerui::MaterialThemeDefinition(std::move(spec)), std::move(content)};
}

View ReducedMotionMaterialProgressBarApp() {
  return ReducedMotionMaterialTheme(ProgressBar());
}

View AdjustableProgressBarApp() {
  auto duration = UseState(ProgressBarStyle::Default().animation_duration);
  progress_bar_animation_duration = duration;
  ProgressBarStyle style = ProgressBarStyle::Default();
  style.animation_duration = duration.Get();
  ThemeDefinition definition;
  definition.Set(style);
  return Theme {
    std::move(definition),
    Row {
      ProgressBar(),
    },
  };
}

View SliderApp() {
  auto value = UseState(4.0F);
  slider_value = value;
  return Row {
    Slider(value)
        .Range(0.0F, 10.0F)
        .Step(2.0F)
        .OnChanged([value](float changed) {
          ++slider_changes;
          value = changed;
        })
        .On<ViewEvents::KeyDown>([](const KeyEvent&) {
          ++slider_key_events;
          return true;
        }),
  };
}

State<float> lifecycle_slider_value;
State<float> lifecycle_slider_maximum;
State<float> lifecycle_slider_step;
State<bool> lifecycle_slider_enabled;
State<bool> lifecycle_slider_visible;
std::vector<std::pair<std::string, float>> slider_lifecycle_events;
bool accept_slider_proposals = true;

View SliderLifecycleApp() {
  lifecycle_slider_value = UseState(4.0F);
  lifecycle_slider_maximum = UseState(10.0F);
  lifecycle_slider_step = UseState(2.0F);
  lifecycle_slider_enabled = UseState(true);
  lifecycle_slider_visible = UseState(true);
  if (!lifecycle_slider_visible.Get()) {
    return Text("Replacement");
  }
  return Slider(lifecycle_slider_value)
      .Range(0.0F, lifecycle_slider_maximum.Get())
      .Step(lifecycle_slider_step.Get())
      .OnStarted([](float value) { slider_lifecycle_events.emplace_back("started", value); })
      .OnChanged([](float value) {
        slider_lifecycle_events.emplace_back("changed", value);
        if (accept_slider_proposals) {
          lifecycle_slider_value = value;
        }
      })
      .OnCommitted([](float value) { slider_lifecycle_events.emplace_back("committed", value); })
      .OnCanceled([] { slider_lifecycle_events.emplace_back("canceled", 0.0F); })
      .With(Enabled{lifecycle_slider_enabled.Get()});
}

View MaterialSliderApp() {
  return huxerui::MaterialTheme {
    Row {
      Slider(4.0F).Range(0.0F, 10.0F).Step(2.0F),
    },
  };
}

View DisabledSliderApp() {
  return huxerui::MaterialTheme {
    Slider(0.5F).OnChanged([](float) { ++slider_changes; }).With(Enabled{false}),
  };
}

} // namespace

TEST_CASE("TestProgressCircleDrawingStateAndAnimation") {
  constexpr float pi = 3.14159265358979323846F;
  const auto arcs = [](const FlattenedScene& scene) {
    std::vector<DrawArcCommand> result;
    for (const auto& command : scene.Commands()) {
      if (const auto* arc = std::get_if<DrawArcCommand>(&command)) {
        result.push_back(*arc);
      }
    }
    return result;
  };

  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow determinate{DeterminateProgressCircleApp, platform};
  determinate.SetWindowMetrics({.viewport = {64.0F, 64.0F}});
  const FlattenedScene& initial = determinate.BuildFrame();
  const auto initial_arcs = arcs(initial);
  REQUIRE(initial_arcs.size() == 2);
  REQUIRE(std::abs(initial_arcs[0].sweep_angle - pi * 2.0F) < 0.001F);
  REQUIRE(initial_arcs[0].style.cap == StrokeCap::Butt);
  REQUIRE(std::abs(initial_arcs[1].sweep_angle - pi * 0.5F) < 0.001F);
  REQUIRE(initial_arcs[1].style.cap == StrokeCap::Round);

  const auto* root = determinate.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children.size() == 1);
  const auto* progress_node = root->children[0].get();
  REQUIRE(progress_node->kind == huxerui::detail::NodeKind::ProgressCircle);
  REQUIRE(progress_node->measured_size.width == ProgressCircleStyle::Default().size);
  REQUIRE(progress_node->measured_size.height == ProgressCircleStyle::Default().size);
  const std::uint64_t identity = progress_node->identity;

  progress_circle_value = 0.75F;
  const auto updated_arcs = arcs(determinate.BuildFrame());
  REQUIRE(updated_arcs.size() == 2);
  REQUIRE(std::abs(updated_arcs[1].sweep_angle - pi * 1.5F) < 0.001F);
  REQUIRE(determinate.RootNode()->children[0]->identity == identity);

  TestPlatform empty_platform{platform.platform_resources};
  UiWindow empty{EmptyProgressCircleApp, empty_platform};
  empty.SetWindowMetrics({.viewport = {64.0F, 64.0F}});
  REQUIRE(arcs(empty.BuildFrame()).size() == 1);

  TestPlatform full_platform{platform.platform_resources};
  UiWindow full{FullProgressCircleApp, full_platform};
  full.SetWindowMetrics({.viewport = {64.0F, 64.0F}});
  const auto full_arcs = arcs(full.BuildFrame());
  REQUIRE(full_arcs.size() == 2);
  REQUIRE(std::abs(full_arcs[1].sweep_angle - pi * 2.0F) < 0.001F);

  TestPlatform animated_platform;
  animated_platform.platform_resources = BuiltinTestResources();
  UiWindow animated{IndeterminateProgressCircleApp, animated_platform};
  animated.SetWindowMetrics({.viewport = {64.0F, 64.0F}});
  const int requests_before = animated_platform.requested_frames;
  const auto animated_initial = arcs(animated.BuildFrame());
  REQUIRE(animated_initial.size() == 2);
  REQUIRE(animated_platform.requested_frames == requests_before);
  REQUIRE(animated.LastCommit().next_frame_deadline == animated_platform.current_time);
  const float initial_start = animated_initial[1].start_angle;

  animated_platform.AdvanceTime(0.48);
  const auto animated_next = arcs(animated.BuildFrame());
  REQUIRE(animated_next.size() == 2);
  REQUIRE(std::abs(animated_next[1].start_angle - initial_start) > 0.1F);

  TestPlatform reduced_platform;
  reduced_platform.platform_resources = BuiltinTestResources();
  UiWindow reduced{ReducedMotionProgressCircleApp, reduced_platform};
  reduced.SetWindowMetrics({.viewport = {64.0F, 64.0F}});
  const int reduced_requests_before = reduced_platform.requested_frames;
  const auto reduced_arcs = arcs(reduced.BuildFrame());
  REQUIRE(reduced_arcs.size() == 2);
  REQUIRE(reduced_platform.requested_frames == reduced_requests_before);
  REQUIRE_FALSE(reduced.LastCommit().next_frame_deadline.has_value());
}

TEST_CASE("TestMaterialProgressCircleUsesVisibleGapAndPulsingArcMotion") {
  constexpr float pi = 3.14159265358979323846F;
  const auto arcs = [](const FlattenedScene& scene) {
    std::vector<DrawArcCommand> result;
    for (const PaintCommand& command : scene.Commands()) {
      if (const auto* arc = std::get_if<DrawArcCommand>(&command)) {
        result.push_back(*arc);
      }
    }
    return result;
  };
  const ProgressCircleStyle style = ThemeDefinitionValue<ProgressCircleStyle>(MaterialThemeDefinition());

  TestPlatform determinate_platform;
  determinate_platform.platform_resources = BuiltinTestResources();
  UiWindow determinate{MaterialDeterminateProgressCircleApp, determinate_platform};
  determinate.SetWindowMetrics({.viewport = {64.0F, 64.0F}});
  const auto determinate_arcs = arcs(determinate.BuildFrame());
  REQUIRE(determinate_arcs.size() == 2);
  const DrawArcCommand& track = determinate_arcs[0];
  const DrawArcCommand& indicator = determinate_arcs[1];
  const float expected_gap_angle =
      (style.track_gap + style.stroke_width) / (style.size * 0.5F - style.stroke_width * 0.5F);
  REQUIRE(track.color == style.track_color);
  REQUIRE(track.style.cap == StrokeCap::Round);
  REQUIRE(indicator.style.cap == StrokeCap::Round);
  REQUIRE(std::abs(track.start_angle - (indicator.start_angle + indicator.sweep_angle + expected_gap_angle)) < 0.001F);
  REQUIRE(std::abs(track.sweep_angle - (pi * 2.0F - indicator.sweep_angle - expected_gap_angle * 2.0F)) < 0.001F);

  TestPlatform animated_platform;
  animated_platform.platform_resources = BuiltinTestResources();
  UiWindow animated{MaterialIndeterminateProgressCircleApp, animated_platform};
  animated.SetWindowMetrics({.viewport = {64.0F, 64.0F}});
  const auto initial = arcs(animated.BuildFrame());
  REQUIRE(initial.size() == 1);
  REQUIRE(initial[0].color == style.indicator_color);
  REQUIRE(std::abs(initial[0].sweep_angle - pi * 2.0F * style.minimum_indeterminate_arc_fraction) < 0.001F);

  animated_platform.AdvanceTime(style.animation_duration * 0.1);
  const auto advanced = arcs(animated.BuildFrame());
  REQUIRE(advanced.size() == 1);
  REQUIRE(advanced[0].sweep_angle > initial[0].sweep_angle);
  REQUIRE(std::abs(advanced[0].start_angle - initial[0].start_angle) > 0.1F);
}

TEST_CASE("TestProgressBarDrawingStateAndAnimation") {
  const ProgressBarStyle style = ProgressBarStyle::Default();
  const float indeterminate_width = style.width * style.indeterminate_fraction;

  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow determinate{DeterminateProgressBarApp, platform};
  determinate.SetWindowMetrics({.viewport = {style.width, 20.0F}});
  const auto initial_rectangles = DrawRectangles(determinate.BuildFrame());
  REQUIRE(initial_rectangles.size() == 2);
  REQUIRE(initial_rectangles[0].rect.width == style.width);
  REQUIRE(initial_rectangles[0].rect.height == style.height);
  REQUIRE(initial_rectangles[0].corner_radii == style.corner_radius);
  REQUIRE(initial_rectangles[1].rect.width == style.width * 0.25F);

  const auto* root = determinate.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children.size() == 1);
  const auto* progress_node = root->children[0].get();
  REQUIRE(progress_node->kind == huxerui::detail::NodeKind::ProgressBar);
  REQUIRE(progress_node->measured_size.width == style.width);
  REQUIRE(progress_node->measured_size.height == style.height);
  const std::uint64_t identity = progress_node->identity;

  progress_bar_value = 0.75F;
  const auto updated_rectangles = DrawRectangles(determinate.BuildFrame());
  REQUIRE(updated_rectangles.size() == 2);
  REQUIRE(updated_rectangles[1].rect.width == style.width * 0.75F);
  REQUIRE(determinate.RootNode()->children[0]->identity == identity);

  TestPlatform empty_platform{platform.platform_resources};
  UiWindow empty{EmptyProgressBarApp, empty_platform};
  empty.SetWindowMetrics({.viewport = {style.width, 20.0F}});
  REQUIRE(DrawRectangles(empty.BuildFrame()).size() == 1);

  TestPlatform full_platform{platform.platform_resources};
  UiWindow full{FullProgressBarApp, full_platform};
  full.SetWindowMetrics({.viewport = {style.width, 20.0F}});
  const auto full_rectangles = DrawRectangles(full.BuildFrame());
  REQUIRE(full_rectangles.size() == 2);
  REQUIRE(full_rectangles[1].rect.width == style.width);

  TestPlatform animated_platform;
  animated_platform.platform_resources = BuiltinTestResources();
  UiWindow animated{IndeterminateProgressBarApp, animated_platform};
  animated.SetWindowMetrics({.viewport = {style.width, 20.0F}});
  const int requests_before = animated_platform.requested_frames;
  const auto animated_initial = DrawRectangles(animated.BuildFrame());
  REQUIRE(animated_initial.size() == 2);
  REQUIRE(animated_platform.requested_frames == requests_before);
  REQUIRE(animated.LastCommit().next_frame_deadline == animated_platform.current_time);
  const float initial_x = animated_initial[1].rect.x;
  const double animation_duration = style.animation_duration;

  animated_platform.AdvanceTime(animation_duration * 0.4);
  const auto animated_next = DrawRectangles(animated.BuildFrame());
  REQUIRE(animated_next.size() == 2);
  REQUIRE(animated_next[1].rect.x > initial_x);

  animated_platform.AdvanceTime(animation_duration * 0.59);
  const FlattenedScene& wrapped_scene = animated.BuildFrame();
  const auto wrapped = DrawRectangles(wrapped_scene);
  REQUIRE(wrapped.size() == 3);
  REQUIRE(wrapped[1].rect.width == indeterminate_width);
  REQUIRE(wrapped[2].rect.width == indeterminate_width);
  REQUIRE(std::abs(wrapped[2].rect.x - (wrapped[1].rect.x - style.width)) < 0.001F);
  REQUIRE(
      std::ranges::count_if(wrapped_scene.Commands(), [](const auto& command) {
        return std::holds_alternative<PushClipCommand>(command);
      }) == 1
  );
  REQUIRE(
      std::ranges::count_if(wrapped_scene.Commands(), [](const auto& command) {
        return std::holds_alternative<PopClipCommand>(command);
      }) == 1
  );

  animated_platform.AdvanceTime(animation_duration * 0.02);
  const auto after_wrap = DrawRectangles(animated.BuildFrame());
  REQUIRE(after_wrap.size() == 2);
  REQUIRE(after_wrap[1].rect.x > 0.0F);
  REQUIRE(after_wrap[1].rect.x < style.width * 0.025F);
  REQUIRE(after_wrap[1].rect.width == indeterminate_width);

  TestPlatform reduced_platform;
  reduced_platform.platform_resources = BuiltinTestResources();
  UiWindow reduced{ReducedMotionProgressBarApp, reduced_platform};
  reduced.SetWindowMetrics({.viewport = {style.width, 20.0F}});
  const int reduced_requests_before = reduced_platform.requested_frames;
  const auto reduced_rectangles = DrawRectangles(reduced.BuildFrame());
  REQUIRE(reduced_rectangles.size() == 2);
  REQUIRE(reduced_platform.requested_frames == reduced_requests_before);
  REQUIRE_FALSE(reduced.LastCommit().next_frame_deadline.has_value());
}

TEST_CASE("TestProgressBarStyleChangesSpeedWithoutResettingPhase") {
  const ProgressBarStyle style = ProgressBarStyle::Default();
  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{AdjustableProgressBarApp, platform};
  runtime.SetWindowMetrics({.viewport = {style.width, 20.0F}});
  runtime.BuildFrame();

  platform.AdvanceTime(style.animation_duration * 0.25);
  const auto before_change = DrawRectangles(runtime.BuildFrame());
  REQUIRE(before_change.size() == 2);
  REQUIRE(std::abs(before_change[1].rect.x - style.width * 0.25F) < 0.001F);

  const double faster_duration = style.animation_duration * 0.5;
  progress_bar_animation_duration = faster_duration;
  const auto duration_changed = DrawRectangles(runtime.BuildFrame());
  REQUIRE(duration_changed.size() == 2);
  REQUIRE(std::abs(duration_changed[1].rect.x - before_change[1].rect.x) < 0.001F);

  platform.AdvanceTime(faster_duration * 0.1);
  const auto faster = DrawRectangles(runtime.BuildFrame());
  REQUIRE(faster.size() == 2);
  REQUIRE(std::abs(faster[1].rect.x - style.width * 0.35F) < 0.001F);
}

TEST_CASE("TestMaterialProgressBarUsesSeparatedTrackStopAndSegmentedMotion") {
  const ThemeDefinition definition = huxerui::MaterialThemeDefinition();
  const ProgressBarStyle style = ThemeDefinitionValue<ProgressBarStyle>(definition);

  TestPlatform determinate_platform;
  determinate_platform.platform_resources = BuiltinTestResources();
  UiWindow determinate{MaterialDeterminateProgressBarApp, determinate_platform};
  determinate.SetWindowMetrics({.viewport = {280.0F, 20.0F}});
  const FlattenedScene& determinate_scene = determinate.BuildFrame();
  const detail::MountedNode* progress_node = FindMountedKind(*determinate.RootNode(), detail::NodeKind::ProgressBar);
  REQUIRE(progress_node != nullptr);
  const float bar_width = progress_node->Bounds().width;
  const DrawRectCommand* track = nullptr;
  const DrawRectCommand* indicator = nullptr;
  const DrawCircleCommand* stop = nullptr;
  for (const PaintCommand& command : determinate_scene.Commands()) {
    if (const auto* rectangle = std::get_if<DrawRectCommand>(&command)) {
      if (BrushIsColor(rectangle->brush, style.track_color)) {
        track = rectangle;
      } else if (rectangle->brush == style.indicator) {
        indicator = rectangle;
      }
    } else if (const auto* circle = std::get_if<DrawCircleCommand>(&command)) {
      if (style.indicator == circle->color && circle->radius == style.stop_indicator_size * 0.5F) {
        stop = circle;
      }
    }
  }
  REQUIRE(track != nullptr);
  REQUIRE(indicator != nullptr);
  REQUIRE(stop != nullptr);
  REQUIRE(std::abs(indicator->rect.width - bar_width * 0.25F) < 0.001F);
  REQUIRE(std::abs(track->rect.x - (bar_width * 0.25F + style.track_gap)) < 0.001F);
  REQUIRE(std::abs(track->rect.width - (bar_width * 0.75F - style.track_gap)) < 0.001F);
  REQUIRE(std::abs(stop->center.x - (bar_width - style.stop_indicator_size * 0.5F)) < 0.001F);

  TestPlatform animated_platform;
  animated_platform.platform_resources = BuiltinTestResources();
  UiWindow animated{MaterialIndeterminateProgressBarApp, animated_platform};
  animated.SetWindowMetrics({.viewport = {280.0F, 20.0F}});
  animated.BuildFrame();
  animated_platform.AdvanceTime(style.animation_duration * 0.6);
  const FlattenedScene& animated_scene = animated.BuildFrame();
  const auto indicator_segments = std::ranges::count_if(animated_scene.Commands(), [&](const PaintCommand& command) {
    const auto* rectangle = std::get_if<DrawRectCommand>(&command);
    return rectangle != nullptr && rectangle->brush == style.indicator;
  });
  REQUIRE(indicator_segments == 2);

  TestPlatform reduced_platform;
  reduced_platform.platform_resources = BuiltinTestResources();
  UiWindow reduced{ReducedMotionMaterialProgressBarApp, reduced_platform};
  reduced.SetWindowMetrics({.viewport = {280.0F, 20.0F}});
  const int requests_before = reduced_platform.requested_frames;
  const FlattenedScene& reduced_scene = reduced.BuildFrame();
  REQUIRE(std::ranges::count_if(reduced_scene.Commands(), [&](const PaintCommand& command) {
            const auto* rectangle = std::get_if<DrawRectCommand>(&command);
            return rectangle != nullptr && rectangle->brush == style.indicator;
          }) == 2);
  REQUIRE(reduced_platform.requested_frames == requests_before);
  REQUIRE_FALSE(reduced.LastCommit().next_frame_deadline.has_value());
}

TEST_CASE("Reduced motion stops custom progress loops without hiding the indicators", "[reduced-motion]") {
  static State<bool> reduced;
  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{[]() -> View {
    reduced = UseState(false);
    auto spec = MaterialLightThemeSpec();
    spec.motion.reduced_motion = reduced;
    auto theme = MaterialThemeDefinition(spec);
    const auto animated = MaterialThemeDefinition();
    theme.Set(ThemeDefinitionValue<ProgressCircleStyle>(animated));
    theme.Set(ThemeDefinitionValue<ProgressBarStyle>(animated));
    return Theme {
      std::move(theme),
      Column {
        ProgressCircle(),
        ProgressBar(),
      },
    };
  }, platform};
  runtime.SetWindowMetrics({.viewport = {300.0F, 120.0F}});
  REQUIRE(runtime.BuildCommit().next_frame_deadline == platform.current_time);
  platform.AdvanceTime(0.2);
  runtime.BuildFrame();

  reduced = true;
  const auto& scene = runtime.BuildFrame();
  CHECK_FALSE(runtime.LastCommit().next_frame_deadline);
  const auto bar = ThemeDefinitionValue<ProgressBarStyle>(MaterialThemeDefinition());
  const auto rectangles = DrawRectangles(scene);
  CHECK(std::ranges::count_if(rectangles, [&](const auto& rect) { return rect.brush == bar.indicator; }) == 2);
  const auto commands = scene.Commands();
  const auto is_arc = [](const auto& command) { return std::holds_alternative<DrawArcCommand>(command); };
  CHECK(std::ranges::count_if(commands, is_arc) == 1);
  platform.AdvanceTime(0.5);
  CHECK(runtime.BuildFrame().Commands() == commands);
  CHECK_FALSE(runtime.LastCommit().next_frame_deadline);

  reduced = false;
  CHECK(runtime.BuildCommit().next_frame_deadline == platform.current_time);
}

TEST_CASE("TestControlledSliderPointerKeyboardAndDrawing") {
  slider_changes = 0;
  slider_key_events = 0;
  const SliderStyle style = SliderStyle::Default();

  TestPlatform platform;
  UiWindow runtime{SliderApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 64.0F}});
  const FlattenedScene& initial = runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children.size() == 1);
  const auto* slider = root->children[0].get();
  REQUIRE(slider->kind == huxerui::detail::NodeKind::Slider);
  REQUIRE(slider->IsFocusable());
  REQUIRE(slider->measured_size.width == style.width);
  REQUIRE(slider->measured_size.height == style.height);

  const huxerui::DrawRectCommand* initial_thumb = nullptr;
  for (const PaintCommand& command : initial.Commands()) {
    if (const auto* rectangle = std::get_if<huxerui::DrawRectCommand>(&command)) {
      if (BrushIsColor(rectangle->brush, style.thumb) && rectangle->rect.width == style.thumb_width &&
          rectangle->rect.height == style.thumb_height) {
        initial_thumb = rectangle;
        break;
      }
    }
  }
  REQUIRE(initial_thumb != nullptr);
  const float initial_thumb_width = initial_thumb->rect.width;
  const float maximum_thumb_width = std::max({style.thumb_width, style.hovered_thumb_width, style.pressed_thumb_width});
  const float inset = maximum_thumb_width * 0.5F;
  const Rect bounds = slider->PresentationBounds();
  const float travel = bounds.width - inset * 2.0F;
  REQUIRE(
      std::abs(initial_thumb->rect.x + initial_thumb->rect.width * 0.5F - (bounds.x + inset + travel * 0.4F)) < 0.001F
  );

  const Point pointer{
      bounds.x + inset + travel * 0.74F,
      bounds.y + bounds.height * 0.5F,
  };
  runtime.HandlePointerEvent(PointerEvent{
      .type = PointerEventType::Down,
      .pointer_id = 42,
      .position = pointer,
      .device_kind = PointerDeviceKind::Touch,
  });
  REQUIRE(slider_changes == 1);
  REQUIRE(slider_value.Get() == 8.0F);
  runtime.BuildFrame();
  platform.AdvanceTime(style.animation_duration);
  const FlattenedScene& pressed = runtime.BuildFrame();
  const huxerui::DrawRectCommand* pressed_thumb = nullptr;
  for (const PaintCommand& command : pressed.Commands()) {
    if (const auto* rectangle = std::get_if<huxerui::DrawRectCommand>(&command)) {
      if (BrushIsColor(rectangle->brush, style.thumb) && rectangle->rect.height == style.pressed_thumb_height &&
          rectangle->rect.width > style.track_height) {
        pressed_thumb = rectangle;
        break;
      }
    }
  }
  REQUIRE(pressed_thumb != nullptr);
  REQUIRE(pressed_thumb->rect.width > initial_thumb_width);

  runtime.HandlePointerEvent(PointerEvent{
      .type = PointerEventType::Move,
      .pointer_id = 42,
      .position = {bounds.x + bounds.width + 20.0F, pointer.y},
      .device_kind = PointerDeviceKind::Touch,
  });
  REQUIRE(slider_changes == 2);
  REQUIRE(slider_value.Get() == 10.0F);
  runtime.BuildFrame();
  runtime.HandlePointerEvent(PointerEvent{
      .type = PointerEventType::Up,
      .pointer_id = 42,
      .position = {bounds.x + bounds.width - inset, pointer.y},
      .device_kind = PointerDeviceKind::Touch,
  });
  REQUIRE(slider_changes == 2);

  runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::ArrowLeft});
  REQUIRE(slider_changes == 3);
  REQUIRE(slider_value.Get() == 8.0F);
  runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::ArrowLeft, .repeat = true});
  REQUIRE(slider_changes == 4);
  REQUIRE(slider_value.Get() == 6.0F);
  runtime.BuildFrame();
  runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::Home});
  REQUIRE(slider_changes == 5);
  REQUIRE(slider_value.Get() == 0.0F);
  runtime.BuildFrame();
  runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::End});
  REQUIRE(slider_changes == 6);
  REQUIRE(slider_value.Get() == 10.0F);
  REQUIRE(slider_key_events == 0);
  REQUIRE((runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::Unknown})));
  REQUIRE(slider_key_events == 1);

  const Point cancelled_pointer{
      bounds.x + inset + travel * 0.25F,
      pointer.y,
  };
  runtime.HandlePointerEvent(PointerEvent{
      .type = PointerEventType::Down,
      .pointer_id = 84,
      .position = cancelled_pointer,
      .device_kind = PointerDeviceKind::Touch,
  });
  REQUIRE(slider_changes == 7);
  runtime.HandlePointerEvent(PointerEvent{
      .type = PointerEventType::Cancel,
      .pointer_id = 84,
      .position = cancelled_pointer,
      .device_kind = PointerDeviceKind::Touch,
  });
  runtime.HandlePointerEvent(PointerEvent{
      .type = PointerEventType::Move,
      .pointer_id = 84,
      .position = {bounds.x + bounds.width, pointer.y},
      .device_kind = PointerDeviceKind::Touch,
  });
  REQUIRE(slider_changes == 7);
}

TEST_CASE("TestMaterialSliderUsesSplitTrackAndVerticalHandle") {
  const ThemeDefinition definition = huxerui::MaterialThemeDefinition();
  const SliderStyle style = ThemeDefinitionValue<SliderStyle>(definition);
  TestPlatform platform;
  UiWindow runtime{MaterialSliderApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 64.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const huxerui::DrawRectCommand* thumb = nullptr;
  bool drew_inactive_track = false;
  int indicators = 0;
  for (const PaintCommand& command : scene.Commands()) {
    if (const auto* rectangle = std::get_if<huxerui::DrawRectCommand>(&command)) {
      if (BrushIsColor(rectangle->brush, style.thumb) && rectangle->rect.width == style.thumb_width &&
          rectangle->rect.height == style.thumb_height) {
        thumb = rectangle;
      }
    }
    if (const auto* fill = std::get_if<huxerui::FillPathCommand>(&command)) {
      if (BrushIsColor(fill->brush, style.inactive_track) && fill->path.Bounds().height == style.track_height) {
        drew_inactive_track = true;
      }
    }
    if (const auto* circle = std::get_if<huxerui::DrawCircleCommand>(&command)) {
      if (circle->radius == style.tick_size * 0.5F || circle->radius == style.stop_indicator_size * 0.5F) {
        ++indicators;
      }
    }
  }
  REQUIRE(thumb != nullptr);
  REQUIRE(thumb->corner_radii == style.thumb_width * 0.5F);
  REQUIRE(drew_inactive_track);
  REQUIRE(indicators >= 3);

  runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::Tab});
  runtime.BuildFrame();
  platform.AdvanceTime(style.animation_duration);
  const FlattenedScene& focused = runtime.BuildFrame();
  const bool drew_node_focus_ring = std::ranges::any_of(focused.Commands(), [](const PaintCommand& command) {
    return std::holds_alternative<DrawBorderCommand>(command);
  });
  const bool drew_focused_handle = std::ranges::any_of(focused.Commands(), [&](const PaintCommand& command) {
    const auto* rectangle = std::get_if<DrawRectCommand>(&command);
    return rectangle != nullptr && BrushIsColor(rectangle->brush, style.thumb) &&
           rectangle->rect.width == style.pressed_thumb_width;
  });
  REQUIRE_FALSE(drew_node_focus_ring);
  REQUIRE(drew_focused_handle);
}

TEST_CASE("Slider pointer adjustment preserves proposals across controlled writeback and recomposition") {
  slider_lifecycle_events.clear();
  accept_slider_proposals = true;
  TestPlatform platform;
  UiWindow runtime{SliderLifecycleApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 64.0F}});
  runtime.BuildFrame();
  REQUIRE(slider_lifecycle_events.empty());
  const Rect bounds = runtime.RootNode()->PresentationBounds();
  const Point end{bounds.x + bounds.width - 1.0F, bounds.y + bounds.height * 0.5F};
  runtime.HandlePointerEvent({PointerEventType::Down, 901, end});
  runtime.BuildFrame();
  lifecycle_slider_value = 2.0F;
  runtime.InvalidateRoot();
  runtime.BuildFrame();
  runtime.HandlePointerEvent({PointerEventType::Move, 901, end});
  runtime.HandlePointerEvent({PointerEventType::Up, 901, end});
  runtime.HandlePointerEvent({PointerEventType::Cancel, 901, end});
  const std::vector<std::pair<std::string, float>> expected{
      {"started", 4.0F}, {"changed", 10.0F}, {"committed", 10.0F},
  };
  REQUIRE(slider_lifecycle_events == expected);
  REQUIRE(lifecycle_slider_value.Get() == 2.0F);
}

TEST_CASE("Slider unchanged pointer clicks commit and rejected proposals remain proposals") {
  slider_lifecycle_events.clear();
  accept_slider_proposals = false;
  TestPlatform platform;
  UiWindow runtime{SliderLifecycleApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 64.0F}});
  runtime.BuildFrame();
  lifecycle_slider_value = 0.0F;
  runtime.BuildFrame();
  const Rect bounds = runtime.RootNode()->PresentationBounds();
  const Point start{bounds.x + 1.0F, bounds.y + bounds.height * 0.5F};
  const Point end{bounds.x + bounds.width - 1.0F, start.y};
  ClickAt(runtime, start);
  ClickAt(runtime, end);
  const std::vector<std::pair<std::string, float>> expected{
      {"started", 0.0F}, {"committed", 0.0F},
      {"started", 0.0F}, {"changed", 10.0F}, {"committed", 10.0F},
  };
  REQUIRE(slider_lifecycle_events == expected);
  REQUIRE(lifecycle_slider_value.Get() == 0.0F);
}

TEST_CASE("Slider cancellation terminates once without rollback") {
  slider_lifecycle_events.clear();
  accept_slider_proposals = true;
  TestPlatform platform;
  UiWindow runtime{SliderLifecycleApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 64.0F}});
  runtime.BuildFrame();
  const Rect bounds = runtime.RootNode()->PresentationBounds();
  const Point end{bounds.x + bounds.width - 1.0F, bounds.y + bounds.height * 0.5F};
  runtime.HandlePointerEvent({PointerEventType::Down, 902, end});
  runtime.BuildFrame();

  SECTION("pointer cancel") {
    runtime.HandlePointerEvent({PointerEventType::Cancel, 902, end});
  }
  SECTION("escape") {
    runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Escape});
  }
  SECTION("disabled") {
    lifecycle_slider_enabled = false;
  }
  SECTION("range change") {
    lifecycle_slider_maximum = 20.0F;
  }
  SECTION("step change") {
    lifecycle_slider_step = 1.0F;
  }
  runtime.BuildFrame();
  runtime.HandlePointerEvent({PointerEventType::Cancel, 902, end});
  runtime.HandlePointerEvent({PointerEventType::Up, 902, end});
  runtime.BuildFrame();
  const std::vector<std::pair<std::string, float>> expected{
      {"started", 4.0F}, {"changed", 10.0F}, {"canceled", 0.0F},
  };
  REQUIRE(slider_lifecycle_events == expected);
  REQUIRE(lifecycle_slider_value.Get() == 10.0F);
}

TEST_CASE("Slider ignores another pointer and does not emit a destructor event") {
  slider_lifecycle_events.clear();
  accept_slider_proposals = true;
  TestPlatform platform;
  UiWindow runtime{SliderLifecycleApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 64.0F}});
  runtime.BuildFrame();
  const Rect bounds = runtime.RootNode()->PresentationBounds();
  const Point end{bounds.x + bounds.width - 1.0F, bounds.y + bounds.height * 0.5F};
  const Point start{bounds.x + 1.0F, end.y};
  runtime.HandlePointerEvent({PointerEventType::Down, 903, end, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Down, 904, start, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 904, start, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 903, end, PointerDeviceKind::Touch});
  const std::vector<std::pair<std::string, float>> expected{
      {"started", 4.0F}, {"changed", 10.0F}, {"committed", 10.0F},
  };
  REQUIRE(slider_lifecycle_events == expected);
  lifecycle_slider_visible = false;
  runtime.BuildFrame();
  REQUIRE(slider_lifecycle_events == expected);
}

TEST_CASE("Slider keyboard repeats and accessibility adjustments commit independently") {
  slider_lifecycle_events.clear();
  accept_slider_proposals = true;
  TestPlatform platform;
  UiWindow runtime{SliderLifecycleApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 64.0F}});
  runtime.BuildFrame();
  runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Tab});
  runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::ArrowRight});
  runtime.BuildFrame();
  runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::ArrowRight, .repeat = true});
  runtime.BuildFrame();
  runtime.HandleKeyEvent({.type = KeyEventType::Up, .key = Key::ArrowRight});
  const auto& nodes = runtime.LastCommit().semantic_frame->nodes;
  const auto slider = std::ranges::find(nodes, SemanticRole::Slider, &SemanticNode::role);
  REQUIRE(slider != nodes.end());
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(slider->id, {SemanticActionKind::Increment, std::monostate{}}));
  runtime.BuildFrame();
  runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::ArrowRight, .repeat = true});
  const std::vector<std::pair<std::string, float>> expected{
      {"started", 4.0F}, {"changed", 6.0F}, {"committed", 6.0F},
      {"started", 6.0F}, {"changed", 8.0F}, {"committed", 8.0F},
      {"started", 8.0F}, {"changed", 10.0F}, {"committed", 10.0F},
  };
  REQUIRE(slider_lifecycle_events == expected);
}

TEST_CASE("TestDisabledSliderIgnoresPointerInput") {
  slider_changes = 0;
  TestPlatform platform;
  UiWindow runtime{DisabledSliderApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 64.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const auto* slider = FindMountedKind(*runtime.RootNode(), huxerui::detail::NodeKind::Slider);
  REQUIRE(slider != nullptr);
  REQUIRE(slider->kind == huxerui::detail::NodeKind::Slider);
  REQUIRE_FALSE(slider->interaction.enabled);
  const Rect bounds = slider->PresentationBounds();
  runtime.HandlePointerEvent(PointerEvent{
      .type = PointerEventType::Down,
      .pointer_id = 85,
      .position = {bounds.x + bounds.width * 0.75F, bounds.y + bounds.height * 0.5F},
      .device_kind = PointerDeviceKind::Mouse,
  });
  REQUIRE(slider_changes == 0);

  const SliderStyle style = ThemeDefinitionValue<SliderStyle>(huxerui::MaterialThemeDefinition());
  bool drew_disabled_active_track = false;
  bool drew_disabled_inactive_track = false;
  bool drew_disabled_thumb = false;
  for (const PaintCommand& command : scene.Commands()) {
    if (const auto* fill = std::get_if<FillPathCommand>(&command)) {
      drew_disabled_active_track |= BrushIsColor(fill->brush, style.disabled_active_track);
      drew_disabled_inactive_track |= BrushIsColor(fill->brush, style.disabled_inactive_track);
    } else if (const auto* rectangle = std::get_if<DrawRectCommand>(&command)) {
      drew_disabled_thumb |= BrushIsColor(rectangle->brush, style.disabled_thumb);
    }
  }
  REQUIRE(drew_disabled_active_track);
  REQUIRE(drew_disabled_inactive_track);
  REQUIRE(drew_disabled_thumb);
}

TEST_CASE("TestSliderRejectsInvalidConfiguration") {
  REQUIRE_THROWS_AS(Slider(std::numeric_limits<float>::quiet_NaN()), std::invalid_argument);
  REQUIRE_THROWS_AS(Slider(0.5F).Range(1.0F, 1.0F), std::invalid_argument);
  REQUIRE_THROWS_AS(Slider(0.5F).Range(2.0F, 1.0F), std::invalid_argument);
  REQUIRE_THROWS_AS(Slider(0.5F).Step(0.0F), std::invalid_argument);
}

} // namespace huxerui::test
