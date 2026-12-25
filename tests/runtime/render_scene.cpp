#include "runtime_test_support.h"

#include <limits>

#include "external_texture_test_support.h"

namespace huxerui::test {

View RenderSceneApp() {
  return Column{
      Text("content").With(Frame{80.0F, 20.0F}),
      Checkbox(true),
  }
      .With(Spacing{6.0F});
}

State<bool> paint_reuse_changed;
State<bool> presentation_reuse_moved;
State<bool> removal_damage_visible;
State<bool> clip_damage_expanded;
State<bool> retained_opacity_faded;
State<bool> child_order_reversed;
State<bool> overflowing_paint_changed;
State<bool> shadow_changed;
State<bool> canvas_changed;
State<bool> clip_children_enabled;
State<bool> overflow_clip_enabled;
State<bool> geometry_measurement_changed;
std::shared_ptr<ExternalTexture> render_scene_external_texture;
bool render_scene_external_texture_visible = true;
int canvas_paint_count = 0;
int clipped_child_clicks = 0;
int overflowing_child_clicks = 0;
TextMeasurer* expected_geometry_text_measurer = nullptr;
bool geometry_used_expected_text_measurer = false;
int geometry_text_measurement_count = 0;
float geometry_measured_text_width = 0.0F;
Point geometry_window_origin;
std::optional<Point> geometry_local_origin;
Rect geometry_window_bounds;
Shadow invalid_shadow;

struct OverflowPaint;
struct FramePaintInvalidation;
struct GeometryMeasurement;

class OverflowPaintExtension final : public NodeExtension {
public:
  OverflowPaintExtension(ViewNode& node, const OverflowPaint& modifier);

  void Update(ViewNode& node, const OverflowPaint& modifier);

  void PaintAboveContent(const ViewNode& node, PaintContext& context) const override;

private:
  Color color_;
};

struct OverflowPaint {
  using Extension = OverflowPaintExtension;

  Color color;

  bool operator==(const OverflowPaint&) const = default;
};

class FramePaintInvalidationExtension final : public NodeExtension {
public:
  FramePaintInvalidationExtension(ViewNode& node, const FramePaintInvalidation& modifier);

  void Update(ViewNode& node, const FramePaintInvalidation& modifier);

  FrameResult OnFrame(ViewNode&, const FrameInfo&) override {
    InvalidatePaint();
    return {};
  }
};

struct FramePaintInvalidation {
  using Extension = FramePaintInvalidationExtension;

  bool operator==(const FramePaintInvalidation&) const = default;
};

class GeometryMeasurementExtension final : public NodeExtension {
public:
  GeometryMeasurementExtension(ViewNode& node, const GeometryMeasurement& modifier);

  void Update(ViewNode& node, const GeometryMeasurement& modifier);

  PaintInvalidation PrepareGeometry(ViewNode& node, TextMeasurer& text_measurer) override;

  void PaintAboveContent(const ViewNode& node, PaintContext& context) const override;

private:
  struct Input {
    Rect bounds;
    std::string text;

    bool operator==(const Input&) const = default;
  };

  std::string text_;
  std::optional<Input> prepared_input_;
  float measured_width_ = 0.0F;
};

struct GeometryMeasurement {
  using Extension = GeometryMeasurementExtension;

  std::string text;

