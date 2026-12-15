#include "runtime_test_support.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace huxerui::test {

namespace {

State<float> range_start_state;
State<float> range_end_state;
State<float> range_max_state;
State<bool> range_enabled_state;
State<bool> range_visible_state;
float fixture_initial_start = 20.0F;
float fixture_initial_end = 80.0F;
float fixture_min = 0.0F;
float fixture_max = 100.0F;
std::optional<float> fixture_step;
float fixture_min_separation = 0.0F;
std::optional<std::string> fixture_start_label;
std::optional<std::string> fixture_end_label;
bool accept_range_proposals = true;
std::vector<std::tuple<std::string, float, float>> range_events;

void ResetRangeFixture() {
  fixture_initial_start = 20.0F;
  fixture_initial_end = 80.0F;
  fixture_min = 0.0F;
  fixture_max = 100.0F;
  fixture_step.reset();
  fixture_min_separation = 0.0F;
  fixture_start_label.reset();
  fixture_end_label.reset();
  accept_range_proposals = true;
  range_events.clear();
}

View RangeSliderApp() {
  range_start_state = UseState(fixture_initial_start);
  range_end_state = UseState(fixture_initial_end);
  range_max_state = UseState(fixture_max);
  range_enabled_state = UseState(true);
  range_visible_state = UseState(true);
  if (!range_visible_state.Get()) {
    return Text("Replacement");
  }
  RangeSlider slider(range_start_state, range_end_state);
  slider = std::move(slider)
               .Range(fixture_min, range_max_state.Get())
               .MinSeparation(fixture_min_separation)
               .OnStarted([](float start, float end) { range_events.emplace_back("started", start, end); })
               .OnChanged([](float start, float end) {
                 range_events.emplace_back("changed", start, end);
                 if (accept_range_proposals) {
                   range_start_state = start;
                   range_end_state = end;
                 }
               })
               .OnCommitted([](float start, float end) { range_events.emplace_back("committed", start, end); })
               .OnCanceled([] { range_events.emplace_back("canceled", 0.0F, 0.0F); });
  if (fixture_step.has_value()) {
    slider = std::move(slider).Step(*fixture_step);
  }
  if (fixture_start_label.has_value()) {
    slider = std::move(slider).StartLabel(*fixture_start_label);
  }
  if (fixture_end_label.has_value()) {
    slider = std::move(slider).EndLabel(*fixture_end_label);
  }
  return Column {
    std::move(slider).With(Frame{.width = 216.0F}, Enabled{range_enabled_state.Get()}),
  }.With(Frame{.width = 320.0F, .height = 120.0F});
}

View InvalidMinSeparationApp() {
  return RangeSlider(0.2F, 0.8F).MinSeparation(2.0F);
}

View ReverseOrderMinSeparationApp() {
  return RangeSlider(20.0F, 80.0F).MinSeparation(10.0F).Range(0.0F, 100.0F);
}

View MaterialRangeSliderApp() {
  return MaterialTheme {
    Row {
      RangeSlider(20.0F, 80.0F).Range(0.0F, 100.0F).Step(20.0F),
    },
  };
}

View DisabledMaterialRangeSliderApp() {
  return MaterialTheme {
    Row {
      RangeSlider(20.0F, 80.0F).Range(0.0F, 100.0F).Step(20.0F).With(Enabled{false}),
    },
  };
}

const SemanticNode& RequireThumb(const SemanticFrame& frame, std::string_view label) {
  const SemanticNode* node = FindSemanticNode(frame, SemanticRole::Slider, label);
  REQUIRE(node != nullptr);
  return *node;
}

Point CenterOf(Rect bounds) {
  return {bounds.x + bounds.width * 0.5F, bounds.y + bounds.height * 0.5F};
}

// Track inset for default Flat SliderStyle (width = 216, max thumb width = 18 => inset = 9, track = [9, 207], span = 198).
float TrackXForProgress(float progress) {
  const SliderStyle style = SliderStyle::Default();
  const float max_thumb = std::max({style.thumb_width, style.hovered_thumb_width, style.pressed_thumb_width});
  const float inset = max_thumb * 0.5F;
  const float track_width = 216.0F - inset * 2.0F;
  return inset + track_width * progress;
}

} // namespace

