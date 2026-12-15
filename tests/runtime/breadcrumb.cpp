#include "runtime_test_support.h"

#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace huxerui::test {

namespace {

VectorAsset BreadcrumbTestIcon() {
  static const VectorAsset icon = VectorAsset::Create({16.0F, 16.0F}, [](VectorBuilder& builder) {
    builder.FillPath(Path::RoundedRect({2.0F, 2.0F, 12.0F, 12.0F}, CornerRadii{2.0F}), Color::Black());
  });
  return icon;
}

Point CenterOf(Rect bounds) {
  return {bounds.x + bounds.width * 0.5F, bounds.y + bounds.height * 0.5F};
}

std::vector<std::size_t> selected_indices;
State<bool> breadcrumb_enabled_state;
State<std::size_t> breadcrumb_count_state;
std::optional<std::size_t> fixture_max_visible;
std::optional<std::string> fixture_separator_text;
bool fixture_separator_icon = false;
bool fixture_disable_second = false;
bool fixture_with_icons = false;
bool fixture_icon_only_root = false;
std::optional<float> fixture_max_width;

void ResetBreadcrumbFixture() {
  selected_indices.clear();
  fixture_max_visible.reset();
  fixture_separator_text.reset();
  fixture_separator_icon = false;
  fixture_disable_second = false;
  fixture_with_icons = false;
  fixture_icon_only_root = false;
  fixture_max_width.reset();
}

View BreadcrumbApp() {
  breadcrumb_enabled_state = UseState(true);
  breadcrumb_count_state = UseState<std::size_t>(5);
  const std::vector<std::string> labels{"Workspace", "Projects", "HuxerUI", "Components", "Breadcrumb"};
  const std::size_t count = std::min(breadcrumb_count_state.Get(), labels.size());

  std::vector<BreadcrumbItem> items;
  items.reserve(count);
  for (std::size_t i = 0; i < count; ++i) {
    if (i == 0 && fixture_icon_only_root) {
      items.push_back(BreadcrumbItem::IconOnly(BreadcrumbTestIcon(), labels[i]));
      continue;
    }
    BreadcrumbItem item = fixture_with_icons ? BreadcrumbItem(BreadcrumbTestIcon(), labels[i]) : BreadcrumbItem(labels[i]);
    if (i == 1 && fixture_disable_second) {
      item = std::move(item).Enabled(false);
    }
    items.push_back(std::move(item));
  }

  Breadcrumb trail(std::move(items));
  if (fixture_max_visible.has_value()) {
    trail = std::move(trail).MaxVisibleItems(*fixture_max_visible);
  }
  if (fixture_separator_text.has_value()) {
    trail = std::move(trail).Separator(*fixture_separator_text);
  } else if (fixture_separator_icon) {
    trail = std::move(trail).SeparatorIcon(BreadcrumbTestIcon());
  }
  trail = std::move(trail).OnSelected([](std::size_t index) { selected_indices.push_back(index); });

  View content = fixture_max_width.has_value()
                     ? std::move(trail).With(Enabled{breadcrumb_enabled_state.Get()}, Frame{.max_width = *fixture_max_width})
                     : std::move(trail).With(Enabled{breadcrumb_enabled_state.Get()});
  return Column {
    std::move(content),
  }.With(Frame{.width = 640.0F, .height = 200.0F});
}

View EmptyBreadcrumbApp() {
  return Column {
    Breadcrumb(std::vector<StringVariant>{}),
  }.With(Frame{.width = 320.0F, .height = 80.0F});
}

View MaterialBreadcrumbApp() {
  return MaterialTheme {
    Column {
      Breadcrumb({"Home", "Library", "Current"}).Label("Document path"),
    },
  };
}

View InvalidStyleBreadcrumbApp() {
  BreadcrumbStyle style = BreadcrumbStyle::Default();
  style.icon_size = 0.0F;
  ThemeDefinition definition;
  definition.Set(style);
  return Theme {
      std::move(definition),
      Breadcrumb({"Home", "Current"}),
  };
}

} // namespace