  bool operator==(const GeometryMeasurement&) const = default;
};

FramePaintInvalidationExtension::FramePaintInvalidationExtension(
    ViewNode&, const FramePaintInvalidation&
) {}

void FramePaintInvalidationExtension::Update(ViewNode&, const FramePaintInvalidation&) {}

GeometryMeasurementExtension::GeometryMeasurementExtension(
    ViewNode& node, const GeometryMeasurement& modifier
) {
  Update(node, modifier);
}

void GeometryMeasurementExtension::Update(ViewNode&, const GeometryMeasurement& modifier) {
  text_ = modifier.text;
}

NodeExtension::PaintInvalidation
GeometryMeasurementExtension::PrepareGeometry(ViewNode& node, TextMeasurer& text_measurer) {
  geometry_used_expected_text_measurer = &text_measurer == expected_geometry_text_measurer;
  geometry_window_origin = node.LocalToWindow({});
  geometry_local_origin = node.WindowToLocal(geometry_window_origin);
  geometry_window_bounds = node.LocalToWindowBounds(node.Bounds());
  Input input{node.Bounds(), text_};
  if (prepared_input_ == input) {
    return PaintInvalidation::None;
  }
  prepared_input_ = std::move(input);
  measured_width_ = text_measurer.MeasureRun(text_, TextStyle::Default()).advance;
  geometry_measured_text_width = measured_width_;
  ++geometry_text_measurement_count;
  return PaintInvalidation::Foreground;
}

void GeometryMeasurementExtension::PaintAboveContent(const ViewNode&, PaintContext& context) const {
  context.DrawRect({0.0F, 0.0F, measured_width_, 2.0F}, Color::Black());
}

OverflowPaintExtension::OverflowPaintExtension(ViewNode&, const OverflowPaint& modifier)
    : color_(modifier.color) {}

void OverflowPaintExtension::Update(ViewNode&, const OverflowPaint& modifier) {
  color_ = modifier.color;
}

void OverflowPaintExtension::PaintAboveContent(const ViewNode&, PaintContext& context) const {
  context.DrawRect({-200.0F, 0.0F, 80.0F, 20.0F}, color_);
}

View PaintReuseApp() {
  auto changed = UseState(false);
  paint_reuse_changed = changed;
  return Column{
      Text(changed.Get() ? "changed" : "initial"),
      Text("stable"),
  };
}

View ExternalTextureRenderApp() {
  if (!render_scene_external_texture_visible) {
    return Spacer().With(Frame{80.0F, 40.0F});
  }
  return Image(render_scene_external_texture).Fit(ImageFit::Fill).With(Frame{80.0F, 40.0F});
}

View FramePaintInvalidationApp() {
  return Spacer().With(Frame{40.0F, 20.0F}, FramePaintInvalidation{});
}

View GeometryMeasurementApp() {
  auto changed = UseState(false);
  geometry_measurement_changed = changed;
  return Spacer().With(
      Frame{80.0F, 20.0F},
      Offset{Point{changed.Get() ? 30.0F : 0.0F, 0.0F}},
      GeometryMeasurement{changed.Get() ? "wide" : "a"}
  );
}

View ShadowApp() {
  auto changed = UseState(false);
  shadow_changed = changed;
  return Row {
      Spacer().With(
          Frame{40.0F, 20.0F},
          Background{Color::White()},
          CornerRadius{6.0F},
          Shadow{
              .color = Color::Rgb(0, 0, 0, changed.Get() ? 0.4F : 0.2F),
              .offset = {4.0F, 5.0F},
              .blur_radius = 6.0F,
              .spread = 2.0F,
          }
      ),
  }.With(CrossAlign{CrossAxisAlignment::Start});
}

View InvalidShadowApp() {
  return Spacer().With(invalid_shadow);
}

View CanvasApp() {
  auto changed = UseState(false);
  canvas_changed = changed;
  const Color color = changed.Get() ? Color::White() : Color::Black();
  return Row {
      Canvas([color](PaintContext& paint, Size size) {
        ++canvas_paint_count;
        REQUIRE(size == Size{60.0F, 40.0F});
        REQUIRE(paint.Bounds() == Rect{0.0F, 0.0F, 60.0F, 40.0F});
        paint.DrawRect({0.0F, 0.0F, size.width, size.height}, color);
      }).With(Frame{80.0F, 60.0F}, Padding(10.0F)),
  };
}

View ClipChildrenApp() {
  auto enabled = UseState(true);
  clip_children_enabled = enabled;
  View result = Stack {
    Button("clipped child").With(Frame{80.0F, 80.0F}).OnClick([] { ++clipped_child_clicks; }),
  }.With(Frame{80.0F, 80.0F}, Background{Color::White()}, CornerRadius{20.0F});
  if (enabled.Get()) {
    result = std::move(result).With(ClipChildren{});
  }
  return result;
}

View AsymmetricClipChildrenApp() {
  return Stack {
    Spacer().With(Frame{80.0F, 80.0F}, Background{Color::White()}),
  }.With(Frame{80.0F, 80.0F}, CornerRadius{CornerRadii::Top(20.0F)}, ClipChildren{});
}

View FullCornerClipChildrenApp() {
  return Stack {
    Spacer().With(Frame{120.0F, 40.0F}),
  }.With(Frame{120.0F, 40.0F}, Background{Color::White()}, CornerRadius{10000.0F}, ClipChildren{});
}

View AnimatedClipChildrenApp() {
  return Button("animated clip")
      .OnClick([] {})
      .With(
          Frame{80.0F, 48.0F},
          CornerRadius{8.0F},
          ClipChildren{},
          Indication{
              .press = IndicationLayer{
                  .corner_radii = CornerRadii{20.0F},
                  .enter = SnapSpec{},
                  .exit = SnapSpec{},
              },
          }
      );
}

View OverflowChildHitTestApp() {
  auto clipped = UseState(true);
  overflow_clip_enabled = clipped;
  View result = Stack {
    Button("overflowing child")
        .With(Frame{80.0F, 40.0F}, Offset{Point{40.0F, 20.0F}})
        .OnClick([] { ++overflowing_child_clicks; }),
  }.With(Frame{80.0F, 80.0F});
  if (clipped.Get()) {
    result = std::move(result).With(ClipChildren{});
  }
  return Row {
    std::move(result),
  };
}

View ClippedScrollViewApp() {
  return Row {
    ScrollView {
      Spacer().With(Frame{160.0F, 160.0F}),
    }.With(Frame{80.0F, 80.0F}, Padding{10.0F}, CornerRadius{CornerRadii::Top(16.0F)}, ClipChildren{}),
  };
}

View PresentationReuseApp() {
  auto moved = UseState(false);
  presentation_reuse_moved = moved;
  return Text("moving").With(
      Offset{AnimateTo(Point{moved.Get() ? 80.0F : 0.0F, 0.0F}, TweenSpec{1.0, Easing::Linear})}
  );
}

View RemovalDamageApp() {
  auto visible = UseState(true);
  removal_damage_visible = visible;
  if (!visible.Get()) {
    return {};
  }
  return Text("removed").With(Frame{70.0F, 20.0F});
}

View ClipDamageApp() {
  auto expanded = UseState(false);
  clip_damage_expanded = expanded;
  return Column{
      ScrollView{
          Text("clipped").With(Frame{100.0F, 100.0F}),
      }
          .With(Frame{100.0F, expanded.Get() ? 60.0F : 40.0F}),
  };
}

View RetainedOpacityApp() {
  auto faded = UseState(false);
  retained_opacity_faded = faded;
  return Column{
      Text("faded child"),
      Checkbox(true),
  }
      .With(Opacity{AnimateTo(faded.Get() ? 0.0F : 1.0F, TweenSpec{1.0, Easing::Linear})});
}

View RetainedScrollApp() {
  return ScrollView{
      Column{
          Text("first").With(Frame{100.0F, 40.0F}),
          Text("second").With(Frame{100.0F, 40.0F}),
          Text("third").With(Frame{100.0F, 40.0F}),
      },
  };
}

View ChildOrderDamageApp() {
  auto reversed = UseState(false);
  child_order_reversed = reversed;
  View first = Text("first").With(Frame{80.0F, 20.0F}).Key("first");
  View second = Text("second").With(Frame{80.0F, 20.0F}).Key("second");
  if (reversed.Get()) {
    return Stack{
        std::move(second),
        std::move(first),
    };
  }
  return Stack{
      std::move(first),
      std::move(second),
  };
}

View OverflowingChildApp() {
  return Stack{
      Column{
          Text("visible child").With(Frame{80.0F, 20.0F}, Offset{Point{-200.0F, 0.0F}}),
      }
          .With(Frame{80.0F, 20.0F}, Offset{Point{200.0F, 0.0F}}),
  };
}

View ClippedOverflowingChildApp() {
  return Stack{
      ScrollView{
          Text("clipped child").With(Frame{80.0F, 20.0F}, Offset{Point{-200.0F, 0.0F}}),
      }
          .With(Frame{80.0F, 20.0F}, Offset{Point{200.0F, 0.0F}}),
  };
}

View OverflowingPaintApp() {
  auto changed = UseState(false);
  overflowing_paint_changed = changed;
  return Spacer().With(
      Frame{80.0F, 20.0F},
      Offset{Point{200.0F, 0.0F}},
      OverflowPaint{changed.Get() ? Color::White() : Color::Black()}
  );
}

View ClippedOverflowingPaintApp() {
  return ScrollView{
      Spacer().With(Frame{80.0F, 20.0F}, OverflowPaint{Color::White()}),
  }
      .With(Frame{80.0F, 20.0F}, Offset{Point{200.0F, 0.0F}});
}

const RenderNode* FindRenderNode(const RenderNode& node, std::uint64_t id) {
  if (node.id == id) {
    return &node;
  }
  for (const RenderNode* child : node.children) {
    if (child != nullptr) {
      if (const RenderNode* found = FindRenderNode(*child, id)) {
        return found;
      }
    }
  }
  return nullptr;
}

bool DamageContains(const DamageRegion& damage, Rect bounds) {
  return std::any_of(damage.rects.begin(), damage.rects.end(), [bounds](Rect rect) {
    return rect.x <= bounds.x && rect.y <= bounds.y && rect.x + rect.width >= bounds.x + bounds.width &&
           rect.y + rect.height >= bounds.y + bounds.height;
  });
}

TEST_CASE("RuntimePublishesStableRenderSceneNodes") {
  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{RenderSceneApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});

  const RenderFrame& first_frame = runtime.BuildRenderFrame();
  REQUIRE(first_frame.scene.root != nullptr);
  REQUIRE(first_frame.damage.full);
  REQUIRE(first_frame.damage.rects.size() == 1);
  REQUIRE(first_frame.damage.rects[0].width == 160.0F);
  REQUIRE(first_frame.damage.rects[0].height == 100.0F);

  const auto* mounted_root = runtime.RootNode();
  REQUIRE(mounted_root != nullptr);
  REQUIRE(mounted_root->children.size() == 2);
  const std::uint64_t text_id = mounted_root->children[0]->identity;
  const std::uint64_t checkbox_id = mounted_root->children[1]->identity;

  const RenderNode* first_text = FindRenderNode(*first_frame.scene.root, text_id);
  const RenderNode* first_checkbox = FindRenderNode(*first_frame.scene.root, checkbox_id);
  REQUIRE(first_text != nullptr);
  REQUIRE(first_checkbox != nullptr);
  REQUIRE(first_text->content.Commands().size() == 1);
  REQUIRE(first_text->foreground.Commands().empty());
  REQUIRE(first_checkbox->content.Commands().empty());
  REQUIRE(!first_checkbox->foreground.Commands().empty());
  REQUIRE(first_checkbox->offset.y == 26.0F);

