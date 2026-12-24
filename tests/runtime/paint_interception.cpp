#include "runtime_test_support.h"

#include "external_texture_test_support.h"
#include "runtime/transition_internal.h"

namespace huxerui::test {
namespace {

using PaintScope = NodeExtension::PaintScope;

std::function<View()> paint_app;

View PaintApp() {
  return paint_app();
}

struct Probe {
  PaintScope scope = PaintScope::Subtree;
  std::function<void(ViewNode&, PaintInterceptContext&)> intercept;
  int calls = 0;
  bool refresh = false;
};

struct Inspect {
  class Extension;
  Probe& probe;

  bool operator==(const Inspect& other) const { return &probe == &other.probe; }
};

class Inspect::Extension final : public NodeExtension {
public:
  Extension(ViewNode&, const Inspect& value) : probe_(&value.probe) {}

  using NodeExtension::InvalidateInterceptedPaint;

  void Update(ViewNode&, const Inspect& value) {
    probe_ = &value.probe;
    InvalidateInterceptedPaint();
  }

  PaintScope PaintInterceptScope() const noexcept override { return probe_->scope; }

  FrameResult OnFrame(ViewNode&, const FrameInfo&) override {
    if (std::exchange(probe_->refresh, false)) InvalidateInterceptedPaint();
    return {};
  }

  void InterceptPaint(ViewNode& node, PaintInterceptContext& context) const override {
    ++probe_->calls;
    if (probe_->intercept) probe_->intercept(node, context);
  }

private:
  Probe* probe_;
};

struct Foreground {
  class Extension;
  int& calls;
};

class Foreground::Extension final : public NodeExtension {
public:
  Extension(ViewNode&, const Foreground& value) : calls_(&value.calls) {}

  void Update(ViewNode&, const Foreground& value) { calls_ = &value.calls; }