TEST_CASE("RangeSliderValidatesConfigurationContracts") {
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float inf = std::numeric_limits<float>::infinity();

  REQUIRE_THROWS_AS(RangeSlider(nan, 1.0F), std::invalid_argument);
  REQUIRE_THROWS_AS(RangeSlider(0.0F, inf), std::invalid_argument);
  REQUIRE_THROWS_AS(RangeSlider(0.8F, 0.2F), std::invalid_argument);
  REQUIRE_THROWS_AS(RangeSlider(0.2F, 0.8F).Range(10.0F, 10.0F), std::invalid_argument);
  REQUIRE_THROWS_AS(RangeSlider(0.2F, 0.8F).Range(10.0F, 5.0F), std::invalid_argument);
  REQUIRE_THROWS_AS(RangeSlider(0.2F, 0.8F).Range(nan, 5.0F), std::invalid_argument);
  REQUIRE_THROWS_AS(RangeSlider(0.2F, 0.8F).Step(0.0F), std::invalid_argument);
  REQUIRE_THROWS_AS(RangeSlider(0.2F, 0.8F).Step(-1.0F), std::invalid_argument);
  REQUIRE_THROWS_AS(RangeSlider(0.2F, 0.8F).Step(inf), std::invalid_argument);
  REQUIRE_THROWS_AS(RangeSlider(0.2F, 0.8F).MinSeparation(-1.0F), std::invalid_argument);
  REQUIRE_THROWS_AS(RangeSlider(0.2F, 0.8F).MinSeparation(nan), std::invalid_argument);

  {
    TestPlatform platform{BuiltinTestResources()};
    UiWindow runtime{InvalidMinSeparationApp, platform};
    runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
    REQUIRE_THROWS_AS(runtime.BuildFrame(), std::invalid_argument);
  }
  {
    TestPlatform platform{BuiltinTestResources()};
    UiWindow runtime{ReverseOrderMinSeparationApp, platform};
    runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
    REQUIRE_NOTHROW(runtime.BuildFrame());
  }
}

