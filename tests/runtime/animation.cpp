#include "runtime_test_support.h"

#include <algorithm>
#include <limits>
#include <memory>
#include <unordered_set>

#include "components/indication_internal.h"
#include "runtime/transition_internal.h"

namespace huxerui::test {
namespace {

State<bool> scene_transition_changed;
State<bool> scene_transition_anchor_visible;
std::optional<ViewHandle> scene_target;
State<bool> platform_scene_transition_changed;
State<bool> synchronized_transition_selected;
std::optional<SceneTransitionHandle> interaction_scene_transition;

View SynchronizedTransitionApp() {
  auto selected = UseState(false);
  synchronized_transition_selected = selected;
  return Stack {}.With(
      Frame{100.0F, 50.0F},
      ViewMotion{AnimateTo(selected ? 1.0F : 0.0F, TweenSpec{1.0, Easing::Linear})}
          .Opacity(0.5F, 1.0F)
          .Offset({-10.0F, 0.0F}, {})
  );
}

View SceneTransitionApp() {
  auto changed = UseState(false);
  scene_transition_changed = changed;
  auto transition = UseSceneTransition();
  interaction_scene_transition = transition;
  return Column {
    Button("Change")
        .OnClick([transition, changed] {
          transition.RunFromCurrentInteraction(
              Transition{CircularRevealTransition{}, TweenSpec{0.36, Easing::EaseInOut}},
              [changed] { changed = true; });
        })
        .With(Frame{80.0F, 40.0F}),
    Text(changed ? "new" : "old"),
  };
}

View PlatformSceneTransitionApp() {
  auto changed = UseState(false);
  platform_scene_transition_changed = changed;
  auto transition = UseSceneTransition();
  auto target = UseViewHandle();
  return Column {
    Button("Change")
        .OnClick([transition, target, changed] {
          transition.RunFromView(target, Transition{CircularRevealTransition{}, TweenSpec{0.36, Easing::EaseInOut}},
                                 [changed] { changed = true; });
        })
        .With(target, Frame{80.0F, 40.0F}),
    Stack {
      huxerui::PlatformView("test/View").With(Frame{80.0F, 40.0F}),
      Text(changed ? "new" : "old"),
    },
  };
}

View SceneTransitionAnchorLifecycleApp() {
  auto visible = UseState(true);
  scene_transition_anchor_visible = visible;
  interaction_scene_transition = UseSceneTransition();
  scene_target = UseViewHandle();
  View anchor = Stack {};
  if (visible.Get()) {
    anchor = std::move(anchor).With(*scene_target);
  }
  return anchor;
}

View DuplicateSceneTransitionAnchorApp() {
  auto target = UseViewHandle();
  return Row {
    Stack {}.With(target),
    Stack {}.With(target),
  };
}

View UndampedSceneTransitionApp() {
  auto transition = UseSceneTransition();
  return Button("Change").OnClick([transition] {
    transition.Run(Transition{FadeTransition{}, SpringSpec{.damping_ratio = 0.0F}}, [] {});
  });
}

} // namespace

TEST_CASE("ViewMotionProjectsOneProgressOntoPresentationProperties") {
  TestPlatform platform;
  UiWindow runtime{SynchronizedTransitionApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  runtime.BuildRenderFrame();
  REQUIRE(runtime.RootNode()->render_node.opacity == Catch::Approx(0.5F));
  REQUIRE(runtime.RootNode()->render_node.transform.translate_x == Catch::Approx(-10.0F));

  synchronized_transition_selected = true;
  runtime.BuildRenderFrame();
  platform.AdvanceTime(0.5);
  runtime.BuildRenderFrame();
  REQUIRE(runtime.RootNode()->render_node.opacity == Catch::Approx(0.75F));
  REQUIRE(runtime.RootNode()->render_node.transform.translate_x == Catch::Approx(-5.0F));
}

TEST_CASE("ViewMotion and presentation effects share a pure single-view sample") {
  struct Lift {
    float distance = 12.0F;

    TransitionSample Evaluate(const TransitionContext& context) const {
      TransitionSample sample;
      sample.transform.translate_y = distance * (1.0F - context.progress);
      sample.opacity = context.progress;
      return sample;
    }

    bool operator==(const Lift&) const = default;
  };

  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    return Stack {}.With(Frame{80.0F, 40.0F}, ViewMotion{0.25F, Lift{}});
  }, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  runtime.BuildRenderFrame();
  REQUIRE(runtime.RootNode()->render_node.transform.translate_y == Catch::Approx(9.0F));
  REQUIRE(runtime.RootNode()->render_node.opacity == Catch::Approx(0.25F));

  detail::LayerTransitionState layer;
  layer.motion.enter = PresentationEffect{Lift{}, TweenSpec{1.0, Easing::Linear}};
  REQUIRE(layer.Advance({.timestamp = 0.0}));
  REQUIRE(layer.Advance({.timestamp = 0.25}));
  const auto sample = layer.Sample(*runtime.RootNode(), {});
  CHECK(sample.transform == runtime.RootNode()->render_node.transform);
  CHECK(sample.opacity == runtime.RootNode()->render_node.opacity);
  CHECK(layer.motion.enter == PresentationEffect{Lift{}, TweenSpec{1.0, Easing::Linear}});
  CHECK_FALSE(layer.motion.enter == PresentationEffect{Lift{6.0F}, TweenSpec{1.0, Easing::Linear}});
  CHECK_THROWS_AS((ViewMotion{0.2F, Lift{}}.Opacity(0.0F, 1.0F)), std::invalid_argument);
  CHECK_THROWS_AS((PresentationEffect{Lift{}, SnapSpec{}}.Scale(0.9F)), std::invalid_argument);
}

TEST_CASE("ViewMotion preserves spring overshoot in geometry while bounding opacity") {
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    const auto selected = UseState(false);
    synchronized_transition_selected = selected;
    return Stack {}.With(
        Frame{80.0F, 40.0F},
        ViewMotion{AnimateTo(selected ? 1.0F : 0.0F, SpringSpec{100.0F, 0.25F})}
            .Opacity(0.0F, 1.0F)
            .Offset({}, {20.0F, 0.0F})
    );
  }, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 100.0F}});
  runtime.BuildRenderFrame();
  synchronized_transition_selected = true;
  runtime.BuildRenderFrame();
  platform.AdvanceTime(0.3);
  runtime.BuildRenderFrame();
  CHECK(runtime.RootNode()->render_node.transform.translate_x > 20.0F);
  CHECK(runtime.RootNode()->render_node.opacity == 1.0F);
}

