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

} // namespace huxerui::test