  const std::uint64_t first_revision = first_frame.revision;
  const std::uint64_t first_root_revision = first_frame.scene.root->revision;
  const std::uint64_t first_text_revision = first_text->revision;
  const std::uint64_t first_checkbox_revision = first_checkbox->revision;
  const PaintCommand* first_text_commands = first_text->content.Commands().data();
  const RenderFrame& second_frame = runtime.BuildRenderFrame();
  const RenderNode* second_text = FindRenderNode(*second_frame.scene.root, text_id);
  const RenderNode* second_checkbox = FindRenderNode(*second_frame.scene.root, checkbox_id);
  REQUIRE(second_text == first_text);
  REQUIRE(second_checkbox == first_checkbox);
  REQUIRE(second_frame.revision > first_revision);
  REQUIRE(second_frame.scene.root->revision == first_root_revision);
  REQUIRE(second_text->revision == first_text_revision);
  REQUIRE(second_checkbox->revision == first_checkbox_revision);
  REQUIRE(second_text->content.Commands().data() == first_text_commands);
  REQUIRE_FALSE(second_frame.damage.full);
  REQUIRE(second_frame.damage.rects.empty());
}

TEST_CASE("ClipChildrenPublishesARoundedClipAndRestrictsDescendantHitTesting") {
  clipped_child_clicks = 0;
  TestPlatform platform;
  UiWindow runtime{ClipChildrenApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});

  const RenderFrame& frame = runtime.BuildRenderFrame();
  REQUIRE(frame.scene.root != nullptr);
  const detail::MountedNode* mounted = runtime.RootNode();
  REQUIRE(mounted != nullptr);
  const RenderNode* render_node = FindRenderNode(*frame.scene.root, mounted->identity);
  REQUIRE(render_node != nullptr);
  REQUIRE(render_node->child_clips.size() == 1);
  const auto* child_clip = std::get_if<PushClipCommand>(&render_node->child_clips.front());
  REQUIRE(child_clip != nullptr);
  REQUIRE(child_clip->rect == mounted->bounds);
  REQUIRE(child_clip->corner_radii == 20.0F);

  ClickAt(runtime, {1.0F, 1.0F}, 1);
  REQUIRE(clipped_child_clicks == 0);

  clip_children_enabled = false;
  const RenderFrame& unclipped_frame = runtime.BuildRenderFrame();
  render_node = FindRenderNode(*unclipped_frame.scene.root, mounted->identity);
  REQUIRE(render_node != nullptr);
  REQUIRE(render_node->child_clips.empty());
  ClickAt(runtime, {1.0F, 1.0F}, 2);
  REQUIRE(clipped_child_clicks == 1);
  ClickAt(runtime, {40.0F, 40.0F}, 3);
  REQUIRE(clipped_child_clicks == 2);
}

TEST_CASE("ClipChildrenPreservesAsymmetricCornerRadii") {
  TestPlatform platform;
  UiWindow runtime{AsymmetricClipChildrenApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});

  const RenderFrame& frame = runtime.BuildRenderFrame();
  REQUIRE(frame.scene.root != nullptr);
  const detail::MountedNode* mounted = runtime.RootNode();
  REQUIRE(mounted != nullptr);
  const RenderNode* render_node = FindRenderNode(*frame.scene.root, mounted->identity);
  REQUIRE(render_node != nullptr);
  REQUIRE(render_node->child_clips.size() == 1);
  const auto* child_clip = std::get_if<PushClipCommand>(&render_node->child_clips.front());
  REQUIRE(child_clip != nullptr);
  REQUIRE(child_clip->rect == mounted->bounds);
  REQUIRE(child_clip->corner_radii == CornerRadii::Top(20.0F));
}

TEST_CASE("FullCornerRadiusProducesMatchingCapsulePaintAndChildClip") {
  TestPlatform platform;
  UiWindow runtime{FullCornerClipChildrenApp, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 40.0F}});

  const RenderFrame& frame = runtime.BuildRenderFrame();
  REQUIRE(frame.scene.root != nullptr);
  const detail::MountedNode* mounted = runtime.RootNode();
  REQUIRE(mounted != nullptr);
  const RenderNode* render_node = FindRenderNode(*frame.scene.root, mounted->identity);
  REQUIRE(render_node != nullptr);
  REQUIRE(render_node->content.Commands().size() == 1);
  const auto* background = std::get_if<DrawRectCommand>(&render_node->content.Commands().front());
  REQUIRE(background != nullptr);
  REQUIRE(background->corner_radii == 20.0F);
  REQUIRE(render_node->child_clips.size() == 1);
  const auto* child_clip = std::get_if<PushClipCommand>(&render_node->child_clips.front());
  REQUIRE(child_clip != nullptr);
  REQUIRE(child_clip->corner_radii == 20.0F);
}

TEST_CASE("CornerRadiusConstructorsPreserveCornerGeometry") {
  REQUIRE(CornerRadius{}.value == CornerRadii{});
  REQUIRE(CornerRadius{12.0F}.value == CornerRadii{12.0F});
  REQUIRE(CornerRadius{CornerRadii::Top(16.0F)}.value == CornerRadii::Top(16.0F));
  REQUIRE((CornerRadius{16.0F, 4.0F, 16.0F, 4.0F}.value == CornerRadii{16.0F, 4.0F, 16.0F, 4.0F}));
}

TEST_CASE("ClipChildrenUsesTheResolvedIndicationCornerRadii") {
  TestPlatform platform;
  UiWindow runtime{AnimatedClipChildrenApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 60.0F}});
  runtime.BuildRenderFrame();

  runtime.HandlePointerEvent({PointerEventType::Down, 4, {40.0F, 24.0F}});
  const RenderFrame& frame = runtime.BuildRenderFrame();
  REQUIRE(frame.scene.root != nullptr);
  const detail::MountedNode* mounted = runtime.RootNode();
  REQUIRE(mounted != nullptr);
  const RenderNode* render_node = FindRenderNode(*frame.scene.root, mounted->identity);
  REQUIRE(render_node != nullptr);
  REQUIRE(render_node->child_clips.size() == 1);
  const auto* child_clip = std::get_if<PushClipCommand>(&render_node->child_clips.front());
  REQUIRE(child_clip != nullptr);
  REQUIRE(child_clip->corner_radii == 20.0F);
}

TEST_CASE("OverflowingChildrenRemainInteractiveUntilClipChildrenIsApplied") {
  overflowing_child_clicks = 0;
  TestPlatform platform;
  UiWindow runtime{OverflowChildHitTestApp, platform};
  runtime.SetWindowMetrics({.viewport = {140.0F, 100.0F}});

  runtime.BuildRenderFrame();
  ClickAt(runtime, {100.0F, 40.0F}, 1);
  REQUIRE(overflowing_child_clicks == 0);

  overflow_clip_enabled = false;
  runtime.BuildRenderFrame();
  ClickAt(runtime, {100.0F, 40.0F}, 2);
  REQUIRE(overflowing_child_clicks == 1);
}

TEST_CASE("ScrollViewRetainsContainerAndContentClips") {
  TestPlatform platform;
  UiWindow runtime{ClippedScrollViewApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});

  const RenderFrame& frame = runtime.BuildRenderFrame();
  REQUIRE(frame.scene.root != nullptr);
  const detail::MountedNode* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children.size() == 1);
  const detail::MountedNode* scroll_view = root->children.front().get();
  REQUIRE(scroll_view->kind == detail::NodeKind::ScrollView);
  const RenderNode* render_node = FindRenderNode(*frame.scene.root, scroll_view->identity);
  REQUIRE(render_node != nullptr);
  REQUIRE(render_node->child_clips.size() == 2);
  REQUIRE(std::get<PushClipCommand>(render_node->child_clips[0]).corner_radii == CornerRadii::Top(16.0F));
  const auto* content_clip = std::get_if<PushClipCommand>(&render_node->child_clips[1]);
  REQUIRE(content_clip != nullptr);
  REQUIRE(content_clip->rect == Rect{10.0F, 10.0F, 60.0F, 60.0F});
}

