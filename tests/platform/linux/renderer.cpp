#include <catch2/catch_amalgamated.hpp>

#include <gtk/gtk.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include <huxerui/paint.h>
#include <huxerui/text.h>

#include "linux_renderer.h"

#include "text/text_internal.h"
#include "font_test_support.h"

namespace huxerui::test {
namespace {

GskRenderNode* Snapshot(detail::LinuxRenderer& renderer, const RenderFrame& frame) {
  GtkSnapshot* snapshot = gtk_snapshot_new();
  renderer.Snapshot(snapshot, frame);
  GskRenderNode* node = gtk_snapshot_free_to_node(snapshot);
  REQUIRE(node != nullptr);
  return node;
}

void RenderSnapshot(detail::LinuxRenderer& renderer, const RenderFrame& frame, cairo_surface_t* surface) {
  GskRenderNode* node = Snapshot(renderer, frame);
  cairo_t* context = cairo_create(surface);
  REQUIRE(cairo_status(context) == CAIRO_STATUS_SUCCESS);
  gsk_render_node_draw(node, context);
  cairo_destroy(context);
  gsk_render_node_unref(node);
  cairo_surface_flush(surface);
}

} // namespace

TEST_CASE("LinuxRendererSnapshotsPaintCommandsIntoGskNodes") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  RenderNode root;
  PaintContext paint(root.content, {0.0F, 0.0F, 8.0F, 8.0F});
  paint.DrawRect({1.0F, 1.0F, 6.0F, 6.0F}, Color::Rgb(255, 0, 0));
  paint.Finish();
  RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true}, .revision = 1};

  cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 8, 8);
  REQUIRE(cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS);
  RenderSnapshot(renderer, frame, surface);

  const auto* pixels = reinterpret_cast<const std::uint32_t*>(cairo_image_surface_get_data(surface));
  REQUIRE(pixels[4 * 8 + 4] == 0xFFFF0000U);
  REQUIRE(pixels[0] == 0U);
  cairo_surface_destroy(surface);
  renderer.Discard();
}

TEST_CASE("LinuxRendererTransformsLinearAndRadialGradientSamplingWithoutTransformingGeometry") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const Transform2D quarter_turn{0.0F, 1.0F, -1.0F, 0.0F, 1.0F, 0.0F};
  RenderNode root;
  PaintContext paint(root.content, {0.0F, 0.0F, 44.0F, 20.0F});
  paint.DrawRect(
      {0.0F, 0.0F, 20.0F, 20.0F},
      LinearGradient{
          .start = {0.0F, 0.0F},
          .end = {1.0F, 0.0F},
          .stops = {{0.0F, Color::Rgb(255, 0, 0)}, {1.0F, Color::Rgb(0, 0, 255)}},
          .transform = quarter_turn,
      }
  );
  paint.DrawRect(
      {24.0F, 0.0F, 20.0F, 20.0F},
      RadialGradient{
          .radius = {0.4F, 0.15F},
          .stops = {{0.0F, Color::White()}, {1.0F, Color::Black()}},
          .transform = quarter_turn,
      }
  );
  paint.Finish();
  RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true}, .revision = 1};

  cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 44, 20);
  REQUIRE(cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS);
  RenderSnapshot(renderer, frame, surface);

  const auto* pixels = reinterpret_cast<const std::uint32_t*>(cairo_image_surface_get_data(surface));
  const std::uint32_t linear_top = pixels[2 * 44 + 10];
  const std::uint32_t linear_bottom = pixels[17 * 44 + 10];
  REQUIRE(((linear_top >> 16U) & 0xFFU) > (linear_top & 0xFFU));
  REQUIRE((linear_bottom & 0xFFU) > ((linear_bottom >> 16U) & 0xFFU));
  const std::uint32_t radial_horizontal = pixels[10 * 44 + 39];
  const std::uint32_t radial_vertical = pixels[15 * 44 + 34];
  REQUIRE((radial_vertical & 0xFFU) > (radial_horizontal & 0xFFU));
  cairo_surface_destroy(surface);
  renderer.Discard();
}

TEST_CASE("LinuxRendererStrokesPathsWithLinearAndRadialGradients") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  RenderNode root;
  PaintContext paint(root.content, {0.0F, 0.0F, 48.0F, 24.0F});
  paint.StrokePath(Path::RoundedRect({2.0F, 2.0F, 18.0F, 18.0F}, CornerRadii{2.0F}),
                   LinearGradient{
                       .start = {0.0F, 0.0F},
                       .end = {0.0F, 1.0F},
                       .stops = {{0.0F, Color::Rgb(255, 0, 0)}, {1.0F, Color::Rgb(0, 0, 255)}},
                   },
                   StrokeStyle{.width = 3.0F, .join = StrokeJoin::Round});
  paint.StrokePath(Path{}.MoveTo({34.0F, 12.0F}).LineTo({44.0F, 12.0F}),
                   RadialGradient{
                       .stops = {{0.0F, Color::White()}, {1.0F, Color::Black()}},
                   },
                   {24.0F, 2.0F, 20.0F, 20.0F}, StrokeStyle{.width = 3.0F, .cap = StrokeCap::Round});
  paint.Finish();
  RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true}, .revision = 1};

  cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 48, 24);
  REQUIRE(cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS);
  RenderSnapshot(renderer, frame, surface);

  const auto* pixels = reinterpret_cast<const std::uint32_t*>(cairo_image_surface_get_data(surface));
  const std::uint32_t linear_top = pixels[2 * 48 + 11];
  const std::uint32_t linear_bottom = pixels[19 * 48 + 11];
  REQUIRE(((linear_top >> 16U) & 0xFFU) > (linear_top & 0xFFU));
  REQUIRE((linear_bottom & 0xFFU) > ((linear_bottom >> 16U) & 0xFFU));
  const std::uint32_t radial_center = pixels[12 * 48 + 34];
  const std::uint32_t radial_edge = pixels[12 * 48 + 43];
  REQUIRE((radial_center & 0xFFU) > (radial_edge & 0xFFU));
  cairo_surface_destroy(surface);
  renderer.Discard();
}

TEST_CASE("LinuxRendererDrawsDirectedDashedLines") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  RenderNode root;
  PaintContext paint(root.content, {0.0F, 0.0F, 40.0F, 16.0F});
  paint.DrawLine({4.0F, 8.0F}, {36.0F, 8.0F}, Color::White(),
                 StrokeStyle{.width = 2.0F, .dash_pattern = {4.0F, 4.0F}});
  paint.Finish();
  RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true}, .revision = 1};

  cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 40, 16);
  REQUIRE(cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS);
  RenderSnapshot(renderer, frame, surface);

  const auto* pixels = reinterpret_cast<const std::uint32_t*>(cairo_image_surface_get_data(surface));
  REQUIRE((pixels[8 * 40 + 5] >> 24U) > 0U);
  REQUIRE(pixels[8 * 40 + 10] == 0U);
  cairo_surface_destroy(surface);
  renderer.Discard();
}

