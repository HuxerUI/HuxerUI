#include "runtime_test_support.h"

namespace huxerui::test {

namespace {

std::optional<State<std::size_t>> navigation_selection;
std::optional<State<bool>> navigation_pane_expanded;
std::optional<State<bool>> drawer_open;
std::optional<State<bool>> edge_start_open;
std::optional<State<bool>> edge_end_open;
std::optional<State<bool>> disable_edge_drag;
std::optional<ScrollController> edge_scroll_controller;
std::optional<State<bool>> responsive_start_open;
std::optional<State<bool>> responsive_end_open;
std::optional<State<bool>> dynamic_show_start;
std::optional<State<bool>> dynamic_show_end;
std::optional<State<bool>> dynamic_start_open;
std::optional<State<bool>> dynamic_end_open;
std::size_t navigation_change = 0;
int application_back_requests = 0;
int drawer_actions = 0;
int content_actions = 0;
int start_edge_actions = 0;
int end_edge_actions = 0;
int close_handle_actions = 0;
int top_app_bar_actions = 0;

VectorAsset NavigationTestIcon() {
  static const VectorAsset icon = VectorAsset::Create({16.0F, 16.0F}, [](VectorBuilder& builder) {
    builder.FillPath(Path::RoundedRect({2.0F, 2.0F, 12.0F, 12.0F}, CornerRadii{2.0F}), Color::Black());
  });
  return icon;
}

View NavigationBarApp() {
  auto selected = UseState<std::size_t>(0);
  navigation_selection = selected;
  return huxerui::NavigationBar(
             {
                 huxerui::NavigationItem(NavigationTestIcon(), "Home"),
                 huxerui::NavigationItem(NavigationTestIcon(), "Search"),
                 std::move(huxerui::NavigationItem(NavigationTestIcon(), "Disabled")).Enabled(false),
             },
             selected
  )
      .OnChanged([selected](std::size_t index) {
        navigation_change = index;
        selected = index;
      });
}

View ExpandedNavigationPaneApp() {
  return huxerui::NavigationPane({huxerui::NavigationItem("Home")}, 0, true);
}

View CompactNavigationPaneWithoutIconsApp() {
  return huxerui::NavigationPane({huxerui::NavigationItem("Home")}, 0);
}

View DynamicNavigationPaneApp() {
  auto expanded = UseState(false);
  navigation_pane_expanded = expanded;
  return huxerui::NavigationPane({huxerui::NavigationItem(NavigationTestIcon(), "Home")}, 0, expanded.Get());
}

View MaterialNavigationBarApp() {
  return MaterialTheme {huxerui::NavigationBar({huxerui::NavigationItem(NavigationTestIcon(), "Home")}, 0)};
}

View MaterialNavigationPaneApp() {
  return MaterialTheme {
    huxerui::NavigationPane({huxerui::NavigationItem(NavigationTestIcon(), "Home")}, 0, true),
  };
}

View TopAppBarApp() {
  return Column {
    TopAppBar(
        "Library",
        IconButton(NavigationTestIcon(), "Back"),
        {
            IconButton(NavigationTestIcon(), "More actions").OnClick([] { ++top_app_bar_actions; }),
        }
    ),
  }.With(CrossAlign(CrossAxisAlignment::Stretch));
}

View CenteredTopAppBarApp() {
  return Column {
    TopAppBar(
        "Centered",
        std::optional<View>{IconButton(NavigationTestIcon(), "Back")},
        {
            IconButton(NavigationTestIcon(), "Search"),
            IconButton(NavigationTestIcon(), "More actions"),
        }
    ).TitleAlignment(TopAppBarTitleAlignment::Center),
  }.With(CrossAlign(CrossAxisAlignment::Stretch));
}

View NarrowTopAppBarApp() {
  return Column {
    TopAppBar(
        "A very long title",
        std::optional<View>{IconButton(NavigationTestIcon(), "Back")},
        {
            IconButton(NavigationTestIcon(), "First action"),
            IconButton(NavigationTestIcon(), "Second action"),
            IconButton(NavigationTestIcon(), "Third action"),
        }
    ),
  }.With(CrossAlign(CrossAxisAlignment::Stretch));
}

View MaterialTopAppBarApp() {
  return MaterialTheme {
    Column {
      TopAppBar("Material"),
    }.With(CrossAlign(CrossAxisAlignment::Stretch)),
  };
}

View MaterialDrawerApp() {
  return MaterialTheme {
    huxerui::DrawerLayout {
      Text("Material content"),
      huxerui::StartDrawer {
        Text("Material drawer"),
      }.Open(true),
    },
  };
}

View DrawerApp() {
  auto open = UseState(false);
  drawer_open = open;
  return huxerui::DrawerLayout {
    Button("Main content")
        .OnClick([] { ++content_actions; })
        .On<ViewEvents::BackRequested>([] { ++application_back_requests; }),
    huxerui::StartDrawer {
      Column {
        Button("Drawer action").OnClick([] { ++drawer_actions; }),
      }.With(Padding(16.0F))
    }.Open(open).OnOpenChanged([open](bool value) { open = value; }),
  };
}

View EdgeControlsDrawerApp() {
  auto start_open = UseState(false);
  auto end_open = UseState(false);
  auto no_edge_drag = UseState(false);
  auto scroll = UseScrollController();
  edge_start_open = start_open;
  edge_end_open = end_open;
  disable_edge_drag = no_edge_drag;
  edge_scroll_controller = scroll;

  DrawerStyle style = DrawerStyle::Default();
  if (no_edge_drag.Get()) {
    style.edge_drag_width = 0.0F;
  }
  ThemeDefinition definition = HuxerThemeDefinition();
  definition.Set(style);

  return Theme {
    definition,
    huxerui::DrawerLayout {
      ScrollView {
        Column {
          Row {
            Button("Start edge").OnClick([] { ++start_edge_actions; }).With(Frame{.width = 40.0F, .height = 40.0F}),
            Spacer().With(Grow()),
            Button("End edge").OnClick([] { ++end_edge_actions; }).With(Frame{.width = 40.0F, .height = 40.0F}),
          }.With(CrossAlign(CrossAxisAlignment::Center)),
          Spacer().With(Frame{.height = 600.0F}),
        }.With(CrossAlign(CrossAxisAlignment::Stretch)),
      }.Controller(scroll),
      huxerui::StartDrawer {
        Column {
          Row {
            Spacer().With(Grow()),
            Button("Inner close")
                .OnClick([start_open] {
                  ++close_handle_actions;
                  start_open = false;
                })
                .With(Frame{.width = 40.0F, .height = 40.0F}),
          },
        }.With(CrossAlign(CrossAxisAlignment::Stretch)),
      }.Open(start_open).OnOpenChanged([start_open](bool value) { start_open = value; }),
      huxerui::EndDrawer {
        Text("Edge end panel"),
      }.Open(end_open).OnOpenChanged([end_open](bool value) { end_open = value; }),
    },
  };
}

View ResponsiveDrawerApp() {
  auto start_open = UseState(false);
  auto end_open = UseState(false);
  responsive_start_open = start_open;
  responsive_end_open = end_open;
  return huxerui::DrawerLayout {
    Button("Responsive content").OnClick([] {}),
    huxerui::StartDrawer {
      Text("Start panel"),
    }.Open(start_open).OnOpenChanged([start_open](bool value) { start_open = value; }),
    huxerui::EndDrawer {
      Text("End panel"),
    }.Open(end_open).OnOpenChanged([end_open](bool value) { end_open = value; }),
  };
}

View ConstrainedResponsiveDrawerApp() {
  return Stack {
    huxerui::DrawerLayout {
      Button("Responsive content").OnClick([] {}),
      huxerui::StartDrawer {
        Text("Start panel"),
      }.Open(false),
      huxerui::EndDrawer {
        Text("End panel"),
      }.Open(false),
    }.With(Frame{.width = 700.0F}),
  };
}

View DynamicEmptyDrawerApp() {
  auto show_start = UseState(false);
  auto show_end = UseState(true);
  auto start_open = UseState(true);
  auto end_open = UseState(false);
  dynamic_show_start = show_start;
  dynamic_show_end = show_end;
  dynamic_start_open = start_open;
  dynamic_end_open = end_open;
  return huxerui::DrawerLayout {
    Button("Dynamic content").OnClick([] { ++content_actions; }),
    huxerui::StartDrawer(show_start.Get() ? View{Text("Dynamic start")} : View{})
        .Open(start_open)
        .OnOpenChanged([start_open](bool value) { start_open = value; }),
    huxerui::EndDrawer(show_end.Get() ? View{Text("Dynamic end")} : View{})
        .Open(end_open)
        .OnOpenChanged([end_open](bool value) { end_open = value; }),
  };
}

bool ContainsMountedText(const detail::MountedNode& node, std::string_view text) {
  if (node.text.PlainText() == text) {
    return true;
  }
  return std::ranges::any_of(node.children, [text](const auto& child) { return ContainsMountedText(*child, text); });
}

const detail::MountedNode* FindClickableContaining(const detail::MountedNode& node, std::string_view text) {
  for (const auto& child : node.children) {
    if (const detail::MountedNode* found = FindClickableContaining(*child, text)) {
      return found;
    }
  }
  if (detail::HasEventBinding<ViewEvents::Click>(node.event_bindings) && ContainsMountedText(node, text)) {
    return &node;
  }
  return nullptr;
}

const detail::MountedNode* FindDrawerLayout(const detail::MountedNode& node) {
  if (node.ChildCount() == 3 &&
      ContainsMountedText(static_cast<const detail::MountedNode&>(node.ChildAt(0)), "Responsive content") &&
      ContainsMountedText(static_cast<const detail::MountedNode&>(node.ChildAt(1)), "Start panel") &&
      ContainsMountedText(static_cast<const detail::MountedNode&>(node.ChildAt(2)), "End panel")) {
    return &node;
  }
  for (const auto& child : node.children) {
    if (const detail::MountedNode* found = FindDrawerLayout(*child)) {
      return found;
    }
  }
  return nullptr;
}

const detail::MountedNode* FindTopAppBar(const detail::MountedNode& node, std::string_view title) {
  if (node.ChildCount() == 3 &&
      ContainsMountedText(static_cast<const detail::MountedNode&>(node.ChildAt(1)), title)) {
    return &node;
  }
  for (const auto& child : node.children) {
    if (const detail::MountedNode* found = FindTopAppBar(*child, title)) {
      return found;
    }
  }
  return nullptr;
}

const detail::MountedNode* FindFocusableContaining(const detail::MountedNode& node, std::string_view text) {
  if (node.IsFocusable() && ContainsMountedText(node, text)) {
    return &node;
  }
  for (const auto& child : node.children) {
    if (const detail::MountedNode* found = FindFocusableContaining(*child, text)) {
      return found;
    }
  }
  return nullptr;
}

const detail::MountedNode* FindBackground(const detail::MountedNode& node, Color color) {
  if (node.properties.background == color) {
    return &node;
  }
  for (const auto& child : node.children) {
    if (const detail::MountedNode* found = FindBackground(*child, color)) {
      return found;
    }
  }
  return nullptr;
}

const detail::MountedNode*
FindBackgroundContaining(const detail::MountedNode& node, const VisualFill& color, std::string_view text) {
  if (node.properties.background == color && ContainsMountedText(node, text)) {
    return &node;
  }
  for (const auto& child : node.children) {
    if (const detail::MountedNode* found = FindBackgroundContaining(*child, color, text)) {
      return found;
    }
  }
  return nullptr;
}

void CollectBackgrounds(const detail::MountedNode& node, Color color, std::vector<const detail::MountedNode*>& nodes) {
  if (node.properties.background == color) {
    nodes.push_back(&node);
  }
  for (const auto& child : node.children) {
    CollectBackgrounds(*child, color, nodes);
  }
}

void ResetNavigationUiState() {
  navigation_selection.reset();
  navigation_pane_expanded.reset();
  drawer_open.reset();
  edge_start_open.reset();
  edge_end_open.reset();
  disable_edge_drag.reset();
  edge_scroll_controller.reset();
  responsive_start_open.reset();
  responsive_end_open.reset();
  dynamic_show_start.reset();
  dynamic_show_end.reset();
  dynamic_start_open.reset();
  dynamic_end_open.reset();
  navigation_change = 0;
  application_back_requests = 0;
  drawer_actions = 0;
  content_actions = 0;
  start_edge_actions = 0;
  end_edge_actions = 0;
  close_handle_actions = 0;
  top_app_bar_actions = 0;
}

} // namespace

TEST_CASE("TopAppBarMeasuresSlotsAndPreservesActionBehavior") {
  ResetNavigationUiState();
  TestPlatform platform;
  UiWindow runtime(TopAppBarApp, platform);
  runtime.SetWindowMetrics({.viewport = {320.0F, 100.0F}});
  REQUIRE(ContainsText(runtime.BuildFrame(), "Library"));

  const detail::MountedNode* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  const detail::MountedNode* bar = FindTopAppBar(*root, "Library");
  REQUIRE(bar != nullptr);
  REQUIRE((bar->LayoutSize() == Size{320.0F, 62.0F}));
  const auto& leading = static_cast<const detail::MountedNode&>(bar->ChildAt(0));
  const auto& title = static_cast<const detail::MountedNode&>(bar->ChildAt(1));
  const auto& actions = static_cast<const detail::MountedNode&>(bar->ChildAt(2));
  REQUIRE(leading.LayoutOffset().x == 14.0F);
  REQUIRE(title.LayoutOffset().x == 60.0F);
  REQUIRE(actions.LayoutOffset().x == 268.0F);

  const detail::MountedNode* action = FindClickableContaining(*bar, "More actions");
  REQUIRE(action != nullptr);
  InvokeClick(*action);
  REQUIRE(top_app_bar_actions == 1);
}

TEST_CASE("TopAppBarCentersItsTitleWithinAvailableSlots") {
  TestPlatform platform;
  UiWindow runtime(CenteredTopAppBarApp, platform);
  runtime.SetWindowMetrics({.viewport = {360.0F, 100.0F}});
  runtime.BuildFrame();

  const detail::MountedNode* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  const detail::MountedNode* bar = FindTopAppBar(*root, "Centered");
  REQUIRE(bar != nullptr);
  const auto& title = static_cast<const detail::MountedNode&>(bar->ChildAt(1));
  REQUIRE(title.LayoutOffset().x + title.LayoutSize().width * 0.5F == Catch::Approx(180.0F));
}

TEST_CASE("TopAppBarConstrainsExcessActionsWithoutOverlappingLeadingContent") {
  TestPlatform platform;
  UiWindow runtime(NarrowTopAppBarApp, platform);
  runtime.SetWindowMetrics({.viewport = {140.0F, 100.0F}});
  runtime.BuildFrame();

  const detail::MountedNode* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  const detail::MountedNode* bar = FindTopAppBar(*root, "A very long title");
  REQUIRE(bar != nullptr);
  const auto& leading = static_cast<const detail::MountedNode&>(bar->ChildAt(0));
  const auto& title = static_cast<const detail::MountedNode&>(bar->ChildAt(1));
  const auto& actions = static_cast<const detail::MountedNode&>(bar->ChildAt(2));
  REQUIRE(actions.LayoutOffset().x >= leading.LayoutOffset().x + leading.LayoutSize().width);
  REQUIRE(actions.LayoutOffset().x + actions.LayoutSize().width <= bar->LayoutSize().width);
  REQUIRE(title.LayoutSize().width == 0.0F);
  REQUIRE(title.properties.text_layout_options.wrap == TextWrap::NoWrap);
  REQUIRE(actions.properties.clip_children);
}

TEST_CASE("TopAppBarPublishesOneHeadingAndPreservesActionSemantics") {
  TestPlatform platform;
  UiWindow runtime(TopAppBarApp, platform);
  runtime.SetWindowMetrics({.viewport = {320.0F, 100.0F}});
  const FrameCommit& commit = runtime.BuildCommit();
  REQUIRE(commit.semantic_frame);
  const SemanticNode* heading = FindSemanticNode(*commit.semantic_frame, "Library");
  REQUIRE(heading != nullptr);
  REQUIRE(heading->role == SemanticRole::Heading);
  REQUIRE(heading->heading_level == 1);
  REQUIRE(heading->children.empty());
  const SemanticNode* leading = FindSemanticNode(*commit.semantic_frame, "Back");
  const SemanticNode* action = FindSemanticNode(*commit.semantic_frame, "More actions");
  REQUIRE(leading != nullptr);
  REQUIRE(action != nullptr);
  REQUIRE((!leading->parent.has_value() || *leading->parent != heading->id));
  REQUIRE((!action->parent.has_value() || *action->parent != heading->id));
  REQUIRE(
      std::ranges::count_if(commit.semantic_frame->nodes, [](const SemanticNode& node) {
        return node.label == "Library";
      }) == 1
  );
}

TEST_CASE("NavigationSelectionControlsEmitTypedChanges") {
  ResetNavigationUiState();
  TestPlatform platform;
  UiWindow runtime(NavigationBarApp, platform);
  runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();
  REQUIRE(ContainsText(scene, "Home"));
  REQUIRE(ContainsText(scene, "Search"));
  REQUIRE(navigation_selection.has_value());

  const detail::MountedNode* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  const detail::MountedNode* search = FindClickableContaining(*root, "Search");
  REQUIRE(search != nullptr);
  InvokeClick(*search);
  REQUIRE(navigation_change == 1);
  REQUIRE(navigation_selection->Get() == 1);
}

TEST_CASE("NavigationBar label modes preserve item geometry, semantics and input") {
  ResetNavigationUiState();
  static bool material;
  material = GENERATE(false, true);
  CAPTURE(material);
  static State<NavigationBarLabelMode> mode;
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    mode = UseState(NavigationBarLabelMode::SelectedOnly);
    auto theme = material ? MaterialThemeDefinition() : HuxerThemeDefinition();
    auto style = ThemeDefinitionValue<NavigationBarStyle>(theme);
    style.label_mode = mode;
    theme.Set(style);
    return Theme {theme, NavigationBarApp()};
  }, platform};
  runtime.SetWindowMetrics({.viewport = {360.0F, 120.0F}});
  const auto& initial = runtime.BuildFrame();
  CHECK(ContainsText(initial, "Home"));
  CHECK_FALSE(ContainsText(initial, "Search"));
  CHECK_FALSE(ContainsText(initial, "Disabled"));
  REQUIRE(navigation_selection);
  *navigation_selection = 1;
  const auto& changed = runtime.BuildFrame();
  CHECK_FALSE(ContainsText(changed, "Home"));
  CHECK(ContainsText(changed, "Search"));
  const auto before = runtime.LastCommit().semantic_frame;
  REQUIRE(before);
  const auto* previous = FindSemanticNode(*before, "Home");
  REQUIRE(previous);

  mode = NavigationBarLabelMode::None;
  const auto& icons = runtime.BuildFrame();
  CHECK_FALSE(ContainsText(icons, "Home"));
  CHECK_FALSE(ContainsText(icons, "Search"));
  CHECK_FALSE(ContainsText(icons, "Disabled"));
  const auto frame = runtime.LastCommit().semantic_frame;
  REQUIRE(frame);
  const auto* home = FindSemanticNode(*frame, SemanticRole::Button, "Home");
  const auto* search = FindSemanticNode(*frame, SemanticRole::Button, "Search");
  const auto* disabled = FindSemanticNode(*frame, SemanticRole::Button, "Disabled");
  REQUIRE(home);
  REQUIRE(search);
  REQUIRE(disabled);
  CHECK(home->id == previous->id);
  CHECK(home->bounds == previous->bounds);
  CHECK(home->selected == false);
  CHECK(search->selected == true);
  CHECK_FALSE(disabled->enabled);
  const auto* icon = FindMountedKind(*runtime.RootNode(), detail::NodeKind::Image);
  REQUIRE(icon);
  const auto center = [](Rect rect) { return Point{rect.x + rect.width * 0.5F, rect.y + rect.height * 0.5F}; };
  CHECK(center(icon->PresentationBounds()) == center(home->bounds));
  ClickAt(runtime, center(home->bounds));
  REQUIRE(navigation_selection->Get() == 0);
  runtime.BuildFrame();
  REQUIRE(runtime.HandleKeyEvent({KeyEventType::Down, Key::ArrowLeft}));
  CHECK(navigation_selection->Get() == 1);

  mode = NavigationBarLabelMode::All;
  const auto& all = runtime.BuildFrame();
  CHECK(ContainsText(all, "Home"));
  CHECK(ContainsText(all, "Search"));
  CHECK(ContainsText(all, "Disabled"));
}