TEST_CASE("RenderSceneRerecordsOnlyChangedDeclarativePaint") {
  TestPlatform platform;
  UiWindow runtime{PaintReuseApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});

  const RenderFrame& first_frame = runtime.BuildRenderFrame();
  REQUIRE(first_frame.scene.root != nullptr);
  const auto* mounted_root = runtime.RootNode();
  REQUIRE(mounted_root != nullptr);
  REQUIRE(mounted_root->children.size() == 2);
  const std::uint64_t changed_id = mounted_root->children[0]->identity;
  const std::uint64_t stable_id = mounted_root->children[1]->identity;
  const RenderNode* changed_before = FindRenderNode(*first_frame.scene.root, changed_id);
  const RenderNode* stable_before = FindRenderNode(*first_frame.scene.root, stable_id);
  REQUIRE(changed_before != nullptr);
  REQUIRE(stable_before != nullptr);
  const std::uint64_t changed_revision = changed_before->revision;
  const std::uint64_t stable_revision = stable_before->revision;
  const PaintCommand* stable_commands = stable_before->content.Commands().data();
  const Rect changed_bounds = mounted_root->children[0]->PresentationBounds();
  const Rect stable_bounds = mounted_root->children[1]->PresentationBounds();

  paint_reuse_changed = true;
  const RenderFrame& second_frame = runtime.BuildRenderFrame();
  const RenderNode* changed_after = FindRenderNode(*second_frame.scene.root, changed_id);
  const RenderNode* stable_after = FindRenderNode(*second_frame.scene.root, stable_id);
  REQUIRE(changed_after == changed_before);
  REQUIRE(stable_after == stable_before);
  REQUIRE(changed_after->revision > changed_revision);
  REQUIRE(stable_after->revision == stable_revision);
  REQUIRE(stable_after->content.Commands().data() == stable_commands);
  REQUIRE_FALSE(second_frame.damage.full);
  REQUIRE(DamageContains(second_frame.damage, changed_bounds));
  REQUIRE(std::none_of(second_frame.damage.rects.begin(), second_frame.damage.rects.end(), [stable_bounds](Rect rect) {
    return rect.Intersects(stable_bounds);
  }));
}

TEST_CASE("PresentationAnimationReusesDrawings") {
  TestPlatform platform;
  UiWindow runtime{PresentationReuseApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});
  runtime.BuildRenderFrame();

  presentation_reuse_moved = true;
  const RenderFrame& animation_start = runtime.BuildRenderFrame();
  const auto* mounted_root = runtime.RootNode();
  REQUIRE(mounted_root != nullptr);
  const std::uint64_t node_id = mounted_root->identity;
  const RenderNode* before = FindRenderNode(*animation_start.scene.root, node_id);
  REQUIRE(before != nullptr);
  REQUIRE(!before->content.Commands().empty());
  const std::uint64_t before_revision = before->revision;
  const PaintCommand* before_commands = before->content.Commands().data();
  const Rect before_bounds = mounted_root->PresentationBounds();

  platform.AdvanceTime(0.5);
  const RenderFrame& animation_frame = runtime.BuildRenderFrame();
  const RenderNode* after = FindRenderNode(*animation_frame.scene.root, node_id);
  REQUIRE(after == before);
  REQUIRE(after->revision > before_revision);
  REQUIRE(after->transform.translate_x > 0.0F);
  REQUIRE(after->content.Commands().data() == before_commands);
  REQUIRE_FALSE(animation_frame.damage.full);
  const Rect after_bounds = mounted_root->PresentationBounds();
  REQUIRE(DamageContains(animation_frame.damage, before_bounds));
  REQUIRE(DamageContains(animation_frame.damage, after_bounds.Intersection({0.0F, 0.0F, 160.0F, 100.0F})));
}

TEST_CASE("FrameCommitSeparatesRuntimeWorkFromPlatformScheduling") {
  TestPlatform platform;
  platform.current_time = 12.5;
  UiWindow runtime{PresentationReuseApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});
  runtime.BuildCommit();

  const int requests_before_invalidation = platform.requested_frames;
  presentation_reuse_moved = true;
  REQUIRE(platform.requested_frames == requests_before_invalidation + 1);
  REQUIRE(platform.requested_deadlines.back() == platform.current_time);

  const int requests_before_build = platform.requested_frames;
  const FrameCommit& commit = runtime.BuildCommit();
  REQUIRE(platform.requested_frames == requests_before_build);
  REQUIRE(commit.next_frame_deadline == platform.current_time);
}

TEST_CASE("ExternalTextureFramesReusePaintAndDamageOnlyTheVisibleTexture") {
  const auto texture = std::make_shared<ExternalTextureTestTexture>(Size{40.0F, 20.0F});
  int notifications = 0;
  auto subscription = texture->SubscribeFrameAvailable([&] { ++notifications; });
  REQUIRE_FALSE(texture->IsActive());
  render_scene_external_texture = texture;
  render_scene_external_texture_visible = true;
  TestPlatform platform;
  UiWindow runtime{ExternalTextureRenderApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});

  const RenderFrame& first = runtime.BuildRenderFrame();
  const detail::MountedNode* mounted = runtime.RootNode();
  REQUIRE(mounted != nullptr);
  const RenderNode* before = FindRenderNode(*first.scene.root, mounted->identity);
  REQUIRE(before != nullptr);
  REQUIRE(before->content.Commands().size() == 1);
  REQUIRE(std::holds_alternative<DrawExternalTextureCommand>(before->content.Commands().front()));
  const std::uint64_t render_revision = before->revision;
  const std::uint64_t paint_revision = before->content.Revision();
  const PaintCommand* commands = before->content.Commands().data();

  const int requests_before_frame = platform.requested_frames;
  REQUIRE(texture->IsActive());
  texture->PublishFrame();
  texture->PublishFrame();
  REQUIRE(notifications == 2);
  REQUIRE(platform.requested_frames == requests_before_frame);
  platform.RunPlatformModuleTasks();
  REQUIRE(platform.requested_frames == requests_before_frame + 1);

  const RenderFrame& updated = runtime.BuildRenderFrame();
  const RenderNode* after = FindRenderNode(*updated.scene.root, mounted->identity);
  REQUIRE(after == before);
  REQUIRE(after->revision == render_revision);
  REQUIRE(after->content.Revision() == paint_revision);
  REQUIRE(after->content.Commands().data() == commands);
  REQUIRE_FALSE(updated.damage.full);
  REQUIRE(DamageContains(updated.damage, Rect{0.0F, 0.0F, 80.0F, 40.0F}));

  render_scene_external_texture_visible = false;
  runtime.InvalidateRoot();
  runtime.BuildRenderFrame();
  const int requests_after_hiding = platform.requested_frames;
  REQUIRE_FALSE(texture->IsActive());
  texture->PublishFrame();
  platform.RunPlatformModuleTasks();
  REQUIRE(notifications == 3);
  REQUIRE(platform.requested_frames == requests_after_hiding);

  TestPlatform other_platform;
  UiWindow other_runtime{ExternalTextureRenderApp, other_platform};
  render_scene_external_texture_visible = true;
  runtime.InvalidateRoot();
  runtime.BuildRenderFrame();
  other_runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});
  other_runtime.BuildRenderFrame();

  const int first_runtime_requests = platform.requested_frames;
  const int second_runtime_requests = other_platform.requested_frames;
  subscription.Cancel();
  texture->PublishFrame();
  REQUIRE(notifications == 3);
  platform.RunPlatformModuleTasks();
  other_platform.RunPlatformModuleTasks();
  REQUIRE(platform.requested_frames == first_runtime_requests + 1);
  REQUIRE(other_platform.requested_frames == second_runtime_requests + 1);
}

TEST_CASE("InFramePaintInvalidationDoesNotScheduleRedundantWork") {
  TestPlatform platform;
  UiWindow runtime{FramePaintInvalidationApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});

  const FrameCommit& commit = runtime.BuildCommit();

  REQUIRE_FALSE(commit.next_frame_deadline.has_value());
}

