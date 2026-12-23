#include "runtime_test_support.h"

#include <algorithm>
#include <numeric>

#include "components/indication_internal.h"

namespace huxerui::test {
namespace {

const SemanticNode& TreeNode(const SemanticFrame& frame, std::string_view label) {
  const auto found = std::ranges::find(frame.nodes, label, &SemanticNode::label);
  REQUIRE(found != frame.nodes.end());
  return *found;
}

const SemanticNode& TreeNode(const SemanticFrame& frame, SemanticNodeId id) {
  const auto found = std::ranges::find(frame.nodes, id, &SemanticNode::id);
  REQUIRE(found != frame.nodes.end());
  return *found;
}

struct TreeFixture;
TreeFixture* active_tree_fixture = nullptr;

struct TreeFixture {
  TreeFixture() { active_tree_fixture = this; }
  State<std::vector<int>> roots;
  State<std::vector<int>> children;
  State<bool> expanded;
  State<bool> enabled;
  State<bool> single_click_expand;
  State<std::optional<bool>> show_disclosure;
  State<std::optional<bool>> show_focus_indicator;
  State<std::optional<int>> selected;
  ScrollController scroll;
  std::optional<TreeViewStyle> style_override;
  int declarations = 0;
  int compositions = 0;
  int expansions = 0;
  int selections = 0;
  int activations = 0;
  int child_reads = 0;
  int requested_item = -1;
  bool requested_value = false;
  bool accept = true;
  bool editors = false;
  bool buttons = false;
  int button_clicks = 0;
  State<TextEditingValue> editing;
  std::unordered_map<int, State<int>> row_states;

  View Build() {
    roots = UseState(std::vector<int>{0, 1});
    children = UseState(std::vector<int>{2, 3});
    expanded = UseState(false);
    enabled = UseState(true);
    single_click_expand = UseState(false);
    show_disclosure = UseState(std::optional<bool>{});
    show_focus_indicator = UseState(std::optional<bool>{});
    selected = UseState(std::optional<int>{});
    editing = UseState(TextEditingValue{"draft"});
    auto tree = TreeView<int>(roots.Get(), [this](int node) {
      ++declarations;
      return Scope([this, node]() -> View {
        ++compositions;
        const auto local = UseState(0);
        row_states.insert_or_assign(node, local);
        if (buttons && node == 2) {
          return Button("Row button").OnClick([this] { ++button_clicks; });
        }
        if (editors && node == 2) {
          return Row {
            Text("item 2"),
            TextField(editing.Get()).Label("Editor").OnChanged([this](const TextEditingValue& value) {
              editing = value;
            }),
          };
        }
        return View(Text("item " + std::to_string(node) + ":" + std::to_string(local.Get())));
      }).Key(node);
    }, [this](int node) {
      return TreeItemInfo{
          .label = "item " + std::to_string(node),
          .enabled = node != 3,
          .expandable = node == 0,
          .expanded = node == 0 && expanded.Get(),
          .selected = selected.Get() == node,
      };
    }).Children([this](int node) {
      ++child_reads;
      return node == 0 ? children.Get() : std::vector<int>{};
    }).OnExpandedChanged([this](int node, bool value) {
      ++expansions;
      requested_item = node;
      requested_value = value;
      if (accept) {
        expanded = value;
      }
    }).OnSelectionChanged([this](int node, bool value) {
      ++selections;
      requested_item = node;
      requested_value = value;
      if (accept) {
        selected = value ? std::optional{node} : std::nullopt;
      }
    }).OnActivated([this](int node) {
      ++activations;
      requested_item = node;
    }).Label("Files").ItemExtent(25.0F).CacheExtent(0.0F).ExpandOnSingleClick(single_click_expand.Get())
        .Controller(scroll);
    const std::optional<bool> show_disc = show_disclosure.Get();
    if (show_disc.has_value()) {
      tree = std::move(tree).ShowDisclosure(*show_disc);
    }
    const std::optional<bool> show_indicator = show_focus_indicator.Get();
    if (show_indicator.has_value()) {
      tree = std::move(tree).ShowFocusIndicator(*show_indicator);
    }
    if (style_override.has_value()) {
      tree = std::move(tree).Style(*style_override);
    }
    return std::move(tree).With(Enabled{enabled.Get()});
  }
};

View TreeApp() { return active_tree_fixture->Build(); }

void TreeKey(UiWindow& runtime, Key key) {
  REQUIRE(runtime.HandleKeyEvent({.type = KeyEventType::Down, .key = key}));
  runtime.BuildFrame();
}

void TapAt(UiWindow& runtime, Point position, PointerDeviceKind device_kind, std::int64_t pointer_id = 0) {
  runtime.HandlePointerEvent({PointerEventType::Down, pointer_id, position, device_kind});
  runtime.HandlePointerEvent({PointerEventType::Up, pointer_id, position, device_kind});
}

const detail::DefaultIndication* FindDefaultIndication(const detail::MountedNode& node) {
  for (const detail::NodeExtensionEntry& entry : node.extensions) {
    if (detail::IsDefaultIndicationDescriptor(entry.descriptor)) {
      return static_cast<const detail::DefaultIndication*>(entry.value.get());
    }
  }
  for (const auto& child : node.children) {
    if (const auto* indication = FindDefaultIndication(*child)) {
      return indication;
    }
  }
  return nullptr;
}

View IndicatedTreeApp() {
  TreeViewStyle style = TreeViewStyle::Default();
  style.item_corner_radii = CornerRadii{3.0F, 5.0F, 7.0F, 9.0F};
  style.indication = Indication{
      .hover = IndicationLayer{.fill = Color::Rgb(18, 52, 86)},
  };
  return TreeView<int>({1}, [](int item) { return Text(std::to_string(item)).Key(item); },
                       [](int item) { return TreeItemInfo{.label = std::to_string(item), .selected = true}; })
      .Style(style);
}

VectorAsset TreeDisclosureIcon() {
  static const VectorAsset icon = VectorAsset::Create({10.0F, 10.0F}, [](VectorBuilder& builder) {
    builder.FillPath(Path{}.MoveTo({1.0F, 1.0F}).LineTo({9.0F, 5.0F}).LineTo({1.0F, 9.0F}).Close(),
                     Color::Black());
  });
  return icon;
}

State<bool> disclosure_expanded;

View CustomDisclosureIconApp() {
  TreeViewStyle style = TreeViewStyle::Default();
  style.foreground = Color::Rgb(18, 86, 140);
  return TreeView<int>({0, 1}, [](int item) { return Text(std::to_string(item)).Key(item); }, [](int item) {
    return TreeItemInfo{.label = std::to_string(item), .expandable = true, .expanded = item == 1};
  })
      .DisclosureIcon(TreeDisclosureIcon())
      .Style(style);
}

View AnimatedDisclosureIconApp(bool reduced_motion) {
  disclosure_expanded = UseState(false);
  TreeViewStyle style = TreeViewStyle::Default();
  style.disclosure_motion = TweenSpec{1.0, Easing::Linear};
  View tree = TreeView<int>({0}, [](int item) { return Text(std::to_string(item)).Key(item); },
                            [expanded = disclosure_expanded](int item) {
                              return TreeItemInfo{
                                  .label = std::to_string(item),
                                  .expandable = true,
                                  .expanded = expanded.Get(),
                              };
                            })
                  .DisclosureIcon(TreeDisclosureIcon())
                  .Style(style);
  if (!reduced_motion) {
    return tree;
  }
  ThemeSpec theme = HuxerLightThemeSpec();
  theme.motion.reduced_motion = true;
  return Theme {ThemeDefinition{theme}, std::move(tree)};
}

const PushTransformCommand* FindDisclosureRotation(const FlattenedScene& scene) {
  for (const PaintCommand& command : scene.Commands()) {
    if (const auto* transform = std::get_if<PushTransformCommand>(&command);
        transform && std::abs(transform->transform.m12) > 0.001F) {
      return transform;
    }
  }
  return nullptr;
}

} // namespace

TEST_CASE("TreeView separates declaration snapshots from virtual row composition", "[tree]") {
  TreeFixture fixture;
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{TreeApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 100.0F}});
  runtime.BuildFrame();
  std::vector<int> roots(1000);
  std::iota(roots.begin(), roots.end(), 10);
  fixture.roots = roots;
  fixture.declarations = 0;
  fixture.compositions = 0;
  auto frame = runtime.BuildCommit().semantic_frame;
  REQUIRE(fixture.declarations == 1000);
  REQUIRE(fixture.compositions <= 4);
  REQUIRE(fixture.child_reads == 0);
  const auto offscreen = TreeNode(*frame, "item 510");
  REQUIRE(offscreen.offscreen);
  const SemanticNode& tree = TreeNode(*frame, "Files");
  REQUIRE(tree.children.size() == 1000);
  REQUIRE((tree.collection == SemanticCollection{.item_count = 1000, .row_count = 1000, .column_count = 1}));
  REQUIRE(frame->nodes.size() == 1002);
  REQUIRE(fixture.scroll.ScrollTo(12500.0F));
  frame = runtime.BuildCommit().semantic_frame;
  REQUIRE(fixture.declarations == 1000);
  REQUIRE(fixture.compositions <= 8);
  REQUIRE(TreeNode(*frame, "item 510").id == offscreen.id);
  REQUIRE_FALSE(TreeNode(*frame, "item 510").offscreen);
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(TreeNode(*frame, "item 999").id, {SemanticActionKind::Focus}));
  frame = runtime.BuildCommit().semantic_frame;
  REQUIRE(TreeNode(*frame, "item 999").focused);
  REQUIRE_FALSE(TreeNode(*frame, "Files").focused);
  REQUIRE(fixture.declarations == 1000);
}

