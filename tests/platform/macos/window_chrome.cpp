#include "appkit_window_chrome.h"
#include "runtime_test_support.h"

namespace huxerui::test {

TEST_CASE("MacTitleBarMetricsReserveSystemControlsWithinTheViewport") {
  const WindowTitleBarMetrics preferred =
      detail::ResolveMacTitleBarMetrics(40.0F, 28.0F, {320.0F, 200.0F}, Rect{8.0F, 7.0F, 52.0F, 14.0F}, false);
  REQUIRE(preferred.height == 40.0F);
  REQUIRE(preferred.left_inset == 60.0F);
  REQUIRE(preferred.right_inset == 0.0F);
  REQUIRE_FALSE(preferred.maximized);

  const WindowTitleBarMetrics system_height =
      detail::ResolveMacTitleBarMetrics(12.0F, 28.0F, {320.0F, 200.0F}, Rect{8.0F, 7.0F, 52.0F, 14.0F}, false);
  REQUIRE(system_height.height == 28.0F);

  const WindowTitleBarMetrics constrained =
      detail::ResolveMacTitleBarMetrics(40.0F, 28.0F, {40.0F, 16.0F}, Rect{8.0F, 7.0F, 52.0F, 14.0F}, true);
  REQUIRE(constrained.height == 16.0F);
  REQUIRE(constrained.left_inset == 40.0F);
  REQUIRE(constrained.maximized);

  const WindowTitleBarMetrics without_controls =
      detail::ResolveMacTitleBarMetrics(40.0F, 28.0F, {320.0F, 200.0F}, std::nullopt, false);
  REQUIRE(without_controls.height == 40.0F);
  REQUIRE(without_controls.left_inset == 0.0F);
}

TEST_CASE("MacTitleBarControlsCenterWithinTheResolvedHeight") {
  REQUIRE(detail::ResolveMacTitleBarControlOriginY(40.0F, 14.0F) == 13.0F);
  REQUIRE(detail::ResolveMacTitleBarControlOriginY(28.0F, 14.0F) == 7.0F);
  REQUIRE(detail::ResolveMacTitleBarControlOriginY(16.0F, 14.0F) == 1.0F);
}

TEST_CASE("MacTitleBarDoubleClickActionHonorsSystemPreference") {
  using detail::MacTitleBarDoubleClickAction;
  using detail::ResolveMacTitleBarDoubleClickAction;

  REQUIRE(ResolveMacTitleBarDoubleClickAction(std::nullopt) == MacTitleBarDoubleClickAction::Zoom);
  REQUIRE(ResolveMacTitleBarDoubleClickAction("") == MacTitleBarDoubleClickAction::Zoom);
  REQUIRE(ResolveMacTitleBarDoubleClickAction("Maximize") == MacTitleBarDoubleClickAction::Zoom);
  REQUIRE(ResolveMacTitleBarDoubleClickAction("maximize") == MacTitleBarDoubleClickAction::Zoom);
  REQUIRE(ResolveMacTitleBarDoubleClickAction("Fill") == MacTitleBarDoubleClickAction::Zoom);
  REQUIRE(ResolveMacTitleBarDoubleClickAction("Minimize") == MacTitleBarDoubleClickAction::Minimize);
  REQUIRE(ResolveMacTitleBarDoubleClickAction("minimize") == MacTitleBarDoubleClickAction::Minimize);
  REQUIRE(ResolveMacTitleBarDoubleClickAction("None") == MacTitleBarDoubleClickAction::None);
  REQUIRE(ResolveMacTitleBarDoubleClickAction("none") == MacTitleBarDoubleClickAction::None);
}

TEST_CASE("MacTitleBarDoubleClickBehaviorChecksWindowChromeAndCapabilities") {
  using detail::MacTitleBarDoubleClickAction;
  using detail::ResolveMacTitleBarDoubleClickBehavior;

  REQUIRE(
      ResolveMacTitleBarDoubleClickBehavior(true, false, true, true, true, "Maximize") ==
      MacTitleBarDoubleClickAction::Zoom
  );
  REQUIRE(
      ResolveMacTitleBarDoubleClickBehavior(true, false, true, true, true, "Fill") ==
      MacTitleBarDoubleClickAction::Zoom
  );
  REQUIRE(
      ResolveMacTitleBarDoubleClickBehavior(true, false, true, true, true, "Minimize") ==
      MacTitleBarDoubleClickAction::Minimize
  );
  REQUIRE(
      ResolveMacTitleBarDoubleClickBehavior(true, false, true, true, true, "None") ==
      MacTitleBarDoubleClickAction::None
  );

  // Borderless, fullscreen, non-activating, non-resizable, and non-miniaturizable guards.
  REQUIRE(
      ResolveMacTitleBarDoubleClickBehavior(false, false, true, true, true, "Maximize") ==
      MacTitleBarDoubleClickAction::None
  );
  REQUIRE(
      ResolveMacTitleBarDoubleClickBehavior(true, true, true, true, true, "Maximize") ==
      MacTitleBarDoubleClickAction::None
  );
  REQUIRE(
      ResolveMacTitleBarDoubleClickBehavior(true, false, false, true, true, "Maximize") ==
      MacTitleBarDoubleClickAction::None
  );
  REQUIRE(
      ResolveMacTitleBarDoubleClickBehavior(true, false, true, false, true, "Maximize") ==
      MacTitleBarDoubleClickAction::None
  );
  REQUIRE(
      ResolveMacTitleBarDoubleClickBehavior(true, false, true, false, true, "Minimize") ==
      MacTitleBarDoubleClickAction::Minimize
  );
  REQUIRE(
      ResolveMacTitleBarDoubleClickBehavior(true, false, true, true, false, "Minimize") ==
      MacTitleBarDoubleClickAction::None
  );
}

TEST_CASE("MacTitleBarDoubleClickTriggerRequiresCustomChromeAndStationaryFirstClick") {
  using detail::ShouldHandleMacTitleBarDoubleClick;

  REQUIRE(ShouldHandleMacTitleBarDoubleClick(true, 2, false, true));
  REQUIRE_FALSE(ShouldHandleMacTitleBarDoubleClick(false, 2, false, true));
  REQUIRE_FALSE(ShouldHandleMacTitleBarDoubleClick(true, 1, false, true));
  REQUIRE_FALSE(ShouldHandleMacTitleBarDoubleClick(true, 3, false, true));
  REQUIRE_FALSE(ShouldHandleMacTitleBarDoubleClick(true, 2, true, true));
  REQUIRE_FALSE(ShouldHandleMacTitleBarDoubleClick(true, 2, false, false));
}

TEST_CASE("MacDisplayAndWindowCoordinateConversionRoundTripsAcrossDisplays") {
  constexpr float primary_height = 900.0F;
  // Primary display: AppKit (0, 0, 1440, 900) -> top-left (0, 0, 1440, 900).
  REQUIRE((detail::MacAppKitRectToTopLeft({0.0F, 0.0F, 1440.0F, 900.0F}, primary_height) ==
           Rect{0.0F, 0.0F, 1440.0F, 900.0F}));
  // Visible work area with 25pt menu bar at top and 55pt dock at bottom.
  REQUIRE((detail::MacAppKitRectToTopLeft({0.0F, 55.0F, 1440.0F, 820.0F}, primary_height) ==
           Rect{0.0F, 25.0F, 1440.0F, 820.0F}));
  // Secondary display stacked above primary: AppKit y = 900..1980 -> top-left y = -1080..0.
  REQUIRE((detail::MacAppKitRectToTopLeft({0.0F, 900.0F, 1920.0F, 1080.0F}, primary_height) ==
           Rect{0.0F, -1080.0F, 1920.0F, 1080.0F}));

  // Outer window frame 600x400 positioned at top-left (100, 120) -> AppKit origin (100, 900 - 120 - 400 = 380).
  const Point appkit_origin = detail::MacTopLeftOriginToAppKitOrigin({100.0F, 120.0F}, 400.0F, primary_height);
  REQUIRE((appkit_origin == Point{100.0F, 380.0F}));
  const Rect round_trip =
      detail::MacAppKitRectToTopLeft({appkit_origin.x, appkit_origin.y, 600.0F, 400.0F}, primary_height);
  REQUIRE((round_trip == Rect{100.0F, 120.0F, 600.0F, 400.0F}));

  // Centering a 600x400 window inside visibleFrame (0, 55, 1440, 820) yields AppKit origin (420, 265).
  REQUIRE((detail::MacCenteredOriginInWorkArea({0.0F, 55.0F, 1440.0F, 820.0F}, {600.0F, 400.0F}) ==
           Point{420.0F, 265.0F}));
}

TEST_CASE("MacContentSizeLimitsEnforceMinimumPrecedenceOverMaximum") {
  const auto [unconstrained_min, unconstrained_max] = detail::ResolveMacContentSizeLimits(std::nullopt, std::nullopt);
  REQUIRE((unconstrained_min == Size{0.0F, 0.0F}));
  REQUIRE(unconstrained_max.width > 1e30F);
  REQUIRE(unconstrained_max.height > 1e30F);

  const auto [clamped_min, clamped_max] =
      detail::ResolveMacContentSizeLimits(Size{600.0F, 500.0F}, Size{400.0F, 700.0F});
  REQUIRE((clamped_min == Size{600.0F, 500.0F}));
  REQUIRE((clamped_max == Size{600.0F, 700.0F}));
}

} // namespace huxerui::test