TEST_CASE("Programmatic navigation selection respects reduced motion", "[reduced-motion]") {
  const bool pane = GENERATE(false, true);
  CAPTURE(pane);
  ResetNavigationUiState();
  TestPlatform platform;
  static State<bool> reduced;
  static constexpr auto themed = [](View content) {
    reduced = UseState(false);
    auto spec = HuxerLightThemeSpec();
    spec.motion.reduced_motion = reduced;
    return HuxerTheme {spec, std::move(content)};
  };
  const RootFactory bar_app = []() -> View { return themed(NavigationBarApp()); };
  const RootFactory pane_app = []() -> View {
    auto selected = UseState<std::size_t>(0);
    navigation_selection = selected;
    return themed(NavigationPane({NavigationItem("Home"), NavigationItem("Search")}, selected, true));
  };
  UiWindow runtime(pane ? pane_app : bar_app, platform);
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  const Color color = pane ? NavigationPaneStyle::Default().indicator : NavigationBarStyle::Default().indicator;
  const auto start = FindPresentedRectWithColor(runtime.BuildFrame(), color);
  REQUIRE(start.has_value());
  REQUIRE(navigation_selection.has_value());
  *navigation_selection = 1;
  REQUIRE(runtime.BuildCommit().next_frame_deadline == platform.current_time);
  platform.AdvanceTime(0.016);
  REQUIRE(runtime.BuildCommit().next_frame_deadline == platform.current_time);
  platform.AdvanceTime(0.080);
  const auto moved = FindPresentedRectWithColor(runtime.BuildFrame(), color);
  REQUIRE(moved.has_value());
  REQUIRE((pane ? moved->y > start->y : moved->x > start->x));
  platform.AdvanceTime(2.0);
  const auto end = FindPresentedRectWithColor(runtime.BuildFrame(), color);
  REQUIRE(end);
  REQUIRE_FALSE(runtime.LastCommit().next_frame_deadline);

  reduced = true;
  *navigation_selection = 0;
  CHECK(FindPresentedRectWithColor(runtime.BuildFrame(), color) == start);

  // Changing the theme also invalidates its readers. Check scheduling with only the selection changing.
  *navigation_selection = 1;
  CHECK(FindPresentedRectWithColor(runtime.BuildFrame(), color) == end);
  CHECK_FALSE(runtime.LastCommit().next_frame_deadline);
}