TEST_CASE("TreeView keeps expansion selection and activation controlled and distinct", "[tree]") {
  TreeFixture fixture;
  fixture.accept = false;
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{TreeApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 100.0F}});
  auto frame = runtime.BuildCommit().semantic_frame;
  const auto parent = TreeNode(*frame, "item 0").id;
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(parent, {SemanticActionKind::Expand}));
  frame = runtime.BuildCommit().semantic_frame;
  REQUIRE(fixture.expansions == 1);
  REQUIRE_FALSE(TreeNode(*frame, parent).expanded.value());
  REQUIRE(TreeNode(*frame, parent).children.empty());
  fixture.expanded = true;
  frame = runtime.BuildCommit().semantic_frame;
  REQUIRE(fixture.expansions == 1);
  const auto child = TreeNode(*frame, "item 2").id;
  REQUIRE(TreeNode(*frame, child).parent == parent);
  REQUIRE(TreeNode(*frame, parent).children.size() == 2);
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(child, {SemanticActionKind::SetSelected, true}));
  REQUIRE(fixture.selections == 1);
  REQUIRE(fixture.activations == 0);
  REQUIRE(fixture.requested_item == 2);
  frame = runtime.BuildCommit().semantic_frame;
  REQUIRE_FALSE(TreeNode(*frame, child).selected.value());
  REQUIRE_FALSE(runtime.CoreRuntime().PerformSemanticAction(child, {SemanticActionKind::SetSelected, 1.0}));
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(child, {SemanticActionKind::Activate}));
  REQUIRE(fixture.activations == 1);
  fixture.accept = true;
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(child, {SemanticActionKind::SetSelected, true}));
  runtime.BuildFrame();
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(parent, {SemanticActionKind::SetSelected, true}));
  REQUIRE(fixture.selections == 3);
  fixture.selected = 2;
  fixture.expanded = false;
  frame = runtime.BuildCommit().semantic_frame;
  REQUIRE(fixture.selected.Get() == 2);
  REQUIRE_FALSE(runtime.CoreRuntime().PerformSemanticAction(child, {SemanticActionKind::Activate}));
  REQUIRE(TreeNode(*frame, parent).children.empty());
}

