#include "runtime_test_support.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace huxerui::test {
namespace {

State<std::size_t> indexed_page_selection;
State<std::size_t> pager_selection;
State<std::size_t> reduced_motion_pager_selection;
std::vector<std::size_t> reduced_motion_pager_settlements;
ScrollController first_indexed_page_scroll;
ScrollController second_indexed_page_scroll;
State<std::size_t> indexed_scroll_page;
State<std::size_t> interactive_pager_page;
State<bool> interactive_pager_drag_enabled;
State<std::size_t> reversed_pager_page;
std::vector<std::size_t> pager_proposals;
std::vector<std::size_t> pager_settlements;
bool accept_pager_proposals = true;

View IndexedCounterPage(std::string label) {
  HUXERUI_SCOPE({
    auto count = UseState(0);
    return Column {
      Text::Format("{} {}", label, count),
      Button("Increment " + label).OnClick([count] { count += 1; }),
    };
  });
}

View IndexedPagesApp() {
  auto selected = UseState<std::size_t>(0);
  indexed_page_selection = selected;
  return IndexedPages(
      {
          IndexedCounterPage("First"),
          IndexedCounterPage("Second"),
      },
      selected
  );
}

View PagerLayoutApp() {
  auto selected = UseState<std::size_t>(1);
  pager_selection = selected;
  return Pager(
      {
          Text("First"),
          Text("Second"),
          Text("Third"),
          Text("Fourth").With(Semantics{.selected = false}),
      },
      selected
  );
}

View ReducedMotionPagerApp() {
  auto selected = UseState<std::size_t>(0);
  reduced_motion_pager_selection = selected;
  ThemeSpec theme = FlatLightThemeSpec();
  theme.motion.reduced_motion = true;
  return Theme {
    ThemeDefinition{theme},
    Pager({Text("First"), Text("Second")}, selected)
        .OnSettled([](std::size_t index) { reduced_motion_pager_settlements.push_back(index); }),
  };
}

View IndexedScrollablePage(std::size_t index) {
  HUXERUI_SCOPE({
    auto scroll = UseScrollController();
    if (index == 0) {
      first_indexed_page_scroll = scroll;
    } else {
      second_indexed_page_scroll = scroll;
    }
    return ScrollView {
      Column {
        Text::Format("Page {}", index),
        Spacer().With(huxerui::Frame{100.0F, 300.0F}),
      },
    }.Controller(scroll);
  });
}

View IndexedScrollingApp() {
  auto selected = UseState<std::size_t>(0);
  indexed_scroll_page = selected;
  return IndexedPages(
      {
          IndexedScrollablePage(0),
          IndexedScrollablePage(1),
      },
      selected
  );
}

View InteractivePagerApp() {
  auto selected = UseState<std::size_t>(1);
  auto drag_enabled = UseState(true);
  interactive_pager_page = selected;
  interactive_pager_drag_enabled = drag_enabled;
  return Pager(
             {
                 Text("Previous"),
                 Text("Current"),
                 Text("Next"),
             },
             selected
  )
      .DragEnabled(drag_enabled)
      .OnChanged([selected](std::size_t index) {
        pager_proposals.push_back(index);
        if (accept_pager_proposals) {
          selected = index;
        }
      })
      .OnSettled([](std::size_t index) { pager_settlements.push_back(index); });
}

View ReversedVerticalPagerApp() {
  auto selected = UseState<std::size_t>(1);
  reversed_pager_page = selected;
  return Pager(
             {
                 Text("First"),
                 Text("Second"),
                 Text("Third"),
             },
             selected
  )
      .ScrollAxis(Axis::Vertical)
      .Reverse()
      .OnChanged([selected](std::size_t index) {
        pager_proposals.push_back(index);
        selected = index;
      });
}

} // namespace

TEST_CASE("IndexedPages validates its page set and selection") {
  REQUIRE_THROWS_AS(IndexedPages({}, 0), std::invalid_argument);
  REQUIRE_THROWS_AS(IndexedPages({Text("Page")}, 1), std::invalid_argument);
  REQUIRE_THROWS_AS(IndexedPages({View{}}, 0), std::invalid_argument);
}