  void PaintAboveContent(const ViewNode& node, PaintContext& paint) const override {
    ++*calls_;
    paint.DrawRect(node.Bounds(), Color::White());
  }

private:
  int* calls_;
};

TEST_CASE("PaintInterceptionSelectsOneOwnerIndependentlyForSelfAndDescendants") {
  Probe outer, inner, local, idle;
  local.scope = PaintScope::Self;
  idle.scope = PaintScope::None;
  std::vector<std::string> visited;
  outer.intercept = [&](ViewNode& node, PaintInterceptContext& paint) {
    visited.push_back(&node == &paint.Root() ? "root" : "outer");
    if (&node != &paint.Root()) paint.ReplaceContent();
  };
  local.intercept = [&](ViewNode& node, PaintInterceptContext& paint) {
    REQUIRE(&node == &paint.Root());
    visited.push_back("local");
  };
  inner.intercept = [&](ViewNode& node, PaintInterceptContext& paint) {
    REQUIRE(&paint.Root().ChildAt(0) == &node);
    visited.push_back("inner");
  };
  paint_app = [&] {
    return Column {
      Row {
        Text("A"),
      }.With(Inspect{inner}, Inspect{local}, Inspect{idle}),
      Row {
        Text("B"),
      }.With(Inspect{local}),
    }.With(Inspect{outer});
  };
  TestPlatform platform;
  UiWindow window{PaintApp, platform};
  window.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  const auto& scene = window.BuildFrame();
  REQUIRE(visited == std::vector<std::string>{"root", "local", "inner", "local", "outer"});
  REQUIRE(FindText(scene, "A"));
  REQUIRE_FALSE(FindText(scene, "B"));
  REQUIRE(idle.calls == 0);

  visited.clear();
  outer.refresh = true;
  window.BuildFrame();
  REQUIRE(visited == std::vector<std::string>{"root", "outer"});
  inner.scope = PaintScope::None;
  visited.clear();
  REQUIRE_FALSE(FindText(window.BuildFrame(), "A"));
  REQUIRE(visited == std::vector<std::string>{"outer"});
  inner.scope = PaintScope::Subtree;
  REQUIRE(FindText(window.BuildFrame(), "A"));
}

TEST_CASE("PaintInterceptionRecordsOnlyRequestedOriginalPhasesAndRestoresThem") {
  int content = 0;
  int foreground = 0;
  Probe probe;
  paint_app = [&] {
    return Canvas([&](PaintContext& paint, Size) {
      ++content;
      paint.DrawText({0, 0, 70, 20}, "source", TextStyle{});
    }).With(Foreground{foreground}, Inspect{probe});
  };
  probe.intercept = [](ViewNode& node, PaintInterceptContext& context) {
    REQUIRE(context.IsSourceDirty());
    REQUIRE_FALSE(context.TryReuse());
    auto& paint = context.ReplaceContent();
    REQUIRE(&context.ReplaceContent() == &paint);
    paint.DrawRect(node.Bounds(), Color::Black());
    context.ReplaceForeground();
    REQUIRE_THROWS_AS(context.ReplaceSubtree(), std::logic_error);
    REQUIRE_THROWS_AS(context.TryReuse(), std::logic_error);
  };
  TestPlatform platform;
  UiWindow window{PaintApp, platform};
  window.SetWindowMetrics({.viewport = {120.0F, 60.0F}});
  window.BuildRenderFrame();
  const auto& output = window.RootNode()->render_node;
  REQUIRE(content == 0);
  REQUIRE(foreground == 0);
  REQUIRE(output.content.Commands().size() == 1);
  REQUIRE(output.foreground.Commands().empty());
  const auto revision = output.content.Revision();
  const auto& still = window.BuildRenderFrame();
  REQUIRE(still.damage.rects.empty());
  REQUIRE_FALSE(still.damage.full);
  REQUIRE(probe.calls == 1);

  probe.refresh = true;
  probe.intercept = [](ViewNode&, PaintInterceptContext& context) {
    REQUIRE_FALSE(context.IsSourceDirty());
    const auto& drawing = context.OriginalForeground();
    REQUIRE(&context.OriginalForeground() == &drawing);
    REQUIRE(drawing.Commands().size() == 1);
    REQUIRE(context.TryReuse());
    REQUIRE_THROWS_AS(context.ReplaceContent(), std::logic_error);
  };
  const auto& reused = window.BuildRenderFrame();
  REQUIRE(probe.calls == 2);
  REQUIRE(content == 0);
  REQUIRE(foreground == 1);
  REQUIRE(output.content.Revision() == revision);
  REQUIRE(output.foreground.Commands().empty());
  REQUIRE(reused.damage.rects.empty());
  REQUIRE_FALSE(window.LastCommit().next_frame_deadline);

  probe.refresh = true;
  probe.intercept = [](ViewNode&, PaintInterceptContext& context) {
    context.ReplaceForeground();
    const auto& original = context.OriginalContent();
    REQUIRE(&original == &context.OriginalContent());
    REQUIRE(std::holds_alternative<DrawTextCommand>(original.Commands().at(0)));
  };
  REQUIRE(FindText(window.BuildFrame(), "source"));
  REQUIRE(content == 1);
  REQUIRE(foreground == 1);
  REQUIRE(output.content.Revision() > revision);

  probe.scope = PaintScope::None;
  window.BuildRenderFrame();
  REQUIRE(content == 1);
  REQUIRE(foreground == 2);
  REQUIRE(output.foreground.Commands().size() == 1);
}

TEST_CASE("PaintInterceptionCanHideTheFocusRingWithoutLosingKeyboardFocus") {
  const Color color = Color::Rgb(22, 82, 150);
  Probe probe;
  paint_app = [&] {
    auto spec = HuxerLightThemeSpec();
    spec.interactions.focus_ring = FocusRing{color, 2, 3};
    return Theme {ThemeDefinition{spec}, Text("focus").With(Focusable{}, Inspect{probe})};
  };
  TestPlatform platform;
  UiWindow window{PaintApp, platform};
  window.SetWindowMetrics({.viewport = {120, 60}});
  window.BuildFrame();
  probe.intercept = [](ViewNode&, PaintInterceptContext& context) {
    REQUIRE(context.IsSourceDirty());
    REQUIRE(std::holds_alternative<DrawBorderCommand>(context.OriginalForeground().Commands().at(0)));
    context.ReplaceForeground();
  };
  window.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::Tab});
  const auto& hidden = window.BuildFrame();
  REQUIRE(FindText(hidden, "focus"));
  REQUIRE_FALSE(FindBorderWithColor(hidden, color));
  probe.scope = PaintScope::None;
  REQUIRE(FindBorderWithColor(window.BuildFrame(), color));
}