TEST_CASE("TreeView observes unloaded branches and restores active parent after collapse", "[tree]") {
  TreeFixture fixture;
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{TreeApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 100.0F}});
  runtime.BuildFrame();
  fixture.children = std::vector<int>{};
  fixture.expanded = true;
  auto frame = runtime.BuildCommit().semantic_frame;
  REQUIRE(TreeNode(*frame, "item 0").expanded.value());
  fixture.children = std::vector<int>{2, 3};
  frame = runtime.BuildCommit().semantic_frame;
  const auto child = TreeNode(*frame, "item 2").id;
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(child, {SemanticActionKind::Focus}));
  runtime.BuildFrame();
  fixture.expanded = false;
  frame = runtime.BuildCommit().semantic_frame;
  REQUIRE(TreeNode(*frame, "item 0").focused);
  REQUIRE(fixture.expansions == 0);
  TreeKey(runtime, Key::ArrowRight);
  REQUIRE(fixture.expanded.Get());
  TreeKey(runtime, Key::ArrowRight);
  frame = runtime.BuildCommit().semantic_frame;
  REQUIRE(TreeNode(*frame, "item 2").focused);
  TreeKey(runtime, Key::ArrowDown);
  frame = runtime.BuildCommit().semantic_frame;
  REQUIRE(TreeNode(*frame, "item 1").focused);
  TreeKey(runtime, Key::Home);
  TreeKey(runtime, Key::Space);
  REQUIRE(fixture.selected.Get() == 0);
  REQUIRE(fixture.activations == 0);
  TreeKey(runtime, Key::Enter);
  REQUIRE(fixture.activations == 1);
  fixture.enabled = false;
  frame = runtime.BuildCommit().semantic_frame;
  REQUIRE(TreeNode(*frame, "item 0").actions == 0);
  REQUIRE_FALSE(runtime.CoreRuntime().PerformSemanticAction(child, {SemanticActionKind::Focus}));
}

TEST_CASE("TreeView preserves keyed anchors and row state across reorder and eviction", "[tree]") {
  TreeFixture fixture;
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{TreeApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 100.0F}});
  runtime.BuildFrame();
  std::vector<int> roots(100);
  std::iota(roots.begin(), roots.end(), 10);
  fixture.roots = roots;
  runtime.BuildFrame();
  fixture.row_states.at(10) = 42;
  runtime.BuildFrame();
  REQUIRE(fixture.scroll.ScrollTo(1257.0F));
  auto frame = runtime.BuildCommit().semantic_frame;
  const auto anchor = TreeNode(*frame, "item 60");
  roots.insert(roots.begin(), 999);
  fixture.roots = roots;
  frame = runtime.BuildCommit().semantic_frame;
  REQUIRE(fixture.scroll.Offset() == 1282.0F);
  REQUIRE(TreeNode(*frame, "item 60").bounds == anchor.bounds);
  REQUIRE(TreeNode(*frame, "item 60").id == anchor.id);
  REQUIRE(fixture.scroll.ScrollTo(0.0F));
  const auto& scene = runtime.BuildFrame();
  REQUIRE(ContainsText(scene, "item 10:42"));
  std::swap(roots[1], roots[2]);
  fixture.roots = roots;
  REQUIRE(ContainsText(runtime.BuildFrame(), "item 10:42"));
  REQUIRE(fixture.scroll.ScrollTo(750.0F));
  roots.insert(roots.begin(), 998);
  fixture.roots = roots;
  runtime.BuildFrame();
  REQUIRE(fixture.scroll.Offset() == 750.0F);
}

TEST_CASE("TreeView retains nested editor semantics and focus outside the viewport", "[tree]") {
  TreeFixture fixture;
  fixture.editors = true;
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{TreeApp, platform};
  runtime.SetWindowMetrics({.viewport = {320.0F, 100.0F}});
  runtime.BuildFrame();
  fixture.expanded = true;
  std::vector<int> children(100);
  std::iota(children.begin(), children.end(), 2);
  fixture.children = children;
  auto frame = runtime.BuildCommit().semantic_frame;
  const auto editor = TreeNode(*frame, "Editor");
  REQUIRE(editor.role == SemanticRole::TextField);
  REQUIRE(editor.parent == TreeNode(*frame, "item 2").id);
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(editor.id, {SemanticActionKind::Focus}));
  REQUIRE(fixture.scroll.ScrollTo(1500.0F));
  frame = runtime.BuildCommit().semantic_frame;
  REQUIRE(TreeNode(*frame, "Editor").id == editor.id);
  REQUIRE(TreeNode(*frame, "Editor").focused);
  REQUIRE(TreeNode(*frame, "Editor").offscreen);
  REQUIRE_FALSE(TreeNode(*frame, "item 2").focused);
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(editor.id,
                                                      {SemanticActionKind::SetText, std::string{"updated"}}));
  runtime.BuildFrame();
  REQUIRE(fixture.editing.Get().text == "updated");
  REQUIRE(fixture.selections == 0);
  fixture.expanded = false;
  runtime.BuildFrame();
  REQUIRE_FALSE(runtime.CoreRuntime().PerformSemanticAction(editor.id,
                                                            {SemanticActionKind::SetText, std::string{"stale"}}));
  frame = runtime.BuildCommit().semantic_frame;
  REQUIRE(TreeNode(*frame, "item 0").focused);
}

