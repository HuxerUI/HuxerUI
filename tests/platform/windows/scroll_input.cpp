#include <catch2/catch_amalgamated.hpp>

#include <limits>

#include "win32_internal.h"

namespace huxerui::test {

TEST_CASE("Win32DirectManipulationDeltaConvertsPhysicalTranslationToDips") {
  // Moving content left/up (negative translation) advances content scroll offset positively.
  const Point delta = detail::ResolveWin32DirectManipulationDelta(10.0F, 20.0F, -20.0F, -25.0F, 1.5F);
  REQUIRE(delta.x == Catch::Approx(20.0F));
  REQUIRE(delta.y == Catch::Approx(30.0F));

  // Moving content right/down (positive translation) decreases content scroll offset.
  const Point reverse = detail::ResolveWin32DirectManipulationDelta(0.0F, 0.0F, 48.0F, 24.0F, 2.0F);
  REQUIRE(reverse.x == Catch::Approx(-24.0F));
  REQUIRE(reverse.y == Catch::Approx(-12.0F));

  // Sub-epsilon jitter and non-finite inputs collapse cleanly to zero.
  REQUIRE(detail::ResolveWin32DirectManipulationDelta(0.0F, 0.0F, 1.0e-5F, -1.0e-5F, 1.0F) == Point{0.0F, 0.0F});
  REQUIRE(detail::ResolveWin32DirectManipulationDelta(
              0.0F, 0.0F, std::numeric_limits<float>::infinity(), 10.0F, 1.0F
          ) == Point{0.0F, 0.0F});
  REQUIRE(detail::ResolveWin32DirectManipulationDelta(0.0F, 0.0F, 10.0F, 10.0F, 0.0F) == Point{0.0F, 0.0F});
}

TEST_CASE("Win32WheelFallbackSeparatesDiscreteMouseWheelAndHighPrecisionTouchpad") {
  // Standard discrete mouse wheel notch preserves the 120-DIP step and Wheel classification.
  const detail::Win32WheelFallback mouse_notch = detail::ResolveWin32WheelFallback(120, false, true, false, false);
  REQUIRE(mouse_notch.kind == ScrollInputKind::Wheel);
  REQUIRE(mouse_notch.delta == Catch::Approx(120.0F));

  // A discrete mouse notch also stays Wheel even if a prior fallback touchpad timer is still active.
  const detail::Win32WheelFallback mouse_after_touchpad =
      detail::ResolveWin32WheelFallback(-120, false, true, true, false);
  REQUIRE(mouse_after_touchpad.kind == ScrollInputKind::Wheel);
  REQUIRE(mouse_after_touchpad.delta == Catch::Approx(-120.0F));

  // Fast first touchpad frame exceeding WHEEL_DELTA with a non-multiple delta stays Touchpad.
  const detail::Win32WheelFallback fast_touchpad = detail::ResolveWin32WheelFallback(156, false, false, false, false);
  REQUIRE(fast_touchpad.kind == ScrollInputKind::Touchpad);
  REQUIRE(fast_touchpad.delta == Catch::Approx(78.0F));

  // Explicit touchpad input source stays Touchpad even when delta happens to be an exact WHEEL_DELTA multiple.
  const detail::Win32WheelFallback exact_touchpad = detail::ResolveWin32WheelFallback(120, true, false, false, false);
  REQUIRE(exact_touchpad.kind == ScrollInputKind::Touchpad);
  REQUIRE(exact_touchpad.delta == Catch::Approx(60.0F));

  // Control+wheel and pinch-to-zoom remain Wheel so zoom handlers receive unmodified wheel semantics.
  const detail::Win32WheelFallback ctrl_wheel = detail::ResolveWin32WheelFallback(36, true, false, true, true);
  REQUIRE(ctrl_wheel.kind == ScrollInputKind::Wheel);
  REQUIRE(ctrl_wheel.delta == Catch::Approx(36.0F));
}

} // namespace huxerui::test