TEST_CASE("LinuxRendererArcStartsANewCairoPath") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  RenderNode root;
  PaintContext paint(root.content, {0.0F, 0.0F, 32.0F, 32.0F});
  paint.DrawArc({24.0F, 24.0F}, 4.0F, 0.0F, 1.5707963F, Color::White(), StrokeStyle{.width = 2.0F});
  paint.Finish();
  RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true}, .revision = 1};

  cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 32, 32);
  REQUIRE(cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS);
  RenderSnapshot(renderer, frame, surface);

  const auto* pixels = reinterpret_cast<const std::uint32_t*>(cairo_image_surface_get_data(surface));
  REQUIRE(pixels[12 * 32 + 14] == 0U);
  cairo_surface_destroy(surface);
  renderer.Discard();
}

TEST_CASE("LinuxRendererBorderStartsANewCairoPath") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  RenderNode root;
  PaintContext paint(root.content, {0.0F, 0.0F, 32.0F, 32.0F});
  paint.DrawBorder({20.0F, 20.0F, 10.0F, 10.0F}, Color::White(), StrokeStyle{.width = 2.0F});
  paint.Finish();
  RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true}, .revision = 1};

  cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 32, 32);
  REQUIRE(cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS);
  RenderSnapshot(renderer, frame, surface);

  const auto* pixels = reinterpret_cast<const std::uint32_t*>(cairo_image_surface_get_data(surface));
  REQUIRE(pixels[7 * 32 + 7] == 0U);
  REQUIRE((pixels[20 * 32 + 24] >> 24U) > 0U);
  cairo_surface_destroy(surface);
  renderer.Discard();
}

TEST_CASE("LinuxRendererDrawsNegativeArcSweepCounterclockwise") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  RenderNode root;
  PaintContext paint(root.content, {0.0F, 0.0F, 32.0F, 32.0F});
  paint.DrawArc({16.0F, 16.0F}, 8.0F, 0.0F, -1.5707963F, Color::White(), StrokeStyle{.width = 3.0F});
  paint.Finish();
  RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true}, .revision = 1};

  cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 32, 32);
  REQUIRE(cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS);
  RenderSnapshot(renderer, frame, surface);

  const auto* pixels = reinterpret_cast<const std::uint32_t*>(cairo_image_surface_get_data(surface));
  REQUIRE((pixels[10 * 32 + 22] >> 24U) > 0U);
  REQUIRE(pixels[22 * 32 + 22] == 0U);
  cairo_surface_destroy(surface);
  renderer.Discard();
}

TEST_CASE("LinuxRendererBlurredRectShadowExcludesTheCasterInterior") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  RenderNode root;
  PaintContext paint(root.content, {0.0F, 0.0F, 40.0F, 40.0F});
  paint.DrawShadow({12.0F, 12.0F, 16.0F, 16.0F}, Color::Black(), {}, 6.0F);
  paint.Finish();
  RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true}, .revision = 1};

  cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 40, 40);
  REQUIRE(cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS);
  RenderSnapshot(renderer, frame, surface);

  const auto* pixels = reinterpret_cast<const std::uint32_t*>(cairo_image_surface_get_data(surface));
  REQUIRE((pixels[20 * 40 + 10] >> 24U) > 0U);
  REQUIRE(pixels[20 * 40 + 20] == 0U);
  REQUIRE(pixels[0] == 0U);
  cairo_surface_destroy(surface);
  renderer.Discard();
}

TEST_CASE("LinuxRendererBlurredPathShadowExcludesTheShiftedCasterInterior") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  Path path;
  path.MoveTo({12.0F, 12.0F})
      .LineTo({28.0F, 12.0F})
      .LineTo({28.0F, 28.0F})
      .LineTo({12.0F, 28.0F})
      .Close();
  RenderNode root;
  PaintContext paint(root.content, {0.0F, 0.0F, 48.0F, 40.0F});
  paint.DrawPathShadow(path, Color::Black(), {4.0F, 0.0F}, 6.0F);
  paint.Finish();
  RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true}, .revision = 1};

  cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 48, 40);
  REQUIRE(cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS);
  RenderSnapshot(renderer, frame, surface);

  const auto* pixels = reinterpret_cast<const std::uint32_t*>(cairo_image_surface_get_data(surface));
  REQUIRE((pixels[20 * 48 + 14] >> 24U) > 0U);
  REQUIRE(pixels[20 * 48 + 20] == 0U);
  REQUIRE(pixels[0] == 0U);
  cairo_surface_destroy(surface);
  renderer.Discard();
}

TEST_CASE("LinuxRendererBatchesAdjacentCairoCommandsIntoOneGskNode") {
  detail::LinuxRenderer renderer;
  RenderNode root;
  PaintContext paint(root.content, {0.0F, 0.0F, 20.0F, 20.0F});
  paint.DrawRect({0.0F, 0.0F, 8.0F, 8.0F}, Color::Rgb(255, 0, 0));
  paint.DrawCircle({10.0F, 10.0F}, 4.0F, Color::Rgb(0, 255, 0));
  paint.DrawLine({2.0F, 18.0F}, {18.0F, 18.0F}, Color::Rgb(0, 0, 255), StrokeStyle{.width = 2.0F});
  paint.Finish();
  const RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true}, .revision = 1};

  GskRenderNode* node = Snapshot(renderer, frame);
  REQUIRE(gsk_render_node_get_node_type(node) == GSK_CAIRO_NODE);
  gsk_render_node_unref(node);
  renderer.Discard();
}

TEST_CASE("LinuxUnboundedTextMeasurementIgnoresParagraphAlignment") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  const float unbounded = std::numeric_limits<float>::infinity();
  const TextLayoutMetrics leading =
      renderer.MeasureText("Button", style, unbounded, {.align = TextAlign::Leading, .wrap = TextWrap::NoWrap});
  const TextLayoutMetrics centered =
      renderer.MeasureText("Button", style, unbounded, {.align = TextAlign::Center, .wrap = TextWrap::NoWrap});
  const TextLayoutMetrics trailing =
      renderer.MeasureText("Button", style, unbounded, {.align = TextAlign::Trailing, .wrap = TextWrap::NoWrap});

  REQUIRE(leading.size.width > 0.0F);
  REQUIRE(centered.size == leading.size);
  REQUIRE(trailing.size == leading.size);
  renderer.Discard();
}