TEST_CASE("TreeView qualifies sibling keys by parent and validates configuration", "[tree]") {
  TestPlatform platform{BuiltinTestResources()};
  UiWindow valid{[]() -> View {
    const auto factory = [](int node) { return Text(std::to_string(node)).Key(node); };
    const auto info = [](int node) {
      return TreeItemInfo{.label = std::to_string(node), .expandable = node < 2, .expanded = node < 2};
    };
    return TreeView<int>(std::vector<int>{0, 1}, factory, info).Children([](int) { return std::vector<int>{2}; });
  }, platform};
  valid.SetWindowMetrics({.viewport = {240.0F, 100.0F}});
  auto frame = valid.BuildCommit().semantic_frame;
  REQUIRE(std::ranges::count(frame->nodes, SemanticRole::TreeItem, &SemanticNode::role) == 4);
  std::vector<SemanticNodeId> ids;
  for (const auto& node : frame->nodes) {
    if (node.label == "2") {
      ids.push_back(node.id);
    }
  }
  REQUIRE(ids.size() == 2);
  REQUIRE(ids[0] != ids[1]);
  TestPlatform duplicate_platform{platform.platform_resources};
  UiWindow duplicate{[]() -> View {
    return TreeView<int>(std::vector<int>{1, 1}, [](int node) { return Text("row").Key(node); },
                         [](int) { return TreeItemInfo{.label = "row"}; });
  }, duplicate_platform};
  REQUIRE_THROWS_AS(duplicate.BuildFrame(), std::logic_error);
  const auto factory = [](int) { return View{}; };
  const auto info = [](int) { return TreeItemInfo{.label = "row"}; };
  const std::function<TreeItemInfo(const int&)> empty_info;
  REQUIRE_THROWS_AS(TreeView<int>({}, factory, empty_info), std::invalid_argument);
  REQUIRE_THROWS_AS(TreeView<int>({}, factory, info).ItemExtent(0.0F), std::invalid_argument);
  REQUIRE_THROWS_AS(TreeView<int>({}, factory, info).ItemSpacing(-1.0F), std::invalid_argument);
  REQUIRE_THROWS_AS(TreeView<int>({}, factory, info).ItemInset(-1.0F), std::invalid_argument);
  REQUIRE_THROWS_AS(TreeView<int>({}, factory, info).CacheExtent(-1.0F), std::invalid_argument);
  const ImageVariant empty_icon = ImageAsset{};
  REQUIRE_THROWS_AS(TreeView<int>({}, factory, info).DisclosureIcon(empty_icon), std::invalid_argument);
  const std::function<View(bool)> empty_bool_disclosure;
  REQUIRE_THROWS_AS(TreeView<int>({}, factory, info).Disclosure(empty_bool_disclosure), std::invalid_argument);
  const std::function<View(const int&, bool)> empty_node_disclosure;
  REQUIRE_THROWS_AS(TreeView<int>({}, factory, info).Disclosure(empty_node_disclosure), std::invalid_argument);
  TestPlatform empty_platform{platform.platform_resources};
  UiWindow empty{[]() -> View {
    return TreeView<int>({}, [](int) { return View{}; }, [](int) { return TreeItemInfo{.label = "row"}; });
  }, empty_platform};
  REQUIRE_NOTHROW(empty.BuildFrame());
}

TEST_CASE("TreeView applies its configured default indication", "[tree]") {
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{IndicatedTreeApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 40.0F}});
  runtime.BuildFrame();
  const auto* indication = FindDefaultIndication(*runtime.RootNode());
  REQUIRE(indication != nullptr);
  REQUIRE(indication->value.has_value());
  const Indication expected{
      .hover = IndicationLayer{
          .fill = Color::Rgb(18, 52, 86),
      },
  };
  REQUIRE(*indication->value == expected);
  runtime.HandlePointerEvent({PointerEventType::Move, 1, {60.0F, 16.0F}});
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  const auto& frame = runtime.BuildFrame();
  for (const Color color : {TreeViewStyle::Default().selected_background, Color::Rgb(18, 52, 86)}) {
    const auto* highlight = FindRectWithColor(frame, color);
    REQUIRE(highlight != nullptr);
    REQUIRE(highlight->corner_radii == CornerRadii{3.0F, 5.0F, 7.0F, 9.0F});
  }
}

TEST_CASE("TreeView default style uses the theme disabled opacity", "[tree]") {
  ThemeSpec theme = HuxerLightThemeSpec();
  theme.colors.on_surface.alpha = 0.8F;
  theme.interactions.disabled_opacity = 0.25F;
  const TreeViewStyle style = detail::DefaultTreeViewStyle(theme);
  REQUIRE(style.disabled_foreground.alpha == Catch::Approx(0.2F));
  REQUIRE(style.disclosure_motion.duration == theme.motion.fast);
  REQUIRE(style.disclosure_motion.easing == TimingCurve{Easing::EaseOut});
}