TEST_CASE("PaintInterceptionPlacesSurfaceBorderInOriginalForeground") {
  const Color fill_color = Color::Rgb(241, 245, 249);
  const Color border_color = Color::Rgb(100, 116, 139);
  const Color replacement_color = Color::Rgb(203, 213, 225);
  Probe probe;
  probe.scope = PaintScope::Self;
  paint_app = [&] {
    return Column {
      Text("body"),
    }.With(Frame{96, 48}, Background{fill_color}, Border{border_color, 1}, CornerRadius{8}, Inspect{probe});
  };
  probe.intercept = [&](ViewNode& node, PaintInterceptContext& context) {
    REQUIRE(context.OriginalContent().Commands().size() == 1);
    REQUIRE(std::holds_alternative<DrawRectCommand>(context.OriginalContent().Commands().at(0)));
    REQUIRE(context.OriginalForeground().Commands().size() == 1);
    REQUIRE(std::holds_alternative<DrawBorderCommand>(context.OriginalForeground().Commands().at(0)));
    context.ReplaceContent().DrawRect(node.Bounds(), replacement_color, node.ResolvedCornerRadii());
  };
  TestPlatform platform;
  UiWindow window{PaintApp, platform};
  window.SetWindowMetrics({.viewport = {120, 80}});
  const FlattenedScene& content_replaced = window.BuildFrame();
  REQUIRE(FindRectWithColor(content_replaced, replacement_color) != nullptr);
  REQUIRE(FindBorderWithColor(content_replaced, border_color) != nullptr);

  probe.refresh = true;
  probe.intercept = [&](ViewNode& node, PaintInterceptContext& context) {
    context.ReplaceSubtree().DrawRect(node.Bounds(), replacement_color, node.ResolvedCornerRadii());
  };
  const FlattenedScene& subtree_replaced = window.BuildFrame();
  REQUIRE(FindRectWithColor(subtree_replaced, replacement_color) != nullptr);
  REQUIRE(FindBorderWithColor(subtree_replaced, border_color) == nullptr);
  REQUIRE_FALSE(FindText(subtree_replaced, "body"));
}

TEST_CASE("PaintInterceptionSchedulesOutsideFramesAndRejectsIncompleteOutput") {
  Probe probe;
  paint_app = [&] { return Text("source").With(Inspect{probe}); };
  probe.intercept = [](ViewNode& node, PaintInterceptContext& context) {
    context.ReplaceContent().DrawRect(node.Bounds(), Color::Black());
  };
  TestPlatform platform;
  UiWindow window{PaintApp, platform};
  window.SetWindowMetrics({.viewport = {120, 60}});
  window.BuildFrame();
  const auto requests = platform.requested_frames;
  auto& extension = dynamic_cast<Inspect::Extension&>(*window.RootNode()->extensions.front().extension);
  extension.InvalidateInterceptedPaint();
  REQUIRE(platform.requested_frames > requests);
  probe.intercept = [](ViewNode&, PaintInterceptContext& context) {
    REQUIRE_FALSE(context.IsSourceDirty());
    context.ReplaceContent().PushTransform({});
  };
  REQUIRE_THROWS_AS(window.BuildFrame(), std::logic_error);
  probe.intercept = [](ViewNode&, PaintInterceptContext& context) {
    REQUIRE_FALSE(context.TryReuse());
  };
  REQUIRE(FindText(window.BuildFrame(), "source"));
}