TEST_CASE("LinuxFontMetricsArePositiveAndFinite") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const FontMetrics metrics = renderer.Metrics(Font::System(14.0F));
  REQUIRE(metrics.ascent > 0.0F);
  REQUIRE(metrics.descent > 0.0F);
  REQUIRE(metrics.leading >= 0.0F);
  REQUIRE(std::isfinite(metrics.ascent));
  REQUIRE(std::isfinite(metrics.descent));
  renderer.Discard();
}

TEST_CASE("LinuxMeasureRunProducesPositiveAdvance") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  const TextRunMetrics run = renderer.MeasureRun("Hello", style, {});
  REQUIRE(run.advance > 0.0F);
  REQUIRE(run.visual_bounds.width > 0.0F);
  REQUIRE(run.font_metrics.ascent > 0.0F);
  renderer.Discard();
}

TEST_CASE("LinuxTextLayoutHonorsExplicitDirection") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  const std::unique_ptr<detail::TextLayoutBackend> left_to_right = renderer.CreatePlatformTextLayout(
      "abc",
      style,
      200.0F,
      {.shaping = {.direction = TextDirection::LeftToRight}, .wrap = TextWrap::NoWrap}
  );
  const std::unique_ptr<detail::TextLayoutBackend> right_to_left = renderer.CreatePlatformTextLayout(
      "abc",
      style,
      200.0F,
      {.shaping = {.direction = TextDirection::RightToLeft}, .wrap = TextWrap::NoWrap}
  );
  const Rect left_to_right_start = left_to_right->CaretRect(0, TextAffinity::Downstream);
  const Rect left_to_right_end = left_to_right->CaretRect(3, TextAffinity::Downstream);
  const Rect right_to_left_start = right_to_left->CaretRect(0, TextAffinity::Downstream);
  const Rect right_to_left_end = right_to_left->CaretRect(3, TextAffinity::Downstream);
  REQUIRE(left_to_right_end.x > left_to_right_start.x);
  REQUIRE(right_to_left_start.x > right_to_left_end.x);
  renderer.Discard();
}

TEST_CASE("LinuxTextLayoutReturnsDisjointRangesForMixedDirectionText") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  const std::unique_ptr<detail::TextLayoutBackend> layout =
      renderer.CreatePlatformTextLayout("abc \u05D0\u05D1\u05D2 def", style, 300.0F, {.wrap = TextWrap::NoWrap});
  const std::vector<Rect> rects = layout->RangeRects({1, 6});

  REQUIRE(rects.size() == 2);
  REQUIRE(rects[0].width > 0.0F);
  REQUIRE(rects[1].width > 0.0F);
  REQUIRE_FALSE(rects[0].Intersects(rects[1]));
  renderer.Discard();
}

TEST_CASE("LinuxWordWrappingPreservesUtf8ScalarBoundaries") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  const float character_width = renderer.MeasureRun("\u4E16", style, {}).advance;
  const TextLayoutMetrics metrics =
      renderer.MeasureText("\u4E16\u754C", style, character_width + 0.1F, {.wrap = TextWrap::Word});
  REQUIRE(metrics.line_count == 2);
  const std::unique_ptr<detail::TextLayoutBackend> layout =
      renderer.CreatePlatformTextLayout("\u4E16\u754C", style, character_width + 0.1F, {.wrap = TextWrap::Word});
  REQUIRE(layout->NextCaretOffset(0) == 1);
  REQUIRE(layout->NextCaretOffset(1) == 2);
  renderer.Discard();
}

TEST_CASE("LinuxTextMeasurementPreservesTrailingEmptyLine") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  const TextLayoutMetrics metrics = renderer.MeasureText("one\n", style, 200.0F, {.wrap = TextWrap::NoWrap});
  REQUIRE(metrics.line_count == 2);
  REQUIRE(metrics.last_baseline > metrics.first_baseline);
  renderer.Discard();
}

TEST_CASE("LinuxTextDecorationContributesToRunBounds") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle plain{Font::System(14.0F), Color::Black()};
  const TextStyle decorated{
      Font::System(14.0F),
      Color::Black(),
      TextDecoration::Underline | TextDecoration::StrikeThrough,
  };
  const TextRunMetrics plain_metrics = renderer.MeasureRun("Decorated", plain, {});
  const TextRunMetrics decorated_metrics = renderer.MeasureRun("Decorated", decorated, {});
  REQUIRE(decorated_metrics.advance == plain_metrics.advance);
  REQUIRE(decorated_metrics.visual_bounds.y <= plain_metrics.visual_bounds.y);
  REQUIRE(decorated_metrics.visual_bounds.height >= plain_metrics.visual_bounds.height);
  renderer.Discard();
}

TEST_CASE("LinuxMeasureTextReportsLineCountForNewlines") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  const TextLayoutMetrics metrics = renderer.MeasureText("one\ntwo\nthree", style, 200.0F, {.wrap = TextWrap::NoWrap});
  REQUIRE(metrics.line_count == 3);
  REQUIRE(metrics.size.height > 0.0F);
  REQUIRE(metrics.first_baseline > 0.0F);
  REQUIRE(metrics.last_baseline > metrics.first_baseline);
  renderer.Discard();
}

TEST_CASE("LinuxMeasureTextWrapsAtWordBoundaries") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  const float width = renderer.MeasureText("Hello World", style, 100000.0F, {.wrap = TextWrap::NoWrap}).size.width;
  REQUIRE(width > 0.0F);
  // A width that fits "Hello" but not "Hello World" must break at the space,
  // producing two lines instead of splitting a word mid-glyph.
  const float narrow = width * 0.6F;
  const TextLayoutMetrics wrapped = renderer.MeasureText("Hello World", style, narrow, {.wrap = TextWrap::Word});
  REQUIRE(wrapped.line_count == 2);
  REQUIRE(wrapped.size.width <= narrow);
  renderer.Discard();
}

TEST_CASE("LinuxMeasureTextKeepsSingleLongWordOnOneLineWhenUnbounded") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  const TextLayoutMetrics metrics =
      renderer
          .MeasureText("Supercalifragilistic", style, std::numeric_limits<float>::infinity(), {.wrap = TextWrap::Word});
  REQUIRE(metrics.line_count == 1);
  REQUIRE(metrics.size.width > 0.0F);
  renderer.Discard();
}