TEST_CASE("TreeView tints and rotates a custom disclosure icon", "[tree]") {
  TestPlatform platform;
  UiWindow runtime{CustomDisclosureIconApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 80.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();
  const Color tint = Color::Rgb(18, 86, 140);

  REQUIRE(std::ranges::count_if(scene.Commands(), [tint](const PaintCommand& command) {
    const auto* path = std::get_if<FillPathCommand>(&command);
    return path != nullptr && BrushIsColor(path->brush, tint);
  }) == 2);
  REQUIRE(std::ranges::count_if(scene.Commands(), [](const PaintCommand& command) {
    const auto* transform = std::get_if<PushTransformCommand>(&command);
    return transform != nullptr && std::abs(transform->transform.m11) < 0.001F &&
           std::abs(transform->transform.m12 - 1.0F) < 0.001F &&
           std::abs(transform->transform.m21 + 1.0F) < 0.001F &&
           std::abs(transform->transform.m22) < 0.001F;
  }) == 1);
}

TEST_CASE("TreeView animates disclosure rotation through retained presentation", "[tree]") {
  TestPlatform platform;
  UiWindow runtime{[] { return AnimatedDisclosureIconApp(false); }, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 40.0F}});
  REQUIRE(FindDisclosureRotation(runtime.BuildFrame()) == nullptr);

  disclosure_expanded = true;
  REQUIRE(FindDisclosureRotation(runtime.BuildFrame()) == nullptr);
  platform.AdvanceTime(0.5);
  const PushTransformCommand* middle = FindDisclosureRotation(runtime.BuildFrame());
  REQUIRE(middle != nullptr);
  REQUIRE(middle->transform.m11 == Catch::Approx(0.7071F).margin(0.001F));
  REQUIRE(middle->transform.m12 == Catch::Approx(0.7071F).margin(0.001F));

  platform.AdvanceTime(0.5);
  const PushTransformCommand* expanded = FindDisclosureRotation(runtime.BuildFrame());
  REQUIRE(expanded != nullptr);
  REQUIRE(expanded->transform.m11 == Catch::Approx(0.0F).margin(0.001F));
  REQUIRE(expanded->transform.m12 == Catch::Approx(1.0F).margin(0.001F));

  disclosure_expanded = false;
  runtime.BuildFrame();
  platform.AdvanceTime(0.25);
  const PushTransformCommand* reversing = FindDisclosureRotation(runtime.BuildFrame());
  REQUIRE(reversing != nullptr);
  REQUIRE(reversing->transform.m12 < 1.0F);
  REQUIRE(reversing->transform.m12 > 0.7F);
}

TEST_CASE("TreeView resolves disclosure rotation immediately with reduced motion", "[tree]") {
  TestPlatform platform;
  UiWindow runtime{[] { return AnimatedDisclosureIconApp(true); }, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 40.0F}});
  runtime.BuildFrame();

  disclosure_expanded = true;
  const PushTransformCommand* expanded = FindDisclosureRotation(runtime.BuildFrame());
  REQUIRE(expanded != nullptr);
  REQUIRE(expanded->transform.m11 == Catch::Approx(0.0F).margin(0.001F));
  REQUIRE(expanded->transform.m12 == Catch::Approx(1.0F).margin(0.001F));
}

TEST_CASE("TreeView pointer input distinguishes disclosure row selection and cancellation", "[tree]") {
  TreeFixture fixture;
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{TreeApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 100.0F}});
  runtime.BuildFrame();
  ClickAt(runtime, {80.0F, 12.0F});
  runtime.BuildFrame();
  REQUIRE(fixture.selected.Get() == 0);
  REQUIRE(fixture.selections == 1);
  REQUIRE(fixture.expansions == 0);
  ClickAt(runtime, {30.0F, 12.0F});
  runtime.BuildFrame();
  REQUIRE(fixture.expanded.Get());
  REQUIRE(fixture.expansions == 1);
  REQUIRE(fixture.selections == 1);
  ClickAt(runtime, {80.0F, 62.0F});
  runtime.BuildFrame();
  REQUIRE(fixture.selections == 1);
  runtime.HandlePointerEvent({PointerEventType::Down, 42, {80.0F, 37.0F}});
  runtime.HandlePointerEvent({PointerEventType::Cancel, 42, {80.0F, 37.0F}});
  runtime.HandlePointerEvent({PointerEventType::Up, 42, {80.0F, 37.0F}});
  runtime.BuildFrame();
  REQUIRE(fixture.selections == 1);
  REQUIRE(fixture.activations == 0);
}

TEST_CASE("TreeView applies pointer-specific row expansion and activation conventions", "[tree]") {
  TreeFixture fixture;
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{TreeApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 100.0F}});
  runtime.BuildFrame();

  SECTION("mouse double click toggles an expandable row") {
    ClickAt(runtime, {80.0F, 12.0F});
    runtime.BuildFrame();
    REQUIRE(fixture.selected.Get() == 0);
    REQUIRE(fixture.expansions == 0);
    platform.AdvanceTime(0.1);
    ClickAt(runtime, {80.0F, 12.0F});
    runtime.BuildFrame();
    REQUIRE(fixture.expanded.Get());
    REQUIRE(fixture.expansions == 1);
    REQUIRE(fixture.activations == 0);
  }

  SECTION("touch tap selects and toggles an expandable row") {
    TapAt(runtime, {80.0F, 12.0F}, PointerDeviceKind::Touch);
    runtime.BuildFrame();
    REQUIRE(fixture.selected.Get() == 0);
    REQUIRE(fixture.expanded.Get());
    REQUIRE(fixture.selections == 1);
    REQUIRE(fixture.expansions == 1);
  }

  SECTION("mouse double click activates a leaf row") {
    ClickAt(runtime, {80.0F, 37.0F});
    runtime.BuildFrame();
    REQUIRE(fixture.selected.Get() == 1);
    REQUIRE(fixture.activations == 0);
    platform.AdvanceTime(0.1);
    ClickAt(runtime, {80.0F, 37.0F});
    runtime.BuildFrame();
    REQUIRE(fixture.activations == 1);
    REQUIRE(fixture.requested_item == 1);
    REQUIRE(fixture.expansions == 0);
  }

  SECTION("ExpandOnSingleClick toggles branches on single click while keeping leaf double click activation") {
    fixture.single_click_expand = true;
    runtime.BuildFrame();

    ClickAt(runtime, {80.0F, 12.0F});
    runtime.BuildFrame();
    REQUIRE(fixture.selected.Get() == 0);
    REQUIRE(fixture.expanded.Get());
    REQUIRE(fixture.selections == 1);
    REQUIRE(fixture.expansions == 1);
    REQUIRE(fixture.activations == 0);

    // A second click within the multi-tap interval collapses back without emitting activation.
    platform.AdvanceTime(0.1);
    ClickAt(runtime, {80.0F, 12.0F});
    runtime.BuildFrame();
    REQUIRE_FALSE(fixture.expanded.Get());
    REQUIRE(fixture.expansions == 2);
    REQUIRE(fixture.activations == 0);

    // Clicking the disclosure indicator still toggles expansion once without altering selection.
    fixture.selected = 1;
    runtime.BuildFrame();
    ClickAt(runtime, {30.0F, 12.0F});
    runtime.BuildFrame();
    REQUIRE(fixture.expanded.Get());
    REQUIRE(fixture.expansions == 3);
    REQUIRE(fixture.selected.Get() == 1);

    // Leaf rows still select on single click and activate on double click.
    ClickAt(runtime, {80.0F, 87.0F});
    runtime.BuildFrame();
    REQUIRE(fixture.selected.Get() == 1);
    REQUIRE(fixture.activations == 0);
    platform.AdvanceTime(0.1);
    ClickAt(runtime, {80.0F, 87.0F});
    runtime.BuildFrame();
    REQUIRE(fixture.activations == 1);
    REQUIRE(fixture.requested_item == 1);

    // Disabling single-click expansion restores double-click toggling on mounted rows.
    fixture.single_click_expand = false;
    runtime.BuildFrame();
    platform.AdvanceTime(1.0);
    ClickAt(runtime, {80.0F, 12.0F});
    runtime.BuildFrame();
    REQUIRE(fixture.expanded.Get());
    REQUIRE(fixture.expansions == 3);
    platform.AdvanceTime(0.1);
    ClickAt(runtime, {80.0F, 12.0F});
    runtime.BuildFrame();
    REQUIRE_FALSE(fixture.expanded.Get());
    REQUIRE(fixture.expansions == 4);
  }
}