TEST_CASE("BreadcrumbValidatesConfigurationContracts") {
  REQUIRE_THROWS_AS(BreadcrumbItem::IconOnly(BreadcrumbTestIcon(), ""), std::invalid_argument);
  REQUIRE_THROWS_AS(BreadcrumbItem::IconOnly(BreadcrumbTestIcon(), "   "), std::invalid_argument);
  REQUIRE_THROWS_AS(BreadcrumbItem(ImageVariant{VectorAsset{}}, "Home"), std::invalid_argument);
  REQUIRE_THROWS_AS(Breadcrumb({"A", "B", "C"}).MaxVisibleItems(0), std::invalid_argument);
  REQUIRE_THROWS_AS(Breadcrumb({"A", "B", "C"}).MaxVisibleItems(1), std::invalid_argument);
  REQUIRE_THROWS_AS(Breadcrumb({"A", "B"}).SeparatorIcon(ImageVariant{VectorAsset{}}), std::invalid_argument);

  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{InvalidStyleBreadcrumbApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
  REQUIRE_THROWS_AS(runtime.BuildFrame(), std::invalid_argument);
}

TEST_CASE("BreadcrumbAllowsEmptyListAndSingleItem") {
  {
    TestPlatform platform{BuiltinTestResources()};
    UiWindow runtime{EmptyBreadcrumbApp, platform};
    runtime.SetWindowMetrics({.viewport = {320.0F, 80.0F}});
    const std::shared_ptr<const SemanticFrame> frame = runtime.BuildCommit().semantic_frame;
    REQUIRE(FindSemanticNode(*frame, SemanticRole::Navigation, "Breadcrumb") == nullptr);
  }
  {
    ResetBreadcrumbFixture();
    TestPlatform platform{BuiltinTestResources()};
    UiWindow runtime{BreadcrumbApp, platform};
    runtime.SetWindowMetrics({.viewport = {640.0F, 200.0F}});
    runtime.BuildCommit();
    breadcrumb_count_state = 1;
    const std::shared_ptr<const SemanticFrame> frame = runtime.BuildCommit().semantic_frame;
    const SemanticNode* current = FindSemanticNode(*frame, SemanticRole::Text, "Workspace");
    REQUIRE(current != nullptr);
    REQUIRE(current->selected == true);
    REQUIRE(FindSemanticNode(*frame, SemanticRole::Button, "More items") == nullptr);
  }
}

TEST_CASE("BreadcrumbAncestorClicksCurrentNonInteractiveAndCancelSuppression") {
  ResetBreadcrumbFixture();
  fixture_disable_second = true;

  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{BreadcrumbApp, platform};
  runtime.SetWindowMetrics({.viewport = {640.0F, 200.0F}});
  const std::shared_ptr<const SemanticFrame> frame = runtime.BuildCommit().semantic_frame;

  const SemanticNode* nav = FindSemanticNode(*frame, SemanticRole::Navigation, "Breadcrumb");
  const SemanticNode* root_link = FindSemanticNode(*frame, SemanticRole::Link, "Workspace");
  const SemanticNode* disabled_link = FindSemanticNode(*frame, SemanticRole::Link, "Projects");
  const SemanticNode* third_link = FindSemanticNode(*frame, SemanticRole::Link, "HuxerUI");
  const SemanticNode* current = FindSemanticNode(*frame, SemanticRole::Text, "Breadcrumb");
  REQUIRE(nav != nullptr);
  REQUIRE(root_link != nullptr);
  REQUIRE(disabled_link != nullptr);
  REQUIRE(third_link != nullptr);
  REQUIRE(current != nullptr);
  REQUIRE(current->selected == true);
  REQUIRE(FindSemanticNode(*frame, SemanticRole::Button, "More items") == nullptr);

  // Clicking enabled ancestors emits their zero-based indices.
  ClickAt(runtime, CenterOf(root_link->bounds), 1);
  ClickAt(runtime, CenterOf(third_link->bounds), 2);
  REQUIRE(selected_indices == std::vector<std::size_t>{0, 2});

  // Clicking the disabled item or trailing current item emits nothing.
  ClickAt(runtime, CenterOf(disabled_link->bounds), 3);
  ClickAt(runtime, CenterOf(current->bounds), 4);
  REQUIRE(selected_indices == std::vector<std::size_t>{0, 2});

  // Pointer Cancel suppresses activation.
  const Point target = CenterOf(third_link->bounds);
  runtime.HandlePointerEvent({PointerEventType::Down, 5, target});
  runtime.HandlePointerEvent({PointerEventType::Cancel, 5, target});
  REQUIRE(selected_indices == std::vector<std::size_t>{0, 2});

  // Disabling the entire Breadcrumb suppresses further activation.
  breadcrumb_enabled_state = false;
  runtime.BuildCommit();
  ClickAt(runtime, CenterOf(root_link->bounds), 6);
  REQUIRE(selected_indices == std::vector<std::size_t>{0, 2});
}

TEST_CASE("BreadcrumbKeyboardNavigationAndSemanticActions") {
  ResetBreadcrumbFixture();

  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{BreadcrumbApp, platform};
  runtime.SetWindowMetrics({.viewport = {640.0F, 200.0F}});
  const std::shared_ptr<const SemanticFrame> frame = runtime.BuildCommit().semantic_frame;

  // Tab to first link ("Workspace") and press Enter; Tab to second ("Projects") and press Space.
  runtime.HandleKeyEvent({KeyEventType::Down, Key::Tab});
  runtime.HandleKeyEvent({KeyEventType::Down, Key::Enter});
  runtime.HandleKeyEvent({KeyEventType::Down, Key::Tab});
  runtime.HandleKeyEvent({KeyEventType::Down, Key::Space});
  REQUIRE(selected_indices == std::vector<std::size_t>{0, 1});

  const SemanticNode* fourth = FindSemanticNode(*frame, SemanticRole::Link, "Components");
  REQUIRE(fourth != nullptr);
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(fourth->id, {SemanticActionKind::Activate}));
  REQUIRE(selected_indices == std::vector<std::size_t>{0, 1, 3});
}