TEST_CASE("IndexedPages retains every page and presents only the selected page") {
  TestPlatform platform;
  UiWindow runtime{IndexedPagesApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 120.0F}});
  const FlattenedScene& initial = runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children.size() == 2);
  const std::uint64_t first_identity = root->children[0]->identity;
  const std::uint64_t second_identity = root->children[1]->identity;
  REQUIRE(root->children[0]->participates_in_layout);
  REQUIRE_FALSE(root->children[1]->participates_in_layout);
  REQUIRE(ContainsText(initial, "First 0"));
  REQUIRE_FALSE(ContainsText(initial, "Second 0"));
  REQUIRE(runtime.LastCommit().semantic_frame != nullptr);
  const auto has_semantic_label = [&runtime](std::string_view label) {
    return std::ranges::any_of(runtime.LastCommit().semantic_frame->nodes, [label](const SemanticNode& node) {
      return node.label == label;
    });
  };
  REQUIRE(has_semantic_label("Increment First"));
  REQUIRE_FALSE(has_semantic_label("Increment Second"));

  const std::uint64_t measure_revision = root->measure_revision;
  const std::uint64_t layout_revision = root->layout_revision;
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root->measure_revision == measure_revision);
  REQUIRE(root->layout_revision == layout_revision);

  const Rect first_button = root->children[0]->children[0]->children[1]->PresentationBounds();
  ClickAt(runtime, {first_button.x + first_button.width * 0.5F, first_button.y + first_button.height * 0.5F});
  REQUIRE(ContainsText(runtime.BuildFrame(), "First 1"));

  indexed_page_selection = 1;
  const FlattenedScene& second = runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root->children[0]->identity == first_identity);
  REQUIRE(root->children[1]->identity == second_identity);
  REQUIRE_FALSE(root->children[0]->participates_in_layout);
  REQUIRE(root->children[1]->participates_in_layout);
  REQUIRE_FALSE(ContainsText(second, "First 1"));
  REQUIRE(ContainsText(second, "Second 0"));
  REQUIRE_FALSE(has_semantic_label("Increment First"));
  REQUIRE(has_semantic_label("Increment Second"));

  indexed_page_selection = 0;
  const FlattenedScene& restored = runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root->children[0]->identity == first_identity);
  REQUIRE(root->children[1]->identity == second_identity);
  REQUIRE(ContainsText(restored, "First 1"));
  REQUIRE_FALSE(ContainsText(restored, "Second 0"));
}

TEST_CASE("Pager validates and retains its controlled page set") {
  REQUIRE_THROWS_AS(Pager({}, 0), std::invalid_argument);
  REQUIRE_THROWS_AS(Pager({Text("Page")}, 1), std::invalid_argument);
  REQUIRE_THROWS_AS(Pager({View{}}, 0), std::invalid_argument);

  TestPlatform platform;
  UiWindow runtime{PagerLayoutApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 120.0F}});
  const FlattenedScene& initial = runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->kind == detail::NodeKind::ScrollView);
  REQUIRE(root->children.size() == 4);
  REQUIRE_FALSE(root->children[0]->participates_in_layout);
  REQUIRE(root->children[1]->participates_in_layout);
  REQUIRE_FALSE(root->children[2]->participates_in_layout);
  REQUIRE_FALSE(root->children[3]->participates_in_layout);
  REQUIRE(root->scroll_state->offset_x == 240.0F);
  REQUIRE(root->scroll_state->content_width == 720.0F);
  REQUIRE_FALSE(ContainsText(initial, "First"));
  REQUIRE(ContainsText(initial, "Second"));
  REQUIRE_FALSE(ContainsText(initial, "Third"));
  REQUIRE(runtime.LastCommit().semantic_frame != nullptr);
  const auto second_semantics = std::ranges::find(
      runtime.LastCommit().semantic_frame->nodes, std::string{"Second"}, &SemanticNode::label
  );
  REQUIRE(second_semantics != runtime.LastCommit().semantic_frame->nodes.end());
  REQUIRE(second_semantics->selected == std::optional{true});
  REQUIRE(second_semantics->collection_item == std::optional{SemanticCollectionItem{.index = 1}});

  const std::uint64_t measure_revision = root->measure_revision;
  const std::uint64_t layout_revision = root->layout_revision;
  runtime.InvalidateRoot();
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root->measure_revision == measure_revision);
  REQUIRE(root->layout_revision == layout_revision);

  const std::uint64_t first_identity = root->children[0]->identity;
  runtime.SetWindowMetrics({.viewport = {300.0F, 120.0F}});
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_x == 300.0F);
  REQUIRE(root->children[1]->PresentationBounds().x == Catch::Approx(0.0F));

  pager_selection = 3;
  runtime.BuildFrame();
  platform.AdvanceTime(0.25);
  const FlattenedScene& selected = runtime.BuildFrame();
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root->children[0]->identity == first_identity);
  REQUIRE(root->children[3]->participates_in_layout);
  REQUIRE(ContainsText(selected, "Fourth"));
  const auto fourth_semantics = std::ranges::find(
      runtime.LastCommit().semantic_frame->nodes, std::string{"Fourth"}, &SemanticNode::label
  );
  REQUIRE(fourth_semantics != runtime.LastCommit().semantic_frame->nodes.end());
  REQUIRE(fourth_semantics->selected == std::optional{false});
}