TEST_CASE("TreeView controls leading focus indicator visibility via TreeViewStyle and ShowFocusIndicator", "[tree]") {
  const Color indicator_color = Color::Rgb(210, 45, 90);
  const auto has_indicator_bar = [&](const FlattenedScene& scene) {
    return std::ranges::any_of(scene.Commands(), [&](const PaintCommand& command) {
      const auto* rect = std::get_if<DrawRectCommand>(&command);
      return rect != nullptr && rect->rect.width == Catch::Approx(2.0F) && BrushIsColor(rect->brush, indicator_color);
    });
  };

  SECTION("drawn by default when focused and suppressed by ShowFocusIndicator(false)") {
    TreeFixture fixture;
    TreeViewStyle style = TreeViewStyle::Default();
    style.focus_indicator = indicator_color;
    fixture.style_override = style;
    TestPlatform platform{BuiltinTestResources()};
    UiWindow runtime{TreeApp, platform};
    runtime.SetWindowMetrics({.viewport = {240.0F, 100.0F}});
    runtime.BuildFrame();

    ClickAt(runtime, {80.0F, 12.0F});
    REQUIRE(has_indicator_bar(runtime.BuildFrame()));

    fixture.show_focus_indicator = false;
    const FlattenedScene& hidden = runtime.BuildFrame();
    REQUIRE_FALSE(has_indicator_bar(hidden));
    REQUIRE(FindRectWithColor(hidden, style.selected_background) != nullptr);
  }

  SECTION("TreeViewStyle::show_focus_indicator can hide by default and ShowFocusIndicator(true) overrides it") {
    TreeFixture fixture;
    TreeViewStyle style = TreeViewStyle::Default();
    style.focus_indicator = indicator_color;
    style.show_focus_indicator = false;
    fixture.style_override = style;
    TestPlatform platform{BuiltinTestResources()};
    UiWindow runtime{TreeApp, platform};
    runtime.SetWindowMetrics({.viewport = {240.0F, 100.0F}});
    runtime.BuildFrame();

    ClickAt(runtime, {80.0F, 12.0F});
    REQUIRE_FALSE(has_indicator_bar(runtime.BuildFrame()));

    fixture.show_focus_indicator = true;
    REQUIRE(has_indicator_bar(runtime.BuildFrame()));
  }

  SECTION("transparent focus_indicator skips emitting a 2 DIP bar draw command") {
    TreeFixture fixture;
    TreeViewStyle style = TreeViewStyle::Default();
    style.focus_indicator = Color::Transparent();
    fixture.style_override = style;
    TestPlatform platform{BuiltinTestResources()};
    UiWindow runtime{TreeApp, platform};
    runtime.SetWindowMetrics({.viewport = {240.0F, 100.0F}});
    runtime.BuildFrame();

    ClickAt(runtime, {80.0F, 12.0F});
    const FlattenedScene& scene = runtime.BuildFrame();
    REQUIRE_FALSE(std::ranges::any_of(scene.Commands(), [](const PaintCommand& command) {
      const auto* rect = std::get_if<DrawRectCommand>(&command);
      return rect != nullptr && rect->rect.width == Catch::Approx(2.0F);
    }));
  }
}

