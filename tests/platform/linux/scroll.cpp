#include "linux_internal.h"
#include "runtime_test_support.h"

#include <cmath>
#include <limits>

namespace huxerui::test {

namespace {

ScrollController inner;
ScrollController outer;
bool consume_input;
bool fling_enabled;
State<int> item_key;
int input_count;

View NestedTouchpadScroll() {
  item_key = UseState(1);
  inner = UseScrollController();
  outer = UseScrollController();
  return ScrollView {
    Column {
      ScrollView {
        Spacer().With(Frame{100.0F, 300.0F}),
      }.Controller(inner)
       .With(Frame{100.0F, 100.0F}, ScrollPhysics{.fling_enabled = fling_enabled})
       .On<ViewEvents::ScrollInput>([](const ScrollInputEvent&) {
         ++input_count;
         return consume_input;
       })
       .Key(item_key.Get()),
      Spacer().With(Frame{100.0F, 500.0F}),
    },
  }.Controller(outer);
}

struct ScrollFixture {
  TestPlatform platform;
  UiWindow window{NestedTouchpadScroll, platform};
  detail::LinuxKineticScroll kinetic;

  ScrollFixture() {
    consume_input = false;
    fling_enabled = true;
    input_count = 0;
    window.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
    window.BuildFrame();
  }

  void Advance(double seconds) {
    window.BuildFrame();
    platform.AdvanceTime(seconds);
    window.BuildFrame();
  }
};

constexpr Point position{50.0F, 50.0F};

} // namespace

TEST_CASE_METHOD(ScrollFixture, "LinuxKineticScrollUsesMountedMomentumAndHandsOffAtTheBoundary") {
  REQUIRE(kinetic.Scroll(window, {position, 0.0F, 60.0F}, 1.0F, true, 1.0).y == 60.0F);
  REQUIRE(kinetic.Scroll(window, {position, 0.1F, 0.0F}, 1.0F, true, 1.01) == Point{});
  kinetic.Release(window, 5.0, 3600.0, 1.02, true);
  Advance(0.05);
  REQUIRE(inner.Offset() == 200.0F);
  Advance(0.05);
  REQUIRE(outer.Offset() > 0.0F);
  const float stopped = outer.Offset();
  kinetic.Cancel(window);
  Advance(0.05);
  REQUIRE(outer.Offset() == stopped);
  REQUIRE(input_count == 2);
}

TEST_CASE_METHOD(ScrollFixture, "LinuxKineticScrollUsesTheLastSampleUnitAndReleasesOnce") {
  REQUIRE(kinetic.Scroll(window, {position, 0.0F, 1.25F}, 40.0F, true, 2.0).y == 1.25F);
  kinetic.Release(window, 0.0, 20.0, 2.01, true);
  kinetic.Release(window, 0.0, -60.0, 2.02, true);
  Advance(0.05);
  const float expected = 1.25F + 800.0F * (1.0F - std::exp(-3.0F * 0.05F)) / 3.0F;
  REQUIRE(std::abs(inner.Offset() - expected) < 0.01F);
  REQUIRE(input_count == 1);
}

TEST_CASE_METHOD(ScrollFixture, "LinuxKineticScrollLeavesConsumedRawEventsAndWheelStepsAlone") {
  consume_input = true;
  REQUIRE(kinetic.Scroll(window, {position, 0.0F, 5.0F}, 1.0F, true, 1.0).y == 5.0F);
  kinetic.Release(window, 0.0, 900.0, 1.01, true);
  Advance(0.05);
  REQUIRE(input_count == 1);
  REQUIRE(inner.Offset() == 0.0F);
  REQUIRE(outer.Offset() == 0.0F);
  consume_input = false;
  REQUIRE(kinetic.Scroll(window, {position, 0.0F, 40.0F}, 40.0F, false, 1.1).y == 40.0F);
  kinetic.Release(window, 0.0, 90.0, 1.11, true);
  Advance(0.05);
  REQUIRE(inner.Offset() == 40.0F);
  REQUIRE(input_count == 2);
}

TEST_CASE_METHOD(ScrollFixture, "LinuxKineticScrollRejectsStaleModifiedDisabledAndCanceledReleases") {
  ScrollInputEvent event{position, 0.0F, 10.0F};
  double release = 1.01;
  double velocity = 900.0;
  bool animations = true;
  bool cancel = false;
  SECTION("stationary hold") { release = 1.2; }
  SECTION("control shortcut") { event.modifiers.control = true; }
  SECTION("GTK animations disabled") { animations = false; }
  SECTION("interrupted sequence") { cancel = true; }
  SECTION("invalid velocity") { velocity = std::numeric_limits<double>::infinity(); }
  SECTION("zero velocity") { velocity = 0.0; }
  REQUIRE(kinetic.Scroll(window, event, 1.0F, true, 1.0).y == 10.0F);
  if (cancel) kinetic.Cancel(window);
  kinetic.Release(window, 0.0, velocity, release, animations);
  Advance(0.05);
  REQUIRE(inner.Offset() == 10.0F);
  REQUIRE(outer.Offset() == 0.0F);
}

TEST_CASE_METHOD(ScrollFixture, "LinuxKineticScrollDoesNotRetargetAReplacementBeforeRelease") {
  REQUIRE(kinetic.Scroll(window, {position, 0.0F, 10.0F}, 1.0F, true, 1.0).y == 10.0F);
  item_key = 2;
  window.BuildFrame();
  const float replacement_offset = inner.Offset();
  kinetic.Release(window, 0.0, 900.0, 1.01, true);
  Advance(0.05);
  REQUIRE(inner.Offset() == replacement_offset);
  REQUIRE(outer.Offset() == 0.0F);
}

TEST_CASE("LinuxKineticScrollRespectsPerContainerFlingPolicy") {
  fling_enabled = false;
  consume_input = false;
  TestPlatform platform;
  UiWindow window{NestedTouchpadScroll, platform};
  window.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  window.BuildFrame();
  detail::LinuxKineticScroll kinetic;
  REQUIRE(kinetic.Scroll(window, {position, 0.0F, 10.0F}, 1.0F, true, 1.0).y == 10.0F);
  kinetic.Release(window, 0.0, 900.0, 1.01, true);
  window.BuildFrame();
  platform.AdvanceTime(0.05);
  window.BuildFrame();
  REQUIRE(inner.Offset() == 10.0F);
  REQUIRE(outer.Offset() == 0.0F);
}

} // namespace huxerui::test