TEST_CASE("SceneTransitionPublishesFrozenAndLiveSceneComposition") {
  TestPlatform platform;
  UiWindow runtime{SceneTransitionApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  const RenderFrame& initial = runtime.BuildRenderFrame();
  REQUIRE(initial.scene.root != nullptr);
  const std::uint64_t live_root_identity = initial.scene.root->id;

  ClickAt(runtime, {20.0F, 20.0F});
  REQUIRE(scene_transition_changed.Get());
  const RenderFrame& transition = runtime.BuildRenderFrame();
  REQUIRE(transition.damage.full);
  REQUIRE(transition.scene.root != nullptr);
  REQUIRE(transition.scene.root->id == std::numeric_limits<std::uint64_t>::max());
  REQUIRE(transition.scene.root->children.size() == 2);
  REQUIRE(transition.scene.root->children[1]->child_clips.size() == 1);
  const auto* reveal =
      std::get_if<PushPathClipCommand>(&transition.scene.root->children[1]->child_clips.front());
  REQUIRE(reveal != nullptr);
  REQUIRE(reveal->path.Bounds() == Rect{20.0F, 20.0F, 0.0F, 0.0F});

  platform.AdvanceTime(0.5);
  const RenderFrame& completed = runtime.BuildRenderFrame();
  REQUIRE(completed.damage.full);
  REQUIRE(completed.scene.root != nullptr);
  REQUIRE(completed.scene.root->id == live_root_identity);
}

TEST_CASE("SceneTransitionRequiresASynchronousInteractionForImplicitOrigin") {
  TestPlatform platform;
  UiWindow runtime{SceneTransitionApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  runtime.BuildRenderFrame();

  REQUIRE(interaction_scene_transition.has_value());
  REQUIRE_THROWS_AS(interaction_scene_transition->RunFromCurrentInteraction(
      Transition{CircularRevealTransition{}, TweenSpec{0.36, Easing::EaseInOut}}, [] {}), std::logic_error);
}

TEST_CASE("SceneTransitionReplacementKeepsTheNewTreeAuthoritative") {
  TestPlatform platform;
  UiWindow runtime{SceneTransitionApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  const std::uint64_t live_root_identity = runtime.BuildRenderFrame().scene.root->id;

  ClickAt(runtime, {20.0F, 20.0F});
  runtime.BuildRenderFrame();
  platform.AdvanceTime(0.1);
  runtime.BuildRenderFrame();
  REQUIRE(interaction_scene_transition.has_value());
  interaction_scene_transition->Run(Transition{FadeTransition{}, TweenSpec{0.22, Easing::EaseInOut}},
                                    [] { scene_transition_changed = false; });
  const RenderFrame& replacement = runtime.BuildRenderFrame();
  REQUIRE(replacement.damage.full);
  REQUIRE(replacement.scene.root->children.size() == 2);
  REQUIRE_FALSE(scene_transition_changed.Get());

  platform.AdvanceTime(0.5);
  REQUIRE(runtime.BuildRenderFrame().scene.root->id == live_root_identity);
  REQUIRE(FindText(runtime.BuildFrame(), "old") != nullptr);
  REQUIRE(FindText(runtime.BuildFrame(), "new") == nullptr);
}

TEST_CASE("SceneTransitionRetainedHandleRejectsRequestsAfterRuntimeDestruction") {
  TestPlatform platform;
  {
    UiWindow runtime{SceneTransitionApp, platform};
    runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
    runtime.BuildRenderFrame();
    ClickAt(runtime, {20.0F, 20.0F});
    runtime.BuildRenderFrame();
  }

  REQUIRE(interaction_scene_transition.has_value());
  bool mutated = false;
  REQUIRE_THROWS_AS(interaction_scene_transition->Run(
      Transition{FadeTransition{}, TweenSpec{0.22, Easing::EaseInOut}}, [&] { mutated = true; }), std::logic_error);
  REQUIRE_FALSE(mutated);
}

TEST_CASE("SceneTransitionCancelsWhenViewportChanges") {
  TestPlatform platform;
  UiWindow runtime{SceneTransitionApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  const std::uint64_t live_root_identity = runtime.BuildRenderFrame().scene.root->id;

  ClickAt(runtime, {20.0F, 20.0F});
  runtime.SetWindowMetrics({.viewport = {320.0F, 200.0F}});
  const RenderFrame& frame = runtime.BuildRenderFrame();
  REQUIRE(frame.scene.root != nullptr);
  REQUIRE(frame.scene.root->id == live_root_identity);
}

TEST_CASE("SceneTransitionPaintsFrozenFallbackAboveLivePlatformViewScene") {
  TestPlatform platform;
  UiWindow runtime{PlatformSceneTransitionApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  const RenderFrame& initial = runtime.BuildRenderFrame();
  REQUIRE(initial.scene.root != nullptr);
  const std::uint64_t live_root_identity = initial.scene.root->id;

  ClickAt(runtime, {20.0F, 20.0F});
  REQUIRE(platform_scene_transition_changed.Get());
  const RenderFrame& transition = runtime.BuildRenderFrame();
  REQUIRE(transition.scene.root != nullptr);
  REQUIRE(transition.scene.root->children.size() == 2);
  REQUIRE(transition.scene.root->children[0]->id == live_root_identity);
  REQUIRE(transition.scene.root->children[1]->id == std::numeric_limits<std::uint64_t>::max() - 1);
}

TEST_CASE("SceneTransitionAnchorCanUnmountAndMountAgain") {
  TestPlatform platform;
  UiWindow runtime{SceneTransitionAnchorLifecycleApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  runtime.BuildRenderFrame();

  scene_transition_anchor_visible = false;
  runtime.BuildRenderFrame();
  const Transition effect{CircularRevealTransition{}, TweenSpec{0.36}};
  int mutations = 0;
  REQUIRE_THROWS_AS(interaction_scene_transition->RunFromView(*scene_target, effect, [&] { ++mutations; }),
                    std::logic_error);
  REQUIRE(mutations == 0);
  scene_transition_anchor_visible = true;
  runtime.BuildRenderFrame();
  interaction_scene_transition->RunFromView(*scene_target, effect, [&] {
    ++mutations;
    scene_transition_anchor_visible = false;
  });
  REQUIRE(mutations == 1);
  REQUIRE_NOTHROW(runtime.BuildRenderFrame());
}

TEST_CASE("SceneTransitionAnchorRejectsSimultaneousMounts") {
  TestPlatform platform;
  UiWindow runtime{DuplicateSceneTransitionAnchorApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  REQUIRE_THROWS_AS(runtime.BuildRenderFrame(), std::logic_error);
}

TEST_CASE("SceneTransitionRejectsAnUndampedSpring") {
  TestPlatform platform;
  UiWindow runtime{UndampedSceneTransitionApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  runtime.BuildRenderFrame();

  REQUIRE_THROWS_AS(ClickAt(runtime, {20.0F, 20.0F}), std::invalid_argument);
}

namespace {
struct ClippedSceneEffect {
  TransitionFrame Evaluate(const TransitionContext& context) const {
    auto frame = FadeTransition{}.Evaluate(context);
    frame.order = TransitionOrder::OutgoingAbove;
    frame.outgoing.clip = ClipShape::Rectangle({10.0F, 20.0F, 80.0F, 60.0F});
    frame.incoming.transform.translate_x = 30.0F * (1.0F - context.progress);
    return frame;
  }

  bool operator==(const ClippedSceneEffect&) const = default;
};

struct RecursiveSceneEffect {
  TransitionFrame Evaluate(const TransitionContext&) const {
    interaction_scene_transition->Run(Transition{}, [] {});
    return {};
  }

  bool operator==(const RecursiveSceneEffect&) const = default;
};

struct FailingSceneEffect {
  TransitionFrame Evaluate(const TransitionContext& context) const {
    if (context.progress > 0.0F) { throw std::invalid_argument("HuxerUI test effect failure"); }
    return FadeTransition{}.Evaluate(context);
  }

  bool operator==(const FailingSceneEffect&) const = default;
};
}

TEST_CASE("SceneTransitionEvaluatesCustomClipsTransformsAndOrder") {
  TestPlatform platform;
  UiWindow runtime{SceneTransitionApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  runtime.BuildRenderFrame();
  interaction_scene_transition->Run(Transition{ClippedSceneEffect{}, TweenSpec{1.0, Easing::Linear}}, [] {});
  runtime.BuildRenderFrame();
  platform.AdvanceTime(0.5);
  const auto* composite = runtime.BuildRenderFrame().scene.root;
  REQUIRE(composite->children.size() == 2);
  const auto* incoming = composite->children[0];
  const auto* outgoing = composite->children[1];
  REQUIRE(incoming->children_transform.translate_x == Catch::Approx(15.0F));
  REQUIRE(incoming->opacity == Catch::Approx(0.5F));
  REQUIRE(outgoing->child_clips.size() == 1);
  REQUIRE(std::get<PushClipCommand>(outgoing->child_clips[0]).rect == Rect{10.0F, 20.0F, 80.0F, 60.0F});
}

TEST_CASE("SceneTransitionRejectsReentryAndPreservesWritesOnMutationFailure") {
  TestPlatform platform;
  UiWindow runtime{SceneTransitionApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  runtime.BuildRenderFrame();
  bool inner_mutation = false;
  REQUIRE_THROWS_AS(interaction_scene_transition->Run(Transition{}, [&] {
    scene_transition_changed = true;
    interaction_scene_transition->Run(Transition{}, [&] { inner_mutation = true; });
  }), std::logic_error);
  REQUIRE(scene_transition_changed.Get());
  REQUIRE_FALSE(inner_mutation);
  REQUIRE_THROWS_AS(interaction_scene_transition->Run(
      Transition{RecursiveSceneEffect{}, TweenSpec{}}, [] {}), std::logic_error);
  REQUIRE_NOTHROW(runtime.BuildRenderFrame());
  REQUIRE_NOTHROW(interaction_scene_transition->Run(Transition{}, [] {}));
}

TEST_CASE("SceneTransitionValidatesOriginBeforeMutationAndRecoversFromEffectFailure") {
  TestPlatform platform;
  UiWindow runtime{SceneTransitionApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  runtime.BuildRenderFrame();
  bool mutated = false;
  REQUIRE_THROWS_AS(interaction_scene_transition->Run(
      Transition{CircularRevealTransition{}, TweenSpec{}}, [&] { mutated = true; }), std::logic_error);
  REQUIRE_FALSE(mutated);
  interaction_scene_transition->Run(Transition{FailingSceneEffect{}, TweenSpec{1.0}}, [] {
    scene_transition_changed = true;
  });
  runtime.BuildRenderFrame();
  platform.AdvanceTime(0.1);
  REQUIRE_THROWS_AS(runtime.BuildRenderFrame(), std::invalid_argument);
  REQUIRE(scene_transition_changed.Get());
  REQUIRE_NOTHROW(runtime.BuildRenderFrame());
}

TEST_CASE("SceneTransitionReplacesCommittedVisualAcrossSameFrameRequests") {
  TestPlatform platform;
  UiWindow runtime{SceneTransitionApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  const auto identity = runtime.BuildRenderFrame().scene.root->id;
  const Transition effect{FadeTransition{}, TweenSpec{1.0}};
  int mutations = 0;
  for (int index = 0; index < 4; ++index) {
    interaction_scene_transition->Run(effect, [&] {
      ++mutations;
      scene_transition_changed = !scene_transition_changed.Get();
    });
    interaction_scene_transition->Run(effect, [&] { ++mutations; });
    const auto* root = runtime.BuildRenderFrame().scene.root;
    REQUIRE(root->id != identity);
  }
  REQUIRE(mutations == 8);
  interaction_scene_transition->Run(Transition{}, [] {});
  interaction_scene_transition->Run(effect, [] {});
  REQUIRE(runtime.BuildRenderFrame().scene.root->id == identity);
}

TEST_CASE("SceneTransitionReducedMotionRunsMutationWithoutRetainingVisuals") {
  TestPlatform platform;
  UiWindow runtime([]() -> View {
    auto theme = HuxerLightThemeSpec();
    theme.motion.reduced_motion = true;
    return HuxerTheme{theme, Scope(SceneTransitionApp)};
  }, platform);
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  const auto identity = runtime.BuildRenderFrame().scene.root->id;
  interaction_scene_transition->Run(Transition{ClippedSceneEffect{}, TweenSpec{10.0}}, [] {
    scene_transition_changed = true;
  });
  REQUIRE(scene_transition_changed.Get());
  REQUIRE(runtime.BuildRenderFrame().scene.root->id == identity);
}

namespace {

State<int> presentation_test_order;
State<bool> presentation_test_visible;
State<bool> presentation_test_modifier;
State<bool> presentation_test_reordered;
int presentation_test_clicked = 0;

struct TestNodePresentation {
  int order = 0;
  std::vector<ClipShape> clips;

  static const detail::ModifierDescriptor& Descriptor();

  bool operator==(const TestNodePresentation&) const = default;
};

class TestNodePresentationExtension final : public NodeExtension {
public:
  TestNodePresentationExtension(ViewNode& node, const TestNodePresentation& value) { Update(node, value); }

  void Update(ViewNode&, const TestNodePresentation& value) { value_ = value; }

  FrameResult OnFrame(ViewNode& node, const FrameInfo&) override {
    auto& presentation = static_cast<detail::MountedNode&>(node).presentation;
    presentation.z_index = value_.order;
    presentation.children_clips.insert(presentation.children_clips.end(), value_.clips.begin(), value_.clips.end());
    return {};
  }

private:
  TestNodePresentation value_;
};

const detail::ModifierDescriptor& TestNodePresentation::Descriptor() {
  return detail::ModifierDescriptorFor<TestNodePresentation, TestNodePresentationExtension>();
}

std::vector<std::string> PaintedLabels(const FlattenedScene& scene) {
  std::vector<std::string> labels;
  for (const auto& command : scene.Commands()) {
    if (const auto* text = std::get_if<DrawTextCommand>(&command)) {
      labels.emplace_back(text->text.PlainText());
    }
  }
  return labels;
}

} // namespace

TEST_CASE("NodePresentationKeepsStableSiblingPaintAndHitOrderAcrossUpdates") {
  TestPlatform platform;
  presentation_test_clicked = 0;
  UiWindow runtime([]() -> View {
    auto order = UseState(2);
    auto visible = UseState(true);
    auto modifier = UseState(true);
    auto reordered = UseState(false);
    presentation_test_reordered = reordered;
    presentation_test_order = order;
    presentation_test_visible = visible;
    presentation_test_modifier = modifier;
    std::vector<View> children;
    if (visible.Get()) {
      View first = Text("First").With(Frame{100.0F, 40.0F})
          .OnClick([] { presentation_test_clicked = 1; }).Key("first");
      if (modifier.Get()) {
        first = std::move(first).With(TestNodePresentation{order.Get()});
      }
      children.push_back(std::move(first));
    }
    children.push_back(Text("Second").With(Frame{100.0F, 40.0F})
        .OnClick([] { presentation_test_clicked = 2; }).Key("second"));
    children.push_back(Text("Third").With(Frame{100.0F, 40.0F})
        .OnClick([] { presentation_test_clicked = 3; }).Key("third"));
    if (reordered.Get()) {
      std::swap(children[children.size() - 2], children.back());
    }
    return Stack{std::move(children)};
  }, platform);
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  REQUIRE(PaintedLabels(runtime.BuildFrame()) == std::vector<std::string>{"Second", "Third", "First"});
  ClickAt(runtime, {20.0F, 20.0F});
  REQUIRE(presentation_test_clicked == 1);
  presentation_test_reordered = true;
  REQUIRE(PaintedLabels(runtime.BuildFrame()) == std::vector<std::string>{"Third", "Second", "First"});
  ClickAt(runtime, {20.0F, 20.0F});
  REQUIRE(presentation_test_clicked == 1);
  presentation_test_reordered = false;
  presentation_test_order = 0;
  REQUIRE(PaintedLabels(runtime.BuildFrame()) == std::vector<std::string>{"First", "Second", "Third"});
  ClickAt(runtime, {20.0F, 20.0F});
  REQUIRE(presentation_test_clicked == 3);
  presentation_test_order = 2;
  runtime.BuildFrame();
  presentation_test_modifier = false;
  REQUIRE(PaintedLabels(runtime.BuildFrame()) == std::vector<std::string>{"First", "Second", "Third"});
  ClickAt(runtime, {20.0F, 20.0F});
  REQUIRE(presentation_test_clicked == 3);
  presentation_test_modifier = true;
  runtime.BuildFrame();
  presentation_test_visible = false;
  REQUIRE(PaintedLabels(runtime.BuildFrame()) == std::vector<std::string>{"Second", "Third"});
  ClickAt(runtime, {20.0F, 20.0F});
  REQUIRE(presentation_test_clicked == 3);
}

TEST_CASE("NodePresentationIntersectsShapeClipsForPointerAndWindowHitTesting") {
  TestPlatform platform;
  presentation_test_clicked = 0;
  UiWindow pointer_runtime([]() -> View {
    const TestNodePresentation rectangle{0, {ClipShape::Rectangle({0.0F, 0.0F, 50.0F, 100.0F})}};
    const TestNodePresentation circle{0, {ClipShape::Circle({50.0F, 50.0F}, 30.0F)}};
    return Stack {
      Text("Click").With(Frame{100.0F, 100.0F}).OnClick([] { ++presentation_test_clicked; }),
    }.With(rectangle, circle);
  }, platform);
  pointer_runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  pointer_runtime.BuildFrame();
  ClickAt(pointer_runtime, {40.0F, 50.0F});
  REQUIRE(presentation_test_clicked == 1);
  ClickAt(pointer_runtime, {60.0F, 50.0F});
  ClickAt(pointer_runtime, {5.0F, 5.0F});
  REQUIRE(presentation_test_clicked == 1);

  TestPlatform drag_platform{platform.platform_resources};
  UiWindow drag_runtime([]() -> View {
    const TestNodePresentation rectangle{0, {ClipShape::Rectangle({0.0F, 0.0F, 50.0F, 100.0F})}};
    const TestNodePresentation circle{0, {ClipShape::Circle({50.0F, 50.0F}, 30.0F)}};
    return Stack {
      Text("Drag").With(Frame{100.0F, 100.0F}, WindowDragRegion{}),
    }.With(rectangle, circle, Offset{Point{10.0F, 0.0F}});
  }, drag_platform);
  drag_runtime.SetWindowMetrics({
      .viewport = {120.0F, 100.0F},
      .title_bar = WindowTitleBarMetrics{.height = 100.0F},
  });
  drag_runtime.BuildFrame();
  REQUIRE(drag_runtime.IsWindowDragRegion({50.0F, 50.0F}));
  REQUIRE_FALSE(drag_runtime.IsWindowDragRegion({70.0F, 50.0F}));
  REQUIRE_FALSE(drag_runtime.IsWindowDragRegion({15.0F, 5.0F}));
}

namespace {

struct SplitSceneEffect {
  TransitionFrame Evaluate(const TransitionContext& context) const {
    TransitionFrame frame;
    frame.order = TransitionOrder::OutgoingAbove;
    const Rect bounds = context.bounds;
    frame.outgoing.fragments = {
      TransitionFragment{
          .source_clip = ClipShape::Rectangle({bounds.x, bounds.y, bounds.width * 0.5F, bounds.height}),
          .transform = Transform2D{1.0F, 0.0F, 0.0F, 1.0F, -context.progress * 40.0F, 0.0F},
      },
      TransitionFragment{
          .source_clip = ClipShape::Rectangle({bounds.x + bounds.width * 0.5F, bounds.y,
                                             bounds.width * 0.5F, bounds.height}),
          .transform = Transform2D{1.0F, 0.0F, 0.0F, 1.0F, context.progress * 40.0F, 0.0F},
      },
    };
    return frame;
  }

  void Paint(PaintContext& paint, const TransitionContext& context) const {
    paint.DrawRect({context.progress * 100.0F, 0.0F, 5.0F, 5.0F}, Color::White());
  }

  bool operator==(const SplitSceneEffect&) const = default;
};

struct FailingScenePainter {
  bool preflight = true;
  TransitionFrame Evaluate(const TransitionContext& context) const { return FadeTransition{}.Evaluate(context); }

  void Paint(PaintContext&, const TransitionContext& context) const {
    if (preflight || context.progress > 0.0F) { throw std::invalid_argument("HuxerUI test paint failure"); }
  }

  bool operator==(const FailingScenePainter&) const = default;
};

std::vector<std::uint64_t> UniqueRenderIdentities(const RenderNode& root) {
  std::vector<std::uint64_t> identities;
  std::unordered_set<std::uint64_t> seen;
  const auto visit = [&](auto&& self, const RenderNode& node) -> void {
    REQUIRE(seen.insert(node.id).second);
    identities.push_back(node.id);
    for (const RenderNode* child : node.children) { if (child) { self(self, *child); } }
  };
  visit(visit, root);
  return identities;
}

}

TEST_CASE("SceneFragmentsRetainUniqueStableInstancesAndSynchronizedDecorations") {
  TestPlatform platform;
  UiWindow runtime{SceneTransitionApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  runtime.BuildRenderFrame();
  interaction_scene_transition->Run(Transition{SplitSceneEffect{}, TweenSpec{1.0, Easing::Linear}}, [] {
    scene_transition_changed = true;
  });
  const RenderNode* root = runtime.BuildRenderFrame().scene.root;
  const auto identities = UniqueRenderIdentities(*root);
  platform.AdvanceTime(0.25);
  root = runtime.BuildRenderFrame().scene.root;
  REQUIRE(UniqueRenderIdentities(*root) == identities);
  const auto* outgoing = root->children.back();
  REQUIRE(outgoing->children.size() == 2);
  REQUIRE(outgoing->children[0]->transform.translate_x == Catch::Approx(-10.0F));
  REQUIRE(outgoing->children[1]->transform.translate_x == Catch::Approx(10.0F));
  REQUIRE(std::get<PushClipCommand>(outgoing->children[0]->child_clips.front()).rect ==
          Rect{0.0F, 0.0F, 120.0F, 160.0F});
  REQUIRE(std::get<DrawRectCommand>(root->foreground.Commands()[1]).rect.x == Catch::Approx(25.0F));
  const auto revision = root->foreground.Revision();
  REQUIRE(runtime.BuildRenderFrame().scene.root->foreground.Revision() == revision);
  platform.AdvanceTime(0.25);
  root = runtime.BuildRenderFrame().scene.root;
  REQUIRE(root->foreground.Revision() > revision);
  REQUIRE(std::get<DrawRectCommand>(root->foreground.Commands()[1]).rect.x == Catch::Approx(50.0F));
  platform.AdvanceTime(1.0);
  REQUIRE(ContainsText(runtime.BuildFrame(), "new"));
  REQUIRE_FALSE(ContainsText(runtime.BuildFrame(), "old"));
}

TEST_CASE("SceneDecorationFailureValidatesBeforeMutationAndReleasesActiveVisuals") {
  TestPlatform platform;
  UiWindow runtime{SceneTransitionApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  runtime.BuildRenderFrame();
  bool mutated = false;
  REQUIRE_THROWS_AS(interaction_scene_transition->Run(
      Transition{FailingScenePainter{}, TweenSpec{1.0}}, [&] { mutated = true; }), std::invalid_argument);
  REQUIRE_FALSE(mutated);
  interaction_scene_transition->Run(
      Transition{FailingScenePainter{false}, TweenSpec{1.0}}, [] { scene_transition_changed = true; });
  runtime.BuildRenderFrame();
  platform.AdvanceTime(0.1);
  REQUIRE_THROWS_AS(runtime.BuildRenderFrame(), std::invalid_argument);
  REQUIRE(ContainsText(runtime.BuildFrame(), "new"));
  REQUIRE_FALSE(ContainsText(runtime.BuildFrame(), "old"));
}

TEST_CASE("FragmentCopiesAndFrozenScenesPreserveOutputBeyondFormerRetentionLimits") {
  std::vector<RenderNode> chain(257);
  for (std::size_t index = 0; index < chain.size(); ++index) {
    chain[index].id = index + 1;
    if (index + 1 < chain.size()) { chain[index].children.push_back(&chain[index + 1]); }
  }
  RenderNode& source = chain.front();
  const RenderClip clip = PushClipCommand{Rect{0.0F, 0.0F, 100.0F, 100.0F}};
  source.child_clips.assign(256, clip);
  PaintContext paint{source.content, {0.0F, 0.0F, 100.0F, 100.0F}};
  for (int index = 0; index < 2100; ++index) { paint.DrawRect(paint.Bounds(), Color::White()); }
  paint.Finish();
  const std::vector<const RenderNode*> sources{&source};
  const std::vector<TransitionFragment> fragments(65);
  detail::FragmentRenderGroup group;
  group.Update(sources, fragments);
  REQUIRE(group.roots.size() == fragments.size());
  REQUIRE(group.nodes.size() == (chain.size() + 1) * fragments.size());
  for (const RenderNode* fragment : group.roots) {
    REQUIRE(fragment->children.front()->content.Commands().size() == 2100);
    REQUIRE(fragment->children.front()->child_clips.size() == 256);
  }
  RenderNode composite;
  composite.id = 1000;
  composite.children = group.roots;
  const auto frozen = detail::FreezeRenderScene(&composite);
  REQUIRE(frozen);
  REQUIRE(frozen->nodes.size() == group.nodes.size() + 1);
  REQUIRE(UniqueRenderIdentities(*frozen->root).size() == frozen->nodes.size());
  group.Update(sources, {});
  REQUIRE(group.roots == sources);
  REQUIRE(group.nodes.empty());
  group.Clear();
  REQUIRE(group.roots.empty());
  REQUIRE(group.nodes.empty());
}

TEST_CASE("SceneFragmentReplacementKeepsIdentitiesUniqueAndReleasesVisualsOnCompletion") {
  TestPlatform platform;
  UiWindow runtime{SceneTransitionApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 160.0F}});
  const auto live_identity = runtime.BuildRenderFrame().scene.root->id;
  const Transition effect{SplitSceneEffect{}, TweenSpec{1.0}};
  std::size_t previous_size = 0;
  for (int index = 0; index < 4; ++index) {
    interaction_scene_transition->Run(effect, [] { scene_transition_changed = !scene_transition_changed.Get(); });
    const RenderNode* root = runtime.BuildRenderFrame().scene.root;
    REQUIRE(root->id != live_identity);
    const auto size = UniqueRenderIdentities(*root).size();
    REQUIRE(size > previous_size);
    previous_size = size;
  }
  platform.AdvanceTime(2.0);
  REQUIRE(runtime.BuildRenderFrame().scene.root->id == live_identity);
}

namespace {

State<bool> animation_target;
State<bool> transform_animation_target;
int indication_clicks = 0;
int transformed_clicks = 0;
State<bool> show_modifier_branch;

View AnimationApp() {
  animation_target = UseState(false);
  const bool moved = animation_target.Get();
  return Text("animated")
      .With(
          Offset{AnimateTo(Point{moved ? 100.0F : 0.0F, 0.0F}, TweenSpec{1.0, Easing::Linear})},
          Opacity{AnimateTo(moved ? 0.0F : 1.0F, TweenSpec{1.0, Easing::Linear})}
      );
}

View TransformAnimationApp() {
  transform_animation_target = UseState(false);
  const bool transformed = transform_animation_target.Get();
  return Stack {
    Text("transform")
        .With(
            huxerui::Frame{80.0F, 40.0F},
            Scale{AnimateTo(transformed ? 2.0F : 1.0F, TweenSpec{1.0, Easing::Linear})},
            Rotation{AnimateTo(transformed ? 90.0F : 0.0F, TweenSpec{1.0, Easing::Linear})}
        ),
  };
}

View TransformedHitTestApp() {
  return Stack {
    Button("transformed").With(huxerui::Frame{80.0F, 40.0F}, Scale{1.5F}, Rotation{45.0F}).OnClick([] {
      ++transformed_clicks;
    }),
  };
}

View IndicationApp() {
  return Button("press").OnClick([] { ++indication_clicks; });
}

View PresentedIndicationApp() {
  return Stack {
    Button("presented").With(huxerui::Frame{80.0F, 40.0F}, Offset{Point{50.0F, 0.0F}}, Opacity{0.5F}).OnClick([] {}),
  };
}

View ExplicitIndicationApp() {
  return Button("explicit").OnClick([] { ++indication_clicks; }).With(huxerui::Indication{});
}

constexpr Color surface_hover_color = Color::Rgb(50, 80, 160);
constexpr Color default_foreground = Color::Rgb(150, 30, 60);
State<bool> alternate_surface;
bool configure_feedback = true;
bool click_before_surface = false;
bool use_built_in_button = false;

struct SurfaceFeedback {
  void Configure(ModifierContext& context) const {
    context.Apply(Indication{.hover = IndicationLayer{.fill = surface_hover_color, .enter = SnapSpec{}}});
  }
};

struct ThemedSurface {
  class Extension final : public NodeExtension {
  public:
    Extension(ViewNode&, const ThemedSurface&) {}

    void Update(ViewNode&, const ThemedSurface&) {}
  };

  bool feedback;

  void Configure(ModifierContext& context) const {
    context.Apply(Background(context.GetEnvironment<ThemeSpec>().colors.surface));
    if (feedback) {
      context.Apply(SurfaceFeedback{});
    }
  }

  bool operator==(const ThemedSurface&) const = default;
};

struct InvalidExtensionConstructor {
  struct Extension : NodeExtension {
    explicit Extension(ViewNode&) {}

    void Update(ViewNode&, const InvalidExtensionConstructor&) {}
  };

  void Configure(ModifierContext&) const {}
};

struct InvalidExtensionUpdate {
  struct Extension : NodeExtension {
    Extension(ViewNode&, const InvalidExtensionUpdate&) {}

    void Update(ViewNode&, InvalidExtensionUpdate&) {}
  };

  void Configure(ModifierContext&) const {}
};

static_assert(ViewModifier<SurfaceFeedback>);
static_assert(ViewModifier<ThemedSurface>);
static_assert(!ViewModifier<InvalidExtensionConstructor>);
static_assert(!ViewModifier<InvalidExtensionUpdate>);

View ConfiguredSurfaceApp() {
  auto alternate = UseState(false);
  alternate_surface = alternate;
  ThemeSpec theme = ThemeSpec::Default();
  theme.colors.surface = alternate.Get() ? Color::White() : Color::Black();
  theme.interactions.indication = Indication{
      .hover = IndicationLayer{.foreground = default_foreground},
      .ripple = RippleEffect{},
  };
  ButtonStyle style = ButtonStyle::Default();
  style.indication = theme.interactions.indication;
  ThemeDefinition definition(theme);
  definition.Set(style);

  const auto clicked = [] { ++indication_clicks; };
  View surface = use_built_in_button ? View(Button("Surface")) : View(Text("Surface"));
  if (click_before_surface) {
    surface = std::move(surface).OnClick(clicked);
  }
  surface = std::move(surface).With(Background(Color::Transparent()), ThemedSurface{configure_feedback},
                                   Foreground(Color::Rgb(42, 70, 89)));
  if (!click_before_surface) {
    surface = std::move(surface).OnClick(clicked);
  }
  return Theme {std::move(definition), std::move(surface)};
}

struct SwipeOffset {
  std::shared_ptr<MotionController> motion;

  class Extension final : public NodeExtension {
  public:
    Extension(ViewNode& node, const SwipeOffset& value) { Update(node, value); }

    void Update(ViewNode&, const SwipeOffset& value) { motion_ = value.motion; }

    FrameResult OnFrame(ViewNode&, const FrameInfo& frame) override {
      const auto result = motion_->Advance(frame);
      return {result.needs_frame, result.wake_after, Transform2D{.translate_x = motion_->Value()}};
    }

  private:
    std::shared_ptr<MotionController> motion_;
  };

  bool operator==(const SwipeOffset&) const = default;
};

State<bool> swipe_enabled;
ScrollController swipe_scroll;
std::shared_ptr<MotionController> swipe_motion;
int swipe_row_clicks = 0;
int swipe_action_clicks = 0;

View SwipeActionApp() {
  auto enabled = UseState(true);
  swipe_enabled = enabled;
  swipe_scroll = UseScrollController();
  View row = Button("Message").With(Frame{160.0F, 44.0F}, Indication{}).OnClick([] { ++swipe_row_clicks; });
  if (enabled.Get()) {
    row = std::move(row).With(SwipeOffset{swipe_motion});
  }
  auto swipe_row = Stack {
    Row {
      Spacer().With(Grow{}),
      Button("Archive").With(Frame{52.0F, 44.0F}).OnClick([] { ++swipe_action_clicks; }),
    },
    std::move(row),
  }.With(
      ClipChildren{},
      DragGesture{.axis = Axis::Horizontal, .minimum_distance = 4.0F}
  ).On<DragEvents::Changed>([](const DragEvent& event) {
    swipe_motion->Set(std::clamp(event.translation.x, -60.0F, 0.0F));
  }).On<DragEvents::Canceled>([](const DragEvent&) {
    swipe_motion->AnimateTo(0.0F, TweenSpec{0.2, Easing::Linear});
  });
  return ScrollView(Column {
    std::move(swipe_row),
    Spacer().With(Frame{160.0F, 100.0F}),
  }).Controller(swipe_scroll);
}

View NodeExtensionPruningApp() {
  auto visible = UseState(true);
  show_modifier_branch = visible;
  if (visible.Get()) {
    return Column {
      Text("plain"),
      Button("interactive").OnClick([] {}),
    };
  }
  return Column {
    Text("plain"),
  };
}

} // namespace

TEST_CASE("TestAnimatedOffsetAndOpacityModifiers") {
  TestPlatform platform;
  UiWindow runtime{AnimationApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 100.0F}});
  runtime.BuildFrame();

  animation_target = true;
  runtime.BuildFrame();
  platform.AdvanceTime(0.5);
  const FlattenedScene& middle = runtime.BuildFrame();

  const DrawTextCommand* animated = nullptr;
  for (const auto& command : middle.Commands()) {
    if (const auto* text = std::get_if<DrawTextCommand>(&command); text && text->text.PlainText() == "animated") {
      animated = text;
      break;
    }
  }
  REQUIRE(animated != nullptr);
  const PushTransformCommand* transform = nullptr;
  for (const auto& command : middle.Commands()) {
    if (const auto* candidate = std::get_if<PushTransformCommand>(&command);
        candidate && std::abs(candidate->transform.translate_x - 50.0F) < 0.01F) {
      transform = candidate;
      break;
    }
  }
  REQUIRE(transform != nullptr);
  REQUIRE(animated->style.foreground.alpha == 1.0F);
  REQUIRE(std::abs(runtime.RootNode()->render_node.opacity - 0.5F) < 0.01F);

  platform.AdvanceTime(0.5);
  const FlattenedScene& finished = runtime.BuildFrame();
  REQUIRE(!ContainsText(finished, "animated"));
}

TEST_CASE("TestAnimatedScaleAndRotationModifiers") {
  TestPlatform platform;
  UiWindow runtime{TransformAnimationApp, platform};
  runtime.SetWindowMetrics({.viewport = {240.0F, 200.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children.size() == 1);
  const auto* content = root->children[0].get();
  REQUIRE(content->PresentationBounds().width == 80.0F);
  REQUIRE(content->PresentationBounds().height == 40.0F);

  transform_animation_target = true;
  runtime.BuildFrame();
  platform.AdvanceTime(0.5);
  const FlattenedScene& middle = runtime.BuildFrame();

  root = runtime.RootNode();
  content = root->children[0].get();
  constexpr float middle_extent = 127.27922F;
  REQUIRE(std::abs(content->PresentationBounds().width - middle_extent) < 0.01F);
  REQUIRE(std::abs(content->PresentationBounds().height - middle_extent) < 0.01F);

  const PushTransformCommand* transform = nullptr;
  for (const auto& command : middle.Commands()) {
    if (const auto* candidate = std::get_if<PushTransformCommand>(&command);
        candidate && std::abs(candidate->transform.m12) > 0.01F) {
      transform = candidate;
      break;
    }
  }
  REQUIRE(transform != nullptr);
  REQUIRE(std::abs(transform->transform.m11 - 1.06066F) < 0.01F);
  REQUIRE(std::abs(transform->transform.m12 - 1.06066F) < 0.01F);

  platform.AdvanceTime(0.5);
  runtime.BuildFrame();
  root = runtime.RootNode();
  content = root->children[0].get();
  REQUIRE(std::abs(content->PresentationBounds().width - 80.0F) < 0.01F);
  REQUIRE(std::abs(content->PresentationBounds().height - 160.0F) < 0.01F);
}

TEST_CASE("TestTransformedControlUsesVisualHitRegion") {
  transformed_clicks = 0;

  TestPlatform platform;
  UiWindow runtime{TransformedHitTestApp, platform};
  runtime.SetWindowMetrics({.viewport = {200.0F, 200.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children.size() == 1);
  const auto* button = root->children[0].get();
  REQUIRE(button->Bounds().height == 40.0F);
  REQUIRE(std::abs(button->PresentationBounds().height - 127.27922F) < 0.01F);

  ClickAt(runtime, {1.0F, 39.0F}, 94);
  REQUIRE(transformed_clicks == 0);

  ClickAt(runtime, {80.0F, 60.0F}, 95);
  REQUIRE(transformed_clicks == 1);
}

TEST_CASE("TestClickIndicationUsesPointerObservation") {
  indication_clicks = 0;
  TestPlatform platform;
  UiWindow runtime{IndicationApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 80.0F}});
  runtime.BuildFrame();

  runtime.HandlePointerEvent(PointerEvent{
      PointerEventType::Down,
      91,
      {20.0F, 20.0F},
  });
  runtime.BuildFrame();
  platform.AdvanceTime(0.04);
  const FlattenedScene& pressed = runtime.BuildFrame();

  std::size_t rectangles = 0;
  for (const auto& command : pressed.Commands()) {
    if (std::holds_alternative<DrawRectCommand>(command)) {
      ++rectangles;
    }
  }
  REQUIRE(rectangles >= 2);

  runtime.HandlePointerEvent(PointerEvent{
      PointerEventType::Up,
      91,
      {20.0F, 20.0F},
  });
  REQUIRE(indication_clicks == 1);
}

TEST_CASE("TestModifierPresentationGeometry") {
  TestPlatform platform;
  UiWindow runtime{PresentedIndicationApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 80.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children.size() == 1);
  const auto* button = root->children[0].get();
  REQUIRE(std::abs(button->PresentationBounds().x - 50.0F) < 0.01F);
  REQUIRE(std::abs(button->PresentationOpacity() - 0.5F) < 0.01F);
  REQUIRE(std::abs(button->render_node.opacity - 0.5F) < 0.01F);

  runtime.HandlePointerEvent(PointerEvent{
      PointerEventType::Down,
      92,
      {60.0F, 20.0F},
  });
  runtime.BuildFrame();
  platform.AdvanceTime(0.04);
  const FlattenedScene& pressed = runtime.BuildFrame();

  std::size_t presented_rectangles = 0;
  bool translated = false;
  for (const auto& command : pressed.Commands()) {
    if (const auto* transform = std::get_if<PushTransformCommand>(&command);
        transform && std::abs(transform->transform.translate_x - 50.0F) < 0.01F) {
      translated = true;
    }
    if (const auto* rectangle = std::get_if<DrawRectCommand>(&command);
        rectangle && std::abs(rectangle->rect.x) < 0.01F) {
      ++presented_rectangles;
    }
  }
  const DrawTextCommand* presented_text = FindText(pressed, "presented");
  REQUIRE(presented_text != nullptr);
  REQUIRE(presented_text->style.foreground.alpha == 1.0F);
  REQUIRE(translated);
  REQUIRE(presented_rectangles >= 2);
}

TEST_CASE("TestExplicitIndicationOverridesAutomaticDefault") {
  indication_clicks = 0;
  TestPlatform platform;
  UiWindow runtime{ExplicitIndicationApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 80.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->extensions.size() == 1);
  REQUIRE(huxerui::detail::IsExplicitIndicationDescriptor(root->extensions[0].descriptor));

  ClickAt(runtime, {20.0F, 20.0F}, 93);
  REQUIRE(indication_clicks == 1);
}

TEST_CASE("Configured modifiers follow the mounted environment and replace only default indications", "[modifier]") {
  click_before_surface = GENERATE(false, true);
  use_built_in_button = GENERATE(false, true);
  configure_feedback = GENERATE(false, true);
  indication_clicks = 0;
  TestPlatform platform;
  UiWindow runtime{ConfiguredSurfaceApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 80.0F}});
  CHECK(FindRectWithColor(runtime.BuildFrame(), Color::Black()) != nullptr);
  const auto* mounted = runtime.RootNode()->children.front().get();
  REQUIRE(mounted->extensions.size() == 2);
  const NodeExtension* extension = nullptr;
  for (const auto& entry : mounted->extensions) {
    if (!detail::IsDefaultIndicationDescriptor(entry.descriptor) &&
        !detail::IsExplicitIndicationDescriptor(entry.descriptor)) {
      extension = entry.extension.get();
    }
  }
  REQUIRE(extension != nullptr);
  CHECK(static_cast<bool>(mounted->surface_indication) == !configure_feedback);

  alternate_surface = true;
  CHECK(FindRectWithColor(runtime.BuildFrame(), Color::White()) != nullptr);
  CHECK(std::ranges::any_of(mounted->extensions, [extension](const auto& entry) {
    return entry.extension.get() == extension;
  }));

  runtime.HandlePointerEvent({PointerEventType::Move, 1, {20.0F, 20.0F}, PointerDeviceKind::Mouse});
  CHECK((FindRectWithColor(runtime.BuildFrame(), surface_hover_color) != nullptr) == configure_feedback);
  runtime.HandlePointerEvent({PointerEventType::Down, 1, {20.0F, 20.0F}, PointerDeviceKind::Mouse});
  runtime.BuildFrame();
  platform.AdvanceTime(0.1);
  CHECK(std::ranges::any_of(runtime.BuildFrame().Commands(), [](const PaintCommand& command) {
    return std::holds_alternative<DrawCircleCommand>(command);
  }) == !configure_feedback);
  runtime.HandlePointerEvent({PointerEventType::Up, 1, {20.0F, 20.0F}, PointerDeviceKind::Mouse});
  CHECK(indication_clicks == 1);
}

TEST_CASE("A modifier frame transform moves swipe content and its input and semantics together", "[modifier]") {
  swipe_motion = std::make_shared<MotionController>();
  swipe_row_clicks = 0;
  swipe_action_clicks = 0;
  TestPlatform platform;
  UiWindow runtime{SwipeActionApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 44.0F}});
  const auto check_message = [&](float x) {
    const auto& frame = runtime.BuildCommit();
    REQUIRE(frame.semantic_frame);
    const auto& nodes = frame.semantic_frame->nodes;
    const auto message = std::ranges::find(nodes, "Message", &SemanticNode::label);
    REQUIRE(message != nodes.end());
    CHECK(message->bounds == Rect{x, 0.0F, 160.0F, 44.0F});
    const auto& stack = *runtime.RootNode()->children.front()->children.front();
    const auto& row = *stack.children.back();
    CHECK(row.render_node.transform.translate_x == x);
    CHECK(row.LayoutOffset() == Point{});
  };
  const auto drag_left = [&] {
    runtime.HandlePointerEvent({PointerEventType::Down, 1, {120.0F, 20.0F}, PointerDeviceKind::Touch});
    runtime.HandlePointerEvent({PointerEventType::Move, 1, {60.0F, 20.0F}, PointerDeviceKind::Touch});
  };

  check_message(0.0F);
  drag_left();
  check_message(-60.0F);
  runtime.HandlePointerEvent({PointerEventType::Cancel, 1, {60.0F, 20.0F}, PointerDeviceKind::Touch});
  check_message(-60.0F);
  platform.AdvanceTime(0.1);
  check_message(-30.0F);
  platform.AdvanceTime(0.1);
  check_message(0.0F);
  CHECK(swipe_row_clicks == 0);

  drag_left();
  runtime.HandlePointerEvent({PointerEventType::Up, 1, {60.0F, 20.0F}, PointerDeviceKind::Touch});
  check_message(-60.0F);
  ClickAt(runtime, {20.0F, 20.0F}, 2);
  ClickAt(runtime, {145.0F, 20.0F}, 3);
  CHECK(swipe_row_clicks == 1);
  CHECK(swipe_action_clicks == 1);

  swipe_enabled = false;
  check_message(0.0F);
  ClickAt(runtime, {145.0F, 20.0F}, 4);
  CHECK(swipe_row_clicks == 2);
  CHECK(swipe_action_clicks == 1);

  swipe_enabled = true;
  swipe_motion->Set(0.0F);
  check_message(0.0F);
  runtime.HandlePointerEvent({PointerEventType::Down, 5, {120.0F, 38.0F}, PointerDeviceKind::Touch});
  runtime.HandlePointerEvent({PointerEventType::Move, 5, {120.0F, 5.0F}, PointerDeviceKind::Touch});
  runtime.BuildFrame();
  CHECK(swipe_scroll.Offset() > 0.0F);
  CHECK(swipe_motion->Value() == 0.0F);
  runtime.HandlePointerEvent({PointerEventType::Cancel, 5, {120.0F, 5.0F}, PointerDeviceKind::Touch});
}

TEST_CASE("TestNodeExtensionFrameSubtreeCache") {
  TestPlatform platform;
  UiWindow runtime{NodeExtensionPruningApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 80.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->subtree_has_extensions);
  REQUIRE(root->children.size() == 2);
  REQUIRE(!root->children[0]->subtree_has_extensions);
  REQUIRE(root->children[1]->subtree_has_extensions);

  show_modifier_branch = false;
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root->children.size() == 1);
  REQUIRE(!root->subtree_has_extensions);
}

} // namespace huxerui::test