TEST_CASE("TreeView supports lazy custom disclosure Views and hiding the leading disclosure column", "[tree]") {
  SECTION("bool and node-aware Disclosure factories virtualize and toggle expansion without changing selection") {
    static int disclosure_calls = 0;
    static State<std::unordered_map<int, bool>> expanded_map;
    static State<std::optional<int>> selected_node;
    static State<bool> use_node_signature;
    disclosure_calls = 0;

    TestPlatform platform;
    UiWindow runtime{[]() -> View {
      expanded_map = UseState(std::unordered_map<int, bool>{{0, false}, {1, true}});
      selected_node = UseState(std::optional<int>{1});
      use_node_signature = UseState(false);
      std::vector<int> roots(100);
      std::iota(roots.begin(), roots.end(), 0);
      auto tree = TreeView<int>(
                      std::move(roots),
                      [](int node) { return Text("row " + std::to_string(node)).Key(node); },
                      [](int node) {
                        const auto& map = expanded_map.Get();
                        const bool is_exp = map.contains(node) && map.at(node);
                        return TreeItemInfo{
                            .label = "row " + std::to_string(node),
                            .expandable = node < 50,
                            .expanded = is_exp,
                            .selected = selected_node.Get() == node,
                        };
                      })
                      .Children([](int node) { return node == 0 ? std::vector<int>{1000} : std::vector<int>{}; })
                      .OnExpandedChanged([](int node, bool value) {
                        expanded_map.Update([&](auto& map) { map[node] = value; });
                      })
                      .OnSelectionChanged([](int node, bool value) {
                        selected_node = value ? std::optional{node} : std::nullopt;
                      })
                      .ItemExtent(25.0F)
                      .CacheExtent(0.0F);
      if (use_node_signature.Get()) {
        return std::move(tree).Disclosure([](const int& node, bool expanded) -> View {
          ++disclosure_calls;
          if (node == 2) {
            return View{};
          }
          return Text("N" + std::to_string(node) + (expanded ? "-" : "+"));
        });
      }
      return std::move(tree).Disclosure([](bool expanded) -> View {
        ++disclosure_calls;
        return Text(expanded ? "[-]" : "[+]");
      });
    }, platform};
    runtime.SetWindowMetrics({.viewport = {240.0F, 100.0F}});

    const FlattenedScene& initial = runtime.BuildFrame();
    REQUIRE(disclosure_calls <= 4);
    REQUIRE(ContainsText(initial, "[+]"));
    REQUIRE(ContainsText(initial, "[-]"));

    // Clicking row 0's custom disclosure slot toggles expansion without altering selection.
    ClickAt(runtime, {20.0F, 12.0F});
    const FlattenedScene& toggled = runtime.BuildFrame();
    REQUIRE(expanded_map.Get().at(0));
    REQUIRE(selected_node.Get() == 1);
    REQUIRE(ContainsText(toggled, "row 1000"));

    // Switching to `(const Node&, bool)` renders node-specific indicators and lets empty View{} fall through to row.
    use_node_signature = true;
    const FlattenedScene& node_custom = runtime.BuildFrame();
    REQUIRE(ContainsText(node_custom, "N0-"));
    REQUIRE(ContainsText(node_custom, "N1-"));
    REQUIRE_FALSE(ContainsText(node_custom, "N2+"));
    // Row 2 is at index 3 (after row 0, child 1000, row 1) -> y in [75, 100). Its empty disclosure falls through to
    // row selection rather than toggling expansion.
    ClickAt(runtime, {20.0F, 87.0F});
    runtime.BuildFrame();
    REQUIRE(selected_node.Get() == 2);
    REQUIRE_FALSE(expanded_map.Get().contains(2));
  }

  SECTION("ShowDisclosure(false) and TreeViewStyle::show_disclosure omit the leading column while preserving state") {
    TreeFixture fixture;
    TreeViewStyle style = TreeViewStyle::Default();
    style.show_disclosure = false;
    fixture.style_override = style;
    TestPlatform platform{BuiltinTestResources()};
    UiWindow runtime{TreeApp, platform};
    runtime.SetWindowMetrics({.viewport = {240.0F, 100.0F}});
    runtime.BuildFrame();
    fixture.single_click_expand = true;
    fixture.row_states.at(0) = 7;
    runtime.BuildFrame();

    // With the leading 24 DIP disclosure slot removed, clicking at x = 20 hits the row directly (selecting AND
    // expanding via ExpandOnSingleClick, rather than hitting a disclosure-only target that leaves selection unset).
    ClickAt(runtime, {20.0F, 12.0F});
    const FlattenedScene& expanded_scene = runtime.BuildFrame();
    REQUIRE(fixture.selected.Get() == 0);
    REQUIRE(fixture.expanded.Get());
    REQUIRE(ContainsText(expanded_scene, "item 0:7"));

    // Overriding back to ShowDisclosure(true) restores the independent disclosure target while keeping keyed row state.
    fixture.show_disclosure = true;
    fixture.selected = 1;
    runtime.BuildFrame();
    ClickAt(runtime, {20.0F, 12.0F});
    const FlattenedScene& collapsed_scene = runtime.BuildFrame();
    REQUIRE_FALSE(fixture.expanded.Get());
    REQUIRE(fixture.selected.Get() == 1);
    REQUIRE(ContainsText(collapsed_scene, "item 0:7"));
  }
}