TEST_CASE("Pager retains the departing page when a non-adjacent jump returns to its source", "[pager-retarget]") {
  static Axis axis;
  axis = GENERATE(Axis::Horizontal, Axis::Vertical);
  static bool reverse;
  reverse = GENERATE(false, true);
  static std::size_t initial_index;
  initial_index = GENERATE(std::size_t{1}, std::size_t{3});
  const bool reset_geometry = GENERATE(false, true);
  static std::vector<std::size_t> settlements;
  settlements.clear();
  CAPTURE(axis, reverse, initial_index, reset_geometry);

  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    auto selected = UseState(initial_index);
    pager_selection = selected;
    return Pager({Text("First"), Text("Second"), Text("Third"), Text("Fourth")}, selected)
        .ScrollAxis(axis)
        .Reverse(reverse)
        .OnChanged([](std::size_t) { FAIL("Programmatic paging must not emit Changed"); })
        .OnSettled([](std::size_t index) { settlements.push_back(index); });
  }, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 120.0F}});
  runtime.BuildFrame();
  const auto* root = runtime.RootNode();
  const std::size_t peer_index = initial_index == 1 ? 3 : 1;
  const std::uint64_t source_identity = root->children[initial_index]->identity;
  const std::uint64_t peer_identity = root->children[peer_index]->identity;
  const auto position = [](const detail::MountedNode& page) {
    const Rect bounds = page.PresentationBounds();
    return axis == Axis::Vertical ? bounds.y : bounds.x;
  };

  pager_selection = peer_index;
  runtime.BuildFrame();
  platform.AdvanceTime(0.05);
  runtime.BuildFrame();
  const float source_position = position(*root->children[initial_index]);
  const float peer_position = position(*root->children[peer_index]);
  REQUIRE(source_position != 0.0F);
  REQUIRE(settlements.empty());

  pager_selection = initial_index;
  runtime.BuildFrame();
  REQUIRE(root->children[initial_index]->participates_in_layout);
  REQUIRE(root->children[peer_index]->participates_in_layout);
  REQUIRE(position(*root->children[initial_index]) == Catch::Approx(source_position));
  REQUIRE(position(*root->children[peer_index]) == Catch::Approx(peer_position));
  REQUIRE(root->children[initial_index]->interaction.enabled);
  REQUIRE_FALSE(root->children[peer_index]->interaction.enabled);
  REQUIRE(settlements.empty());

  runtime.SetWindowMetrics({.viewport = {360.0F, 180.0F}});
  runtime.BuildFrame();
  REQUIRE(position(*root->children[initial_index]) == Catch::Approx(source_position * 1.5F));
  REQUIRE(position(*root->children[peer_index]) == Catch::Approx(peer_position * 1.5F));
  if (reset_geometry) {
    reverse = !reverse;
    runtime.InvalidateRoot();
    runtime.BuildFrame();
  }
  SettlePresentation(platform, runtime);
  REQUIRE(position(*root->children[initial_index]) == Catch::Approx(0.0F));
  REQUIRE_FALSE(root->children[peer_index]->participates_in_layout);
  REQUIRE(root->children[initial_index]->identity == source_identity);
  REQUIRE(root->children[peer_index]->identity == peer_identity);
  REQUIRE(settlements == std::vector<std::size_t>{initial_index});

  const std::size_t next_peer = initial_index == 1 ? 0 : 2;
  pager_selection = next_peer;
  runtime.BuildFrame();
  platform.AdvanceTime(0.05);
  runtime.BuildFrame();
  pager_selection = initial_index;
  runtime.BuildFrame();
  REQUIRE(root->children[next_peer]->participates_in_layout);
  REQUIRE_FALSE(root->children[peer_index]->participates_in_layout);
  SettlePresentation(platform, runtime);
  REQUIRE(position(*root->children[initial_index]) == Catch::Approx(0.0F));
  REQUIRE(std::ranges::count_if(root->children, [](const auto& page) {
    return page->participates_in_layout;
  }) == 1);
  REQUIRE(settlements == std::vector<std::size_t>{initial_index, initial_index});
}