TEST_CASE("LinuxTextLayoutCaretOffsetsSkipSurrogatePairs") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  // "A" (1 UTF-16 unit), emoji (2 units), "B" (1 unit); offsets are UTF-16 units.
  const std::unique_ptr<detail::TextLayoutBackend> layout =
      renderer.CreatePlatformTextLayout("A\U0001F600B", style, 200.0F, {.wrap = TextWrap::NoWrap});
  REQUIRE(layout != nullptr);
  REQUIRE(layout->Measure().width > 0.0F);

  REQUIRE(layout->NextCaretOffset(0) == 1);
  REQUIRE(layout->NextCaretOffset(1) == 3);
  REQUIRE(layout->NextCaretOffset(3) == 4);
  REQUIRE(layout->NextCaretOffset(4) == 4);
  REQUIRE(layout->PreviousCaretOffset(4) == 3);
  REQUIRE(layout->PreviousCaretOffset(3) == 1);
  REQUIRE(layout->PreviousCaretOffset(1) == 0);
  REQUIRE(layout->PreviousCaretOffset(0) == 0);

  const std::vector<Rect> rects = layout->RangeRects({0, 4});
  REQUIRE(rects.size() == 1);
  REQUIRE(rects[0].width >= 0.0F);
  renderer.Discard();
}

TEST_CASE("LinuxTextLayoutCaretOffsetsCrossMultibyteCjk") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  // Each CJK character occupies 3 UTF-8 bytes but 1 UTF-16 unit.
  const std::unique_ptr<detail::TextLayoutBackend> layout =
      renderer.CreatePlatformTextLayout("A\u4E16B", style, 200.0F, {.wrap = TextWrap::NoWrap});
  REQUIRE(layout != nullptr);
  REQUIRE(layout->Measure().width > 0.0F);

  REQUIRE(layout->NextCaretOffset(0) == 1);
  REQUIRE(layout->NextCaretOffset(1) == 2);
  REQUIRE(layout->NextCaretOffset(2) == 3);
  REQUIRE(layout->PreviousCaretOffset(3) == 2);
  REQUIRE(layout->PreviousCaretOffset(2) == 1);
  REQUIRE(layout->PreviousCaretOffset(1) == 0);

  // A caret inside the surrogate-adjacent or multibyte region never splits a character.
  const Rect caret = layout->CaretRect(1, TextAffinity::Downstream);
  REQUIRE(caret.width == 1.0F);
  REQUIRE(caret.height > 0.0F);
  renderer.Discard();
}

TEST_CASE("LinuxTextLayoutHitTestStaysWithinUtf16Length") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  const std::unique_ptr<detail::TextLayoutBackend> layout =
      renderer.CreatePlatformTextLayout("hello \U0001F600 world", style, 400.0F, {.wrap = TextWrap::NoWrap});
  REQUIRE(layout != nullptr);

  const float width = layout->Measure().width;
  REQUIRE(width > 0.0F);
  // A click far past the end must clamp to the final UTF-16 offset (14 units for
  // "hello \U0001F600 world"), never beyond it.
  const TextPosition position = layout->HitTest({width * 2.0F, 0.0F});
  REQUIRE(position.offset == 14);
  renderer.Discard();
}

TEST_CASE("LinuxRendererDiscardOnFreshInstanceIsNoOp") {
  detail::LinuxRenderer renderer;
  renderer.Discard();
  // Repeated teardown without any presentation setup must stay a no-op.
  renderer.Discard();
}

TEST_CASE("LinuxShapeRunCacheReturnsIdenticalResults") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  const TextRunMetrics first = renderer.MeasureRun("Hello", style, {});
  const TextRunMetrics second = renderer.MeasureRun("Hello", style, {});
  REQUIRE(second.advance == first.advance);

  const std::unique_ptr<detail::TextLayoutBackend> layout =
      renderer.CreatePlatformTextLayout("Hello World", style, 200.0F, {.wrap = TextWrap::NoWrap});
  REQUIRE(layout != nullptr);
  const std::unique_ptr<detail::TextLayoutBackend> repeated =
      renderer.CreatePlatformTextLayout("Hello World", style, 200.0F, {.wrap = TextWrap::NoWrap});
  REQUIRE(repeated != nullptr);
  REQUIRE(repeated->Measure() == layout->Measure());
  renderer.Discard();
}

TEST_CASE("LinuxShapeRunCacheSurvivesEvictionChurn") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  const float original_run0 = renderer.MeasureRun("Run0", style, {}).advance;
  const float original_run1 = renderer.MeasureRun("Run1", style, {}).advance;
  const float original_run2 = renderer.MeasureRun("Run2", style, {}).advance;
  for (int index = 0; index < 1050; ++index) {
    const TextRunMetrics run = renderer.MeasureRun("Run" + std::to_string(index), style, {});
    REQUIRE(run.advance > 0.0F);
  }
  // 1050 distinct runs overflow kMaxShapedRuns (1024), evicting the earliest
  // entries; re-shaping the evicted runs must reproduce their exact advances.
  REQUIRE(renderer.MeasureRun("Run0", style, {}).advance == original_run0);
  REQUIRE(renderer.MeasureRun("Run1", style, {}).advance == original_run1);
  REQUIRE(renderer.MeasureRun("Run2", style, {}).advance == original_run2);
  renderer.Discard();
}

TEST_CASE("LinuxParagraphCacheRepeatedWrapsAreStable") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  const float unbounded = renderer.MeasureText("Hello World", style, 100000.0F, {.wrap = TextWrap::NoWrap}).size.width;
  const float narrow = unbounded * 0.6F;
  const TextLayoutMetrics first = renderer.MeasureText("Hello World", style, narrow, {.wrap = TextWrap::Word});
  const TextLayoutMetrics second = renderer.MeasureText("Hello World", style, narrow, {.wrap = TextWrap::Word});
  const TextLayoutMetrics third = renderer.MeasureText("Hello World", style, narrow, {.wrap = TextWrap::Word});
  REQUIRE(first.line_count == 2);
  REQUIRE(second.size.width == first.size.width);
  REQUIRE(second.line_count == first.line_count);
  REQUIRE(third.size.width == first.size.width);
  REQUIRE(third.line_count == first.line_count);
  renderer.Discard();
}

TEST_CASE("LinuxParagraphMeasurementIsStableAfterDrawingAnAlignedNoWrapParagraph") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();
  const AttributedText text("Ag · 👩‍💻 العربية");
  const TextStyle style{Font::System(14.0F), Color::Black()};
  const TextLayoutOptions options{.align = TextAlign::Center, .wrap = TextWrap::NoWrap};
  const Rect bounds{0.0F, 0.0F, 240.0F, 32.0F};
  const auto before = renderer.MeasureText(text, style, bounds.width, options);

  RenderNode root;
  PaintContext paint(root.content, bounds);
  paint.DrawText(bounds, text, style, options);
  paint.Finish();
  const RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true}, .revision = 1};
  cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 240, 32);
  REQUIRE(cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS);
  RenderSnapshot(renderer, frame, surface);
  cairo_surface_destroy(surface);

  REQUIRE(renderer.MeasureText(text, style, bounds.width, options) == before);
  renderer.Discard();
}

