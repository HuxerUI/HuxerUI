#include <catch2/catch_amalgamated.hpp>

#include <windows.h>
#include <dwmapi.h>
#include <versionhelpers.h>

#include <huxerui/view.h>

#include "win32_application_runner.h"
#include "win32_internal.h"

namespace huxerui::test {

TEST_CASE("Win32OnlyCloaksCustomChromeUntilTheFirstPresentedFrame") {
  if (!IsWindows8OrGreater()) SKIP("Window cloaking requires Windows 8 or later");
  const auto chrome = GENERATE(WindowChromeMode::Custom, WindowChromeMode::System, WindowChromeMode::None);
  const Application application(
      +[]() -> View { return Text("First frame"); },
      AppOptions{.window = {.title = "Win32 First Frame", .initial_size = {240.0F, 160.0F}, .chrome_mode = chrome},
                 .show_debug_overlay = false});

  const int result = detail::RunWin32PlatformApplication(application, [chrome](UiThreadDispatcher post, HWND window) {
    post([window, chrome] {
      const auto cloaked = [window] {
        DWORD flags = 0;
        CHECK(SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &flags, sizeof(flags))));
        return (flags & DWM_CLOAKED_APP) != 0;
      };
      ShowWindow(window, SW_SHOWNA);
      CHECK(IsWindowVisible(window));
      CHECK(cloaked() == (chrome == WindowChromeMode::Custom));

      // An empty paint region skips presentation and must not reveal the frame.
      ValidateRect(window, nullptr);
      SendMessageW(window, WM_PAINT, 0, 0);
      CHECK(cloaked() == (chrome == WindowChromeMode::Custom));
      RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
      CHECK_FALSE(cloaked());

      ShowWindow(window, SW_HIDE);
      ShowWindow(window, SW_SHOWNA);
      CHECK_FALSE(cloaked());
      UseApplication().Quit();
    });
  });
  REQUIRE(result == 0);
}

TEST_CASE("Win32MaximizedClientRectStaysInsideTheWorkArea") {
  const RECT proposed_window{-8, -8, 1928, 1048};
  const RECT client = detail::InsetWin32MaximizedClientRect(proposed_window, 8, 8);
  REQUIRE(client.left == 0);
  REQUIRE(client.top == 0);
  REQUIRE(client.right == 1920);
  REQUIRE(client.bottom == 1040);
}

TEST_CASE("Win32CaptionButtonsUseTheModernMinimumWidth") {
  REQUIRE(detail::ResolveWin32CaptionButtonWidth(36.0F) == 46.0F);
  REQUIRE(detail::ResolveWin32CaptionButtonWidth(52.0F) == 52.0F);
}

TEST_CASE("Win32TitleBarMetricsStayInsideNarrowClientBounds") {
  const WindowTitleBarMetrics constrained = detail::ConstrainWin32TitleBarMetrics(
      WindowTitleBarMetrics{.height = 48.0F, .left_inset = 10.0F, .right_inset = 138.0F, .maximized = true},
      {100.0F, 32.0F}
  );

  REQUIRE(constrained.height == 32.0F);
  REQUIRE(constrained.left_inset == 10.0F);
  REQUIRE(constrained.right_inset == 90.0F);
  REQUIRE(constrained.maximized);
}

TEST_CASE("Win32MinimumTrackSizePreservesClientSizeAtTheCurrentScale") {
  const POINT minimum = detail::ResolveWin32MinimumTrackSize(
      {640.0F, 480.0F}, 1.25F, SIZE{16, 39}, POINT{160, 120}
  );

  REQUIRE(minimum.x == 816);
  REQUIRE(minimum.y == 639);
}

TEST_CASE("Win32MinimumTrackSizePreservesLargerNativeLimits") {
  const POINT minimum = detail::ResolveWin32MinimumTrackSize(
      {320.0F, 240.0F}, 1.0F, SIZE{}, POINT{500, 300}
  );

  REQUIRE(minimum.x == 500);
  REQUIRE(minimum.y == 300);
}

TEST_CASE("Win32MaximumTrackSizePreservesClientSizeAndMinimumPrecedence") {
  const POINT maximum =
      detail::ResolveWin32MaximumTrackSize({1000.0F, 700.0F}, 1.25F, SIZE{16, 39}, POINT{400, 300}, POINT{4000, 3000});
  REQUIRE(maximum.x == 1266);
  REQUIRE(maximum.y == 914);

  const POINT clamped_by_min =
      detail::ResolveWin32MaximumTrackSize({300.0F, 200.0F}, 1.0F, SIZE{16, 39}, POINT{600, 500}, POINT{4000, 3000});
  REQUIRE(clamped_by_min.x == 600);
  REQUIRE(clamped_by_min.y == 500);

  const POINT clamped_by_native =
      detail::ResolveWin32MaximumTrackSize({5000.0F, 4000.0F}, 1.0F, SIZE{}, POINT{100, 100}, POINT{3840, 2160});
  REQUIRE(clamped_by_native.x == 3840);
  REQUIRE(clamped_by_native.y == 2160);
}