TEST_CASE("Pager resolves programmatic selection immediately under reduced motion") {
  reduced_motion_pager_settlements.clear();
  TestPlatform platform;
  UiWindow runtime{ReducedMotionPagerApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  runtime.BuildFrame();

  REQUIRE(reduced_motion_pager_settlements.empty());

  reduced_motion_pager_selection = 1;
  runtime.BuildFrame();
  const FlattenedScene& settled = runtime.BuildFrame();
  REQUIRE_FALSE(ContainsText(settled, "First"));
  REQUIRE(ContainsText(settled, "Second"));
  runtime.BuildFrame();
  REQUIRE(reduced_motion_pager_settlements == std::vector<std::size_t>{1});
  runtime.InvalidateRoot();
  runtime.BuildFrame();
  REQUIRE(reduced_motion_pager_settlements == std::vector<std::size_t>{1});
}

TEST_CASE("IndexedPages retains an independent ScrollView offset for each page") {
  TestPlatform platform;
  UiWindow runtime{IndexedScrollingApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  REQUIRE(first_indexed_page_scroll.IsConnected());
  REQUIRE_FALSE(second_indexed_page_scroll.IsConnected());
  REQUIRE(first_indexed_page_scroll.ScrollTo(60.0F));
  runtime.BuildFrame();
  REQUIRE(first_indexed_page_scroll.Offset() == 60.0F);

  indexed_scroll_page = 1;
  runtime.BuildFrame();
  REQUIRE(second_indexed_page_scroll.IsConnected());
  REQUIRE(second_indexed_page_scroll.ScrollTo(35.0F));
  runtime.BuildFrame();
  REQUIRE(second_indexed_page_scroll.Offset() == 35.0F);

  indexed_scroll_page = 0;
  runtime.BuildFrame();
  REQUIRE(first_indexed_page_scroll.Offset() == 60.0F);
  REQUIRE(second_indexed_page_scroll.Offset() == 35.0F);
}

TEST_CASE("Pager uses direct drag without mapping wheel input and honors DragEnabled") {
  pager_proposals.clear();
  accept_pager_proposals = true;
  TestPlatform platform;
  UiWindow runtime{InteractivePagerApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 80.0F}});
  runtime.BuildFrame();

  REQUIRE(runtime.HandleScrollInput({{50.0F, 40.0F}, 60.0F, 0.0F}) == Point{});
  REQUIRE(interactive_pager_page.Get() == 1);

  runtime.HandlePointerEvent({PointerEventType::Down, 301, {80.0F, 40.0F}, PointerDeviceKind::Mouse});
  runtime.HandlePointerEvent({PointerEventType::Move, 301, {20.0F, 40.0F}, PointerDeviceKind::Mouse});
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->children[2]->PresentationBounds().x == Catch::Approx(40.0F));
  REQUIRE_FALSE(runtime.RootNode()->children[2]->interaction.enabled);
  REQUIRE(std::ranges::none_of(runtime.LastCommit().semantic_frame->nodes, [](const SemanticNode& node) {
    return node.label == "Next";
  }));
  runtime.SetWindowMetrics({.viewport = {200.0F, 80.0F}});
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->children[2]->PresentationBounds().x == Catch::Approx(80.0F));
  runtime.HandlePointerEvent({PointerEventType::Up, 301, {20.0F, 40.0F}, PointerDeviceKind::Mouse});
  runtime.BuildFrame();
  REQUIRE(pager_proposals == std::vector<std::size_t>{2});
  REQUIRE(interactive_pager_page.Get() == 2);

  runtime.HandlePointerEvent({PointerEventType::Down, 305, {80.0F, 40.0F}, PointerDeviceKind::Mouse});
  runtime.HandlePointerEvent({PointerEventType::Move, 305, {20.0F, 40.0F}, PointerDeviceKind::Mouse});
  runtime.HandlePointerEvent({PointerEventType::Up, 305, {20.0F, 40.0F}, PointerDeviceKind::Mouse});
  runtime.BuildFrame();
  REQUIRE(pager_proposals == std::vector<std::size_t>{2});
  REQUIRE(runtime.RootNode()->children[2]->PresentationBounds().x == Catch::Approx(80.0F));
  REQUIRE(runtime.RootNode()->children[2]->interaction.enabled);
  platform.AdvanceTime(0.25);
  runtime.BuildFrame();
  runtime.BuildFrame();
  interactive_pager_drag_enabled = false;
  runtime.BuildFrame();
  runtime.HandlePointerEvent({PointerEventType::Down, 302, {20.0F, 40.0F}, PointerDeviceKind::Mouse});
  runtime.HandlePointerEvent({PointerEventType::Move, 302, {80.0F, 40.0F}, PointerDeviceKind::Mouse});
  runtime.HandlePointerEvent({PointerEventType::Up, 302, {80.0F, 40.0F}, PointerDeviceKind::Mouse});
  runtime.BuildFrame();
  REQUIRE(pager_proposals == std::vector<std::size_t>{2});
}

