#include "runtime_test_support.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "macros_internal.h"

namespace huxerui::test {
namespace {

ScrollController refresh_content_scroll;
State<bool> refresh_box_refreshing;
int refresh_requests = 0;
bool accept_refresh_requests = true;
float refresh_indicator_radius = 20.0F;

View RefreshBoxApp() {
  auto refreshing = UseState(false);
  refresh_box_refreshing = refreshing;
  return RefreshBox(Spacer().With(huxerui::Frame{100.0F, 100.0F}), refreshing)
      .OnRefresh([refreshing] {
        ++refresh_requests;
        if (accept_refresh_requests) {
          refreshing = true;
        }
      });
}

View InvalidRefreshBoxStyleApp() {
  ThemeDefinition definition = HuxerThemeDefinition();
  huxerui::RefreshBoxStyle style = ThemeDefinitionValue<huxerui::RefreshBoxStyle>(definition);
  style.maximum_pull_distance = 40.0F;
  style.trigger_distance = 60.0F;
  definition.Set(style);
  return Theme {
    std::move(definition),
    RefreshBox(Spacer().With(huxerui::Frame{100.0F, 100.0F}), false).OnRefresh([] {}),
  };
}

View NestedRefreshBoxApp() {
  auto scroll = UseScrollController(80.0F);
  refresh_content_scroll = scroll;
  return RefreshBox(
             ScrollView {
               Spacer().With(huxerui::Frame{100.0F, 300.0F}),
             }.Controller(scroll),
             false
  )
      .OnRefresh([] { ++refresh_requests; });
}

View StationaryContentRefreshBoxApp() {
  auto refreshing = UseState(false);
  refresh_box_refreshing = refreshing;
  ThemeDefinition definition = HuxerThemeDefinition();
  huxerui::RefreshBoxStyle style = ThemeDefinitionValue<huxerui::RefreshBoxStyle>(definition);
  style.move_content_on_pull = false;
  refresh_indicator_radius = style.container_size * 0.5F;
  definition.Set(style);
  return Theme {
    std::move(definition),
    RefreshBox(Spacer().With(huxerui::Frame{100.0F, 100.0F}), refreshing)
        .OnRefresh([refreshing] {
          ++refresh_requests;
          if (accept_refresh_requests) {
            refreshing = true;
          }
        }),
  };
}

std::optional<float> RefreshIndicatorCenterY(const FlattenedScene& scene) {
  std::optional<float> center_y;
  for (const PaintCommand& command : scene.Commands()) {
    const auto* circle = std::get_if<DrawCircleCommand>(&command);
    if (circle != nullptr && std::abs(circle->radius - refresh_indicator_radius) < 0.01F) {
      center_y = circle->center.y;
    }
  }
  return center_y;
}

const detail::MountedNode* FindScrollNode(const detail::MountedNode& node) {
  if (node.scroll_state) {
    return &node;
  }
  for (const std::unique_ptr<detail::MountedNode>& child : node.children) {
    if (child) {
      if (const detail::MountedNode* found = FindScrollNode(*child)) {
        return found;
      }
    }
  }
  return nullptr;
}

} // namespace

TEST_CASE("RefreshBox transfers direct pull displacement into controlled refresh state") {
  refresh_requests = 0;
  accept_refresh_requests = true;
  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{RefreshBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 401, {50.0F, 20.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 401, {50.0F, 240.0F}, PointerDeviceKind::Touch});
  REQUIRE(runtime.RootNode()->scroll_state->Motion(Axis::Vertical).overscroll_offset < 0.0F);
  runtime.HandlePointerEvent({PointerEventType::Up, 401, {50.0F, 240.0F}, PointerDeviceKind::Touch});

  REQUIRE(refresh_requests == 1);
  REQUIRE(refresh_box_refreshing.Get());
  REQUIRE(runtime.RootNode()->scroll_state->Motion(Axis::Vertical).overscroll_offset == 0.0F);
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->children.front()->PresentationBounds().y > 0.0F);

  const auto refresh_node = std::ranges::find(
      runtime.LastCommit().semantic_frame->nodes, SemanticRole::ScrollView, &SemanticNode::role
  );
  REQUIRE(refresh_node != runtime.LastCommit().semantic_frame->nodes.end());
  REQUIRE(refresh_node->busy == true);
  REQUIRE(refresh_node->custom_actions.empty());

  refresh_box_refreshing = false;
  runtime.BuildFrame();
  platform.AdvanceTime(0.25);
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->children.front()->PresentationBounds().y == Catch::Approx(0.0F));
}