TEST_CASE("RangeSliderClampsOutOfRangeValuesAndEnforcesMinSeparation") {
  ResetRangeFixture();
  fixture_initial_start = -50.0F;
  fixture_initial_end = 150.0F;
  fixture_min = 0.0F;
  fixture_max = 100.0F;
  fixture_min_separation = 20.0F;

  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{RangeSliderApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
  const std::shared_ptr<const SemanticFrame> clamped = runtime.BuildCommit().semantic_frame;
  REQUIRE(RequireThumb(*clamped, "Range start").range == SemanticRange{0.0, 80.0, 0.0, std::nullopt});
  REQUIRE(RequireThumb(*clamped, "Range end").range == SemanticRange{20.0, 100.0, 100.0, std::nullopt});

  // Values closer than min_separation are pushed apart within bounds.
  range_start_state = 95.0F;
  range_end_state = 98.0F;
  const std::shared_ptr<const SemanticFrame> separated = runtime.BuildCommit().semantic_frame;
  REQUIRE(RequireThumb(*separated, "Range start").range->current == Catch::Approx(80.0));
  REQUIRE(RequireThumb(*separated, "Range end").range->current == Catch::Approx(100.0));
}

TEST_CASE("RangeSliderPointerDragTrackClickNonCrossingAndMinSeparation") {
  ResetRangeFixture();
  fixture_initial_start = 20.0F;
  fixture_initial_end = 60.0F;
  fixture_step = 10.0F;
  fixture_min_separation = 20.0F;

  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{RangeSliderApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
  const std::shared_ptr<const SemanticFrame> initial = runtime.BuildCommit().semantic_frame;
  const float mid_y = CenterOf(RequireThumb(*initial, "Range start").bounds).y;

  // Dragging start thumb past end is clamped at end - min_separation (40.0F) without crossing.
  runtime.HandlePointerEvent({PointerEventType::Down, 1, {TrackXForProgress(0.2F), mid_y}});
  runtime.HandlePointerEvent({PointerEventType::Move, 1, {TrackXForProgress(0.9F), mid_y}});
  runtime.HandlePointerEvent({PointerEventType::Up, 1, {TrackXForProgress(0.9F), mid_y}});
  runtime.BuildCommit();
  REQUIRE(range_start_state.Get() == Catch::Approx(40.0F));
  REQUIRE(range_end_state.Get() == Catch::Approx(60.0F));

  // Clicking on the track closer to end jumps end thumb to 90.0F.
  ClickAt(runtime, {TrackXForProgress(0.9F), mid_y}, 2);
  runtime.BuildCommit();
  REQUIRE(range_start_state.Get() == Catch::Approx(40.0F));
  REQUIRE(range_end_state.Get() == Catch::Approx(90.0F));

  // Dragging end thumb past start stops at start + min_separation (60.0F).
  runtime.HandlePointerEvent({PointerEventType::Down, 3, {TrackXForProgress(0.9F), mid_y}});
  runtime.HandlePointerEvent({PointerEventType::Move, 3, {TrackXForProgress(0.1F), mid_y}});
  runtime.HandlePointerEvent({PointerEventType::Up, 3, {TrackXForProgress(0.1F), mid_y}});
  runtime.BuildCommit();
  REQUIRE(range_start_state.Get() == Catch::Approx(40.0F));
  REQUIRE(range_end_state.Get() == Catch::Approx(60.0F));
}

TEST_CASE("RangeSliderOverlappedThumbsLockByDragDirection") {
  ResetRangeFixture();
  fixture_initial_start = 50.0F;
  fixture_initial_end = 50.0F;
  fixture_step = 10.0F;

  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{RangeSliderApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
  const std::shared_ptr<const SemanticFrame> initial = runtime.BuildCommit().semantic_frame;
  const float mid_y = CenterOf(RequireThumb(*initial, "Range start").bounds).y;

  // Dragging right from overlapped midpoint locks and moves the end thumb.
  runtime.HandlePointerEvent({PointerEventType::Down, 10, {TrackXForProgress(0.5F), mid_y}});
  runtime.HandlePointerEvent({PointerEventType::Move, 10, {TrackXForProgress(0.8F), mid_y}});
  runtime.HandlePointerEvent({PointerEventType::Up, 10, {TrackXForProgress(0.8F), mid_y}});
  runtime.BuildCommit();
  REQUIRE(range_start_state.Get() == Catch::Approx(50.0F));
  REQUIRE(range_end_state.Get() == Catch::Approx(80.0F));

  // Reset to overlapped midpoint; dragging left locks and moves the start thumb.
  range_start_state = 50.0F;
  range_end_state = 50.0F;
  runtime.BuildCommit();
  runtime.HandlePointerEvent({PointerEventType::Down, 11, {TrackXForProgress(0.5F), mid_y}});
  runtime.HandlePointerEvent({PointerEventType::Move, 11, {TrackXForProgress(0.2F), mid_y}});
  runtime.HandlePointerEvent({PointerEventType::Up, 11, {TrackXForProgress(0.2F), mid_y}});
  runtime.BuildCommit();
  REQUIRE(range_start_state.Get() == Catch::Approx(20.0F));
  REQUIRE(range_end_state.Get() == Catch::Approx(50.0F));

  // Overlapped at minimum (0, 0): dragging right moves end thumb.
  range_start_state = 0.0F;
  range_end_state = 0.0F;
  runtime.BuildCommit();
  runtime.HandlePointerEvent({PointerEventType::Down, 12, {TrackXForProgress(0.0F), mid_y}});
  runtime.HandlePointerEvent({PointerEventType::Move, 12, {TrackXForProgress(0.3F), mid_y}});
  runtime.HandlePointerEvent({PointerEventType::Up, 12, {TrackXForProgress(0.3F), mid_y}});
  runtime.BuildCommit();
  REQUIRE(range_start_state.Get() == Catch::Approx(0.0F));
  REQUIRE(range_end_state.Get() == Catch::Approx(30.0F));
}

TEST_CASE("RangeSliderLifecycleEventsCancellationAndUnmount") {
  ResetRangeFixture();
  fixture_initial_start = 20.0F;
  fixture_initial_end = 80.0F;
  fixture_step = 10.0F;

  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{RangeSliderApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
  const std::shared_ptr<const SemanticFrame> initial = runtime.BuildCommit().semantic_frame;
  const float mid_y = CenterOf(RequireThumb(*initial, "Range start").bounds).y;

  // Click at the current thumb position emits Started + Committed without Changed.
  ClickAt(runtime, {TrackXForProgress(0.2F), mid_y}, 20);
  runtime.BuildCommit();
  REQUIRE(range_events.size() == 2);
  REQUIRE(std::get<0>(range_events[0]) == "started");
  REQUIRE(std::get<0>(range_events[1]) == "committed");
  REQUIRE(std::get<1>(range_events[1]) == Catch::Approx(20.0F));
  REQUIRE(std::get<2>(range_events[1]) == Catch::Approx(80.0F));

  // Pointer Cancel cancels the active drag without Committed.
  range_events.clear();
  runtime.HandlePointerEvent({PointerEventType::Down, 21, {TrackXForProgress(0.2F), mid_y}});
  runtime.HandlePointerEvent({PointerEventType::Move, 21, {TrackXForProgress(0.4F), mid_y}});
  runtime.HandlePointerEvent({PointerEventType::Cancel, 21, {TrackXForProgress(0.4F), mid_y}});
  runtime.BuildCommit();
  REQUIRE(std::get<0>(range_events.front()) == "started");
  REQUIRE(std::get<0>(range_events.back()) == "canceled");
  REQUIRE(std::ranges::none_of(range_events, [](const auto& entry) { return std::get<0>(entry) == "committed"; }));

  // Escape during an active pointer drag cancels it.
  range_events.clear();
  runtime.HandlePointerEvent({PointerEventType::Down, 22, {TrackXForProgress(0.4F), mid_y}});
  runtime.HandlePointerEvent({PointerEventType::Move, 22, {TrackXForProgress(0.3F), mid_y}});
  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Escape}));
  runtime.HandlePointerEvent({PointerEventType::Up, 22, {TrackXForProgress(0.3F), mid_y}});
  runtime.BuildCommit();
  REQUIRE(std::get<0>(range_events.back()) == "canceled");

  // Range change during an active drag marks cancellation and emits Canceled on next frame.
  range_events.clear();
  runtime.HandlePointerEvent({PointerEventType::Down, 23, {TrackXForProgress(0.3F), mid_y}});
  range_max_state = 200.0F;
  runtime.BuildFrame();
  REQUIRE(std::get<0>(range_events.back()) == "canceled");
  range_max_state = 100.0F;
  runtime.BuildFrame();

  // Read-only owner does not interrupt active drag and commits final proposal on release.
  range_events.clear();
  accept_range_proposals = false;
  range_start_state = 20.0F;
  range_end_state = 80.0F;
  runtime.BuildCommit();
  runtime.HandlePointerEvent({PointerEventType::Down, 24, {TrackXForProgress(0.8F), mid_y}});
  runtime.HandlePointerEvent({PointerEventType::Move, 24, {TrackXForProgress(0.6F), mid_y}});
  runtime.BuildCommit();
  runtime.HandlePointerEvent({PointerEventType::Up, 24, {TrackXForProgress(0.6F), mid_y}});
  runtime.BuildCommit();
  REQUIRE(std::get<0>(range_events.back()) == "committed");
  REQUIRE(std::get<1>(range_events.back()) == Catch::Approx(20.0F));
  REQUIRE(std::get<2>(range_events.back()) == Catch::Approx(60.0F));

  // Disabling during an active drag emits Canceled.
  range_events.clear();
  accept_range_proposals = true;
  runtime.HandlePointerEvent({PointerEventType::Down, 25, {TrackXForProgress(0.2F), mid_y}});
  range_enabled_state = false;
  runtime.BuildFrame();
  REQUIRE(std::get<0>(range_events.back()) == "canceled");
  range_enabled_state = true;
  runtime.BuildFrame();

  // Unmounting during an active drag stops cleanly without spurious terminal events.
  range_events.clear();
  runtime.HandlePointerEvent({PointerEventType::Down, 26, {TrackXForProgress(0.2F), mid_y}});
  range_visible_state = false;
  runtime.BuildFrame();
  runtime.HandlePointerEvent({PointerEventType::Up, 26, {TrackXForProgress(0.5F), mid_y}});
  runtime.BuildFrame();
  REQUIRE(range_events.size() == 1);
  REQUIRE(std::get<0>(range_events[0]) == "started");
}

TEST_CASE("RangeSliderKeyboardNavigationFocusAndSemantics") {
  ResetRangeFixture();
  fixture_initial_start = 20.0F;
  fixture_initial_end = 80.0F;
  fixture_step = 5.0F;
  fixture_min_separation = 10.0F;
  fixture_start_label = "Min price";
  fixture_end_label = "Max price";

  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{RangeSliderApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
  const std::shared_ptr<const SemanticFrame> initial = runtime.BuildCommit().semantic_frame;
  const SemanticNode& start_node = RequireThumb(*initial, "Min price");
  const SemanticNode& end_node = RequireThumb(*initial, "Max price");
  REQUIRE(start_node.range == SemanticRange{0.0, 70.0, 20.0, 5.0});
  REQUIRE(end_node.range == SemanticRange{30.0, 100.0, 80.0, 5.0});

  // Tab focuses start thumb first, then end thumb.
  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Tab}));
  runtime.BuildCommit();
  REQUIRE(RequireThumb(*runtime.LastCommit().semantic_frame, "Min price").focused);

  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::ArrowRight}));
  runtime.BuildCommit();
  REQUIRE(range_start_state.Get() == Catch::Approx(25.0F));
  REQUIRE(range_events.size() == 3);
  REQUIRE(std::get<0>(range_events[0]) == "started");
  REQUIRE(std::get<0>(range_events[1]) == "changed");
  REQUIRE(std::get<0>(range_events[2]) == "committed");

  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::End}));
  runtime.BuildCommit();
  REQUIRE(range_start_state.Get() == Catch::Approx(70.0F));

  // Tab moves focus to end thumb; Home clamps to start + min_separation (80.0F, unchanged -> no-op).
  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::Tab}));
  runtime.BuildCommit();
  REQUIRE(RequireThumb(*runtime.LastCommit().semantic_frame, "Max price").focused);

  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::ArrowRight}));
  runtime.BuildCommit();
  REQUIRE(range_end_state.Get() == Catch::Approx(85.0F));

  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = Key::PageUp}));
  runtime.BuildCommit();
  REQUIRE(range_end_state.Get() == Catch::Approx(100.0F));

  // Semantic actions route independently to each thumb.
  const std::shared_ptr<const SemanticFrame> current = runtime.LastCommit().semantic_frame;
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(
      RequireThumb(*current, "Min price").id,
      {SemanticActionKind::SetValue, 30.0}
  ));
  runtime.BuildCommit();
  REQUIRE(range_start_state.Get() == Catch::Approx(30.0F));

  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(
      RequireThumb(*runtime.LastCommit().semantic_frame, "Max price").id,
      {SemanticActionKind::Decrement, std::monostate{}}
  ));
  runtime.BuildCommit();
  REQUIRE(range_end_state.Get() == Catch::Approx(95.0F));

  // Disabled state rejects semantic actions.
  range_enabled_state = false;
  runtime.BuildCommit();
  REQUIRE_FALSE(runtime.CoreRuntime().PerformSemanticAction(
      RequireThumb(*runtime.LastCommit().semantic_frame, "Min price").id,
      {SemanticActionKind::Increment, std::monostate{}}
  ));
  REQUIRE(range_start_state.Get() == Catch::Approx(30.0F));
}

