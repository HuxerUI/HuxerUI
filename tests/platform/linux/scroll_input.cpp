#include "linux_internal.h"
#include "runtime_test_support.h"

#include <limits>

#include "macros_internal.h"

namespace huxerui::test {

TEST_CASE("LinuxScrollInputSeparatesTouchpadSurfaceAndDiscreteWheelUnits") {
  constexpr float wheel_step_dips = 40.0F;

  const detail::LinuxScrollInputResolution wayland_touchpad =
      detail::ResolveLinuxScrollInput(true, true, 12.5, -6.25, wheel_step_dips);
  REQUIRE(wayland_touchpad.kind == ScrollInputKind::Touchpad);
  REQUIRE(wayland_touchpad.scale == Catch::Approx(1.0F));
  REQUIRE(wayland_touchpad.delta_x == Catch::Approx(12.5F));
  REQUIRE(wayland_touchpad.delta_y == Catch::Approx(-6.25F));

  // Surface-unit deltas classify as Touchpad even when GDK omits a touchpad source device.
  const detail::LinuxScrollInputResolution surface_only =
      detail::ResolveLinuxScrollInput(false, true, -3.5, 8.0, wheel_step_dips);
  REQUIRE(surface_only.kind == ScrollInputKind::Touchpad);
  REQUIRE(surface_only.scale == Catch::Approx(1.0F));
  REQUIRE(surface_only.delta_x == Catch::Approx(-3.5F));
  REQUIRE(surface_only.delta_y == Catch::Approx(8.0F));

  // X11 touchpad smooth-scroll reports fractional wheel units on a touchpad source device.
  const detail::LinuxScrollInputResolution x11_touchpad =
      detail::ResolveLinuxScrollInput(true, false, 0.25, -0.5, wheel_step_dips);
  REQUIRE(x11_touchpad.kind == ScrollInputKind::Touchpad);
  REQUIRE(x11_touchpad.scale == Catch::Approx(wheel_step_dips));
  REQUIRE(x11_touchpad.delta_x == Catch::Approx(10.0F));
  REQUIRE(x11_touchpad.delta_y == Catch::Approx(-20.0F));

  // Discrete mouse wheel notches preserve the 40-DIP step and Wheel classification.
  const detail::LinuxScrollInputResolution discrete_wheel =
      detail::ResolveLinuxScrollInput(false, false, 0.0, 1.0, wheel_step_dips);
  REQUIRE(discrete_wheel.kind == ScrollInputKind::Wheel);
  REQUIRE(discrete_wheel.scale == Catch::Approx(wheel_step_dips));
  REQUIRE(discrete_wheel.delta_x == 0.0F);
  REQUIRE(discrete_wheel.delta_y == Catch::Approx(40.0F));
}

TEST_CASE("LinuxTouchpadScrollCoordinatorPairsScrollEndAndDecelerateWithoutDoubleFiring") {
  const Point cursor{120.0F, 80.0F};
  const KeyModifiers shift{.shift = true};

  SECTION("GTK4 standard order: scroll-end followed synchronously by decelerate") {
    detail::LinuxTouchpadScrollCoordinator coordinator;
    const auto began = coordinator.Begin(cursor, shift, 1.0F);
    REQUIRE_FALSE(began.flushed_end.has_value());
    REQUIRE(began.primary.has_value());
    REQUIRE(began.primary->kind == ScrollInputKind::Touchpad);
    REQUIRE(began.primary->phase == ScrollInputPhase::Begin);

    const auto updated = coordinator.Update(
        cursor,
        detail::ResolveLinuxScrollInput(true, true, 0.0, 18.0, 40.0F),
        shift
    );
    REQUIRE(updated.primary.has_value());
    REQUIRE(updated.primary->phase == ScrollInputPhase::Update);
    REQUIRE(updated.primary->delta_y == Catch::Approx(18.0F));

    const auto ended = coordinator.End(cursor);
    REQUIRE_FALSE(ended.primary.has_value());
    REQUIRE(ended.arm_end_flush);

    const auto decelerated = coordinator.Decelerate(cursor, -120.0, 960.0);
    REQUIRE(decelerated.cancel_end_flush);
    REQUIRE(decelerated.primary.has_value());
    REQUIRE(decelerated.primary->kind == ScrollInputKind::Touchpad);
    REQUIRE(decelerated.primary->phase == ScrollInputPhase::End);
    REQUIRE(decelerated.primary->release_velocity == std::optional<Point>{Point{-120.0F, 960.0F}});
    REQUIRE_FALSE(decelerated.primary->platform_momentum);
    REQUIRE_FALSE(coordinator.FlushPendingEnd().has_value());
    REQUIRE_FALSE(coordinator.IsActive());
  }

  SECTION("Zero-velocity touchpad release flushes End when GTK4 omits decelerate") {
    detail::LinuxTouchpadScrollCoordinator coordinator;
    HUXERUI_DISCARD(coordinator.Begin(cursor, {}, 1.0F));
    HUXERUI_DISCARD(coordinator.Update(
        cursor,
        detail::ResolveLinuxScrollInput(true, true, 0.0, 6.0, 40.0F),
        {}
    ));
    const auto ended = coordinator.End(cursor);
    REQUIRE_FALSE(ended.primary.has_value());
    REQUIRE(ended.arm_end_flush);

    const std::optional<ScrollInputEvent> flushed = coordinator.FlushPendingEnd();
    REQUIRE(flushed.has_value());
    REQUIRE(flushed->kind == ScrollInputKind::Touchpad);
    REQUIRE(flushed->phase == ScrollInputPhase::End);
    REQUIRE(flushed->release_velocity == std::optional<Point>{Point{0.0F, 0.0F}});
    REQUIRE_FALSE(coordinator.FlushPendingEnd().has_value());
  }

  SECTION("Reverse signal order and X11 wheel-unit velocity scaling") {
    detail::LinuxTouchpadScrollCoordinator coordinator;
    HUXERUI_DISCARD(coordinator.Begin(cursor, {}, 40.0F));
    HUXERUI_DISCARD(coordinator.Update(
        cursor,
        detail::ResolveLinuxScrollInput(true, false, 0.0, 0.5, 40.0F),
        {}
    ));
    const auto decelerated = coordinator.Decelerate(cursor, 0.0, 15.0);
    REQUIRE_FALSE(decelerated.primary.has_value());
    REQUIRE(decelerated.arm_end_flush);

    const auto ended = coordinator.End(cursor);
    REQUIRE(ended.cancel_end_flush);
    REQUIRE(ended.primary.has_value());
    REQUIRE(ended.primary->phase == ScrollInputPhase::End);
    REQUIRE(ended.primary->release_velocity == std::optional<Point>{Point{0.0F, 600.0F}});
    REQUIRE_FALSE(coordinator.FlushPendingEnd().has_value());
  }

  SECTION("Rapid re-touch flushes pending End before starting next Begin") {
    detail::LinuxTouchpadScrollCoordinator coordinator;
    HUXERUI_DISCARD(coordinator.Begin(cursor, {}, 1.0F));
    const auto ended = coordinator.End(cursor);
    REQUIRE(ended.arm_end_flush);

    const auto restarted = coordinator.Begin({140.0F, 90.0F}, {}, 1.0F);
    REQUIRE(restarted.cancel_end_flush);
    REQUIRE(restarted.flushed_end.has_value());
    REQUIRE(restarted.flushed_end->phase == ScrollInputPhase::End);
    REQUIRE(restarted.primary.has_value());
    REQUIRE(restarted.primary->phase == ScrollInputPhase::Begin);
    REQUIRE(restarted.primary->position == Point{140.0F, 90.0F});

    const std::optional<ScrollInputEvent> canceled = coordinator.Cancel();
    REQUIRE(canceled.has_value());
    REQUIRE(canceled->phase == ScrollInputPhase::Cancel);
    REQUIRE_FALSE(coordinator.IsActive());
  }
}

} // namespace huxerui::test