TEST_CASE("Pager returns to controlled selection when a proposal is rejected") {
  pager_settlements.clear();
  pager_proposals.clear();
  accept_pager_proposals = false;
  TestPlatform platform;
  UiWindow runtime{InteractivePagerApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 80.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 303, {80.0F, 40.0F}, PointerDeviceKind::Mouse});
  runtime.HandlePointerEvent({PointerEventType::Move, 303, {20.0F, 40.0F}, PointerDeviceKind::Mouse});
  runtime.HandlePointerEvent({PointerEventType::Up, 303, {20.0F, 40.0F}, PointerDeviceKind::Mouse});
  runtime.BuildFrame();
  REQUIRE(pager_proposals == std::vector<std::size_t>{2});
  REQUIRE(interactive_pager_page.Get() == 1);

  runtime.BuildFrame();
  runtime.BuildFrame();
  platform.AdvanceTime(0.25);
  runtime.BuildFrame();
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->children[1]->PresentationBounds().x == Catch::Approx(0.0F));
  REQUIRE_FALSE(runtime.RootNode()->children[2]->participates_in_layout);
  REQUIRE(pager_settlements == std::vector<std::size_t>{1});
}

TEST_CASE("Pager settles once after accepted dragging or rebound including repeated indices") {
  const std::string scenario = GENERATE("accepted", "insufficient distance", "canceled", "disabled");
  CAPTURE(scenario);
  pager_proposals.clear();
  pager_settlements.clear();
  accept_pager_proposals = true;
  TestPlatform platform;
  UiWindow runtime{InteractivePagerApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 80.0F}});
  runtime.BuildFrame();
  REQUIRE(pager_settlements.empty());

  std::size_t expected = 1;
  for (int attempt = 0; attempt < 2; ++attempt) {
    const std::size_t previous_count = pager_settlements.size();
    const auto pointer = static_cast<std::int64_t>(910 + attempt);
    const bool return_drag = scenario == "accepted" && attempt == 1;
    runtime.HandlePointerEvent({PointerEventType::Down, pointer, {return_drag ? 20.0F : 80.0F, 40.0F}});
    if (scenario == "accepted") {
      const Point destination{return_drag ? 80.0F : 20.0F, 40.0F};
      runtime.HandlePointerEvent({PointerEventType::Move, pointer, destination});
      runtime.HandlePointerEvent({PointerEventType::Up, pointer, destination});
      expected = return_drag ? 1 : 2;
    } else if (scenario == "insufficient distance") {
      runtime.HandlePointerEvent({PointerEventType::Move, pointer, {60.0F, 40.0F}});
      CAPTURE(attempt);
      REQUIRE(runtime.RootNode()->scroll_state->offset_x > 100.0F);
      runtime.HandlePointerEvent({PointerEventType::Up, pointer, {60.0F, 40.0F}});
    } else if (scenario == "canceled") {
      runtime.HandlePointerEvent({PointerEventType::Move, pointer, {20.0F, 40.0F}});
      runtime.HandlePointerEvent({PointerEventType::Cancel, pointer, {20.0F, 40.0F}});
    } else {
      runtime.HandlePointerEvent({PointerEventType::Move, pointer, {20.0F, 40.0F}});
      interactive_pager_drag_enabled = false;
      runtime.BuildFrame();
      runtime.HandlePointerEvent({PointerEventType::Up, pointer, {20.0F, 40.0F}});
    }
    REQUIRE(pager_settlements.size() == previous_count);
    for (int frame = 0; frame < 6; ++frame) {
      runtime.BuildFrame();
      platform.AdvanceTime(0.25);
    }
    REQUIRE(pager_settlements.size() == previous_count + 1);
    REQUIRE(pager_settlements.back() == expected);
    REQUIRE(runtime.RootNode()->children[expected]->PresentationBounds().x == Catch::Approx(0.0F));
    interactive_pager_drag_enabled = true;
    runtime.InvalidateRoot();
    runtime.BuildFrame();
    REQUIRE(pager_settlements.size() == previous_count + 1);
  }
}