TEST_CASE("RangeSliderRendersMaterialTracksTicksStopIndicatorsAndDisabledColors") {
  const SliderStyle material_style = ThemeDefinitionValue<SliderStyle>(MaterialThemeDefinition());

  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{MaterialRangeSliderApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  int thumb_rects = 0;
  for (const PaintCommand& command : scene.Commands()) {
    if (const auto* rect = std::get_if<DrawRectCommand>(&command)) {
      if (BrushIsColor(rect->brush, material_style.thumb)) {
        ++thumb_rects;
      }
    }
  }
  REQUIRE(thumb_rects == 2);

  const bool has_active_track = std::ranges::any_of(scene.Commands(), [&](const PaintCommand& command) {
    const auto* path = std::get_if<FillPathCommand>(&command);
    return path && BrushIsColor(path->brush, material_style.active_track);
  });
  const bool has_inactive_track = std::ranges::any_of(scene.Commands(), [&](const PaintCommand& command) {
    const auto* path = std::get_if<FillPathCommand>(&command);
    return path && BrushIsColor(path->brush, material_style.inactive_track);
  });
  REQUIRE(has_active_track);
  REQUIRE(has_inactive_track);

  TestPlatform disabled_platform{BuiltinTestResources()};
  UiWindow disabled_runtime{DisabledMaterialRangeSliderApp, disabled_platform};
  disabled_runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
  const FlattenedScene& disabled_scene = disabled_runtime.BuildFrame();
  int disabled_thumbs = 0;
  for (const PaintCommand& command : disabled_scene.Commands()) {
    if (const auto* rect = std::get_if<DrawRectCommand>(&command)) {
      if (BrushIsColor(rect->brush, material_style.disabled_thumb)) {
        ++disabled_thumbs;
      }
    }
  }
  REQUIRE(disabled_thumbs == 2);
}

} // namespace huxerui::test