TEST_CASE("TreeView renders continuous indent guides and applies row spacing and horizontal inset", "[tree]") {
  static constexpr Color guide_color = Color::Rgb(40, 130, 210, 0.5F);
  static constexpr Color select_color = Color::Rgb(25, 95, 195, 0.25F);
  static State<bool> show_guides;
  static ScrollController scroll;

  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    show_guides = UseState(true);
    scroll = UseScrollController();
    TreeViewStyle style = TreeViewStyle::Default();
    style.indent_guide = guide_color;
    style.selected_background = select_color;
    // Tree structure:
    //   0 (depth 0, expanded)
    //     1 (depth 1, expanded)
    //       2 (depth 2, selected)
    //     3 (depth 1, leaf)
    //   4 (depth 0, leaf)
    return TreeView<int>(
               {0, 4},
               [](int node) { return Text("n" + std::to_string(node)).Key(node); },
               [](int node) {
                 return TreeItemInfo{
                     .label = "n" + std::to_string(node),
                     .expandable = node == 0 || node == 1,
                     .expanded = node == 0 || node == 1,
                     .selected = node == 2,
                 };
               })
        .Children([](int node) {
          if (node == 0) {
            return std::vector<int>{1, 3};
          }
          if (node == 1) {
            return std::vector<int>{2};
          }
          return std::vector<int>{};
        })
        .ShowDisclosure(false)
        .ShowIndentGuides(show_guides.Get())
        .ItemExtent(20.0F)
        .ItemSpacing(4.0F)
        .ItemInset(6.0F)
        .Controller(scroll)
        .Style(style);
  }, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 130.0F}});

  const auto commit = runtime.BuildCommit();
  const auto& frame = commit.semantic_frame;
  // 5 rows * 20 DIP + 4 gaps * 4 DIP = 116 DIP total content height; each row sits at x = 6, width = 188, stride = 24.
  REQUIRE(scroll.Metrics().content_extent == Catch::Approx(116.0F));
  REQUIRE(scroll.Metrics().maximum_offset == Catch::Approx(0.0F));
  REQUIRE(TreeNode(*frame, "n0").bounds == Rect{6.0F, 0.0F, 188.0F, 20.0F});
  REQUIRE(TreeNode(*frame, "n1").bounds == Rect{6.0F, 24.0F, 188.0F, 20.0F});
  REQUIRE(TreeNode(*frame, "n2").bounds == Rect{6.0F, 48.0F, 188.0F, 20.0F});
  REQUIRE(TreeNode(*frame, "n3").bounds == Rect{6.0F, 72.0F, 188.0F, 20.0F});
  REQUIRE(TreeNode(*frame, "n4").bounds == Rect{6.0F, 96.0F, 188.0F, 20.0F});

  const FlattenedScene& scene = runtime.BuildFrame();
  const DrawRectCommand* selected_rect = FindRectWithColor(scene, select_color);
  REQUIRE(selected_rect != nullptr);
  REQUIRE(selected_rect->rect.width == Catch::Approx(188.0F));
  REQUIRE(selected_rect->rect.height == Catch::Approx(20.0F));

  std::vector<Rect> guide_rects;
  for (const PaintCommand& command : scene.Commands()) {
    if (const auto* rect = std::get_if<DrawRectCommand>(&command);
        rect != nullptr && rect->rect.width == Catch::Approx(1.0F) && BrushIsColor(rect->brush, guide_color)) {
      guide_rects.push_back(rect->rect);
    }
  }
  // Row 1 (depth 1) draws 1 guide (height 24, bridging gap to row 2);
  // Row 2 (depth 2) draws 2 guides (level 0 height 24 bridging to row 3; level 1 height 20 ending before row 3);
  // Row 3 (depth 1) draws 1 guide (level 0 height 20 ending before root row 4). Total = 4 segments.
  REQUIRE(guide_rects.size() == 4);
  REQUIRE(std::ranges::count_if(guide_rects, [](const Rect& r) { return r.height == Catch::Approx(24.0F); }) == 2);
  REQUIRE(std::ranges::count_if(guide_rects, [](const Rect& r) { return r.height == Catch::Approx(20.0F); }) == 2);

  show_guides = false;
  const FlattenedScene& without_guides = runtime.BuildFrame();
  REQUIRE_FALSE(std::ranges::any_of(without_guides.Commands(), [&](const PaintCommand& command) {
    const auto* rect = std::get_if<DrawRectCommand>(&command);
    return rect != nullptr && rect->rect.width == Catch::Approx(1.0F) && BrushIsColor(rect->brush, guide_color);
  }));
}

TEST_CASE("TreeView keeps nested button taps out of row activation", "[tree]") {
  TreeFixture fixture;
  fixture.buttons = true;
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{TreeApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 100.0F}});
  runtime.BuildFrame();
  fixture.expanded = true;
  auto frame = runtime.BuildCommit().semantic_frame;
  const auto button = TreeNode(*frame, "Row button");
  REQUIRE(button.parent == TreeNode(*frame, "item 2").id);
  ClickAt(runtime, {button.bounds.x + button.bounds.width * 0.5F, button.bounds.y + button.bounds.height * 0.5F});
  runtime.BuildFrame();
  REQUIRE(fixture.button_clicks == 1);
  REQUIRE(fixture.selections == 0);
  REQUIRE(fixture.activations == 0);
  platform.AdvanceTime(0.1);
  ClickAt(runtime, {button.bounds.x + button.bounds.width * 0.5F, button.bounds.y + button.bounds.height * 0.5F});
  runtime.BuildFrame();
  REQUIRE(fixture.button_clicks == 2);
  REQUIRE(fixture.selections == 0);
  REQUIRE(fixture.activations == 0);
  REQUIRE(fixture.expansions == 0);
}

TEST_CASE("TreeView scroll drags cancel row selection and activation", "[tree]") {
  TreeFixture fixture;
  TestPlatform platform{BuiltinTestResources()};
  UiWindow runtime{TreeApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 100.0F}});
  runtime.BuildFrame();
  std::vector<int> roots(100);
  std::iota(roots.begin(), roots.end(), 10);
  fixture.roots = roots;
  runtime.BuildFrame();
  runtime.HandlePointerEvent({PointerEventType::Down, 8, {80.0F, 75.0F}, PointerDeviceKind::Touch});
  platform.AdvanceTime(0.02);
  runtime.HandlePointerEvent({PointerEventType::Move, 8, {80.0F, 15.0F}, PointerDeviceKind::Touch});
  runtime.BuildFrame();
  runtime.HandlePointerEvent({PointerEventType::Up, 8, {80.0F, 15.0F}, PointerDeviceKind::Touch});
  runtime.BuildFrame();
  REQUIRE(fixture.scroll.Offset() > 0.0F);
  REQUIRE(fixture.selections == 0);
  REQUIRE(fixture.activations == 0);
}

} // namespace huxerui::test