TEST_CASE("Pager only settles the final programmatic target after retargeting") {
  pager_proposals.clear();
  pager_settlements.clear();
  TestPlatform platform;
  static UiWindow* observed_runtime = nullptr;
  UiWindow runtime{[] {
    return InteractivePagerApp().On<PagerEvents::Settled>([](std::size_t index) {
      const auto* root = observed_runtime->RootNode();
      REQUIRE(root->children[index]->PresentationBounds().x == Catch::Approx(0.0F));
      REQUIRE(root->children[index]->participates_in_layout);
      REQUIRE(std::ranges::count_if(root->children, [](const auto& page) {
        return page->participates_in_layout;
      }) == 1);
      pager_settlements.push_back(index);
    });
  }, platform};
  observed_runtime = &runtime;
  runtime.SetWindowMetrics({.viewport = {100.0F, 80.0F}});
  runtime.BuildFrame();
  interactive_pager_page = 2;
  runtime.BuildFrame();
  platform.AdvanceTime(0.05);
  runtime.BuildFrame();
  REQUIRE(pager_settlements.empty());
  interactive_pager_page = 0;
  for (int frame = 0; frame < 6; ++frame) {
    runtime.BuildFrame();
    platform.AdvanceTime(0.25);
  }
  REQUIRE(pager_proposals.empty());
  REQUIRE(pager_settlements == std::vector<std::size_t>{0});
  REQUIRE(runtime.RootNode()->children[0]->PresentationBounds().x == Catch::Approx(0.0F));
  runtime.InvalidateRoot();
  runtime.BuildFrame();
  REQUIRE(pager_settlements == std::vector<std::size_t>{0});
}

TEST_CASE("Pager composes vertical paging with explicit reversal") {
  pager_proposals.clear();
  TestPlatform platform;
  UiWindow runtime{ReversedVerticalPagerApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 80.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 304, {50.0F, 70.0F}, PointerDeviceKind::Mouse});
  runtime.HandlePointerEvent({PointerEventType::Move, 304, {50.0F, 10.0F}, PointerDeviceKind::Mouse});
  runtime.HandlePointerEvent({PointerEventType::Up, 304, {50.0F, 10.0F}, PointerDeviceKind::Mouse});
  runtime.BuildFrame();
  REQUIRE(pager_proposals == std::vector<std::size_t>{0});
  REQUIRE(reversed_pager_page.Get() == 0);
}

TEST_CASE("Pager maps semantic scrolling to one controlled page proposal") {
  pager_proposals.clear();
  accept_pager_proposals = true;
  TestPlatform platform;
  UiWindow runtime{InteractivePagerApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 80.0F}});
  runtime.BuildFrame();

  REQUIRE(runtime.LastCommit().semantic_frame != nullptr);
  const auto pager = std::ranges::find(
      runtime.LastCommit().semantic_frame->nodes, SemanticRole::ScrollView, &SemanticNode::role
  );
  REQUIRE(pager != runtime.LastCommit().semantic_frame->nodes.end());
  REQUIRE((pager->actions & SemanticActionMask(SemanticActionKind::Scroll)) != 0);
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(
      pager->id, SemanticAction{SemanticActionKind::Scroll, Point{100.0F, 0.0F}}
  ));
  REQUIRE(pager_proposals == std::vector<std::size_t>{2});
  REQUIRE(interactive_pager_page.Get() == 2);
}