TEST_CASE("ExtensionGeometryUsesBorrowedTextMeasurerAndInvalidatesOnlyWhenMeasurementInputsChange") {
  geometry_used_expected_text_measurer = false;
  geometry_text_measurement_count = 0;
  geometry_measured_text_width = 0.0F;
  TestPlatform platform;
  expected_geometry_text_measurer = &platform;
  UiWindow runtime{GeometryMeasurementApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});

  runtime.BuildRenderFrame();
  const auto* mounted = runtime.RootNode();
  REQUIRE(mounted != nullptr);
  REQUIRE(geometry_used_expected_text_measurer);
  REQUIRE(geometry_text_measurement_count == 1);
  REQUIRE(geometry_measured_text_width == 10.0F);
  REQUIRE(geometry_local_origin == Point{});
  REQUIRE(geometry_window_bounds == mounted->PresentationBounds());
  const std::uint64_t initial_revision = mounted->render_node.foreground.Revision();
  const std::uint64_t initial_content_revision = mounted->render_node.content.Revision();
  const PaintCommand* initial_commands = mounted->render_node.foreground.Commands().data();

  runtime.BuildRenderFrame();
  REQUIRE(geometry_text_measurement_count == 1);
  REQUIRE(mounted->render_node.foreground.Revision() == initial_revision);
  REQUIRE(mounted->render_node.foreground.Commands().data() == initial_commands);

  geometry_measurement_changed = true;
  runtime.BuildRenderFrame();
  REQUIRE(geometry_text_measurement_count == 2);
  REQUIRE(geometry_measured_text_width == 40.0F);
  REQUIRE(geometry_window_origin.x == 30.0F);
  REQUIRE(geometry_local_origin == Point{});
  REQUIRE(geometry_window_bounds == mounted->PresentationBounds());
  REQUIRE(mounted->render_node.foreground.Revision() > initial_revision);
  REQUIRE(mounted->render_node.content.Revision() == initial_content_revision);
}

TEST_CASE("MountedNodeConvertsPointsAndAxisAlignedWindowBounds") {
  detail::MountedNode mounted;
  mounted.presentation.resolved_transform = Transform2D{
      .m11 = 0.0F,
      .m12 = 2.0F,
      .m21 = -3.0F,
      .m22 = 0.0F,
      .translate_x = 10.0F,
      .translate_y = 20.0F,
  };
  const huxerui::ViewNode& node = mounted;

  const Point window_point = node.LocalToWindow({1.0F, 2.0F});
  REQUIRE(window_point == Point{4.0F, 22.0F});
  REQUIRE(node.WindowToLocal(window_point) == Point{1.0F, 2.0F});
  REQUIRE(node.LocalToWindowBounds({1.0F, 2.0F, 4.0F, 3.0F}) == Rect{-5.0F, 22.0F, 9.0F, 8.0F});

  mounted.presentation.resolved_transform = Transform2D{
      .m11 = 0.0F,
      .m12 = 0.0F,
      .m21 = 0.0F,
      .m22 = 0.0F,
      .translate_x = 10.0F,
      .translate_y = 20.0F,
  };
  REQUIRE_FALSE(node.WindowToLocal({10.0F, 20.0F}).has_value());
}

TEST_CASE("MountedNodeExposesPaddingDeflatedContentBounds") {
  detail::MountedNode mounted;
  mounted.bounds = {0.0F, 0.0F, 100.0F, 60.0F};
  const huxerui::ViewNode& node = mounted;

  REQUIRE(node.ContentBounds() == node.Bounds());

  mounted.resolved_padding = {.top = 10.0F, .right = 8.0F, .bottom = 12.0F, .left = 6.0F};
  REQUIRE(node.ContentBounds() == Rect{6.0F, 10.0F, 86.0F, 38.0F});

  mounted.resolved_padding = EdgeInsets::All(80.0F);
  REQUIRE(node.ContentBounds() == Rect{80.0F, 80.0F, 0.0F, 0.0F});
}

TEST_CASE("OpacityAnimationUpdatesOnlyTheOwningRenderNode") {
  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{RetainedOpacityApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});
  runtime.BuildRenderFrame();

  retained_opacity_faded = true;
  runtime.BuildRenderFrame();
  const auto* mounted_root = runtime.RootNode();
  REQUIRE(mounted_root != nullptr);
  REQUIRE(mounted_root->children.size() == 2);
  const auto* text = mounted_root->children[0].get();
  const auto* checkbox = mounted_root->children[1].get();
  const std::uint64_t root_revision = mounted_root->render_node.revision;
  const std::uint64_t root_foreground_revision = mounted_root->render_node.foreground.Revision();
  const std::uint64_t text_content_revision = text->render_node.content.Revision();
  const std::uint64_t checkbox_foreground_revision = checkbox->render_node.foreground.Revision();
  const PaintCommand* text_commands = text->render_node.content.Commands().data();
  const PaintCommand* checkbox_commands = checkbox->render_node.foreground.Commands().data();

  platform.AdvanceTime(0.5);
  const RenderFrame& middle = runtime.BuildRenderFrame();
  REQUIRE(mounted_root->render_node.revision > root_revision);
  REQUIRE(std::abs(mounted_root->render_node.opacity - 0.5F) < 0.01F);
  REQUIRE(text->render_node.opacity == 1.0F);
  REQUIRE(checkbox->render_node.opacity == 1.0F);
  REQUIRE(std::abs(text->PresentationOpacity() - 0.5F) < 0.01F);
  REQUIRE(mounted_root->render_node.foreground.Revision() == root_foreground_revision);
  REQUIRE(text->render_node.content.Revision() == text_content_revision);
  REQUIRE(checkbox->render_node.foreground.Revision() == checkbox_foreground_revision);
  REQUIRE(text->render_node.content.Commands().data() == text_commands);
  REQUIRE(checkbox->render_node.foreground.Commands().data() == checkbox_commands);
  REQUIRE(std::get<DrawTextCommand>(text->render_node.content.Commands().front()).style.foreground.alpha == 1.0F);
  REQUIRE_FALSE(middle.damage.full);
  REQUIRE_FALSE(middle.damage.rects.empty());
}

TEST_CASE("ScrollViewUpdatesOnlyItsRetainedChildrenTransform") {
  TestPlatform platform;
  UiWindow runtime{RetainedScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 60.0F}});
  runtime.BuildRenderFrame();

  const auto* scroll_view = runtime.RootNode();
  REQUIRE(scroll_view != nullptr);
  REQUIRE(scroll_view->children.size() == 1);
  const auto* content = scroll_view->children[0].get();
  REQUIRE(content->children.size() == 3);
  const auto* first = content->children[0].get();
  const Point content_offset = content->layout_offset;
  const std::uint64_t scroll_revision = scroll_view->render_node.revision;
  const std::uint64_t content_revision = content->render_node.revision;
  const std::uint64_t first_revision = first->render_node.revision;
  const std::uint64_t first_content_revision = first->render_node.content.Revision();
  const PaintCommand* first_commands = first->render_node.content.Commands().data();
  const Rect first_bounds = first->PresentationBounds();

  runtime.HandleScrollInput(ScrollInputEvent{{50.0F, 30.0F}, 0.0F, 20.0F});
  const RenderFrame& scrolled = runtime.BuildRenderFrame();

  REQUIRE(scroll_view->scroll_state->offset_y == 20.0F);
  REQUIRE(content->layout_offset.x == content_offset.x);
  REQUIRE(content->layout_offset.y == content_offset.y);
  REQUIRE(scroll_view->render_node.children_transform.translate_x == 0.0F);
  REQUIRE(scroll_view->render_node.children_transform.translate_y == -20.0F);
  REQUIRE(scroll_view->render_node.revision > scroll_revision);
  REQUIRE(content->render_node.revision == content_revision);
  REQUIRE(first->render_node.revision == first_revision);
  REQUIRE(first->render_node.content.Revision() == first_content_revision);
  REQUIRE(first->render_node.content.Commands().data() == first_commands);
  REQUIRE(first->PresentationBounds().y == first_bounds.y - 20.0F);
  REQUIRE_FALSE(scrolled.damage.full);
  REQUIRE(DamageContains(scrolled.damage, {0.0F, 0.0F, 100.0F, 60.0F}));
}