TEST_CASE("LinuxParagraphCacheSurvivesEviction") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  TextLayoutMetrics original;
  for (int index = 0; index < 300; ++index) {
    const TextLayoutMetrics metrics = renderer.MeasureText(
        "Paragraph number " + std::to_string(index) + " with some words to wrap",
        style,
        200.0F,
        {.wrap = TextWrap::Word}
    );
    REQUIRE(metrics.line_count > 0);
    if (index == 0) {
      original = metrics;
    }
  }
  // 300 paragraphs overflow kMaxParagraphs (256), evicting the earliest
  // entries; re-wrapping the first must reproduce its exact metrics.
  const TextLayoutMetrics repeated =
      renderer.MeasureText("Paragraph number 0 with some words to wrap", style, 200.0F, {.wrap = TextWrap::Word});
  REQUIRE(repeated.size.width == original.size.width);
  REQUIRE(repeated.line_count == original.line_count);
  renderer.Discard();
}

TEST_CASE("LinuxRendererRepeatedLifecycleIsStable") {
  // Repeated Pango/Cairo state creation and teardown must remain independent.
  detail::LinuxRenderer first;
  first.Initialize();
  REQUIRE(first.Metrics(Font::System(14.0F)).ascent > 0.0F);
  first.Discard();

  detail::LinuxRenderer second;
  second.Initialize();
  REQUIRE(second.Metrics(Font::System(14.0F)).ascent > 0.0F);
  second.Discard();

  detail::LinuxRenderer third;
  third.Initialize();
  REQUIRE(third.Metrics(Font::System(14.0F)).ascent > 0.0F);
  third.Discard();

  // A fresh renderer torn down without Initialize() must stay a no-op.
  detail::LinuxRenderer fresh;
  fresh.Discard();
}

TEST_CASE("LinuxAttributedParagraphKeepsMixedFontAndRangeGeometryAligned") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();
  const TextStyle style{Font::System(14.0F), Color::Black()};
  const AttributedText text{
    TextSpan("small "),
    TextSpan("LARGE").Style({.font_size = 36.0F, .font_weight = FontWeight::Bold}),
    TextSpan(" small"),
  };
  const auto metrics = renderer.MeasureText(text, style, 300.0F, {});
  const auto plain = renderer.MeasureText(text.PlainText(), style, 300.0F, {});
  const auto layout = renderer.CreatePlatformTextLayout(text, style, 300.0F, {.align = TextAlign::Center});
  REQUIRE(metrics.size.height > plain.size.height);
  REQUIRE(layout->Measure().height == metrics.size.height);
  const auto rects = layout->RangeRects({0, text.Length()});
  REQUIRE_FALSE(rects.empty());
  const auto caret = layout->CaretRect(0, TextAffinity::Downstream);
  REQUIRE(std::abs(rects.front().x - caret.x) < 1.0F);
  const auto combining = renderer.CreatePlatformTextLayout(
      AttributedText::FromRanges("a\u0301b", {{{1, 2}, {.font_size = 24.0F}}}), style, 200.0F, {});
  REQUIRE(combining->NextCaretOffset(0) == 2);
  REQUIRE(combining->PreviousCaretOffset(2) == 0);
  const auto bidi = renderer.CreatePlatformTextLayout(AttributedText("abc \u05D0\u05D1\u05D2 xyz"), style, 300.0F, {});
  REQUIRE(bidi->RangeRects({2, 5}).size() >= 2);
}

TEST_CASE("LinuxTextLayoutPreservesAffinityAtSoftWraps") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();
  const TextStyle style{Font::Monospace(20.0F), Color::Black()};
  for (const TextDirection direction : {TextDirection::LeftToRight, TextDirection::RightToLeft}) {
    const std::string text = direction == TextDirection::LeftToRight ? "abcdefghijklm" : "אבגדהוזחטיכלמ";
    for (const TextAlign align : {TextAlign::Leading, TextAlign::Center, TextAlign::Trailing}) {
      const auto layout = renderer.CreatePlatformTextLayout(text, style, 62.0F,
          {.shaping = {.direction = direction}, .align = align});
      TextOffset boundary = 1;
      while (boundary < 13 &&
             layout->CaretRect(boundary, TextAffinity::Downstream).y ==
                 layout->CaretRect(boundary - 1, TextAffinity::Downstream).y) {
        ++boundary;
      }
      REQUIRE(boundary < 13);
      const Rect before = layout->CaretRect(boundary, TextAffinity::Upstream);
      const Rect after = layout->CaretRect(boundary, TextAffinity::Downstream);
      REQUIRE(before.y < after.y);
      const auto fragments = layout->RangeRects({boundary - 1, boundary});
      REQUIRE(fragments.size() == 1);
      const float edge = direction == TextDirection::LeftToRight
          ? fragments.front().x + fragments.front().width : fragments.front().x;
      REQUIRE(std::abs(before.x - edge) < 0.1F);
      const TextPosition hit = layout->HitTest({before.x, before.y + before.height * 0.5F});
      REQUIRE(hit.offset == boundary);
      REQUIRE(hit.affinity == TextAffinity::Upstream);
      REQUIRE(layout->CaretRect(hit.offset, hit.affinity) == before);
    }
  }
}

TEST_CASE("LinuxTextLayoutDoesNotMoveBackAcrossExplicitLineBreaks") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();
  const TextStyle style{Font::Monospace(20.0F), Color::Black()};
  for (const std::string separator : {"\n", "\r\n", "\r"}) {
    const auto layout = renderer.CreatePlatformTextLayout("abc" + separator + "xyz", style, 200.0F);
    const TextOffset offset = 3 + static_cast<TextOffset>(separator.size());
    const Rect before = layout->CaretRect(offset, TextAffinity::Upstream);
    const Rect after = layout->CaretRect(offset, TextAffinity::Downstream);
    REQUIRE(before == after);
    REQUIRE(after.y > layout->CaretRect(0, TextAffinity::Downstream).y);
  }
}