TEST_CASE("Win32DisplayLayoutProjectsMixedDpiMonitorsSeamlessly") {
  const std::vector<detail::Win32PhysicalMonitor> monitors{
      {
          .id = R"(\\.\DISPLAY1)",
          .name = "4K Primary",
          .bounds = {0, 0, 3840, 2160},
          .work_area = {0, 0, 3840, 2080},
          .scale_factor = 2.0F,
          .is_primary = true,
      },
      {
          .id = R"(\\.\DISPLAY2)",
          .name = "1080p Side",
          .bounds = {3840, 0, 5760, 1080},
          .work_area = {3840, 0, 5760, 1040},
          .scale_factor = 1.0F,
          .is_primary = false,
      },
      {
          .id = R"(\\.\DISPLAY3)",
          .name = "Top Monitor",
          .bounds = {0, -1440, 2560, 0},
          .work_area = {0, -1440, 2560, 0},
          .scale_factor = 1.25F,
          .is_primary = false,
      },
  };

  const std::vector<detail::Win32DisplayMapping> layout = detail::BuildWin32DisplayLayout(monitors);
  REQUIRE(layout.size() == 3);
  REQUIRE((layout[0].logical.bounds == Rect{0.0F, 0.0F, 1920.0F, 1080.0F}));
  REQUIRE((layout[0].logical.work_area == Rect{0.0F, 0.0F, 1920.0F, 1040.0F}));
  REQUIRE((layout[1].logical.bounds == Rect{1920.0F, 0.0F, 1920.0F, 1080.0F}));
  REQUIRE((layout[1].logical.work_area == Rect{1920.0F, 0.0F, 1920.0F, 1040.0F}));
  REQUIRE((layout[2].logical.bounds == Rect{0.0F, -1152.0F, 2048.0F, 1152.0F}));

  const POINT primary_physical = detail::Win32LogicalPointToPhysical({100.0F, 200.0F}, layout);
  REQUIRE(primary_physical.x == 200);
  REQUIRE(primary_physical.y == 400);
  REQUIRE((detail::Win32PhysicalPointToLogical(primary_physical, layout) == Point{100.0F, 200.0F}));

  const POINT secondary_physical = detail::Win32LogicalPointToPhysical({2020.0F, 300.0F}, layout);
  REQUIRE(secondary_physical.x == 3940);
  REQUIRE(secondary_physical.y == 300);
  REQUIRE((detail::Win32PhysicalPointToLogical(secondary_physical, layout) == Point{2020.0F, 300.0F}));

  const POINT top_physical = detail::Win32LogicalPointToPhysical({200.0F, -200.0F}, layout);
  REQUIRE(top_physical.x == 250);
  REQUIRE(top_physical.y == -250);
  REQUIRE((detail::Win32PhysicalPointToLogical(top_physical, layout) == Point{200.0F, -200.0F}));
}

TEST_CASE("Win32DisplayLayoutHandlesEmptyNonFirstPrimaryDisconnectedAndOutOfBounds") {
  REQUIRE(detail::BuildWin32DisplayLayout({}).empty());
  REQUIRE((detail::Win32PhysicalPointToLogical({12, 34}, {}) == Point{12.0F, 34.0F}));
  const POINT fallback_physical = detail::Win32LogicalPointToPhysical({12.4F, 34.6F}, {});
  REQUIRE(fallback_physical.x == 12);
  REQUIRE(fallback_physical.y == 35);

  const std::vector<detail::Win32PhysicalMonitor> monitors{
      {
          .id = R"(\\.\DISPLAY2)",
          .name = "Left Secondary",
          .bounds = {-1920, 0, 0, 1080},
          .work_area = {-1920, 0, 0, 1080},
          .scale_factor = 1.0F,
          .is_primary = false,
      },
      {
          .id = R"(\\.\DISPLAY1)",
          .name = "Primary Second Element",
          .bounds = {0, 0, 3840, 2160},
          .work_area = {0, 0, 3840, 2080},
          .scale_factor = 2.0F,
          .is_primary = true,
      },
      {
          .id = R"(\\.\DISPLAY3)",
          .name = "Corner Disconnected",
          .bounds = {3840, 2160, 5760, 3240},
          .work_area = {3840, 2160, 5760, 3240},
          .scale_factor = 1.0F,
          .is_primary = false,
      },
  };

  const std::vector<detail::Win32DisplayMapping> layout = detail::BuildWin32DisplayLayout(monitors);
  REQUIRE(layout.size() == 3);
  REQUIRE((layout[1].logical.bounds == Rect{0.0F, 0.0F, 1920.0F, 1080.0F}));
  REQUIRE((layout[0].logical.bounds == Rect{-1920.0F, 0.0F, 1920.0F, 1080.0F}));
  REQUIRE((layout[2].logical.bounds == Rect{1920.0F, 1080.0F, 1920.0F, 1080.0F}));

  // Out-of-bounds logical point above the left monitor projects using the nearest monitor's scale (1.0x).
  const POINT outside = detail::Win32LogicalPointToPhysical({-100.0F, -50.0F}, layout);
  REQUIRE(outside.x == -100);
  REQUIRE(outside.y == -50);
  REQUIRE((detail::Win32PhysicalPointToLogical(outside, layout) == Point{-100.0F, -50.0F}));
}

} // namespace huxerui::test