TEST_CASE("PaintInterceptionReplacesWholeBranchesAndRetainsTheirMountedState") {
  int recorded = 0;
  Probe parent, child;
  auto texture = MakeTestExternalTexture({32, 24});
  bool hide = false;
  parent.intercept = [&](ViewNode& node, PaintInterceptContext& paint) {
    if (!hide) return;
    paint.ReplaceSubtree().DrawRect(node.Bounds(), Color::Black(), node.ResolvedCornerRadii());
    REQUIRE_THROWS_AS(paint.ReplaceForeground(), std::logic_error);
  };
  parent.scope = PaintScope::Self;
  paint_app = [&] {
    return Column {
      Canvas([&](PaintContext& paint, Size) {
        ++recorded;
        paint.DrawImage(texture, {0, 0, 32, 24});
      }).With(Frame{40, 30}, Inspect{child}),
      PlatformView("test/View").With(Frame{40, 30}),
    }.With(Inspect{parent}, CornerRadius(1000.0F));
  };
  TestPlatform platform;
  UiWindow window{PaintApp, platform};
  window.SetWindowMetrics({.viewport = {100, 80}});
  window.BuildFrame();
  const auto* root = window.RootNode();
  const auto id = root->children.front()->identity;
  REQUIRE(texture->IsActive());
  REQUIRE(detail::RenderSceneHasPlatformViews(&root->render_node));
  hide = true;
  parent.refresh = true;
  child.refresh = true;
  window.BuildFrame();
  REQUIRE_FALSE(texture->IsActive());
  REQUIRE_FALSE(detail::RenderSceneHasPlatformViews(&root->render_node));
  REQUIRE(root->render_node.children.empty());
  REQUIRE(root->render_node.foreground.Commands().empty());
  REQUIRE(root->ResolvedCornerRadii() == CornerRadii{40.0F});
  REQUIRE_FALSE(detail::CaptureRenderSubtree(*root->children.front()));
  REQUIRE_FALSE(detail::CaptureRenderSubtree(*root->children.front(), false));
  REQUIRE(child.calls == 1);
  REQUIRE(recorded == 1);
  parent.refresh = true;
  parent.intercept = [](ViewNode&, PaintInterceptContext& context) { REQUIRE(context.TryReuse()); };
  window.BuildFrame();
  REQUIRE(root->render_node.children.empty());
  REQUIRE(child.calls == 1);
  parent.scope = PaintScope::None;
  window.BuildFrame();
  REQUIRE(child.calls == 2);
  REQUIRE(recorded == 1);
  REQUIRE(root->children.front()->identity == id);
  REQUIRE(root->render_node.children.size() == 2);
  REQUIRE(texture->IsActive());
  REQUIRE(detail::RenderSceneHasPlatformViews(&root->render_node));
}

TEST_CASE("PaintInterceptionKeepsSharedTexturesActiveUntilTheLastOccurrenceIsReplaced") {
  auto texture = MakeTestExternalTexture({32, 24});
  Probe first, second;
  const auto image = [&](Probe& probe) {
    return Canvas([&](PaintContext& paint, Size) {
      paint.DrawImage(texture, {0, 0, 32, 24});
    }).With(Frame{32, 24}, Inspect{probe});
  };
  paint_app = [&] {
    return Row {
      image(first),
      image(second),
    };
  };
  TestPlatform platform;
  UiWindow window{PaintApp, platform};
  window.SetWindowMetrics({.viewport = {100, 60}});
  window.BuildRenderFrame();
  REQUIRE(texture->IsActive());
  first.refresh = true;
  first.intercept = [](ViewNode&, PaintInterceptContext& context) { context.ReplaceContent(); };
  window.BuildRenderFrame();
  REQUIRE(texture->IsActive());
  second.refresh = true;
  second.intercept = first.intercept;
  window.BuildRenderFrame();
  REQUIRE_FALSE(texture->IsActive());
  first.scope = PaintScope::None;
  window.BuildRenderFrame();
  REQUIRE(texture->IsActive());
}