TEST_CASE("LinuxTextLayoutCaretHitTestingPreservesAlignedBidiGeometry") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();
  const TextStyle style{Font::Monospace(20.0F), Color::Black()};
  const std::string text = "abc אבג xyz";
  for (const TextAlign align : {TextAlign::Leading, TextAlign::Center, TextAlign::Trailing}) {
    const auto layout = renderer.CreatePlatformTextLayout(
        text, style, 300.0F, {.align = align, .wrap = TextWrap::NoWrap});
    for (TextOffset offset = 0; offset <= 11; ++offset) {
      for (const TextAffinity affinity : {TextAffinity::Upstream, TextAffinity::Downstream}) {
        const Rect caret = layout->CaretRect(offset, affinity);
        const TextPosition hit = layout->HitTest({caret.x, caret.y + caret.height * 0.5F});
        const Rect resolved = layout->CaretRect(hit.offset, hit.affinity);
        REQUIRE(std::abs(resolved.x - caret.x) < 0.1F);
        REQUIRE(resolved.y == caret.y);
      }
    }
  }
}

TEST_CASE("LinuxTextMeasurementCacheReturnsIdenticalMetricsAcrossEvictions") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  std::vector<std::string> texts;
  texts.reserve(600);
  for (int index = 0; index < 600; ++index) {
    texts.push_back("message " + std::to_string(index) +
                    " with enough text to wrap a few times inside a narrow viewport");
  }

  // More distinct texts than the cache holds, so later passes measure through
  // forced evictions; every pass must produce identical metrics either way.
  const auto measure = [&renderer, &texts, &style](std::size_t index) {
    const float width = 120.0F + static_cast<float>(index % 7) * 40.0F;
    return renderer.MeasureText(texts[index], style, width, {.wrap = TextWrap::Word}).size;
  };

  std::vector<Size> first;
  first.reserve(texts.size());
  for (std::size_t index = 0; index < texts.size(); ++index) {
    first.push_back(measure(index));
  }
  for (std::size_t pass = 0; pass < 3; ++pass) {
    for (std::size_t index = 0; index < texts.size(); ++index) {
      const Size size = measure(index);
      REQUIRE(size.width == first[index].width);
      REQUIRE(size.height == first[index].height);
    }
  }
  renderer.Discard();
}

TEST_CASE("LinuxOversizedTextSkipsTheLayoutCacheWithoutEvictingCachedEntries") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  // ParagraphCacheCost() marks paragraphs above paragraph_cache_budget / 64
  // plain bytes as oversized; these exceed that threshold, so every request is
  // handed to the caller as an owning handle instead of being retained.
  const std::string oversized(140'000, 'x');
  const TextLayoutMetrics first =
      renderer.MeasureText(oversized, style, std::numeric_limits<float>::infinity(), {.wrap = TextWrap::NoWrap});
  const TextLayoutMetrics repeated =
      renderer.MeasureText(oversized, style, std::numeric_limits<float>::infinity(), {.wrap = TextWrap::NoWrap});
  REQUIRE(first.size.width > 0.0F);
  REQUIRE(first.size.height > 0.0F);
  REQUIRE(repeated.size.width == first.size.width);
  REQUIRE(repeated.size.height == first.size.height);

  const TextLayoutMetrics cached_before =
      renderer.MeasureText("cached sentence", style, 200.0F, {.wrap = TextWrap::Word});
  for (int index = 0; index < 4; ++index) {
    const TextLayoutMetrics churn = renderer.MeasureText(
        "oversized churn " + std::to_string(index) + " " + oversized,
        style,
        std::numeric_limits<float>::infinity(),
        {.wrap = TextWrap::NoWrap}
    );
    REQUIRE(churn.size.width > 0.0F);
  }

  // The paint path must release the oversized layout with its handle scope too.
  RenderNode root;
  PaintContext paint(root.content, {0.0F, 0.0F, 64.0F, 16.0F});
  paint.DrawText({0.0F, 0.0F, 64.0F, 16.0F}, oversized, style, {.wrap = TextWrap::NoWrap});
  paint.Finish();
  const RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true}, .revision = 1};
  cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 64, 16);
  REQUIRE(cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS);
  RenderSnapshot(renderer, frame, surface);
  cairo_surface_destroy(surface);

  // Oversized requests must not displace reusable entries or corrupt state.
  const TextLayoutMetrics cached_after =
      renderer.MeasureText("cached sentence", style, 200.0F, {.wrap = TextWrap::Word});
  REQUIRE(cached_after.size.width == cached_before.size.width);
  REQUIRE(cached_after.size.height == cached_before.size.height);
  renderer.Discard();
}

TEST_CASE("LinuxTextDpiScalesEveryFontKindAndRefreshesCachedParagraphs") {
  for (const Font& font : {Font::System(20.0F), Font::Monospace(20.0F), Font::Named("DejaVu Sans", 20.0F),
           Font::FromFamily(TestFontFamily(), 20.0F)}) {
    detail::LinuxRenderer renderer;
    detail::LinuxRenderer reference;
    const TextStyle style{font, Color::Black()};
    const TextLayoutOptions options{.wrap = TextWrap::NoWrap};
    const auto initial = renderer.MeasureText("AA", style, 200.0F, options);
    const auto retained = renderer.CreatePlatformTextLayout("AA", style, 200.0F, options);
    const auto original_caret = retained->CaretRect(2, TextAffinity::Upstream);

    for (const double dpi : {144.0, 96.0, 72.0}) {
      CAPTURE(dpi, font.FamilyKind());
      REQUIRE(renderer.UpdateTextDpi(dpi));
      REQUIRE_FALSE(renderer.UpdateTextDpi(dpi));
      const TextStyle expected{font.WithSize(static_cast<float>(20.0 * dpi / 96.0)), Color::Black()};
      REQUIRE(renderer.MeasureText("AA", style, 200.0F, options).size ==
          reference.MeasureText("AA", expected, 200.0F, options).size);
      REQUIRE(renderer.MeasureRun("AA", style, {}).advance ==
          Catch::Approx(reference.MeasureRun("AA", expected, {}).advance));
      REQUIRE(renderer.Metrics(font).ascent == Catch::Approx(reference.Metrics(expected.font).ascent));
      const auto layout = renderer.CreatePlatformTextLayout("AA", style, 200.0F, options);
      const auto expected_layout = reference.CreatePlatformTextLayout("AA", expected, 200.0F, options);
      REQUIRE(layout->Measure() == expected_layout->Measure());
      REQUIRE(layout->CaretRect(2, TextAffinity::Upstream) ==
          expected_layout->CaretRect(2, TextAffinity::Upstream));
      REQUIRE(retained->Measure() == initial.size);
      REQUIRE(retained->CaretRect(2, TextAffinity::Upstream) == original_caret);
      REQUIRE(reference.MeasureText("AA", style, 200.0F, options).size == initial.size);
      REQUIRE(font.Size() == 20.0F);
    }
    for (const double dpi : {-1.0, 0.0, std::numeric_limits<double>::quiet_NaN(),
             std::numeric_limits<double>::infinity()}) {
      REQUIRE(renderer.UpdateTextDpi(144.0));
      REQUIRE(renderer.UpdateTextDpi(dpi));
      REQUIRE_FALSE(renderer.UpdateTextDpi(96.0));
      REQUIRE(renderer.MeasureText("AA", style, 200.0F, options).size == initial.size);
    }
  }
}