TEST_CASE("ViewportChangesProduceFullDamage") {
  TestPlatform platform;
  platform.platform_resources = BuiltinTestResources();
  UiWindow runtime{RenderSceneApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});
  runtime.BuildRenderFrame();

  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  const RenderFrame& resized = runtime.BuildRenderFrame();
  REQUIRE(resized.damage.full);
  REQUIRE(resized.damage.rects.size() == 1);
  REQUIRE(resized.damage.rects[0].x == 0.0F);
  REQUIRE(resized.damage.rects[0].y == 0.0F);
  REQUIRE(resized.damage.rects[0].width == 200.0F);
  REQUIRE(resized.damage.rects[0].height == 120.0F);

  runtime.SetWindowMetrics({.viewport = {}});
  REQUIRE(runtime.BuildRenderFrame().scene.root == nullptr);
  runtime.SetWindowMetrics({.viewport = {200.0F, 120.0F}});
  const RenderFrame& restored = runtime.BuildRenderFrame();
  REQUIRE(restored.damage.full);
  REQUIRE(restored.damage.rects.size() == 1);
}

TEST_CASE("RemovedAndInsertedNodesDamageTheirCommittedBounds") {
  TestPlatform platform;
  UiWindow runtime{RemovalDamageApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});

  const RenderFrame& first_frame = runtime.BuildRenderFrame();
  REQUIRE(first_frame.scene.root != nullptr);
  const auto* mounted_root = runtime.RootNode();
  REQUIRE(mounted_root != nullptr);
  const Rect committed_bounds = mounted_root->PresentationBounds();

  removal_damage_visible = false;
  const RenderFrame& removed = runtime.BuildRenderFrame();
  REQUIRE_FALSE(removed.damage.full);
  REQUIRE(DamageContains(removed.damage, committed_bounds));

  removal_damage_visible = true;
  const RenderFrame& inserted = runtime.BuildRenderFrame();
  REQUIRE_FALSE(inserted.damage.full);
  REQUIRE(DamageContains(inserted.damage, committed_bounds));
}

TEST_CASE("ReorderedRenderChildrenDamageTheirSharedBounds") {
  TestPlatform platform;
  UiWindow runtime{ChildOrderDamageApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});
  runtime.BuildRenderFrame();

  const auto* mounted_root = runtime.RootNode();
  REQUIRE(mounted_root != nullptr);
  REQUIRE(mounted_root->children.size() == 2);
  const std::uint64_t first_id = mounted_root->children[0]->identity;
  const std::uint64_t second_id = mounted_root->children[1]->identity;
  const Rect bounds = mounted_root->children[0]->PresentationBounds();

  child_order_reversed = true;
  const RenderFrame& reordered = runtime.BuildRenderFrame();
  mounted_root = runtime.RootNode();
  REQUIRE(mounted_root->children[0]->identity == second_id);
  REQUIRE(mounted_root->children[1]->identity == first_id);
  REQUIRE_FALSE(reordered.damage.full);
  REQUIRE(DamageContains(reordered.damage, bounds));
}

TEST_CASE("ClipChangesDamageOldAndNewClippedSubtreeBounds") {
  TestPlatform platform;
  UiWindow runtime{ClipDamageApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});
  runtime.BuildRenderFrame();

  clip_damage_expanded = true;
  const RenderFrame& expanded = runtime.BuildRenderFrame();
  REQUIRE_FALSE(expanded.damage.full);
  REQUIRE(DamageContains(expanded.damage, Rect{0.0F, 0.0F, 100.0F, 60.0F}));
}

TEST_CASE("OffscreenParentsRemainVisibleWhenAnOverflowingChildIsVisible") {
  TestPlatform platform;
  UiWindow runtime{OverflowingChildApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});

  const RenderFrame& frame = runtime.BuildRenderFrame();
  REQUIRE(frame.scene.root != nullptr);
  const auto* mounted_root = runtime.RootNode();
  REQUIRE(mounted_root != nullptr);
  REQUIRE(mounted_root->children.size() == 1);
  const auto* parent = mounted_root->children[0].get();
  REQUIRE(parent->children.size() == 1);
  const RenderNode* parent_render_node = FindRenderNode(*frame.scene.root, parent->identity);
  const RenderNode* child = FindRenderNode(*frame.scene.root, parent->children[0]->identity);
  REQUIRE(parent_render_node != nullptr);
  REQUIRE(parent_render_node->visible);
  REQUIRE(child != nullptr);
  REQUIRE(child->visible);
}

TEST_CASE("OffscreenClipsKeepOverflowingChildrenInvisible") {
  TestPlatform platform;
  UiWindow runtime{ClippedOverflowingChildApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});

  const RenderFrame& frame = runtime.BuildRenderFrame();
  REQUIRE(frame.scene.root != nullptr);
  const auto* mounted_root = runtime.RootNode();
  REQUIRE(mounted_root != nullptr);
  REQUIRE(mounted_root->children.size() == 1);
  const auto* parent = mounted_root->children[0].get();
  REQUIRE(parent->children.size() == 1);
  const RenderNode* parent_render_node = FindRenderNode(*frame.scene.root, parent->identity);
  const RenderNode* child = FindRenderNode(*frame.scene.root, parent->children[0]->identity);
  REQUIRE(parent_render_node != nullptr);
  REQUIRE_FALSE(parent_render_node->visible);
  REQUIRE(child != nullptr);
  REQUIRE_FALSE(child->visible);
}

TEST_CASE("PaintBoundsKeepOffscreenNodesVisibleWhenTheirCommandsOverflowIntoTheViewport") {
  TestPlatform platform;
  UiWindow runtime{OverflowingPaintApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});

  const RenderFrame& first = runtime.BuildRenderFrame();
  const auto* mounted = runtime.RootNode();
  REQUIRE(mounted != nullptr);
  const RenderNode* render_node = FindRenderNode(*first.scene.root, mounted->identity);
  REQUIRE(render_node != nullptr);
  REQUIRE(render_node->visible);
  REQUIRE(render_node->foreground.Bounds() == Rect{-200.0F, 0.0F, 80.0F, 20.0F});
  REQUIRE(BrushIsColor(std::get<DrawRectCommand>(render_node->foreground.Commands().front()).brush, Color::Black()));

  overflowing_paint_changed = true;
  const RenderFrame& changed = runtime.BuildRenderFrame();
  render_node = FindRenderNode(*changed.scene.root, mounted->identity);
  REQUIRE(render_node != nullptr);
  REQUIRE(render_node->visible);
  REQUIRE(BrushIsColor(std::get<DrawRectCommand>(render_node->foreground.Commands().front()).brush, Color::White()));
  REQUIRE_FALSE(changed.damage.full);
  REQUIRE(DamageContains(changed.damage, {0.0F, 0.0F, 80.0F, 20.0F}));
}