TEST_CASE("BreadcrumbMaxVisibleItemsAndOverflowMenuEmitOriginalIndices") {
  ResetBreadcrumbFixture();
  fixture_max_visible = 3;
  fixture_disable_second = true;

  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{BreadcrumbApp, platform};
  runtime.SetWindowMetrics({.viewport = {640.0F, 200.0F}});
  const std::shared_ptr<const SemanticFrame> frame = runtime.BuildCommit().semantic_frame;

  // With 5 items and MaxVisibleItems(3): visible = [0: Workspace], [···], [3: Components], [4: Breadcrumb].
  // Collapsed = [1: Projects (disabled), 2: HuxerUI].
  REQUIRE(FindSemanticNode(*frame, SemanticRole::Link, "Workspace") != nullptr);
  REQUIRE(FindSemanticNode(*frame, SemanticRole::Link, "Projects") == nullptr);
  REQUIRE(FindSemanticNode(*frame, SemanticRole::Link, "HuxerUI") == nullptr);
  REQUIRE(FindSemanticNode(*frame, SemanticRole::Link, "Components") != nullptr);
  REQUIRE(FindSemanticNode(*frame, SemanticRole::Text, "Breadcrumb") != nullptr);

  const SemanticNode* more = FindSemanticNode(*frame, SemanticRole::Button, "More items");
  REQUIRE(more != nullptr);

  // Open the overflow menu and verify both collapsed items are present.
  ClickAt(runtime, CenterOf(more->bounds), 1);
  const std::shared_ptr<const SemanticFrame> menu_frame = runtime.BuildCommit().semantic_frame;
  const SemanticNode* collapsed_disabled = FindSemanticNode(*menu_frame, SemanticRole::MenuItem, "Projects");
  const SemanticNode* collapsed_enabled = FindSemanticNode(*menu_frame, SemanticRole::MenuItem, "HuxerUI");
  REQUIRE(collapsed_disabled != nullptr);
  REQUIRE_FALSE(collapsed_disabled->enabled);
  REQUIRE(collapsed_enabled != nullptr);
  REQUIRE(collapsed_enabled->enabled);

  // Clicking the enabled collapsed menu item emits its original index (2).
  ClickAt(runtime, CenterOf(collapsed_enabled->bounds), 2);
  runtime.BuildCommit();
  REQUIRE(selected_indices == std::vector<std::size_t>{2});
}