TEST_CASE("Pager uses touch release velocity and returns after pointer cancellation") {
  SECTION("velocity") {
    pager_proposals.clear();
    accept_pager_proposals = true;
    TestPlatform platform;
    UiWindow runtime{InteractivePagerApp, platform};
    runtime.SetWindowMetrics({.viewport = {100.0F, 80.0F}});
    runtime.BuildFrame();

    runtime.HandlePointerEvent({PointerEventType::Down, 306, {80.0F, 40.0F}, PointerDeviceKind::Touch});
    platform.AdvanceTime(0.01);
    runtime.HandlePointerEvent({PointerEventType::Move, 306, {60.0F, 40.0F}, PointerDeviceKind::Touch});
    runtime.HandlePointerEvent({PointerEventType::Up, 306, {60.0F, 40.0F}, PointerDeviceKind::Touch});
    runtime.BuildFrame();
    REQUIRE(pager_proposals == std::vector<std::size_t>{2});
  }

  SECTION("cancellation") {
    pager_proposals.clear();
    accept_pager_proposals = true;
    TestPlatform platform;
    UiWindow runtime{InteractivePagerApp, platform};
    runtime.SetWindowMetrics({.viewport = {100.0F, 80.0F}});
    runtime.BuildFrame();

    runtime.HandlePointerEvent({PointerEventType::Down, 307, {80.0F, 40.0F}, PointerDeviceKind::Touch});
    runtime.HandlePointerEvent({PointerEventType::Move, 307, {20.0F, 40.0F}, PointerDeviceKind::Touch});
    runtime.HandlePointerEvent({PointerEventType::Cancel, 307, {20.0F, 40.0F}, PointerDeviceKind::Touch});
    runtime.BuildFrame();
    REQUIRE(pager_proposals.empty());
    REQUIRE(interactive_pager_page.Get() == 1);
  }
}

TEST_CASE("Pager returns to the controlled page when dragging is disabled mid-gesture") {
  const bool released = GENERATE(false, true);
  CAPTURE(released);
  pager_proposals.clear();
  pager_settlements.clear();
  accept_pager_proposals = true;
  TestPlatform platform;
  UiWindow runtime{InteractivePagerApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 80.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 308, {80.0F, 40.0F}, PointerDeviceKind::Mouse});
  runtime.HandlePointerEvent({PointerEventType::Move, 308, {20.0F, 40.0F}, PointerDeviceKind::Mouse});
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->children[2]->PresentationBounds().x == Catch::Approx(40.0F));
  if (released) {
    runtime.HandlePointerEvent({PointerEventType::Up, 308, {20.0F, 40.0F}, PointerDeviceKind::Mouse});
  }

  // A programmatic page change and drag disable in the same turn must settle on the controlled page.
  interactive_pager_page = 2;
  interactive_pager_drag_enabled = false;
  runtime.BuildFrame();

  platform.AdvanceTime(0.05);
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->children[2]->PresentationBounds().x < 40.0F);
  REQUIRE(runtime.RootNode()->children[1]->PresentationBounds().x < -60.0F);

  for (int frame = 0; frame < 6; ++frame) {
    platform.AdvanceTime(0.25);
    runtime.BuildFrame();
  }
  REQUIRE(pager_proposals.empty());
  REQUIRE(interactive_pager_page.Get() == 2);
  REQUIRE(pager_settlements == std::vector<std::size_t>{2});
  REQUIRE(runtime.RootNode()->children[2]->PresentationBounds().x == Catch::Approx(0.0F));
}