TEST_CASE("LinuxTextDpiKeepsAttributedMeasurementCaretAndPaintAlignedAtDeviceScales") {
  detail::LinuxRenderer renderer;
  detail::LinuxRenderer reference;
  const auto font = Font::FromFamily(TestFontFamily(), 20.0F);
  const TextStyle style{font, Color::Black()};
  const TextStyle expected_style{font.WithSize(30.0F), Color::Black()};
  const auto rich = AttributedText::FromRanges("AA", {{{1, 2}, {.font_size = 30.0F, .font_weight = FontWeight::Bold}}});
  const auto expected =
      AttributedText::FromRanges("AA", {{{1, 2}, {.font_size = 45.0F, .font_weight = FontWeight::Bold}}});
  const TextLayoutOptions options{.wrap = TextWrap::NoWrap};
  const auto retained = renderer.CreatePlatformTextLayout(rich, style, 160.0F, options);
  const auto original_size = retained->Measure();
  REQUIRE(renderer.UpdateTextDpi(144.0));
  const auto layout = renderer.CreatePlatformTextLayout(rich, style, 160.0F, options);
  const auto expected_layout = reference.CreatePlatformTextLayout(expected, expected_style, 160.0F, options);
  REQUIRE(renderer.MeasureText(rich, style, 160.0F, options).size == expected_layout->Measure());
  REQUIRE(layout->Measure() == expected_layout->Measure());
  REQUIRE(layout->CaretRect(2, TextAffinity::Upstream).x == Catch::Approx(51.0F));
  REQUIRE(layout->RangeRects({0, 2}) == expected_layout->RangeRects({0, 2}));
  REQUIRE(layout->HitTest({40.0F, 10.0F}).offset == expected_layout->HitTest({40.0F, 10.0F}).offset);
  REQUIRE(retained->Measure() == original_size);

  auto render = [&](detail::LinuxRenderer& target, const AttributedText& text, const TextStyle& text_style,
                    int device_scale) {
    RenderNode root;
    PaintContext paint(root.content, {0.0F, 0.0F, 160.0F, 60.0F});
    paint.DrawText({0.0F, 0.0F, 160.0F, 60.0F}, text, text_style, options);
    paint.Finish();
    RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true}, .revision = 1};
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 160 * device_scale, 60 * device_scale);
    REQUIRE(cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS);
    cairo_surface_set_device_scale(surface, device_scale, device_scale);
    RenderSnapshot(target, frame, surface);
    const auto* data = cairo_image_surface_get_data(surface);
    std::vector<unsigned char> pixels(data, data + cairo_image_surface_get_stride(surface) * 60 * device_scale);
    cairo_surface_destroy(surface);
    return pixels;
  };
  for (const int device_scale : {1, 2}) {
    CAPTURE(device_scale);
    const auto pixels = render(renderer, rich, style, device_scale);
    REQUIRE(pixels == render(reference, expected, expected_style, device_scale));
    bool has_ink = false;
    for (const auto pixel : pixels) has_ink = has_ink || pixel != 0;
    REQUIRE(has_ink);
  }
}

TEST_CASE("LinuxCustomFontsKeepExactFaceAndPrivateMapAcrossRendererDiscard") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();
  const auto font = Font::FromFamily(TestFontFamily(), 20.0F);
  const TextStyle regular{font, Color::Black()};
  REQUIRE(renderer.MeasureRun("AA", regular, {}).advance == Catch::Approx(20.0F));
  REQUIRE(renderer.MeasureRun("AA", {font.WithWeight(FontWeight::Bold), Color::Black()}, {}).advance == Catch::Approx(32.0F));
  const auto rich = AttributedText::FromRanges("AA", {{{1, 2}, {.font_weight = FontWeight::Bold}}});
  auto layout = renderer.CreatePlatformTextLayout(rich, regular, 200.0F, {.wrap = TextWrap::NoWrap});
  REQUIRE(layout->CaretRect(2, TextAffinity::Upstream).x == Catch::Approx(26.0F));
  renderer.Discard();
  REQUIRE(layout->Measure().width == Catch::Approx(26.0F));
  REQUIRE(layout->HitTest({20.0F, 10.0F}).offset == 2);
}

TEST_CASE("LinuxSnapshotDrawsAtlasSubRectImageViaCachedTexture") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  // Build a 4x4 RGBA atlas with four distinct 2x2 solid quadrants:
  // top-left red, top-right green, bottom-left blue, bottom-right yellow.
  Bytes pixels(4 * 4 * 4);
  const auto write_pixel = [&](int x, int y, unsigned char r, unsigned char g, unsigned char b) {
    const std::size_t idx = static_cast<std::size_t>((y * 4 + x) * 4);
    pixels[idx + 0] = static_cast<std::byte>(r);
    pixels[idx + 1] = static_cast<std::byte>(g);
    pixels[idx + 2] = static_cast<std::byte>(b);
    pixels[idx + 3] = static_cast<std::byte>(255);
  };
  for (int y = 0; y < 4; ++y) {
    for (int x = 0; x < 4; ++x) {
      if (y < 2 && x < 2) write_pixel(x, y, 255, 0, 0);
      else if (y < 2 && x >= 2) write_pixel(x, y, 0, 255, 0);
      else if (y >= 2 && x < 2) write_pixel(x, y, 0, 0, 255);
      else write_pixel(x, y, 255, 255, 0);
    }
  }
  const Bitmap atlas = Bitmap::FromRgba8(4, 4, std::move(pixels));

  RenderNode root;
  PaintContext paint(root.content, {0.0F, 0.0F, 16.0F, 8.0F});
  paint.DrawImageRect(atlas, {2.0F, 0.0F, 2.0F, 2.0F}, {0.0F, 0.0F, 8.0F, 8.0F}, ImageSampling::Nearest, 1.0F);
  paint.DrawImageRect(atlas, {0.0F, 2.0F, 2.0F, 2.0F}, {8.0F, 0.0F, 8.0F, 8.0F}, ImageSampling::Nearest, 1.0F);
  paint.Finish();
  const RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true}, .revision = 1};

  cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 16, 8);
  REQUIRE(cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS);
  RenderSnapshot(renderer, frame, surface);
  const auto* out = reinterpret_cast<const std::uint32_t*>(cairo_image_surface_get_data(surface));
  REQUIRE(out[4 * 16 + 4] == 0xFF00FF00U);
  REQUIRE(out[4 * 16 + 12] == 0xFF0000FFU);
  cairo_surface_destroy(surface);
  renderer.Discard();
}