class CountingPlatform final : public TestPlatform {
public:
  int layouts = 0;

  std::unique_ptr<detail::TextLayoutBackend> CreatePlatformTextLayout(
      const AttributedText& text, const TextStyle& style, float width, const TextLayoutOptions& options
  ) override {
    ++layouts;
    return TestPlatform::CreatePlatformTextLayout(text, style, width, options);
  }
};

TEST_CASE("PaintInterceptionUsesDisplayedLinesAndCommandCoordinates") {
  Probe probe;
  CountingPlatform platform;
  int recordings = 0;
  paint_app = [&] {
    return Column {
      Canvas([&](PaintContext& paint, Size) {
        ++recordings;
        paint.DrawText({2, 4, 20, 60}, "abc", TextStyle{}, {.vertical_align = TextVerticalAlign::Bottom}, {1, 2});
        paint.DrawRect({0, 0, 5, 5}, Color::Black());
      }).With(Frame{100, 80}),
      Text("Alignment.md").LineLimit(1).Overflow(TextOverflow::Ellipsis).With(Frame{.width = 40}),
    }.With(Inspect{probe});
  };
  probe.intercept = [&](ViewNode& node, PaintInterceptContext& context) {
    if (&node == &context.Root()) return;
    auto& output = context.ReplaceContent();
    const Drawing& source = context.OriginalContent();
    REQUIRE(&source == &context.OriginalContent());
    const auto layouts = platform.layouts;
    const auto lines = context.TextLineBounds(source, 0);
    if (source.Commands().size() > 1) {
      REQUIRE(lines == std::vector<Rect>{{3, 26, 20, 20}, {3, 46, 10, 20}});
      REQUIRE_THROWS_AS(context.TextLineBounds(source, 1), std::invalid_argument);
      REQUIRE_THROWS_AS(context.TextLineBounds(source, 2), std::invalid_argument);
      REQUIRE_THROWS_AS(context.TextLineBounds(Drawing{}, 0), std::invalid_argument);
    } else {
      REQUIRE(lines == std::vector<Rect>{{0, 0, 40, 20}});
      REQUIRE(platform.layouts == layouts);
    }
    for (Rect line : lines) output.DrawRect(line, Color::White());
  };
  UiWindow window{PaintApp, platform};
  window.SetWindowMetrics({.viewport = {120, 140}});
  window.BuildRenderFrame();
  REQUIRE(recordings == 1);
  const auto& children = window.RootNode()->children;
  REQUIRE(children.front()->render_node.content.Commands().size() == 2);
  REQUIRE(children.back()->render_node.content.Commands().size() == 1);
}