TEST_CASE("NavigationBarKeyboardSelectionSkipsDisabledItems") {
  ResetNavigationUiState();
  TestPlatform platform;
  UiWindow runtime(NavigationBarApp, platform);
  runtime.SetWindowMetrics({.viewport = {320.0F, 120.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();
  const std::optional<Rect> home = FindPresentedTextRect(scene, "Home");
  REQUIRE(home.has_value());
  ClickAt(runtime, {home->x + home->width * 0.5F, home->y + home->height * 0.5F});

  runtime.HandleKeyEvent({KeyEventType::Down, Key::ArrowLeft});
  REQUIRE(navigation_selection->Get() == 1);
}

TEST_CASE("NavigationPaneExpandedConfigurationUpdatesItsComposedContent") {
  TestPlatform platform;
  UiWindow expanded_runtime(ExpandedNavigationPaneApp, platform);
  expanded_runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  REQUIRE(ContainsText(expanded_runtime.BuildFrame(), "Home"));
  const detail::MountedNode* expanded_root = expanded_runtime.RootNode();
  REQUIRE(expanded_root != nullptr);
  const detail::MountedNode* expanded_item = FindClickableContaining(*expanded_root, "Home");
  REQUIRE(expanded_item != nullptr);
  REQUIRE(expanded_item->LayoutSize().width == Catch::Approx(296.0F));

  TestPlatform compact_platform;
  UiWindow compact_runtime(CompactNavigationPaneWithoutIconsApp, compact_platform);
  compact_runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  REQUIRE_THROWS_AS(compact_runtime.BuildFrame(), std::invalid_argument);
}

TEST_CASE("NavigationPaneExpandedConfigurationUpdatesAfterRecomposition") {
  ResetNavigationUiState();
  TestPlatform platform;
  UiWindow runtime(DynamicNavigationPaneApp, platform);
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  REQUIRE_FALSE(ContainsText(runtime.BuildFrame(), "Home"));
  REQUIRE(navigation_pane_expanded.has_value());

  *navigation_pane_expanded = true;
  REQUIRE(ContainsText(runtime.BuildFrame(), "Home"));
}

TEST_CASE("DrawerBackClosesTheTopDrawerBeforeApplicationContent") {
  ResetNavigationUiState();
  TestPlatform platform;
  UiWindow runtime(DrawerApp, platform);
  runtime.SetWindowMetrics({.viewport = {480.0F, 320.0F}});
  const FlattenedScene& initial = runtime.BuildFrame();
  REQUIRE(drawer_open.has_value());
  const detail::MountedNode* closed_root = runtime.RootNode();
  REQUIRE(closed_root != nullptr);
  const detail::MountedNode* closed_scrim = FindBackground(*closed_root, DrawerStyle::Default().scrim);
  REQUIRE(closed_scrim != nullptr);
  REQUIRE(closed_scrim->render_node.opacity == 0.0F);
  const std::optional<Rect> main = FindPresentedTextRect(initial, "Main content");
  REQUIRE(main.has_value());
  ClickAt(runtime, {main->x + main->width * 0.5F, main->y + main->height * 0.5F});
  REQUIRE(content_actions == 1);

  *drawer_open = true;
  runtime.BuildFrame();
  platform.AdvanceTime(0.5);
  runtime.BuildFrame();
  const detail::MountedNode* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  const detail::MountedNode* drawer_focus = FindFocusableContaining(*root, "Drawer action");
  REQUIRE(drawer_focus != nullptr);
  REQUIRE(drawer_focus->interaction.focused);
  const std::optional<Rect> action = FindPresentedTextRect(runtime.BuildFrame(), "Drawer action");
  REQUIRE(action.has_value());
  ClickAt(runtime, {action->x + action->width * 0.5F, action->y + action->height * 0.5F});
  REQUIRE(drawer_actions == 1);

  REQUIRE(runtime.HandleBack());
  REQUIRE_FALSE(drawer_open->Get());
  REQUIRE(application_back_requests == 0);
  runtime.BuildFrame();
  REQUIRE(runtime.HandleBack());
  REQUIRE(application_back_requests == 0);
  root = runtime.RootNode();
  REQUIRE(root != nullptr);
  const detail::MountedNode* main_focus = FindFocusableContaining(*root, "Main content");
  REQUIRE(main_focus != nullptr);
  REQUIRE_FALSE(main_focus->interaction.focused);
  runtime.HandleKeyEvent({KeyEventType::Down, Key::Enter});
  REQUIRE(content_actions == 1);

  platform.AdvanceTime(0.05);
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root != nullptr);
  main_focus = FindFocusableContaining(*root, "Main content");
  REQUIRE(main_focus != nullptr);
  REQUIRE_FALSE(main_focus->interaction.focused);
  runtime.HandleKeyEvent({KeyEventType::Down, Key::Enter});
  REQUIRE(content_actions == 1);

  platform.AdvanceTime(0.5);
  runtime.BuildFrame();
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root != nullptr);
  main_focus = FindFocusableContaining(*root, "Main content");
  REQUIRE(main_focus != nullptr);
  REQUIRE(main_focus->interaction.focused);
  REQUIRE(runtime.HandleBack());
  REQUIRE(application_back_requests == 1);
}

TEST_CASE("DrawerEdgeDragRequestsControlledOpening") {
  ResetNavigationUiState();
  TestPlatform platform;
  UiWindow runtime(DrawerApp, platform);
  runtime.SetWindowMetrics({.viewport = {480.0F, 320.0F}});
  runtime.BuildFrame();
  REQUIRE(drawer_open.has_value());

  runtime.HandlePointerEvent({PointerEventType::Down, 42, {1.0F, 160.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 42, {240.0F, 160.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 42, {240.0F, 160.0F}, PointerDeviceKind::Touch});
  REQUIRE(drawer_open->Get());
}

TEST_CASE("DrawerEdgeGesturePreservesEdgeControlsAndArbitratesHorizontalDrags") {
  ResetNavigationUiState();
  TestPlatform platform;
  UiWindow runtime(EdgeControlsDrawerApp, platform);
  runtime.SetWindowMetrics({.viewport = {480.0F, 320.0F}});
  runtime.BuildFrame();
  REQUIRE(edge_start_open.has_value());
  REQUIRE(edge_end_open.has_value());
  REQUIRE(disable_edge_drag.has_value());
  REQUIRE(edge_scroll_controller.has_value());

  runtime.HandlePointerEvent({PointerEventType::Move, 1, {8.0F, 16.0F}, PointerDeviceKind::Mouse});
  runtime.BuildFrame();
  const detail::MountedNode* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  const detail::MountedNode* start_button = FindClickableContaining(*root, "Start edge");
  REQUIRE(start_button != nullptr);
  REQUIRE(start_button->interaction.hovered);

  ClickAt(runtime, {8.0F, 16.0F});
  REQUIRE(start_edge_actions == 1);
  REQUIRE_FALSE(edge_start_open->Get());

  ClickAt(runtime, {472.0F, 16.0F});
  REQUIRE(end_edge_actions == 1);
  REQUIRE_FALSE(edge_end_open->Get());

  runtime.HandlePointerEvent({PointerEventType::Down, 2, {8.0F, 160.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 2, {9.0F, 80.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 2, {9.0F, 80.0F}, PointerDeviceKind::Touch});
  runtime.BuildFrame();
  REQUIRE(edge_scroll_controller->Offset() > 0.0F);
  REQUIRE_FALSE(edge_start_open->Get());

  runtime.HandlePointerEvent({PointerEventType::Down, 3, {8.0F, 16.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 3, {220.0F, 18.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 3, {220.0F, 18.0F}, PointerDeviceKind::Touch});
  REQUIRE(start_edge_actions == 1);
  REQUIRE(edge_start_open->Get());

  runtime.BuildFrame();
  platform.AdvanceTime(0.5);
  runtime.BuildFrame();
  ClickAt(runtime, {310.0F, 16.0F});
  REQUIRE(close_handle_actions == 1);
  REQUIRE_FALSE(edge_start_open->Get());

  *edge_start_open = true;
  runtime.BuildFrame();
  platform.AdvanceTime(0.5);
  runtime.BuildFrame();
  runtime.HandlePointerEvent({PointerEventType::Down, 4, {312.0F, 16.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 4, {60.0F, 16.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 4, {60.0F, 16.0F}, PointerDeviceKind::Touch});
  REQUIRE(close_handle_actions == 1);
  REQUIRE_FALSE(edge_start_open->Get());
  runtime.BuildFrame();
  platform.AdvanceTime(0.5);
  runtime.BuildFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 5, {472.0F, 16.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 5, {240.0F, 16.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 5, {240.0F, 16.0F}, PointerDeviceKind::Touch});
  REQUIRE(end_edge_actions == 1);
  REQUIRE(edge_end_open->Get());
  *edge_end_open = false;
  runtime.BuildFrame();
  platform.AdvanceTime(0.5);
  runtime.BuildFrame();

  *disable_edge_drag = true;
  runtime.BuildFrame();
  runtime.HandlePointerEvent({PointerEventType::Down, 6, {2.0F, 160.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 6, {240.0F, 160.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 6, {240.0F, 160.0F}, PointerDeviceKind::Touch});
  REQUIRE_FALSE(edge_start_open->Get());
}

TEST_CASE("DrawerLayoutAdaptsModalAndInlinePlacementByViewportClass") {
  ResetNavigationUiState();
  TestPlatform platform;
  UiWindow runtime(ResponsiveDrawerApp, platform);
  runtime.SetWindowMetrics({.viewport = {720.0F, 480.0F}});
  runtime.BuildFrame();

  const detail::MountedNode* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  const detail::MountedNode* layout = FindDrawerLayout(*root);
  const auto* start = FindBackgroundContaining(*root, *DrawerStyle::Default().surface.background, "Start panel");
  const auto* end = FindBackgroundContaining(*root, *DrawerStyle::Default().surface.background, "End panel");
  REQUIRE(layout != nullptr);
  REQUIRE(start != nullptr);
  REQUIRE(end != nullptr);
  const detail::MountedNode* content = &static_cast<const detail::MountedNode&>(layout->ChildAt(0));
  REQUIRE(start->LayoutOffset().x == 0.0F);
  REQUIRE(start->LayoutSize().width == 320.0F);
  REQUIRE(content->LayoutOffset().x == 320.0F);
  REQUIRE(content->LayoutSize().width == 400.0F);
  REQUIRE(end->LayoutSize().width == 320.0F);
  REQUIRE(start->interaction.enabled);
  REQUIRE_FALSE(end->interaction.enabled);
  REQUIRE(start->properties.corner_radii == CornerRadii{});
  REQUIRE_FALSE(start->properties.shadow.has_value());
  const std::uint64_t start_identity = start->identity;
  const std::uint64_t end_identity = end->identity;

  std::vector<const detail::MountedNode*> medium_scrims;
  CollectBackgrounds(*root, DrawerStyle::Default().scrim, medium_scrims);
  REQUIRE(medium_scrims.size() == 2);
  REQUIRE(medium_scrims[0]->render_node.opacity == 0.0F);
  REQUIRE(medium_scrims[1]->render_node.opacity == 0.0F);

  REQUIRE(responsive_end_open.has_value());
  *responsive_end_open = true;
  runtime.BuildFrame();
  platform.AdvanceTime(0.5);
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root != nullptr);
  end = FindBackgroundContaining(*root, *DrawerStyle::Default().surface.background, "End panel");
  REQUIRE(end != nullptr);
  REQUIRE(end->interaction.enabled);
  REQUIRE(end->PresentationBounds().x == 400.0F);
  REQUIRE(end->properties.shadow.has_value());
  REQUIRE(end->properties.corner_radii != CornerRadii{});

  runtime.SetWindowMetrics({.viewport = {840.0F, 480.0F}});
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root != nullptr);
  layout = FindDrawerLayout(*root);
  start = FindBackgroundContaining(*root, *DrawerStyle::Default().surface.background, "Start panel");
  end = FindBackgroundContaining(*root, *DrawerStyle::Default().surface.background, "End panel");
  REQUIRE(layout != nullptr);
  REQUIRE(start != nullptr);
  REQUIRE(end != nullptr);
  content = &static_cast<const detail::MountedNode&>(layout->ChildAt(0));
  REQUIRE(start->identity == start_identity);
  REQUIRE(end->identity == end_identity);
  REQUIRE(start->LayoutSize().width == 240.0F);
  REQUIRE(content->LayoutOffset().x == 240.0F);
  REQUIRE(content->LayoutSize().width == 360.0F);
  REQUIRE(end->PresentationBounds().x == 600.0F);
  REQUIRE(end->LayoutSize().width == 240.0F);
  REQUIRE(start->interaction.enabled);
  REQUIRE(end->interaction.enabled);
  REQUIRE(start->properties.corner_radii == CornerRadii{});
  REQUIRE(end->properties.corner_radii == CornerRadii{});
  REQUIRE_FALSE(start->properties.shadow.has_value());
  REQUIRE_FALSE(end->properties.shadow.has_value());

  std::vector<const detail::MountedNode*> expanded_scrims;
  CollectBackgrounds(*root, DrawerStyle::Default().scrim, expanded_scrims);
  REQUIRE(expanded_scrims.size() == 2);
  REQUIRE(expanded_scrims[0]->render_node.opacity == 0.0F);
  REQUIRE(expanded_scrims[1]->render_node.opacity == 0.0F);
}

TEST_CASE("DrawerLayoutAutomaticallyRevealsPersistentDrawersAfterExpansion") {
  ResetNavigationUiState();
  TestPlatform platform;
  UiWindow runtime(ResponsiveDrawerApp, platform);
  runtime.SetWindowMetrics({.viewport = {480.0F, 480.0F}});
  runtime.BuildFrame();

  const detail::MountedNode* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  const auto* start = FindBackgroundContaining(*root, *DrawerStyle::Default().surface.background, "Start panel");
  const auto* end = FindBackgroundContaining(*root, *DrawerStyle::Default().surface.background, "End panel");
  REQUIRE(start != nullptr);
  REQUIRE(end != nullptr);
  REQUIRE_FALSE(start->interaction.enabled);
  REQUIRE_FALSE(end->interaction.enabled);
  const std::uint64_t start_identity = start->identity;
  const std::uint64_t end_identity = end->identity;

  runtime.SetWindowMetrics({.viewport = {840.0F, 480.0F}});
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root != nullptr);
  start = FindBackgroundContaining(*root, *DrawerStyle::Default().surface.background, "Start panel");
  end = FindBackgroundContaining(*root, *DrawerStyle::Default().surface.background, "End panel");
  REQUIRE(start != nullptr);
  REQUIRE(end != nullptr);
  REQUIRE(start->identity == start_identity);
  REQUIRE(end->identity == end_identity);
  REQUIRE(start->interaction.enabled);
  REQUIRE(end->interaction.enabled);
  REQUIRE(start->properties.corner_radii == CornerRadii{});
  REQUIRE(end->properties.corner_radii == CornerRadii{});
  REQUIRE_FALSE(start->properties.shadow.has_value());
  REQUIRE_FALSE(end->properties.shadow.has_value());
  REQUIRE(responsive_start_open.has_value());
  REQUIRE(responsive_end_open.has_value());
  REQUIRE_FALSE(responsive_start_open->Get());
  REQUIRE_FALSE(responsive_end_open->Get());
}

TEST_CASE("InlineDrawersRemainVisibleWithoutChangingControlledModalState") {
  ResetNavigationUiState();
  TestPlatform platform;
  UiWindow runtime(ResponsiveDrawerApp, platform);
  runtime.SetWindowMetrics({.viewport = {840.0F, 480.0F}});
  runtime.BuildFrame();
  REQUIRE(responsive_start_open.has_value());
  REQUIRE(responsive_end_open.has_value());
  REQUIRE_FALSE(responsive_start_open->Get());
  REQUIRE_FALSE(responsive_end_open->Get());

  const detail::MountedNode* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  const auto* start = FindBackgroundContaining(*root, *DrawerStyle::Default().surface.background, "Start panel");
  const auto* end = FindBackgroundContaining(*root, *DrawerStyle::Default().surface.background, "End panel");
  REQUIRE(start != nullptr);
  REQUIRE(end != nullptr);
  REQUIRE(start->interaction.enabled);
  REQUIRE(end->interaction.enabled);
  REQUIRE_FALSE(runtime.HandleBack());
  REQUIRE_FALSE(responsive_start_open->Get());
  REQUIRE_FALSE(responsive_end_open->Get());
}

TEST_CASE("ResponsiveDrawerStateSurvivesACompactResize") {
  ResetNavigationUiState();
  TestPlatform platform;
  UiWindow runtime(ResponsiveDrawerApp, platform);
  runtime.SetWindowMetrics({.viewport = {840.0F, 480.0F}});
  runtime.BuildFrame();
  REQUIRE(responsive_start_open.has_value());
  REQUIRE(responsive_end_open.has_value());
  *responsive_start_open = true;
  *responsive_end_open = true;

  runtime.SetWindowMetrics({.viewport = {480.0F, 480.0F}});
  runtime.BuildFrame();
  REQUIRE(responsive_start_open->Get());
  REQUIRE(responsive_end_open->Get());

  const detail::MountedNode* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  std::vector<const detail::MountedNode*> scrims;
  CollectBackgrounds(*root, DrawerStyle::Default().scrim, scrims);
  REQUIRE(scrims.size() == 2);
  REQUIRE(scrims[0]->render_node.opacity == 1.0F);
  REQUIRE(scrims[1]->render_node.opacity == 1.0F);

  REQUIRE(runtime.HandleBack());
  REQUIRE(responsive_start_open->Get());
  REQUIRE_FALSE(responsive_end_open->Get());
}

TEST_CASE("DrawerLayoutFallsBackFromTheEndWhenLocalWidthIsConstrained") {
  ResetNavigationUiState();
  TestPlatform platform;
  UiWindow runtime(ConstrainedResponsiveDrawerApp, platform);
  runtime.SetWindowMetrics({.viewport = {840.0F, 480.0F}});
  runtime.BuildFrame();

  const detail::MountedNode* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  const detail::MountedNode* layout = FindDrawerLayout(*root);
  REQUIRE(layout != nullptr);
  const auto& content = static_cast<const detail::MountedNode&>(layout->ChildAt(0));
  REQUIRE(layout->LayoutSize().width == 700.0F);
  REQUIRE(content.LayoutOffset().x == 320.0F);
  REQUIRE(content.LayoutSize().width == 380.0F);

  const auto* start = FindBackgroundContaining(*root, *DrawerStyle::Default().surface.background, "Start panel");
  const auto* end = FindBackgroundContaining(*root, *DrawerStyle::Default().surface.background, "End panel");
  REQUIRE(start != nullptr);
  REQUIRE(end != nullptr);
  REQUIRE(start->interaction.enabled);
  REQUIRE_FALSE(end->interaction.enabled);
  REQUIRE(start->properties.corner_radii == CornerRadii{});
  REQUIRE_FALSE(start->properties.shadow.has_value());

  std::vector<const detail::MountedNode*> scrims;
  CollectBackgrounds(*root, DrawerStyle::Default().scrim, scrims);
  REQUIRE(scrims.size() == 2);
  REQUIRE(scrims[0]->render_node.opacity == 0.0F);
  REQUIRE(scrims[1]->render_node.opacity == 0.0F);
}

TEST_CASE("DrawerLayoutOmitsEmptyDrawersAndPreservesRemainingDrawerIdentity") {
  ResetNavigationUiState();
  TestPlatform platform;
  UiWindow runtime(DynamicEmptyDrawerApp, platform);
  runtime.SetWindowMetrics({.viewport = {840.0F, 480.0F}});
  runtime.BuildFrame();
  REQUIRE(dynamic_show_start.has_value());
  REQUIRE(dynamic_show_end.has_value());
  REQUIRE(dynamic_start_open.has_value());
  REQUIRE(dynamic_end_open.has_value());

  const detail::MountedNode* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE_FALSE(ContainsMountedText(*root, "Dynamic start"));
  const auto* end = FindBackgroundContaining(*root, *DrawerStyle::Default().surface.background, "Dynamic end");
  REQUIRE(end != nullptr);
  const std::uint64_t end_identity = end->identity;

  std::vector<const detail::MountedNode*> scrims;
  CollectBackgrounds(*root, DrawerStyle::Default().scrim, scrims);
  REQUIRE(scrims.size() == 1);

  const detail::MountedNode* content = FindClickableContaining(*root, "Dynamic content");
  REQUIRE(content != nullptr);
  REQUIRE(content->PresentationBounds().x == 0.0F);
  REQUIRE(content->LayoutSize().width == 520.0F);

  runtime.SetWindowMetrics({.viewport = {480.0F, 320.0F}});
  runtime.BuildFrame();
  REQUIRE_FALSE(runtime.HandleBack());
  runtime.HandlePointerEvent({PointerEventType::Down, 11, {2.0F, 160.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 11, {240.0F, 160.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Up, 11, {240.0F, 160.0F}, PointerDeviceKind::Touch});
  REQUIRE(content_actions == 1);
  ClickAt(runtime, {12.0F, 24.0F});
  REQUIRE(content_actions == 2);

  *dynamic_end_open = true;
  runtime.BuildFrame();
  platform.AdvanceTime(0.5);
  runtime.BuildFrame();

  *dynamic_show_start = true;
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(ContainsMountedText(*root, "Dynamic start"));
  end = FindBackgroundContaining(*root, *DrawerStyle::Default().surface.background, "Dynamic end");
  REQUIRE(end != nullptr);
  REQUIRE(end->identity == end_identity);
  REQUIRE(dynamic_end_open->Get());

  *dynamic_show_start = false;
  *dynamic_show_end = false;
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE_FALSE(ContainsMountedText(*root, "Dynamic start"));
  REQUIRE_FALSE(ContainsMountedText(*root, "Dynamic end"));
  scrims.clear();
  CollectBackgrounds(*root, DrawerStyle::Default().scrim, scrims);
  REQUIRE(scrims.empty());
}

TEST_CASE("NavigationUiValidatesRequiredConfiguration") {
  REQUIRE_THROWS_AS(TopAppBar(" \t"), std::invalid_argument);
  REQUIRE_THROWS_AS(TopAppBar("Title", std::optional<View>{View{}}), std::invalid_argument);
  REQUIRE_THROWS_AS(TopAppBar("Title", std::nullopt, std::vector<View>{View{}}), std::invalid_argument);
  REQUIRE_THROWS_AS(huxerui::NavigationBar(std::vector<huxerui::NavigationItem>{}, 0), std::invalid_argument);
  REQUIRE_THROWS_AS(huxerui::NavigationBar({huxerui::NavigationItem("Home")}, 1), std::invalid_argument);
  REQUIRE_THROWS_AS(huxerui::NavigationBar({huxerui::NavigationItem("Home")}, 0), std::invalid_argument);
  REQUIRE_THROWS_AS(NavigationBar({NavigationItem(NavigationTestIcon(), "  ")}, 0), std::invalid_argument);
  REQUIRE_THROWS_AS(huxerui::DrawerLayout(View{}), std::invalid_argument);
  REQUIRE_THROWS_AS(huxerui::DrawerLayout(View{}, huxerui::StartDrawer(Text("Start"))), std::invalid_argument);
  REQUIRE_NOTHROW(huxerui::DrawerLayout(Text("Content"), huxerui::StartDrawer{}, huxerui::EndDrawer{}));
  REQUIRE_NOTHROW(huxerui::DrawerLayout(Text("Content"),
                                        huxerui::StartDrawer(View{}).Open(true).OnOpenChanged([](bool) {}),
                                        huxerui::EndDrawer(View{}).Open(true).OnOpenChanged([](bool) {})));
}

TEST_CASE("BuiltInThemesProvideNavigationSelectionAndDrawerStyles") {
  const ThemeDefinition huxer = HuxerThemeDefinition();
  const ThemeDefinition material = MaterialThemeDefinition();
  const TopAppBarStyle huxer_top_bar = ThemeDefinitionValue<TopAppBarStyle>(huxer);
  const TopAppBarStyle material_top_bar = ThemeDefinitionValue<TopAppBarStyle>(material);
  const huxerui::NavigationBarStyle huxer_bar = ThemeDefinitionValue<huxerui::NavigationBarStyle>(huxer);
  const huxerui::NavigationBarStyle material_bar = ThemeDefinitionValue<huxerui::NavigationBarStyle>(material);
  const huxerui::NavigationPaneStyle material_pane = ThemeDefinitionValue<huxerui::NavigationPaneStyle>(material);
  const huxerui::DrawerStyle material_drawer = ThemeDefinitionValue<huxerui::DrawerStyle>(material);

  REQUIRE(huxer_top_bar.height == 62.0F);
  REQUIRE(material_top_bar.height == 64.0F);
  REQUIRE(huxer_top_bar.surface.backdrop.has_value());
  REQUIRE(material_top_bar.surface.background == MaterialLightThemeSpec().colors.surface);
  REQUIRE(huxer_bar.height < material_bar.height);
  REQUIRE(huxer_bar.label_mode == NavigationBarLabelMode::All);
  REQUIRE(material_bar.label_mode == NavigationBarLabelMode::All);
  REQUIRE(
      huxer_bar.minimum_item_width >=
      huxer_bar.indicator_size.width + huxer_bar.item_padding.left + huxer_bar.item_padding.right
  );
  REQUIRE(
      material_bar.minimum_item_width >=
      material_bar.indicator_size.width + material_bar.item_padding.left + material_bar.item_padding.right
  );
  REQUIRE(material_bar.indicator_corner_radius == MaterialLightThemeSpec().shapes.full);
  REQUIRE(material_pane.item_height == 56.0F);
  REQUIRE(material_pane.surface.background == material_drawer.surface.background);
  REQUIRE(
      material_pane.compact_width >=
      material_pane.compact_indicator_size.width + material_pane.item_margin.left + material_pane.item_margin.right
  );
  REQUIRE(material_drawer.preferred_width == 360.0F);
  REQUIRE(material_drawer.minimum_width == 240.0F);
  REQUIRE(material_drawer.minimum_content_width == 360.0F);
  REQUIRE(material_drawer.motion.has_value());

  TestPlatform top_bar_platform;
  UiWindow top_bar_runtime(MaterialTopAppBarApp, top_bar_platform);
  top_bar_runtime.SetWindowMetrics({.viewport = {320.0F, 100.0F}});
  top_bar_runtime.BuildFrame();
  const detail::MountedNode* top_bar_root = top_bar_runtime.RootNode();
  REQUIRE(top_bar_root != nullptr);
  const detail::MountedNode* top_bar = FindTopAppBar(*top_bar_root, "Material");
  REQUIRE(top_bar != nullptr);
  REQUIRE(top_bar->LayoutSize().height == 64.0F);
  REQUIRE(top_bar->properties.background == MaterialLightThemeSpec().colors.surface);

  TestPlatform bar_platform;
  UiWindow bar_runtime(MaterialNavigationBarApp, bar_platform);
  bar_runtime.SetWindowMetrics({.viewport = {320.0F, 80.0F}});
  bar_runtime.BuildFrame();
  const detail::MountedNode* bar_root = bar_runtime.RootNode();
  REQUIRE(bar_root != nullptr);
  const detail::MountedNode* bar_indicator =
      FindBackground(*bar_root, MaterialLightThemeSpec().colors.secondary_container);
  REQUIRE(bar_indicator != nullptr);
  REQUIRE((bar_indicator->LayoutSize() == Size{64.0F, 32.0F}));
  REQUIRE(bar_indicator->properties.corner_radii.top_left == 16.0F);

  TestPlatform pane_platform;
  UiWindow pane_runtime(MaterialNavigationPaneApp, pane_platform);
  pane_runtime.SetWindowMetrics({.viewport = {360.0F, 240.0F}});
  pane_runtime.BuildFrame();
  const detail::MountedNode* pane_root = pane_runtime.RootNode();
  REQUIRE(pane_root != nullptr);
  const detail::MountedNode* pane_indicator =
      FindBackground(*pane_root, MaterialLightThemeSpec().colors.secondary_container);
  REQUIRE(pane_indicator != nullptr);
  REQUIRE(pane_indicator->LayoutSize().height == 56.0F);
  REQUIRE(pane_indicator->properties.corner_radii.top_left == 28.0F);

  TestPlatform drawer_platform;
  UiWindow drawer_runtime(MaterialDrawerApp, drawer_platform);
  drawer_runtime.SetWindowMetrics({.viewport = {800.0F, 240.0F}});
  drawer_runtime.BuildFrame();
  const detail::MountedNode* drawer_root = drawer_runtime.RootNode();
  REQUIRE(drawer_root != nullptr);
  const detail::MountedNode* drawer = FindBackgroundContaining(
      *drawer_root,
      *material_drawer.surface.background,
      "Material drawer"
  );
  REQUIRE(drawer != nullptr);
  REQUIRE(drawer->LayoutSize().width == material_drawer.preferred_width);
}

} // namespace huxerui::test