TEST_CASE("BreadcrumbAutoCollapsesAndElidesWithinNarrowWidth") {
  ResetBreadcrumbFixture();
  fixture_with_icons = true;
  fixture_max_width = 250.0F;

  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{BreadcrumbApp, platform};
  runtime.SetWindowMetrics({.viewport = {640.0F, 200.0F}});
  const std::shared_ptr<const SemanticFrame> frame = runtime.BuildCommit().semantic_frame;

  const SemanticNode* nav = FindSemanticNode(*frame, SemanticRole::Navigation, "Breadcrumb");
  const SemanticNode* more = FindSemanticNode(*frame, SemanticRole::Button, "More items");
  REQUIRE(nav != nullptr);
  REQUIRE(more != nullptr);
  REQUIRE(nav->bounds.width <= 250.0F + 0.5F);

  // Opening the auto-collapsed menu still lists hidden ancestors and emits their original index.
  ClickAt(runtime, CenterOf(more->bounds), 1);
  const std::shared_ptr<const SemanticFrame> menu_frame = runtime.BuildCommit().semantic_frame;
  const SemanticNode* projects_item = FindSemanticNode(*menu_frame, SemanticRole::MenuItem, "Projects");
  REQUIRE(projects_item != nullptr);
  ClickAt(runtime, CenterOf(projects_item->bounds), 2);
  runtime.BuildCommit();
  REQUIRE(selected_indices == std::vector<std::size_t>{1});
}

TEST_CASE("BreadcrumbSupportsCustomSeparatorsIconsAndMaterialTheme") {
  {
    ResetBreadcrumbFixture();
    fixture_icon_only_root = true;
    fixture_separator_text = "/";

    TestPlatform platform{BuiltinTestResources()};
    UiWindow runtime{BreadcrumbApp, platform};
    runtime.SetWindowMetrics({.viewport = {640.0F, 200.0F}});
    const std::shared_ptr<const SemanticFrame> frame = runtime.BuildCommit().semantic_frame;
    const SemanticNode* root = FindSemanticNode(*frame, SemanticRole::Link, "Workspace");
    REQUIRE(root != nullptr);
    ClickAt(runtime, CenterOf(root->bounds), 1);
    REQUIRE(selected_indices == std::vector<std::size_t>{0});
  }
  {
    ResetBreadcrumbFixture();
    fixture_separator_icon = true;

    TestPlatform platform{BuiltinTestResources()};
    UiWindow runtime{BreadcrumbApp, platform};
    runtime.SetWindowMetrics({.viewport = {640.0F, 200.0F}});
    REQUIRE_NOTHROW(runtime.BuildCommit());
  }
  {
    TestPlatform platform{BuiltinTestResources()};
    UiWindow runtime{MaterialBreadcrumbApp, platform};
    runtime.SetWindowMetrics({.viewport = {480.0F, 120.0F}});
    const std::shared_ptr<const SemanticFrame> frame = runtime.BuildCommit().semantic_frame;
    const SemanticNode* nav = FindSemanticNode(*frame, SemanticRole::Navigation, "Document path");
    REQUIRE(nav != nullptr);
    REQUIRE(FindSemanticNode(*frame, SemanticRole::Link, "Home") != nullptr);
    REQUIRE(FindSemanticNode(*frame, SemanticRole::Text, "Current") != nullptr);
  }
}

} // namespace huxerui::test