TEST_CASE("ShadowsPaintBehindContentAndInvalidateTheirOverflow") {
  TestPlatform platform;
  UiWindow runtime{ShadowApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});

  const RenderFrame& first = runtime.BuildRenderFrame();
  const auto* mounted_root = runtime.RootNode();
  REQUIRE(mounted_root != nullptr);
  REQUIRE(mounted_root->children.size() == 1);
  const auto* mounted = mounted_root->children.front().get();
  const RenderNode* render_node = FindRenderNode(*first.scene.root, mounted->identity);
  REQUIRE(render_node != nullptr);
  REQUIRE(render_node->content.Commands().size() == 2);
  const auto* shadow = std::get_if<DrawShadowCommand>(&render_node->content.Commands()[0]);
  REQUIRE(shadow != nullptr);
  REQUIRE(shadow->corner_radii == 6.0F);
  REQUIRE(std::holds_alternative<DrawRectCommand>(render_node->content.Commands()[1]));
  REQUIRE(render_node->content.Bounds() == Rect{-4.0F, -3.0F, 176.0F, 36.0F});

  shadow_changed = true;
  const RenderFrame& changed = runtime.BuildRenderFrame();
  render_node = FindRenderNode(*changed.scene.root, mounted->identity);
  REQUIRE(render_node != nullptr);
  shadow = std::get_if<DrawShadowCommand>(&render_node->content.Commands()[0]);
  REQUIRE(shadow != nullptr);
  REQUIRE(shadow->color.alpha == 0.4F);
  REQUIRE_FALSE(changed.damage.full);
  REQUIRE(DamageContains(changed.damage, Rect{0.0F, 0.0F, 160.0F, 33.0F}));
}

TEST_CASE("CanvasRecordsInContentLocalCoordinatesAndReusesCleanPaint") {
  canvas_paint_count = 0;
  TestPlatform platform;
  UiWindow runtime{CanvasApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});

  const RenderFrame& first = runtime.BuildRenderFrame();
  const auto* mounted_root = runtime.RootNode();
  REQUIRE(mounted_root != nullptr);
  REQUIRE(mounted_root->children.size() == 1);
  const auto* mounted = mounted_root->children.front().get();
  const RenderNode* render_node = FindRenderNode(*first.scene.root, mounted->identity);
  REQUIRE(render_node != nullptr);
  REQUIRE(canvas_paint_count == 1);
  REQUIRE(render_node->content.Commands().size() == 3);
  REQUIRE(std::holds_alternative<PushTransformCommand>(render_node->content.Commands()[0]));
  REQUIRE(std::get<PushTransformCommand>(render_node->content.Commands()[0]).transform.translate_x == 10.0F);
  REQUIRE(std::get<PushTransformCommand>(render_node->content.Commands()[0]).transform.translate_y == 10.0F);
  REQUIRE(BrushIsColor(std::get<DrawRectCommand>(render_node->content.Commands()[1]).brush, Color::Black()));
  REQUIRE(std::holds_alternative<PopTransformCommand>(render_node->content.Commands()[2]));
  REQUIRE(render_node->content.Bounds() == Rect{10.0F, 10.0F, 60.0F, 40.0F});
  const std::uint64_t first_revision = render_node->revision;

  runtime.BuildRenderFrame();
  REQUIRE(canvas_paint_count == 1);

  canvas_changed = true;
  const RenderFrame& changed = runtime.BuildRenderFrame();
  render_node = FindRenderNode(*changed.scene.root, mounted->identity);
  REQUIRE(render_node != nullptr);
  REQUIRE(canvas_paint_count == 2);
  REQUIRE(render_node->revision > first_revision);
  REQUIRE(BrushIsColor(std::get<DrawRectCommand>(render_node->content.Commands()[1]).brush, Color::White()));
  REQUIRE_FALSE(changed.damage.full);
  REQUIRE(DamageContains(changed.damage, Rect{10.0F, 10.0F, 60.0F, 40.0F}));
}

TEST_CASE("AncestorClipsHideOverflowingPaintOutsideTheirViewport") {
  TestPlatform platform;
  UiWindow runtime{ClippedOverflowingPaintApp, platform};
  runtime.SetWindowMetrics({.viewport = {160.0F, 100.0F}});

  const RenderFrame& frame = runtime.BuildRenderFrame();
  const auto* scroll_view = runtime.RootNode();
  REQUIRE(scroll_view != nullptr);
  REQUIRE(scroll_view->children.size() == 1);
  const RenderNode* child = FindRenderNode(*frame.scene.root, scroll_view->children.front()->identity);
  REQUIRE(child != nullptr);
  REQUIRE_FALSE(child->visible);
  REQUIRE_FALSE(scroll_view->render_node.visible);
}

TEST_CASE("ShadowModifierRejectsInvalidValues") {
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const auto rejects = [](Shadow shadow) {
    invalid_shadow = shadow;
    TestPlatform platform;
    UiWindow runtime{InvalidShadowApp, platform};
    runtime.SetWindowMetrics({.viewport = {120.0F, 80.0F}});
    REQUIRE_THROWS_AS(runtime.BuildFrame(), std::invalid_argument);
  };

  rejects(Shadow{.color = Color::Black(), .blur_radius = -1.0F});
  rejects(Shadow{.color = Color::Black(), .blur_radius = nan});
  rejects(Shadow{.color = Color::Black(), .spread = nan});
}

TEST_CASE("BorderPaintsInForegroundAfterClippedChildrenAndReusesContentOnBorderChange") {
  static State<Color> border_color;
  static constexpr Color card_background = Color::Rgb(248, 250, 252);
  static constexpr Color header_background = Color::Rgb(30, 41, 59);
  static constexpr Color initial_border = Color::Rgb(148, 163, 184);
  static constexpr Color updated_border = Color::Rgb(37, 99, 235);
  static constexpr Color overlay_color = Color::Rgb(16, 185, 129);
  static constexpr Color focus_color = Color::Rgb(245, 158, 11);

  TestPlatform platform;
  UiWindow runtime(
      []() -> View {
        border_color = UseState(initial_border);
        ThemeSpec spec = HuxerLightThemeSpec();
        spec.interactions.focus_ring = FocusRing{focus_color, 2.0F, 3.0F};
        return Theme {
          ThemeDefinition{spec},
          Stack {
            Column {
              Spacer().With(Frame{120.0F, 36.0F}, Background{header_background}),
            }.With(
                Frame{120.0F, 80.0F},
                Background{card_background},
                Border{border_color, 1.0F},
                CornerRadius{12.0F},
                ClipChildren{},
                Focusable{},
                OverflowPaint{overlay_color}
            ),
          },
        };
      },
      platform
  );
  runtime.SetWindowMetrics({.viewport = {160.0F, 120.0F}});
  runtime.BuildFrame();
  runtime.HandleKeyEvent(KeyEvent{.type = KeyEventType::Down, .key = Key::Tab});
  const FlattenedScene& focused = runtime.BuildFrame();

  std::optional<std::size_t> card_fill_index;
  std::optional<std::size_t> push_clip_index;
  std::optional<std::size_t> header_fill_index;
  std::optional<std::size_t> pop_clip_index;
  std::optional<std::size_t> border_index;
  std::optional<std::size_t> above_content_index;
  std::optional<std::size_t> focus_ring_index;
  const auto& commands = focused.Commands();
  for (std::size_t i = 0; i < commands.size(); ++i) {
    if (const auto* rect = std::get_if<DrawRectCommand>(&commands[i])) {
      if (BrushIsColor(rect->brush, card_background)) {
        card_fill_index = i;
      } else if (BrushIsColor(rect->brush, header_background)) {
        header_fill_index = i;
      } else if (BrushIsColor(rect->brush, overlay_color)) {
        above_content_index = i;
      }
    } else if (const auto* clip = std::get_if<PushClipCommand>(&commands[i]);
               clip && clip->rect == Rect{0.0F, 0.0F, 120.0F, 80.0F} && clip->corner_radii == CornerRadii{12.0F}) {
      push_clip_index = i;
    } else if (std::holds_alternative<PopClipCommand>(commands[i]) && push_clip_index && !pop_clip_index) {
      pop_clip_index = i;
    } else if (const auto* border = std::get_if<DrawBorderCommand>(&commands[i])) {
      if (border->color == initial_border) {
        border_index = i;
      } else if (border->color == focus_color) {
        focus_ring_index = i;
      }
    }
  }

  REQUIRE(card_fill_index.has_value());
  REQUIRE(push_clip_index.has_value());
  REQUIRE(header_fill_index.has_value());
  REQUIRE(pop_clip_index.has_value());
  REQUIRE(border_index.has_value());
  REQUIRE(above_content_index.has_value());
  REQUIRE(focus_ring_index.has_value());
  CHECK(*card_fill_index < *push_clip_index);
  CHECK(*push_clip_index < *header_fill_index);
  CHECK(*header_fill_index < *pop_clip_index);
  CHECK(*pop_clip_index < *border_index);
  CHECK(*border_index < *above_content_index);
  CHECK(*above_content_index < *focus_ring_index);

  const auto* stack_node = runtime.RootNode()->children.front().get();
  REQUIRE(stack_node != nullptr);
  REQUIRE_FALSE(stack_node->children.empty());
  const auto* card_node = stack_node->children.front().get();
  REQUIRE(card_node != nullptr);
  const std::uint64_t content_revision = card_node->render_node.content.Revision();
  const std::uint64_t foreground_revision = card_node->render_node.foreground.Revision();
  CHECK_FALSE(std::ranges::any_of(card_node->render_node.content.Commands(), [](const PaintCommand& command) {
    return std::holds_alternative<DrawBorderCommand>(command);
  }));

  border_color = updated_border;
  const FlattenedScene& updated = runtime.BuildFrame();
  CHECK(card_node->render_node.content.Revision() == content_revision);
  CHECK(card_node->render_node.foreground.Revision() > foreground_revision);
  CHECK(FindBorderWithColor(updated, updated_border) != nullptr);
  CHECK(FindBorderWithColor(updated, initial_border) == nullptr);
}