TEST_CASE("LinuxSnapshotCullsOffscreenScrollChildrenWithoutClippingVisibleContent") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  RenderNode offscreen_only;
  offscreen_only.offset = {0.0F, 200.0F};
  {
    PaintContext paint(offscreen_only.content, {0.0F, 0.0F, 32.0F, 32.0F});
    paint.DrawRect({0.0F, 0.0F, 32.0F, 32.0F}, Color::Rgb(255, 0, 0));
    paint.Finish();
  }
  {
    GtkSnapshot* snapshot = gtk_snapshot_new();
    const RenderFrame frame{.scene = {.root = &offscreen_only}, .damage = {.full = true}, .revision = 1};
    renderer.Snapshot(snapshot, frame, nullptr, {64.0F, 64.0F}, 1.0F);
    GskRenderNode* node = gtk_snapshot_free_to_node(snapshot);
    REQUIRE(node == nullptr);
  }

  RenderNode visible_child;
  visible_child.offset = {0.0F, 100.0F};
  {
    PaintContext paint(visible_child.content, {0.0F, 0.0F, 32.0F, 32.0F});
    paint.DrawRect({0.0F, 0.0F, 32.0F, 32.0F}, Color::Rgb(0, 255, 0));
    paint.Finish();
  }
  RenderNode offscreen_above;
  offscreen_above.offset = {0.0F, 0.0F};
  {
    PaintContext paint(offscreen_above.content, {0.0F, 0.0F, 32.0F, 32.0F});
    paint.DrawRect({0.0F, 0.0F, 32.0F, 32.0F}, Color::Rgb(255, 0, 0));
    paint.Finish();
  }
  RenderNode scroll_root;
  scroll_root.child_clips.push_back(PushClipCommand{.rect = {0.0F, 0.0F, 64.0F, 64.0F}, .corner_radius = 0.0F});
  scroll_root.children_transform = Transform2D{1.0F, 0.0F, 0.0F, 1.0F, 0.0F, -100.0F};
  scroll_root.children = {&offscreen_above, &visible_child};

  GtkSnapshot* snapshot = gtk_snapshot_new();
  const RenderFrame frame{.scene = {.root = &scroll_root}, .damage = {.full = true}, .revision = 2};
  renderer.Snapshot(snapshot, frame, nullptr, {64.0F, 64.0F}, 1.0F);
  GskRenderNode* node = gtk_snapshot_free_to_node(snapshot);
  REQUIRE(node != nullptr);

  cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 64, 64);
  REQUIRE(cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS);
  cairo_t* cr = cairo_create(surface);
  gsk_render_node_draw(node, cr);
  cairo_destroy(cr);
  gsk_render_node_unref(node);
  cairo_surface_flush(surface);

  const auto* out = reinterpret_cast<const std::uint32_t*>(cairo_image_surface_get_data(surface));
  REQUIRE(out[16 * 64 + 16] == 0xFF00FF00U);
  REQUIRE(out[48 * 64 + 48] == 0U);
  cairo_surface_destroy(surface);
  renderer.Discard();
}

TEST_CASE("LinuxTextRunCachePreservesMetricsAcrossEvictionsAndDpiChanges") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  std::vector<std::string> labels;
  labels.reserve(600);
  std::vector<float> first_advances;
  first_advances.reserve(600);
  for (int index = 0; index < 600; ++index) {
    labels.push_back("Proxy Node #" + std::to_string(index));
    first_advances.push_back(renderer.MeasureRun(labels.back(), style, {}).advance);
  }
  for (std::size_t index = 0; index < labels.size(); ++index) {
    REQUIRE(renderer.MeasureRun(labels[index], style, {}).advance == Catch::Approx(first_advances[index]));
  }
  REQUIRE(renderer.UpdateTextDpi(144.0));
  REQUIRE(renderer.MeasureRun(labels[0], style, {}).advance > first_advances[0]);
  REQUIRE(renderer.UpdateTextDpi(96.0));
  REQUIRE(renderer.MeasureRun(labels[0], style, {}).advance == Catch::Approx(first_advances[0]));
  renderer.Discard();
}

TEST_CASE("LinuxSnapshotPreservesScaledVectorIconBoundsAtLargeTranslatedOrigin") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const auto icon = VectorAsset::Create({0.0F, 0.0F, 24.0F, 24.0F}, {24.0F, 24.0F}, [](VectorBuilder& builder) {
    builder.FillPath(Path{}.MoveTo({7.0F, 2.0F}).LineTo({17.0F, 2.0F}).LineTo({17.0F, 22.0F})
                         .LineTo({7.0F, 22.0F}).Close(), Color::Black());
  });
  RenderNode icon_node;
  icon_node.offset = {300.0F, 300.0F};
  {
    PaintContext paint(icon_node.content, {0.0F, 0.0F, 20.0F, 20.0F});
    paint.DrawImageRect(icon, {0.0F, 0.0F, 24.0F, 24.0F}, {0.0F, 0.0F, 20.0F, 20.0F}, Color::Rgb(0, 255, 0), 1.0F);
    paint.Finish();
  }
  GtkSnapshot* snapshot = gtk_snapshot_new();
  const RenderFrame frame{.scene = {.root = &icon_node}, .damage = {.full = true}, .revision = 1};
  renderer.Snapshot(snapshot, frame, nullptr, {600.0F, 600.0F}, 1.0F);
  GskRenderNode* node = gtk_snapshot_free_to_node(snapshot);
  REQUIRE(node != nullptr);
  // Scaled vector paths must stay wrapped in a GskTransformNode so GTK4 does not
  // fold a 2D affine scale into gtk_snapshot_append_cairo at large translated origins.
  graphene_rect_t bounds;
  gsk_render_node_get_bounds(node, &bounds);
  REQUIRE(bounds.origin.x == Catch::Approx(300.0F + 7.0F * 20.0F / 24.0F).margin(0.2F));
  REQUIRE(bounds.origin.y == Catch::Approx(300.0F + 2.0F * 20.0F / 24.0F).margin(0.2F));
  REQUIRE(bounds.size.width == Catch::Approx(10.0F * 20.0F / 24.0F).margin(0.2F));
  REQUIRE(bounds.size.height == Catch::Approx(20.0F * 20.0F / 24.0F).margin(0.2F));
  REQUIRE(gsk_render_node_get_node_type(node) == GSK_TRANSFORM_NODE);
  gsk_render_node_unref(node);
  renderer.Discard();
}

} // namespace huxerui::test