TEST_CASE("RefreshBox ignores short, canceled, trailing, and non-drag input") {
  refresh_requests = 0;
  accept_refresh_requests = false;
  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{RefreshBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 402, {50.0F, 20.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 402, {50.0F, 40.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 402, {50.0F, 40.0F}, PointerDeviceKind::Touch});
  REQUIRE(refresh_requests == 0);

  runtime.HandlePointerEvent({PointerEventType::Down, 403, {50.0F, 20.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 403, {50.0F, 240.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Cancel, 403, {50.0F, 240.0F}, PointerDeviceKind::Touch});
  REQUIRE(refresh_requests == 0);

  runtime.HandlePointerEvent({PointerEventType::Down, 404, {50.0F, 80.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 404, {50.0F, 20.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 404, {50.0F, 20.0F}, PointerDeviceKind::Touch});
  REQUIRE(refresh_requests == 0);
  HUXERUI_DISCARD(runtime.HandleScrollInput({{50.0F, 50.0F}, 0.0F, -200.0F}));
  REQUIRE(refresh_requests == 0);
}

TEST_CASE("RefreshBox preserves an active pull when controlled refreshing starts programmatically") {
  refresh_requests = 0;
  accept_refresh_requests = true;
  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{RefreshBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 406, {50.0F, 20.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 406, {50.0F, 80.0F}, PointerDeviceKind::Touch});
  REQUIRE(runtime.RootNode()->scroll_state->Motion(Axis::Vertical).overscroll_offset < 0.0F);

  refresh_box_refreshing = true;
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->scroll_state->Motion(Axis::Vertical).overscroll_offset == 0.0F);
  REQUIRE(runtime.RootNode()->children.front()->PresentationBounds().y > 0.0F);
  REQUIRE(refresh_requests == 0);
}

TEST_CASE("RefreshBox exposes one localized semantic refresh action") {
  refresh_requests = 0;
  accept_refresh_requests = true;
  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{RefreshBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  const auto refresh_node = std::ranges::find(
      runtime.LastCommit().semantic_frame->nodes, SemanticRole::ScrollView, &SemanticNode::role
  );
  REQUIRE(refresh_node != runtime.LastCommit().semantic_frame->nodes.end());
  REQUIRE(refresh_node->busy == false);
  REQUIRE(refresh_node->custom_actions == std::vector<std::pair<std::uint64_t, std::string>>{{1, "Refresh"}});
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(
      refresh_node->id, SemanticAction{SemanticActionKind::Custom, std::uint64_t{1}}
  ));
  REQUIRE(refresh_requests == 1);
  REQUIRE(refresh_box_refreshing.Get());
}

TEST_CASE("RefreshBox receives only the pull remaining after nested content reaches its leading edge") {
  refresh_requests = 0;
  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{NestedRefreshBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();
  REQUIRE(refresh_content_scroll.Offset() == 80.0F);

  runtime.HandlePointerEvent({PointerEventType::Down, 405, {50.0F, 20.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 405, {50.0F, 400.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 405, {50.0F, 400.0F}, PointerDeviceKind::Touch});

  REQUIRE(refresh_content_scroll.Offset() == 0.0F);
  REQUIRE(refresh_requests == 1);
}

TEST_CASE("RefreshBox keeps content stationary while the indicator follows the pull") {
  refresh_requests = 0;
  accept_refresh_requests = true;
  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{StationaryContentRefreshBoxApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  const auto content_y = [&runtime] {
    const detail::MountedNode* refresh = FindScrollNode(*runtime.RootNode());
    REQUIRE(refresh != nullptr);
    REQUIRE(refresh->children.size() == 1);
    return refresh->children.front()->PresentationBounds().y;
  };
  REQUIRE_FALSE(RefreshIndicatorCenterY(runtime.BuildFrame()).has_value());

  runtime.HandlePointerEvent({PointerEventType::Down, 501, {50.0F, 20.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 501, {50.0F, 80.0F}, PointerDeviceKind::Touch});
  REQUIRE(FindScrollNode(*runtime.RootNode())->scroll_state->Motion(Axis::Vertical).overscroll_offset < 0.0F);
  const std::optional<float> short_indicator = RefreshIndicatorCenterY(runtime.BuildFrame());
  REQUIRE(short_indicator.has_value());
  REQUIRE(content_y() == Catch::Approx(0.0F));

  runtime.HandlePointerEvent({PointerEventType::Move, 501, {50.0F, 240.0F}, PointerDeviceKind::Touch});
  const std::optional<float> long_indicator = RefreshIndicatorCenterY(runtime.BuildFrame());
  REQUIRE(long_indicator.has_value());
  REQUIRE(*long_indicator > *short_indicator);
  REQUIRE(content_y() == Catch::Approx(0.0F));

  runtime.HandlePointerEvent({PointerEventType::Up, 501, {50.0F, 240.0F}, PointerDeviceKind::Touch});
  REQUIRE(refresh_requests == 1);
  REQUIRE(refresh_box_refreshing.Get());
  for (int frame = 0; frame < 4; ++frame) {
    platform.AdvanceTime(0.1);
    REQUIRE(RefreshIndicatorCenterY(runtime.BuildFrame()).has_value());
    REQUIRE(content_y() == Catch::Approx(0.0F));
  }

  refresh_box_refreshing = false;
  for (int frame = 0; frame < 4; ++frame) {
    platform.AdvanceTime(0.1);
    runtime.BuildFrame();
    REQUIRE(content_y() == Catch::Approx(0.0F));
  }
  REQUIRE_FALSE(RefreshIndicatorCenterY(runtime.BuildFrame()).has_value());
}

TEST_CASE("RefreshBox validates its required content") {
  REQUIRE_THROWS_AS(RefreshBox(View{}, false), std::invalid_argument);

  TestPlatform platform;
  UiWindow runtime{InvalidRefreshBoxStyleApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  REQUIRE_THROWS_AS(runtime.BuildFrame(), std::invalid_argument);
}

} // namespace huxerui::test