TEST_CASE("ImageBorderPaintsAboveBitmapContent") {
  static constexpr Color border_color = Color::Rgb(59, 130, 246);
  TestPlatform platform;
  UiWindow runtime(
      []() -> View {
        Bitmap bitmap = Bitmap::FromRgba8(2, 2, std::vector<std::byte>(16, std::byte{0xFF}));
        return Image(std::move(bitmap))
            .Fit(ImageFit::Cover)
            .With(Frame{48.0F, 48.0F}, CornerRadius{10.0F}, Border{border_color, 1.0F});
      },
      platform
  );
  runtime.SetWindowMetrics({.viewport = {80.0F, 80.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  std::optional<std::size_t> image_index;
  std::optional<std::size_t> border_index;
  const auto& commands = scene.Commands();
  for (std::size_t i = 0; i < commands.size(); ++i) {
    if (std::holds_alternative<DrawImageCommand>(commands[i])) {
      image_index = i;
    } else if (const auto* border = std::get_if<DrawBorderCommand>(&commands[i]);
               border && border->color == border_color) {
      border_index = i;
    }
  }
  REQUIRE(image_index.has_value());
  REQUIRE(border_index.has_value());
  CHECK(*image_index < *border_index);
}

TEST_CASE("PerEdgeBordersPaintExpectedPrimitivesAndInterpolateInIndication") {
  static constexpr Color accent = Color::Rgb(59, 130, 246);
  static constexpr Color bottom_color = Color::Rgb(220, 38, 38);

  CHECK(Border(accent, 2.0F).IsUniform());
  CHECK_FALSE(Border::Left(accent, 3.0F).IsUniform());
  CHECK(Border::Horizontal(accent, 2.0F).widths == EdgeInsets{.right = 2.0F, .left = 2.0F});
  CHECK(Border::Vertical(accent, 2.0F).widths == EdgeInsets{.top = 2.0F, .bottom = 2.0F});
  CHECK_FALSE(Border(accent, 0.0F).IsVisible());
  {
    TestPlatform invalid_platform;
    REQUIRE_THROWS_AS(
        (UiWindow{[]() -> View { return Column {}.With(Border::Left(accent, -1.0F)); }, invalid_platform}.BuildFrame()),
        std::invalid_argument
    );
  }
  {
    TestPlatform invalid_platform;
    REQUIRE_THROWS_AS(
        (UiWindow{
             []() -> View {
               return Column {}.With(
                   Border(accent, EdgeInsets{0.0F, std::numeric_limits<float>::quiet_NaN(), 0.0F, 0.0F})
               );
             },
             invalid_platform}
             .BuildFrame()),
        std::invalid_argument
    );
  }

  TestPlatform platform;
  UiWindow runtime(
      []() -> View {
        return Stack {
          Column {
            // Single straight left edge -> unclipped DrawRectCommand.
            Column {}.With(Frame{80.0F, 24.0F}, Border::Left(accent, 3.0F)),
            // Single rounded bottom edge -> PushClipCommand + DrawRectCommand + PopClipCommand.
            Column {}.With(Frame{80.0F, 24.0F}, CornerRadius{8.0F}, Border::Bottom(bottom_color, 2.0F)),
            // Multi-edge rounded border -> EvenOdd FillPathCommand.
            Column {}.With(
                Frame{80.0F, 24.0F},
                CornerRadius{8.0F},
                Border(Color::Rgb(16, 185, 129), EdgeInsets{.top = 1.0F, .left = 4.0F})
            ),
            // Interactive View animating from left border to bottom border on press.
            Column {}
                .OnClick([] {})
                .With(
                    Frame{80.0F, 24.0F},
                    Border::Left(accent, 4.0F),
                    Indication{
                        .press = IndicationLayer{
                            .border = Border::Bottom(bottom_color, 2.0F),
                            .enter = TweenSpec{0.2, Easing::Linear},
                        },
                    }
                ),
          }.With(Spacing(4.0F)),
        }.With(Align(HorizontalAlignment::Start, VerticalAlignment::Start));
      },
      platform
  );
  runtime.SetWindowMetrics({.viewport = {160.0F, 160.0F}});
  const FlattenedScene& scene = runtime.BuildFrame();

  const DrawRectCommand* left_bar = FindRectWithColor(scene, accent);
  REQUIRE(left_bar != nullptr);
  CHECK(left_bar->rect == Rect{0.0F, 0.0F, 3.0F, 24.0F});

  const DrawRectCommand* bottom_bar = FindRectWithColor(scene, bottom_color);
  REQUIRE(bottom_bar != nullptr);
  CHECK(bottom_bar->rect == Rect{0.0F, 22.0F, 80.0F, 2.0F});

  const bool has_multi_edge_ring = std::ranges::any_of(scene.Commands(), [](const PaintCommand& command) {
    const auto* fill = std::get_if<FillPathCommand>(&command);
    return fill != nullptr && fill->fill_rule == PathFillRule::EvenOdd &&
           BrushIsColor(fill->brush, Color::Rgb(16, 185, 129));
  });
  CHECK(has_multi_edge_ring);

  // Press the 4th item (y = 3 * 28 = 84..108) and advance halfway through its 0.2s linear transition.
  runtime.HandlePointerEvent(PointerEvent{PointerEventType::Down, 1, {20.0F, 96.0F}});
  runtime.BuildFrame();
  platform.AdvanceTime(0.1);
  runtime.BuildFrame();

  REQUIRE_FALSE(runtime.RootNode()->children.empty());
  const auto* column_node = runtime.RootNode()->children.front().get();
  REQUIRE(column_node->children.size() == 4);
  const auto& animated_border = column_node->children[3]->resolved_surface.border;
  REQUIRE(animated_border.has_value());
  CHECK(animated_border->widths.left == Catch::Approx(2.0F));
  CHECK(animated_border->widths.bottom == Catch::Approx(1.0F));
  CHECK(animated_border->widths.top == Catch::Approx(0.0F));
  CHECK(animated_border->widths.right == Catch::Approx(0.0F));
}

} // namespace huxerui::test