TEST_CASE("PaintInterceptionTracksKeyedTargetsMetadataAndSharedCaptures") {
  struct Block {
    using Value = bool;
  };
  Probe probe;
  bool block = true;
  bool reverse = false;
  bool enabled = true;
  std::string label = "A";
  paint_app = [&] {
    auto first = Text(label).LayoutValue<Block>(block).Key(1);
    auto second = Text("B").Key(2);
    View list = Column {
      reverse ? second : first,
      reverse ? first : second,
    };
    return enabled ? std::move(list).With(Inspect{probe}) : list;
  };
  int changes = 0;
  probe.intercept = [&](ViewNode& node, PaintInterceptContext& context) {
    const auto* marked = node.LayoutValue<Block>();
    if (!marked || context.TryReuse()) return;
    ++changes;
    if (*marked) context.ReplaceContent().DrawRect(node.Bounds(), Color::Black());
  };
  TestPlatform platform;
  UiWindow window{PaintApp, platform};
  window.SetWindowMetrics({.viewport = {120, 120}});
  REQUIRE_FALSE(FindText(window.BuildFrame(), "A"));
  auto& target = *window.RootNode()->children.front();
  const auto identity = target.identity;
  const auto revision = target.render_node.content.Revision();
  const auto capture = detail::CaptureRenderSubtree(target);
  REQUIRE(capture);
  REQUIRE(std::holds_alternative<DrawRectCommand>(capture->root->content.Commands().at(0)));
  REQUIRE(changes == 1);

  reverse = true;
  window.InvalidateRoot();
  REQUIRE_FALSE(FindText(window.BuildFrame(), "A"));
  REQUIRE(window.RootNode()->children.back()->identity == identity);
  REQUIRE(target.render_node.content.Revision() == revision);
  block = false;
  window.InvalidateRoot();
  REQUIRE(FindText(window.BuildFrame(), "A"));
  REQUIRE(changes == 2);
  block = true;
  window.InvalidateRoot();
  REQUIRE_FALSE(FindText(window.BuildFrame(), "A"));
  label = "C";
  window.InvalidateRoot();
  REQUIRE_FALSE(FindText(window.BuildFrame(), "C"));
  REQUIRE(changes == 4);
  enabled = false;
  window.InvalidateRoot();
  REQUIRE(FindText(window.BuildFrame(), "C"));
  REQUIRE(window.RootNode()->children.back()->identity == identity);
}

TEST_CASE("PaintInterceptionReusesGeometryAcrossAnimationAndVirtualItemMovement") {
  struct RowLines {
    std::vector<Rect> lines;
    bool lit = false;
  };
  CountingPlatform platform;
  Probe probe;
  ScrollController scroll;
  int extracted = 0;
  int redrawn = 0;
  int reused = 0;
  float highlight = -1.0F;
  paint_app = [&] {
    scroll = UseScrollController();
    return VirtualList(std::size_t{10000}, [](std::size_t index) {
      return Text(std::to_string(index)).Key(index);
    })
        .ItemExtent(20.0F)
        .CacheExtent(0.0F)
        .Controller(scroll)
        .With(Inspect{probe});
  };
  probe.intercept = [&](ViewNode& node, PaintInterceptContext& context) {
    if (&node == &context.Root()) return;
    auto& row = node.Cache<RowLines>();
    if (context.IsSourceDirty()) {
      ++extracted;
      row.lines = context.TextLineBounds(context.OriginalContent(), 0);
    }
    const bool lit = node.LocalToWindow({}).y == highlight;
    if (lit == row.lit && context.TryReuse()) {
      ++reused;
      return;
    }
    row.lit = lit;
    ++redrawn;
    context.ReplaceContent().DrawRect(row.lines.at(0), lit ? Color::White() : Color::Black());
  };
  UiWindow window{PaintApp, platform};
  window.SetWindowMetrics({.viewport = {120, 1600}});
  window.BuildRenderFrame();
  const int initial = extracted;
  const int layouts = platform.layouts;
  REQUIRE(initial >= 80);
  REQUIRE(initial < 100);
  REQUIRE(redrawn == initial);
  for (int frame = 0; frame < 8; ++frame) {
    highlight = 20.0F * frame;
    probe.refresh = true;
    window.BuildRenderFrame();
  }
  REQUIRE(extracted == initial);
  REQUIRE(redrawn == initial + 15);
  REQUIRE(reused == 8 * initial - 15);
  REQUIRE(platform.layouts == layouts);

  REQUIRE(scroll.ScrollTo(20.0F));
  window.BuildRenderFrame();
  REQUIRE(extracted == initial + 1);
  REQUIRE(redrawn == initial + 18);
  REQUIRE(reused > 8 * initial - 15);
  REQUIRE(scroll.ScrollTo(10000.0F));
  window.BuildRenderFrame();
  REQUIRE(extracted >= initial * 2);
  REQUIRE(extracted < initial * 3);
}

} // namespace
} // namespace huxerui::test