TEST_CASE("Pager tracks horizontal touchpad swipes uses release velocity and ignores momentum") {
  SECTION("velocity commit and platform momentum exclusion") {
    pager_proposals.clear();
    pager_settlements.clear();
    accept_pager_proposals = true;
    TestPlatform platform;
    UiWindow runtime{InteractivePagerApp, platform};
    runtime.SetWindowMetrics({.viewport = {100.0F, 80.0F}});
    runtime.BuildFrame();

    // Small 18-DIP displacement (< 35% of 100 DIPs) over 10 ms (= 1800 DIP/s >= 600 DIP/s) commits page 2.
    runtime.HandleScrollInput({
        .position = {50.0F, 40.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Begin,
        .platform_momentum = true,
    });
    platform.AdvanceTime(0.01);
    REQUIRE(runtime.HandleScrollInput({
                .position = {50.0F, 40.0F},
                .delta_x = 18.0F,
                .kind = ScrollInputKind::Touchpad,
                .phase = ScrollInputPhase::Update,
                .platform_momentum = true,
            }) == Point{18.0F, 0.0F});
    runtime.BuildFrame();
    REQUIRE(runtime.RootNode()->children[2]->PresentationBounds().x == Catch::Approx(82.0F));

    runtime.HandleScrollInput({
        .position = {50.0F, 40.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::End,
        .platform_momentum = true,
    });
    runtime.BuildFrame();
    REQUIRE(pager_proposals == std::vector<std::size_t>{2});
    REQUIRE(interactive_pager_page.Get() == 2);

    for (int frame = 0; frame < 6; ++frame) {
      platform.AdvanceTime(0.1);
      runtime.BuildFrame();
    }
    REQUIRE(pager_settlements == std::vector<std::size_t>{2});

    // Trailing OS trackpad momentum frames must not drag Pager into another page transition.
    REQUIRE(runtime.HandleScrollInput({
                .position = {50.0F, 40.0F},
                .delta_x = -80.0F,
                .kind = ScrollInputKind::Touchpad,
                .phase = ScrollInputPhase::Momentum,
            }) == Point{0.0F, 0.0F});
    runtime.BuildFrame();
    REQUIRE(pager_proposals == std::vector<std::size_t>{2});
    REQUIRE(runtime.RootNode()->children[2]->PresentationBounds().x == Catch::Approx(0.0F));
  }

  SECTION("mid-animation touchpad interrupt rebases backward transition without geometry jump") {
    pager_proposals.clear();
    pager_settlements.clear();
    accept_pager_proposals = true;
    TestPlatform platform;
    UiWindow runtime{InteractivePagerApp, platform};
    runtime.SetWindowMetrics({.viewport = {100.0F, 80.0F}});
    runtime.BuildFrame();

    // Jump programmatically to page 2 and settle, then animate backward 2 -> 1 (2 slots -> 3 slots on interrupt).
    interactive_pager_page = 2;
    for (int frame = 0; frame < 6; ++frame) {
      runtime.BuildFrame();
      platform.AdvanceTime(0.1);
    }
    runtime.BuildFrame();
    REQUIRE(runtime.RootNode()->children[2]->PresentationBounds().x == Catch::Approx(0.0F));

    interactive_pager_page = 1;
    runtime.BuildFrame();
    runtime.BuildFrame();
    platform.AdvanceTime(0.08);
    runtime.BuildFrame();
    const float mid_animation_x = runtime.RootNode()->children[1]->PresentationBounds().x;
    REQUIRE(mid_animation_x < -5.0F);
    REQUIRE(mid_animation_x > -95.0F);

    // Interrupt mid-animation with a tiny +4-DIP touchpad update and verify page 1 shifts by exactly -4 DIPs
    // instead of teleporting by a 100-DIP slot offset.
    runtime.HandleScrollInput({
        .position = {50.0F, 40.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Begin,
    });
    REQUIRE(runtime.HandleScrollInput({
                .position = {50.0F, 40.0F},
                .delta_x = 4.0F,
                .kind = ScrollInputKind::Touchpad,
                .phase = ScrollInputPhase::Update,
            }) == Point{4.0F, 0.0F});
    runtime.BuildFrame();
    REQUIRE(runtime.RootNode()->children[1]->PresentationBounds().x == Catch::Approx(mid_animation_x - 4.0F));

    // Cancel rolls back cleanly to behavior_.selected_index (page 1).
    runtime.HandleScrollInput({
        .position = {50.0F, 40.0F},
        .kind = ScrollInputKind::Touchpad,
        .phase = ScrollInputPhase::Cancel,
    });
    for (int frame = 0; frame < 6; ++frame) {
      runtime.BuildFrame();
      platform.AdvanceTime(0.1);
    }
    runtime.BuildFrame();
    REQUIRE(pager_proposals.empty());
    REQUIRE(interactive_pager_page.Get() == 1);
    REQUIRE(runtime.RootNode()->children[1]->PresentationBounds().x == Catch::Approx(0.0F));
  }
}

} // namespace huxerui::test
