#include <catch2/catch_amalgamated.hpp>

#include <gtk/gtk.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

#include <huxerui/paint.h>
#include <huxerui/text.h>

#include "linux_renderer.h"

#include "text/text_internal.h"
#include "font_test_support.h"
#include "image_test_support.h"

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

TEST_CASE("Linux raster image reuse preserves crop, sampling and opacity") {
  detail::LinuxRenderer renderer;
  const std::array<std::uint8_t, 8> pixels{255, 0, 0, 255, 0, 0, 255, 128};
  const auto bitmap = Bitmap::CopyPixels(2, 1, std::as_bytes(std::span(pixels)), 8, Bitmap::PixelFormat::Rgba8888);
  RenderNode root;
  PaintContext paint(root.content, {0, 0, 13, 1});
  paint.DrawImageRect(bitmap, {0, 0, 1, 1}, {0, 0, 4, 1}, ImageSampling::Nearest);
  paint.DrawImageRect(bitmap, {1, 0, 1, 1}, {4, 0, 4, 1}, ImageSampling::Nearest, 0.5F);
  paint.DrawImage(bitmap, {8, 0, 4, 1}, ImageSampling::Linear);
  paint.DrawImage(ImageAsset::FromEncoded(MakeTestPng(1, 1, {128, 64, 32, 128})), {12, 0, 1, 1});
  paint.Finish();
  const RenderFrame frame{.scene = {.root = &root}, .damage = {}};
  for (int replay = 0; replay < 2; ++replay) {
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 13, 1);
    RenderSnapshot(renderer, frame, surface);
    const auto* row = reinterpret_cast<const std::uint32_t*>(cairo_image_surface_get_data(surface));
    CHECK(row[2] == 0xffff0000U);
    CHECK(row[6] == 0x40000040U);
    CHECK((row[9] & 0xffU) > 0);
    CHECK(((row[9] >> 16U) & 0xffU) > 0);
    CHECK(row[12] == 0x80402010U);
    cairo_surface_destroy(surface);
  }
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
  Path triangle;
  triangle.MoveTo({1.0F, 1.0F}).LineTo({9.0F, 1.0F}).LineTo({5.0F, 9.0F}).Close();
  PaintContext paint(root.content, {0.0F, 0.0F, 20.0F, 20.0F});
  paint.FillPath(triangle, Color::Rgb(255, 0, 0));
  paint.DrawArc({10.0F, 10.0F}, 4.0F, 0.0F, 1.5707963F, Color::Rgb(0, 255, 0), StrokeStyle{.width = 2.0F});
  paint.DrawLine({2.0F, 18.0F}, {18.0F, 18.0F}, Color::Rgb(0, 0, 255), StrokeStyle{.width = 2.0F});
  paint.Finish();
  const RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true, .rects = {}}, .revision = 1};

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

TEST_CASE("Linux cached text runs use the current paint color") {
  detail::LinuxRenderer renderer;
  RenderNode root;
  PaintContext paint(root.content, {0, 0, 80, 20});
  const Font font = Font::System(14);
  paint.DrawTextRun({0, 0, 40, 20}, {0, 15}, "Run", {font, Color::Rgb(255, 0, 0)});
  paint.DrawTextRun({40, 0, 40, 20}, {40, 15}, "Run", {font, Color::Rgb(0, 0, 255)});
  paint.Finish();
  cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 80, 20);
  RenderSnapshot(renderer, {.scene = {.root = &root}, .damage = {}}, surface);
  const auto* row = reinterpret_cast<const std::uint32_t*>(cairo_image_surface_get_data(surface));
  std::uint32_t left = 0, right = 0;
  for (int y = 0; y < 20; ++y, row += 80) {
    for (int x = 0; x < 40; ++x) {
      left |= row[x];
      right |= row[x + 40];
    }
  }
  cairo_surface_destroy(surface);
  REQUIRE((left & 0x00ff0000U) > 0);
  REQUIRE((left & 0x0000ffffU) == 0);
  REQUIRE((right & 0x000000ffU) > 0);
  REQUIRE((right & 0x00ffff00U) == 0);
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
  // Re-shaping an evicted run must reproduce its original advance.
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
  texts.reserve(300);
  for (int index = 0; index < 300; ++index) {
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

namespace {

std::vector<std::uint32_t> RenderBackdropPixels(detail::LinuxRenderer& renderer, const RenderNode& root,
                                                Size viewport, float scale) {
  GtkSnapshot* snapshot = gtk_snapshot_new();
  const RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true, .rects = {}}, .revision = 1};
  renderer.Snapshot(snapshot, frame, nullptr, viewport, scale);
  GskRenderNode* node = gtk_snapshot_free_to_node(snapshot);
  REQUIRE(node != nullptr);
  const int pixel_width = static_cast<int>(std::ceil(viewport.width * scale));
  const int pixel_height = static_cast<int>(std::ceil(viewport.height * scale));
  cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pixel_width, pixel_height);
  REQUIRE(cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS);
  cairo_surface_set_device_scale(surface, scale, scale);
  cairo_t* context = cairo_create(surface);
  REQUIRE(cairo_status(context) == CAIRO_STATUS_SUCCESS);
  gsk_render_node_draw(node, context);
  cairo_destroy(context);
  gsk_render_node_unref(node);
  cairo_surface_flush(surface);

  std::vector<std::uint32_t> pixels(static_cast<std::size_t>(pixel_width) * pixel_height);
  const int stride = cairo_image_surface_get_stride(surface);
  const auto* data = cairo_image_surface_get_data(surface);
  for (int y = 0; y < pixel_height; ++y) {
    const auto* row = reinterpret_cast<const std::uint32_t*>(data + y * stride);
    std::copy_n(row, pixel_width, pixels.data() + static_cast<std::size_t>(y) * pixel_width);
  }
  cairo_surface_destroy(surface);
  return pixels;
}

std::vector<double> ReferenceGaussianBlurChannel(const std::vector<std::uint32_t>& argb, int width, int height,
                                                 int shift, double sigma_x, double sigma_y) {
  const auto kernel = [](double sigma) {
    const int radius = std::max(1, static_cast<int>(std::ceil(4.0 * sigma)));
    std::vector<double> weights(static_cast<std::size_t>(2 * radius + 1));
    double total = 0.0;
    for (int i = -radius; i <= radius; ++i) {
      const double w = std::exp(-0.5 * (static_cast<double>(i) / sigma) * (static_cast<double>(i) / sigma));
      weights[static_cast<std::size_t>(i + radius)] = w;
      total += w;
    }
    for (double& w : weights) w /= total;
    return weights;
  };
  const auto kx = kernel(sigma_x);
  const auto ky = kernel(sigma_y);
  const int rx = static_cast<int>(kx.size() / 2);
  const int ry = static_cast<int>(ky.size() / 2);

  std::vector<double> temp(static_cast<std::size_t>(width) * height);
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      double acc = 0.0;
      for (int i = -rx; i <= rx; ++i) {
        const int sx = std::clamp(x + i, 0, width - 1);
        acc += kx[static_cast<std::size_t>(i + rx)] *
               static_cast<double>((argb[static_cast<std::size_t>(y) * width + sx] >> shift) & 0xFFU);
      }
      temp[static_cast<std::size_t>(y) * width + x] = acc;
    }
  }
  std::vector<double> out(static_cast<std::size_t>(width) * height);
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      double acc = 0.0;
      for (int i = -ry; i <= ry; ++i) {
        const int sy = std::clamp(y + i, 0, height - 1);
        acc += ky[static_cast<std::size_t>(i + ry)] * temp[static_cast<std::size_t>(sy) * width + x];
      }
      out[static_cast<std::size_t>(y) * width + x] = acc;
    }
  }
  return out;
}

bool HasGtkGlBackdropDisplay() {
  if (gdk_display_get_default() == nullptr) return false;
  GError* error = nullptr;
  GdkGLContext* context = gdk_display_create_gl_context(gdk_display_get_default(), &error);
  if (context != nullptr) {
    gdk_gl_context_set_allowed_apis(context, GDK_GL_API_GL);
    gdk_gl_context_set_required_version(context, 3, 2);
  }
  const bool ok = context != nullptr && gdk_gl_context_realize(context, &error);
  if (context != nullptr) g_object_unref(context);
  if (error != nullptr) g_error_free(error);
  return ok;
}

} // namespace

TEST_CASE("LinuxBackdropGaussianBlurEliminatesLargeRadiusAliasingAt1xAnd2xScale") {
  if (!HasGtkGlBackdropDisplay()) {
    SKIP("The current test host has no GTK OpenGL display");
  }

  detail::LinuxRenderer renderer;
  renderer.Initialize();

  constexpr Size viewport{240.0F, 160.0F};
  constexpr Rect panel{48.0F, 32.0F, 144.0F, 96.0F};

  // High-frequency 1px vertical stripes and 2px checkerboard at 1x and 2x scale.
  for (const float scale : {1.0F, 2.0F}) {
    CAPTURE(scale);
    const int pw = static_cast<int>(viewport.width * scale);
    const int ph = static_cast<int>(viewport.height * scale);
    const int x0 = static_cast<int>((panel.x + 20.0F) * scale);
    const int x1 = static_cast<int>((panel.x + panel.width - 20.0F) * scale);
    const int y0 = static_cast<int>((panel.y + 16.0F) * scale);
    const int y1 = static_cast<int>((panel.y + panel.height - 16.0F) * scale);

    for (const bool checkerboard : {false, true}) {
      CAPTURE(checkerboard);
      RenderNode root;
      {
        PaintContext paint(root.content, {0.0F, 0.0F, viewport.width, viewport.height});
        paint.DrawRect({0.0F, 0.0F, viewport.width, viewport.height}, Color::Black());
        if (!checkerboard) {
          for (int x = 0; x < static_cast<int>(viewport.width); x += 2) {
            paint.DrawRect({static_cast<float>(x), 0.0F, 1.0F, viewport.height}, Color::White());
          }
        } else {
          for (int y = 0; y < static_cast<int>(viewport.height); y += 2) {
            for (int x = 0; x < static_cast<int>(viewport.width); x += 2) {
              if (((x / 2) + (y / 2)) % 2 == 0) {
                paint.DrawRect({static_cast<float>(x), static_cast<float>(y), 2.0F, 2.0F}, Color::White());
              }
            }
          }
        }
        paint.DrawBackdrop(panel, BackdropFilter::GaussianBlur(16.0F));
        paint.Finish();
      }
      const auto blurred = RenderBackdropPixels(renderer, root, viewport, scale);

      double sum = 0.0;
      double sum_sq = 0.0;
      double max_grad = 0.0;
      int count = 0;
      for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
          const double v = static_cast<double>((blurred[static_cast<std::size_t>(y) * pw + x] >> 16U) & 0xFFU);
          sum += v;
          sum_sq += v * v;
          ++count;
          if (x + 1 < x1) {
            const double right =
                static_cast<double>((blurred[static_cast<std::size_t>(y) * pw + (x + 1)] >> 16U) & 0xFFU);
            max_grad = std::max(max_grad, std::abs(right - v));
          }
          if (y + 1 < y1) {
            const double down =
                static_cast<double>((blurred[static_cast<std::size_t>(y + 1) * pw + x] >> 16U) & 0xFFU);
            max_grad = std::max(max_grad, std::abs(down - v));
          }
        }
      }
      const double mean = sum / count;
      const double variance = std::max(0.0, sum_sq / count - mean * mean);
      const double stddev = std::sqrt(variance);
      // Old 17-tap sparse sampling produced alternating 0/255 grid aliasing (stddev > 100, max_grad = 255).
      CHECK(mean == Catch::Approx(127.5).margin(4.0));
      CHECK(stddev <= 2.5);
      CHECK(max_grad <= 2.0);
    }

    // High-contrast thin text + step edge compared against high-density reference Gaussian convolution.
    for (const float sigma : {1.5F, 16.0F, 32.0F}) {
      CAPTURE(sigma);
      RenderNode background_only;
      RenderNode with_backdrop;
      const auto record_scene = [&](RenderNode& node, bool include_backdrop) {
        PaintContext paint(node.content, {0.0F, 0.0F, viewport.width, viewport.height});
        paint.DrawRect({0.0F, 0.0F, viewport.width, viewport.height}, Color::White());
        paint.DrawRect({viewport.width * 0.5F, 0.0F, viewport.width * 0.5F, viewport.height}, Color::Rgb(30, 80, 190));
        const TextStyle text_style{Font::System(12.0F), Color::Black()};
        for (int row = 0; row < 8; ++row) {
          paint.DrawText({8.0F, 8.0F + row * 18.0F, viewport.width - 16.0F, 18.0F},
                         "HuxerUI crisp thin text 1234567890 IIIlll", text_style, {.wrap = TextWrap::NoWrap});
        }
        if (include_backdrop) {
          paint.DrawBackdrop(panel, BackdropFilter::GaussianBlur(sigma));
        }
        paint.Finish();
      };
      record_scene(background_only, false);
      record_scene(with_backdrop, true);

      const auto sharp = RenderBackdropPixels(renderer, background_only, viewport, scale);
      const auto actual = RenderBackdropPixels(renderer, with_backdrop, viewport, scale);
      const double physical_sigma = static_cast<double>(sigma) * static_cast<double>(scale);
      const auto expected_r = ReferenceGaussianBlurChannel(sharp, pw, ph, 16, physical_sigma, physical_sigma);

      double total_err = 0.0;
      double max_err = 0.0;
      int count = 0;
      for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
          const std::size_t idx = static_cast<std::size_t>(y) * pw + x;
          const double actual_r = static_cast<double>((actual[idx] >> 16U) & 0xFFU);
          const double err = std::abs(actual_r - expected_r[idx]);
          total_err += err;
          max_err = std::max(max_err, err);
          ++count;
        }
      }
      CHECK(total_err / count <= 3.0);
      CHECK(max_err <= 8.0);
    }
  }

  renderer.Discard();
}

TEST_CASE("LinuxBackdropBlurHandlesEdgeCasesPremultipliedAlphaAndCustomShaders") {
  if (!HasGtkGlBackdropDisplay()) {
    SKIP("The current test host has no GTK OpenGL display");
  }

  detail::LinuxRenderer renderer;
  renderer.Initialize();

  // 1. sigma = 0 leaves sharp backdrop unchanged.
  {
    constexpr Size viewport{64.0F, 64.0F};
    RenderNode root;
    PaintContext paint(root.content, {0.0F, 0.0F, viewport.width, viewport.height});
    paint.DrawRect({0.0F, 0.0F, viewport.width, viewport.height}, Color::Black());
    for (int x = 0; x < 64; x += 2) {
      paint.DrawRect({static_cast<float>(x), 0.0F, 1.0F, viewport.height}, Color::White());
    }
    paint.DrawBackdrop({8.0F, 8.0F, 48.0F, 48.0F}, BackdropFilter::GaussianBlur(0.0F));
    paint.Finish();
    const auto pixels = RenderBackdropPixels(renderer, root, viewport, 1.0F);
    CHECK(pixels[32 * 64 + 20] == 0xFFFFFFFFU);
    CHECK(pixels[32 * 64 + 21] == 0xFF000000U);
  }

  // 2. Tiny 4x4 control with large sigma renders cleanly without crash or edge artifacts.
  {
    constexpr Size viewport{4.0F, 4.0F};
    RenderNode root;
    PaintContext paint(root.content, {0.0F, 0.0F, viewport.width, viewport.height});
    paint.DrawRect({0.0F, 0.0F, 4.0F, 4.0F}, Color::Rgb(40, 120, 200));
    paint.DrawBackdrop({0.0F, 0.0F, 4.0F, 4.0F}, BackdropFilter::GaussianBlur(32.0F));
    paint.Finish();
    const auto pixels = RenderBackdropPixels(renderer, root, viewport, 2.0F);
    REQUIRE(pixels.size() == 8 * 8);
    CHECK(((pixels[4 * 8 + 4] >> 24U) & 0xFFU) == 255U);
    CHECK(((pixels[4 * 8 + 4] >> 16U) & 0xFFU) == Catch::Approx(40).margin(2));
    CHECK(((pixels[4 * 8 + 4] >> 8U) & 0xFFU) == Catch::Approx(120).margin(2));
    CHECK((pixels[4 * 8 + 4] & 0xFFU) == Catch::Approx(200).margin(2));
  }

  // 3. Premultiplied sRGB RGBA transparency stays drift-free without dark fringing.
  {
    constexpr Size viewport{96.0F, 96.0F};
    RenderNode root;
    PaintContext paint(root.content, {0.0F, 0.0F, viewport.width, viewport.height});
    paint.DrawRect({0.0F, 0.0F, viewport.width, viewport.height}, Color::Rgb(255, 0, 0, 0.5F));
    paint.DrawBackdrop({16.0F, 16.0F, 64.0F, 64.0F}, BackdropFilter::GaussianBlur(16.0F));
    paint.Finish();
    const auto pixels = RenderBackdropPixels(renderer, root, viewport, 2.0F);
    const std::uint32_t center = pixels[96 * 192 + 96];
    const unsigned a = (center >> 24U) & 0xFFU;
    const unsigned r = (center >> 16U) & 0xFFU;
    const unsigned g = (center >> 8U) & 0xFFU;
    const unsigned b = center & 0xFFU;
    CHECK(a == Catch::Approx(128).margin(2));
    CHECK(r == Catch::Approx(128).margin(2));
    CHECK(r <= a);
    CHECK(g == 0U);
    CHECK(b == 0U);
  }

  // 4. Custom BackdropShader sampling both sharp and pyramid-blurred inputs at 2x scale keeps aligned UVs.
  {
    constexpr Size viewport{160.0F, 96.0F};
    constexpr Rect panel{16.0F, 16.0F, 128.0F, 64.0F};
    const std::array sources{
        BackdropShader::Source{
            BackdropShader::Language::Glsl,
            R"(
vec4 huxerui_backdrop(HuxerUIBackdropInput data) {
  if (data.position.x < data.size.x * 0.5) {
    return huxerui_sample_backdrop(data, data.position);
  }
  return huxerui_sample_blurred_backdrop(data, data.position);
}
)",
        },
    };
    const auto shader = BackdropShader::FromSources(sources, 0);
    const auto filter = BackdropFilter::FromShader(shader, {}, {.blur_sigma = 16.0F});

    RenderNode root;
    PaintContext paint(root.content, {0.0F, 0.0F, viewport.width, viewport.height});
    paint.DrawRect({0.0F, 0.0F, viewport.width, viewport.height}, Color::Black());
    for (int x = 0; x < static_cast<int>(viewport.width); x += 2) {
      paint.DrawRect({static_cast<float>(x), 0.0F, 1.0F, viewport.height}, Color::White());
    }
    paint.DrawBackdrop(panel, filter);
    paint.Finish();

    constexpr float scale = 2.0F;
    const int pw = static_cast<int>(viewport.width * scale);
    const auto pixels = RenderBackdropPixels(renderer, root, viewport, scale);
    const int mid_y = static_cast<int>((panel.y + panel.height * 0.5F) * scale);

    // Left half uses huxerui_sample_backdrop: sharp alternating 2px-wide physical stripes (0 and 255).
    const int sharp_x = static_cast<int>((panel.x + 20.0F) * scale);
    const unsigned sharp_a = (pixels[static_cast<std::size_t>(mid_y) * pw + sharp_x] >> 16U) & 0xFFU;
    const unsigned sharp_b = (pixels[static_cast<std::size_t>(mid_y) * pw + sharp_x + 2] >> 16U) & 0xFFU;
    CHECK(std::abs(static_cast<int>(sharp_a) - static_cast<int>(sharp_b)) >= 250);

    // Right half uses huxerui_sample_blurred_backdrop: smooth gray ~127.5 with no stripe aliasing.
    const int blur_start = static_cast<int>((panel.x + panel.width * 0.5F + 8.0F) * scale);
    const int blur_end = static_cast<int>((panel.x + panel.width - 8.0F) * scale);
    for (int x = blur_start; x < blur_end; ++x) {
      const unsigned v = (pixels[static_cast<std::size_t>(mid_y) * pw + x] >> 16U) & 0xFFU;
      CHECK(v == Catch::Approx(127.5).margin(5.0));
    }

    // Re-rendering the same frame reuses cached pyramid targets identically.
    REQUIRE(RenderBackdropPixels(renderer, root, viewport, scale) == pixels);
  }

  // 5. Non-uniform transform (sigma_x = 16, sigma_y = 2) blurs horizontally without smearing vertically.
  {
    constexpr Size viewport{160.0F, 120.0F};
    RenderNode background;
    {
      PaintContext paint(background.content, {0.0F, 0.0F, viewport.width, viewport.height});
      paint.DrawRect({0.0F, 0.0F, viewport.width, viewport.height}, Color::Black());
      // Top half has 1px vertical stripes; bottom half is solid black.
      for (int x = 0; x < static_cast<int>(viewport.width); x += 2) {
        paint.DrawRect({static_cast<float>(x), 0.0F, 1.0F, 60.0F}, Color::White());
      }
      paint.Finish();
    }
    RenderNode panel_node;
    panel_node.offset = {16.0F, 16.0F};
    panel_node.transform = {.m11 = 2.0F, .m22 = 0.25F};
    {
      PaintContext paint(panel_node.content, {0.0F, 0.0F, 64.0F, 352.0F});
      paint.DrawBackdrop({0.0F, 0.0F, 64.0F, 352.0F}, BackdropFilter::GaussianBlur(8.0F));
      paint.Finish();
    }
    RenderNode root;
    root.children = {&background, &panel_node};
    const auto pixels = RenderBackdropPixels(renderer, root, viewport, 1.0F);
    // Inside the top half (y = 32), horizontal stripes average smoothly to ~127.5.
    for (int x = 40; x < 120; ++x) {
      const unsigned v = (pixels[static_cast<std::size_t>(32) * 160 + x] >> 16U) & 0xFFU;
      CHECK(v == Catch::Approx(127.5).margin(4.0));
    }
    // 10px below the y = 60 boundary (5 * sigma_y with sigma_y = 2), vertical blur has decayed to ~0.
    const unsigned below = (pixels[static_cast<std::size_t>(70) * 160 + 80] >> 16U) & 0xFFU;
    CHECK(below <= 2U);
  }

  renderer.Discard();
}

TEST_CASE("LinuxRendererUnboundedSingleLinePhysicalLeftLayoutAndDraw") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();
  const TextStyle style{Font::FromFamily(TestFontFamily(), 20.0F), Color::Black()};

  struct Case {
    std::string text;
    TextLayoutOptions options;
  };
  const std::vector<Case> cases{
      {
          "https://example.com/subscription/long-token",
          TextLayoutOptions{.shaping = {.direction = TextDirection::LeftToRight}, .align = TextAlign::Leading, .wrap = TextWrap::NoWrap},
      },
      {
          "\xD7\x90\xD7\x91\xD7\x92\xD7\x93\xD7\x94\xD7\x95\xD7\x96",
          TextLayoutOptions{.shaping = {.direction = TextDirection::RightToLeft}, .align = TextAlign::Trailing, .wrap = TextWrap::NoWrap},
      },
  };

  for (const Case& entry : cases) {
    CAPTURE(entry.text);
    const auto layout = renderer.CreatePlatformTextLayout(
        AttributedText(entry.text),
        style,
        std::numeric_limits<float>::infinity(),
        entry.options
    );
    const Size size = layout->Measure();
    REQUIRE(size.width > 0.0F);

    const TextOffset length = AttributedText(entry.text).Length();
    const Rect start_caret = layout->CaretRect(0, TextAffinity::Downstream);
    const Rect end_caret = layout->CaretRect(length, TextAffinity::Downstream);
    REQUIRE(start_caret.x >= 0.0F);
    REQUIRE(end_caret.x >= 0.0F);
    REQUIRE(std::max(start_caret.x, end_caret.x) <= size.width + 1.0F);

    const auto selection = layout->RangeRects({0, length});
    REQUIRE_FALSE(selection.empty());
    for (const Rect& rect : selection) {
      REQUIRE(rect.x >= 0.0F);
      REQUIRE(rect.x + rect.width <= size.width + 1.0F);
    }

    // Drawing with rect.width >= size.width and negative paragraph_offset keeps ink visible inside the clip.
    const float clip_width = std::max(20.0F, size.width * 0.5F);
    const float scroll_offset = std::max(0.0F, size.width - clip_width);
    RenderNode root;
    {
      PaintContext paint(root.content, {0.0F, 0.0F, clip_width, 40.0F});
      paint.PushClip({0.0F, 0.0F, clip_width, 40.0F});
      paint.DrawText(
          {0.0F, 0.0F, std::max(clip_width, size.width), size.height},
          entry.text,
          style,
          entry.options,
          {-scroll_offset, 0.0F}
      );
      paint.PopClip();
      paint.Finish();
    }
    const auto pixels = RenderBackdropPixels(renderer, root, {clip_width, 40.0F}, 1.0F);
    const bool has_ink = std::ranges::any_of(pixels, [](std::uint32_t pixel) { return (pixel >> 24U) != 0U; });
    REQUIRE(has_ink);
  }

  renderer.Discard();
}

namespace {

bool RenderNodeTreeContainsType(GskRenderNode* node, GskRenderNodeType target) {
  if (node == nullptr) return false;
  const GskRenderNodeType type = gsk_render_node_get_node_type(node);
  if (type == target) return true;
  if (type == GSK_CONTAINER_NODE) {
    const guint count = gsk_container_node_get_n_children(node);
    for (guint index = 0; index < count; ++index) {
      if (RenderNodeTreeContainsType(gsk_container_node_get_child(node, index), target)) return true;
    }
  } else if (type == GSK_TRANSFORM_NODE) {
    return RenderNodeTreeContainsType(gsk_transform_node_get_child(node), target);
  } else if (type == GSK_OPACITY_NODE) {
    return RenderNodeTreeContainsType(gsk_opacity_node_get_child(node), target);
  } else if (type == GSK_CLIP_NODE) {
    return RenderNodeTreeContainsType(gsk_clip_node_get_child(node), target);
  } else if (type == GSK_ROUNDED_CLIP_NODE) {
    return RenderNodeTreeContainsType(gsk_rounded_clip_node_get_child(node), target);
  }
  return false;
}

} // namespace

TEST_CASE("LinuxRendererUsesNativeGskNodesForCommonPrimitives") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const std::array<std::uint8_t, 16> raw{
      255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 0, 255,
  };
  const auto bitmap = Bitmap::CopyPixels(2, 2, std::as_bytes(std::span(raw)), 8, Bitmap::PixelFormat::Rgba8888);

  RenderNode root;
  PaintContext paint(root.content, {0.0F, 0.0F, 120.0F, 80.0F});
  paint.DrawShadow({12.0F, 12.0F, 96.0F, 56.0F}, Color::Rgb(0, 0, 0, 0.25F), {0.0F, 2.0F}, 8.0F, 0.0F, 8.0F);
  paint.DrawRect({12.0F, 12.0F, 96.0F, 56.0F}, Color::Rgb(245, 246, 250), 8.0F);
  paint.DrawBorder({12.0F, 12.0F, 96.0F, 56.0F}, Color::Rgb(200, 204, 214), StrokeStyle{.width = 1.0F}, 8.0F);
  paint.DrawCircle({28.0F, 28.0F}, 6.0F, Color::Rgb(30, 120, 240));
  paint.DrawImage(bitmap, {42.0F, 20.0F, 12.0F, 12.0F}, ImageSampling::Nearest);
  paint.DrawText({18.0F, 42.0F, 84.0F, 20.0F}, "Native GSK", {Font::System(13.0F), Color::Black()});
  paint.Finish();

  const RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true, .rects = {}}, .revision = 1};
  GskRenderNode* node = Snapshot(renderer, frame);
  CHECK(RenderNodeTreeContainsType(node, GSK_OUTSET_SHADOW_NODE));
  CHECK(RenderNodeTreeContainsType(node, GSK_ROUNDED_CLIP_NODE));
  CHECK(RenderNodeTreeContainsType(node, GSK_COLOR_NODE));
  CHECK(RenderNodeTreeContainsType(node, GSK_BORDER_NODE));
  CHECK(RenderNodeTreeContainsType(node, GSK_TEXTURE_SCALE_NODE));
  CHECK(RenderNodeTreeContainsType(node, GSK_TEXT_NODE));
  CHECK_FALSE(RenderNodeTreeContainsType(node, GSK_CAIRO_NODE));
  gsk_render_node_unref(node);
  renderer.Discard();
}

TEST_CASE("LinuxRendererRetainsAndInvalidatesCachedGskRenderNodes") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  RenderNode leaf;
  leaf.id = 20;
  {
    PaintContext paint(leaf.content, {0.0F, 0.0F, 24.0F, 24.0F});
    paint.DrawRect({0.0F, 0.0F, 24.0F, 24.0F}, Color::Rgb(255, 0, 0));
    paint.Finish();
  }
  RenderNode page;
  page.id = 10;
  page.children = {&leaf};

  RenderNode root;
  root.id = 1;
  root.children = {&page};

  const RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true, .rects = {}}, .revision = 1};

  // Initial snapshot populates drawing and subtree caches.
  GskRenderNode* first = Snapshot(renderer, frame);
  gsk_render_node_unref(first);
  const auto initial_stats = renderer.Stats();
  REQUIRE(initial_stats.subtree_node_misses >= 2U);
  REQUIRE(initial_stats.drawing_node_misses >= 1U);

  // Moving and fading the page reuses its cached inner subtree without rebuilding the child drawing.
  renderer.ResetStats();
  page.offset = {12.0F, 0.0F};
  page.opacity = 0.5F;
  cairo_surface_t* moved_surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 48, 32);
  REQUIRE(cairo_surface_status(moved_surface) == CAIRO_STATUS_SUCCESS);
  RenderSnapshot(renderer, frame, moved_surface);
  const auto moved_stats = renderer.Stats();
  CHECK(moved_stats.subtree_node_hits == 1U);
  CHECK(moved_stats.drawing_node_misses == 0U);
  const auto* moved_pixels = reinterpret_cast<const std::uint32_t*>(cairo_image_surface_get_data(moved_surface));
  CHECK(moved_pixels[12 * 48 + 4] == 0U);
  CHECK(((moved_pixels[12 * 48 + 20] >> 24U) & 0xFFU) == Catch::Approx(128).margin(2));
  CHECK(((moved_pixels[12 * 48 + 20] >> 16U) & 0xFFU) == Catch::Approx(128).margin(2));
  cairo_surface_destroy(moved_surface);

  // Rerecording the leaf drawing invalidates both the leaf drawing and ancestor subtree.
  renderer.ResetStats();
  page.offset = {0.0F, 0.0F};
  page.opacity = 1.0F;
  {
    PaintContext paint(leaf.content, {0.0F, 0.0F, 24.0F, 24.0F});
    paint.DrawRect({0.0F, 0.0F, 24.0F, 24.0F}, Color::Rgb(0, 0, 255));
    paint.Finish();
  }
  cairo_surface_t* updated_surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 32, 32);
  RenderSnapshot(renderer, frame, updated_surface);
  const auto updated_stats = renderer.Stats();
  CHECK(updated_stats.drawing_node_misses == 1U);
  const auto* updated_pixels = reinterpret_cast<const std::uint32_t*>(cairo_image_surface_get_data(updated_surface));
  CHECK(updated_pixels[10 * 32 + 10] == 0xFF0000FFU);
  cairo_surface_destroy(updated_surface);

  // Updating text DPI and changing device scale both invalidate retained render nodes.
  renderer.ResetStats();
  REQUIRE(renderer.UpdateTextDpi(144.0));
  GskRenderNode* after_dpi = Snapshot(renderer, frame);
  gsk_render_node_unref(after_dpi);
  CHECK(renderer.Stats().subtree_node_hits == 0U);
  CHECK(renderer.Stats().subtree_node_misses >= 2U);

  renderer.ResetStats();
  GtkSnapshot* scaled_snapshot = gtk_snapshot_new();
  renderer.Snapshot(scaled_snapshot, frame, nullptr, {32.0F, 32.0F}, 2.0F);
  GskRenderNode* after_scale = gtk_snapshot_free_to_node(scaled_snapshot);
  gsk_render_node_unref(after_scale);
  CHECK(renderer.Stats().subtree_node_hits == 0U);
  CHECK(renderer.Stats().subtree_node_misses >= 2U);

  renderer.Discard();
}

TEST_CASE("LinuxRendererParagraphCacheHoldsOver128EntriesWithoutThrashing") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  const TextLayoutOptions options{.wrap = TextWrap::NoWrap};
  constexpr int kWorkingSet = 240;

  for (int i = 0; i < kWorkingSet; ++i) {
    const std::string text = "Navigation card item #" + std::to_string(i);
    const auto metrics = renderer.MeasureText(text, style, 280.0F, options);
    REQUIRE(metrics.size.width > 0.0F);
  }

  renderer.ResetStats();
  for (int i = 0; i < kWorkingSet; ++i) {
    const std::string text = "Navigation card item #" + std::to_string(i);
    const auto metrics = renderer.MeasureText(text, style, 280.0F, options);
    REQUIRE(metrics.size.width > 0.0F);
  }
  const auto stats = renderer.Stats();
  CHECK(stats.text_layout_hits == static_cast<std::uint64_t>(kWorkingSet));
  CHECK(stats.text_layout_misses == 0U);
  renderer.Discard();
}

TEST_CASE("LinuxRendererLocalBackdropCaptureMatchesRasterizeAndReusesSubtrees") {
  if (!HasGtkGlBackdropDisplay()) {
    SKIP("The current test host has no GTK OpenGL display");
  }

  detail::LinuxRenderer renderer;
  renderer.Initialize();

  constexpr Size viewport{320.0F, 240.0F};
  RenderNode bg;
  bg.id = 2;
  {
    PaintContext paint(bg.content, {0.0F, 0.0F, viewport.width, viewport.height});
    paint.DrawRect({0.0F, 0.0F, viewport.width, viewport.height}, Color::Rgb(240, 242, 248));
    paint.Finish();
  }

  std::vector<RenderNode> rows(6);
  std::vector<RenderNode> row_cards(6);
  RenderNode list;
  list.id = 3;
  for (std::size_t i = 0; i < rows.size(); ++i) {
    row_cards[i].id = 100 + i;
    {
      PaintContext paint(row_cards[i].content, {0.0F, 0.0F, 280.0F, 48.0F});
      const Color fill = (i % 2 == 0) ? Color::Rgb(30, 90, 210) : Color::Rgb(220, 70, 50);
      paint.DrawRect({0.0F, 0.0F, 280.0F, 48.0F}, fill, 10.0F);
      paint.Finish();
    }
    rows[i].id = 200 + i;
    rows[i].offset = {20.0F, 12.0F + static_cast<float>(i) * 60.0F};
    rows[i].children = {&row_cards[i]};
    list.children.push_back(&rows[i]);
  }

  RenderNode capsule;
  capsule.id = 4;
  {
    PaintContext paint(capsule.content, {60.0F, 164.0F, 200.0F, 52.0F});
    paint.DrawBackdrop({60.0F, 164.0F, 200.0F, 52.0F}, BackdropFilter::GaussianBlur(12.0F), CornerRadii{26.0F});
    paint.DrawRect({60.0F, 164.0F, 200.0F, 52.0F}, Color::Rgb(255, 255, 255, 0.25F), 26.0F);
    paint.Finish();
  }

  RenderNode root;
  root.id = 1;
  root.children = {&bg, &list, &capsule};

  for (const float scale : {1.0F, 2.0F}) {
    CAPTURE(scale);
    const auto snapshot_pixels = RenderBackdropPixels(renderer, root, viewport, scale);
    const RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true, .rects = {}}, .revision = 1};
    const Bitmap rasterized = renderer.Rasterize(frame, {0.0F, 0.0F, viewport.width, viewport.height}, scale);
    REQUIRE(rasterized.PixelWidth() == static_cast<std::uint32_t>(viewport.width * scale));
    REQUIRE(rasterized.PixelHeight() == static_cast<std::uint32_t>(viewport.height * scale));

    const auto* raster_bytes = reinterpret_cast<const std::uint8_t*>(rasterized.Pixels().data());
    const int pw = static_cast<int>(rasterized.PixelWidth());
    const int ph = static_cast<int>(rasterized.PixelHeight());
    double channel_diff_sum = 0.0;
    std::size_t samples = 0;
    // Compare interior pixels away from 1px rounded-corner AA differences between GSK and Cairo.
    for (int y = 0; y < ph; y += 2) {
      for (int x = 0; x < pw; x += 2) {
        const std::uint32_t snap = snapshot_pixels[static_cast<std::size_t>(y) * pw + x];
        const std::size_t offset = (static_cast<std::size_t>(y) * pw + x) * 4;
        const int sr = static_cast<int>((snap >> 16U) & 0xFFU);
        const int sg = static_cast<int>((snap >> 8U) & 0xFFU);
        const int sb = static_cast<int>(snap & 0xFFU);
        const int rr = raster_bytes[offset + 0];
        const int rg = raster_bytes[offset + 1];
        const int rb = raster_bytes[offset + 2];
        channel_diff_sum += std::abs(sr - rr) + std::abs(sg - rg) + std::abs(sb - rb);
        samples += 3;
      }
    }
    CHECK(channel_diff_sum / static_cast<double>(samples) <= 2.0);
  }

  // Scrolling the list under the floating backdrop reuses cached row subtrees.
  renderer.ResetStats();
  list.children_transform = Transform2D{1.0F, 0.0F, 0.0F, 1.0F, 0.0F, -24.0F};
  const auto scrolled = RenderBackdropPixels(renderer, root, viewport, 2.0F);
  REQUIRE_FALSE(scrolled.empty());
  CHECK(renderer.Stats().subtree_node_hits >= rows.size());

  renderer.Discard();
}

TEST_CASE("LinuxRendererPreservesCairoPathPlacementUnderTranslateAndScaleTransform") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();

  Path icon_square;
  icon_square.MoveTo({0.0F, 0.0F}).LineTo({24.0F, 0.0F}).LineTo({24.0F, 24.0F}).LineTo({0.0F, 24.0F}).Close();
  Path small_square;
  small_square.MoveTo({0.0F, 0.0F}).LineTo({8.0F, 0.0F}).LineTo({8.0F, 8.0F}).LineTo({0.0F, 8.0F}).Close();

  RenderNode root;
  PaintContext paint(root.content, {0.0F, 0.0F, 96.0F, 64.0F});
  // Downscaled vector icon: [0..24] * 0.5 + (40, 20) => [40..52, 20..32].
  paint.PushTransform({.m11 = 0.5F, .m22 = 0.5F, .translate_x = 40.0F, .translate_y = 20.0F});
  paint.FillPath(icon_square, Color::Rgb(255, 0, 0));
  paint.PopTransform();
  // Upscaled vector icon: [0..8] * 2.0 + (10, 12) => [10..26, 12..28].
  paint.PushTransform({.m11 = 2.0F, .m22 = 2.0F, .translate_x = 10.0F, .translate_y = 12.0F});
  paint.FillPath(small_square, Color::Rgb(0, 0, 255));
  paint.PopTransform();
  paint.Finish();

  const RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true, .rects = {}}, .revision = 1};
  cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 96, 64);
  REQUIRE(cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS);
  RenderSnapshot(renderer, frame, surface);

  const auto* pixels = reinterpret_cast<const std::uint32_t*>(cairo_image_surface_get_data(surface));
  // Downscaled icon lands at [40..52, 20..32], not at mis-scaled (tx * sx = 20, ty * sy = 10).
  CHECK(pixels[26 * 96 + 46] == 0xFFFF0000U);
  CHECK(pixels[12 * 96 + 22] == 0xFF0000FFU);
  CHECK(pixels[10 * 96 + 20] == 0U);
  CHECK(pixels[26 * 96 + 38] == 0U);
  CHECK(pixels[26 * 96 + 54] == 0U);
  // Upscaled icon lands at [10..26, 12..28], not at mis-scaled (tx * sx = 20, ty * sy = 24).
  CHECK(pixels[18 * 96 + 16] == 0xFF0000FFU);
  CHECK(pixels[18 * 96 + 8] == 0U);
  CHECK(pixels[30 * 96 + 24] == 0U);

  cairo_surface_destroy(surface);
  renderer.Discard();
}

namespace {

void CollectRenderNodes(GskRenderNode* node, std::vector<GskRenderNode*>& out) {
  if (node == nullptr) {
    return;
  }
  out.push_back(node);
  switch (gsk_render_node_get_node_type(node)) {
  case GSK_CONTAINER_NODE: {
    const guint count = gsk_container_node_get_n_children(node);
    for (guint index = 0; index < count; ++index) {
      CollectRenderNodes(gsk_container_node_get_child(node, index), out);
    }
    break;
  }
  case GSK_TRANSFORM_NODE:
    CollectRenderNodes(gsk_transform_node_get_child(node), out);
    break;
  case GSK_OPACITY_NODE:
    CollectRenderNodes(gsk_opacity_node_get_child(node), out);
    break;
  case GSK_CLIP_NODE:
    CollectRenderNodes(gsk_clip_node_get_child(node), out);
    break;
  case GSK_ROUNDED_CLIP_NODE:
    CollectRenderNodes(gsk_rounded_clip_node_get_child(node), out);
    break;
  case GSK_FILL_NODE:
    CollectRenderNodes(gsk_fill_node_get_child(node), out);
    break;
  case GSK_STROKE_NODE:
    CollectRenderNodes(gsk_stroke_node_get_child(node), out);
    break;
  case GSK_BLUR_NODE:
    CollectRenderNodes(gsk_blur_node_get_child(node), out);
    break;
  case GSK_SHADOW_NODE:
    CollectRenderNodes(gsk_shadow_node_get_child(node), out);
    break;
  case GSK_REPEAT_NODE:
    CollectRenderNodes(gsk_repeat_node_get_child(node), out);
    break;
  case GSK_BLEND_NODE:
    CollectRenderNodes(gsk_blend_node_get_bottom_child(node), out);
    CollectRenderNodes(gsk_blend_node_get_top_child(node), out);
    break;
  case GSK_CROSS_FADE_NODE:
    CollectRenderNodes(gsk_cross_fade_node_get_start_child(node), out);
    CollectRenderNodes(gsk_cross_fade_node_get_end_child(node), out);
    break;
  case GSK_MASK_NODE:
    CollectRenderNodes(gsk_mask_node_get_source(node), out);
    CollectRenderNodes(gsk_mask_node_get_mask(node), out);
    break;
  case GSK_DEBUG_NODE:
    CollectRenderNodes(gsk_debug_node_get_child(node), out);
    break;
  case GSK_SUBSURFACE_NODE:
    CollectRenderNodes(gsk_subsurface_node_get_child(node), out);
    break;
  default:
    break;
  }
}

void AssertNoFractionalY2DTranslateNodes(GskRenderNode* root) {
  std::vector<GskRenderNode*> nodes;
  CollectRenderNodes(root, nodes);
  for (GskRenderNode* node : nodes) {
    if (gsk_render_node_get_node_type(node) != GSK_TRANSFORM_NODE) {
      continue;
    }
    GskTransform* transform = gsk_transform_node_get_transform(node);
    if (gsk_transform_get_category(transform) == GSK_TRANSFORM_CATEGORY_2D_TRANSLATE) {
      float dx = 0.0F;
      float dy = 0.0F;
      gsk_transform_to_translate(transform, &dx, &dy);
      CAPTURE(dx, dy);
      REQUIRE(dy == std::floor(dy));
    }
  }
}

} // namespace

TEST_CASE("LinuxRendererSplitsFractionalYTranslationsAcrossPrimitivesCachesAndTransforms") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();
  constexpr Size viewport{240.0F, 180.0F};

  const auto snapshot_and_check = [&](const RenderNode& root, std::uint64_t rev, float scale = 1.0F) {
    GtkSnapshot* snap = gtk_snapshot_new();
    const RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true, .rects = {}}, .revision = rev};
    renderer.Snapshot(snap, frame, nullptr, viewport, scale);
    GskRenderNode* node = gtk_snapshot_free_to_node(snap);
    REQUIRE(node != nullptr);
    AssertNoFractionalY2DTranslateNodes(node);
    return node;
  };

  // 1. Fractional-Y card (offset.y = 40.5, padding 9.5) covering native GSK primitives, centered/dynamic text,
  //    text runs, child clips, and Cairo fallbacks inside cached drawings and subtrees.
  {
    const std::array<std::uint8_t, 16> raw{
        255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 0, 255,
    };
    const auto sprite = Bitmap::CopyPixels(2, 2, std::as_bytes(std::span(raw)), 8, Bitmap::PixelFormat::Rgba8888);

    RenderNode leaf;
    leaf.id = 101;
    leaf.offset = {8.0F, 9.5F};
    const auto paint_leaf = [&](std::string_view counter) {
      PaintContext paint(leaf.content, {0.0F, 0.0F, 140.0F, 80.0F});
      paint.DrawShadow({4.0F, 4.0F, 100.0F, 40.0F}, Color::Rgb(0, 0, 0, 0.25F), {0.0F, 2.0F}, 6.0F, 0.0F, 6.0F);
      paint.DrawRect({4.0F, 4.0F, 100.0F, 40.0F}, Color::Rgb(40, 120, 220), 6.0F);
      paint.DrawBorder({4.0F, 4.0F, 100.0F, 40.0F}, Color::Rgb(20, 60, 140), StrokeStyle{.width = 1.0F}, 6.0F);
      paint.DrawCircle({120.0F, 20.0F}, 6.0F, Color::Rgb(230, 80, 60));
      paint.DrawImage(sprite, {114.0F, 34.0F, 12.0F, 12.0F}, ImageSampling::Nearest);
      paint.DrawText(
          {10.0F, 10.0F, 84.0F, 21.0F},
          std::string(counter),
          TextStyle{Font::System(12.0F), Color::White()},
          TextLayoutOptions{.vertical_align = TextVerticalAlign::Center}
      );
      TextRun run;
      run.text = std::string(counter);
      run.style = TextStyle{Font::System(11.0F), Color::White()};
      run.baseline_origin = {10.0F, 62.5F};
      run.bounds = {10.0F, 50.5F, 80.0F, 18.0F};
      paint.DrawTextRuns({run});
      paint.DrawBorder(
          {4.0F, 48.0F, 100.0F, 24.0F},
          Color::Rgb(20, 60, 140),
          StrokeStyle{.width = 2.0F, .join = StrokeJoin::Round, .dash_pattern = {4.0F, 2.0F}},
          4.0F
      );
      paint.Finish();
    };
    paint_leaf("123.45 KB/s");

    RenderNode container;
    container.id = 100;
    container.offset = {0.0F, 40.5F};
    container.child_clips.push_back(PushClipCommand{.rect = {0.0F, 0.0F, 160.0F, 100.0F}, .corner_radius = 6.0F});
    container.child_clips.push_back(PushPathClipCommand{
        .path = Path::RoundedRect({2.0F, 2.0F, 156.0F, 96.0F}, 4.0F),
        .fill_rule = PathFillRule::NonZero,
    });
    container.children = {&leaf};
    {
      PaintContext paint(container.content, {0.0F, 0.0F, 160.0F, 100.0F});
      paint.DrawRect({0.0F, 0.0F, 160.0F, 100.0F}, Color::Rgb(240, 244, 248), 8.0F);
      paint.Finish();
    }

    renderer.ResetStats();
    GskRenderNode* frame1 = snapshot_and_check(container, 1);
    REQUIRE(renderer.Stats().subtree_node_misses >= 1U);
    REQUIRE(renderer.Stats().drawing_node_misses >= 2U);
    const auto hits_before = renderer.Stats().subtree_node_hits;
    GskRenderNode* frame2 = snapshot_and_check(container, 2);
    REQUIRE(renderer.Stats().subtree_node_hits > hits_before);

    // Updating the dynamic counter text inside the fractional-Y card must still emit zero fractional-Y
    // 2D_TRANSLATE nodes.
    paint_leaf("987.65 KB/s");
    GskRenderNode* frame3 = snapshot_and_check(container, 3);
    gsk_render_node_unref(frame1);
    gsk_render_node_unref(frame2);
    gsk_render_node_unref(frame3);
  }

  // 2. Nested sidebar (offset.x = 68.5) + 0.5pt divider (offset.y = 40.5) with a 2px indicator bar at y = [30..32]
  //    (canvas y = [70.5, 72.5] -> spans physical rows 70, 71, 72 at scale = 1).
  {
    RenderNode body_bg;
    body_bg.id = 202;
    {
      PaintContext paint(body_bg.content, {0.0F, 0.0F, 140.0F, 100.0F});
      paint.DrawRect({0.0F, 0.0F, 140.0F, 100.0F}, Color::Rgb(24, 30, 44));
      paint.Finish();
    }

    RenderNode body_host;
    body_host.id = 201;
    body_host.offset = {0.0F, 40.5F};
    body_host.children = {&body_bg};
    {
      PaintContext paint(body_host.foreground, {0.0F, 0.0F, 140.0F, 100.0F});
      paint.DrawRect({10.0F, 30.0F, 60.0F, 2.0F}, Color::Rgb(56, 189, 248));
      paint.Finish();
    }

    RenderNode sidebar_shell;
    sidebar_shell.id = 200;
    sidebar_shell.offset = {68.5F, 0.0F};
    sidebar_shell.children = {&body_host};

    GskRenderNode* node = snapshot_and_check(sidebar_shell, 4);
    gsk_render_node_unref(node);

    const auto pixels = RenderBackdropPixels(renderer, sidebar_shell, viewport, 1.0F);
    const int pw = static_cast<int>(viewport.width);
    const std::uint32_t bg_above = pixels[69 * pw + 90];
    const std::uint32_t bar_top = pixels[70 * pw + 90];
    const std::uint32_t bar_mid = pixels[71 * pw + 90];
    const std::uint32_t bar_bottom = pixels[72 * pw + 90];
    const std::uint32_t bg_below = pixels[73 * pw + 90];
    REQUIRE(bar_top != bg_above);
    REQUIRE(bar_mid != bg_above);
    REQUIRE(bar_bottom != bg_below);
    REQUIRE(bg_below == bg_above);
  }

  // 3. Negative fractional Y (offset.y = -0.5, scroll children_transform dy = -12.3),
  //    non-dyadic fractional Y (48.1), and tiny negative boundary (-1e-10).
  {
    RenderNode child_a;
    child_a.id = 301;
    child_a.offset = {10.0F, 48.1F};
    {
      PaintContext paint(child_a.content, {0.0F, 0.0F, 40.0F, 20.0F});
      paint.DrawRect({0.0F, 0.0F, 40.0F, 20.0F}, Color::Rgb(240, 80, 60));
      paint.Finish();
    }

    RenderNode child_b;
    child_b.id = 302;
    child_b.offset = {60.0F, -1e-10F};
    {
      PaintContext paint(child_b.content, {0.0F, 0.0F, 40.0F, 20.0F});
      paint.DrawRect({0.0F, 0.0F, 40.0F, 20.0F}, Color::Rgb(60, 200, 120));
      paint.Finish();
    }

    RenderNode scroller;
    scroller.id = 300;
    scroller.offset = {0.0F, -0.5F};
    scroller.children_transform = Transform2D{1.0F, 0.0F, 0.0F, 1.0F, 0.0F, -12.3F};
    scroller.children = {&child_a, &child_b};

    GskRenderNode* node = snapshot_and_check(scroller, 5);
    gsk_render_node_unref(node);

    // child_a lands at y = -0.5 - 12.3 + 48.1 = 35.3 -> center row 45 must be solid red.
    const auto pixels = RenderBackdropPixels(renderer, scroller, viewport, 1.0F);
    REQUIRE(pixels[45 * static_cast<int>(viewport.width) + 25] == 0xFFF0503CU);
  }

  // 4. Non-translate transform (scale + rotate) and PushTransform under a fractional-Y ancestor,
  //    plus a nested cached subtree with its own fractional Y and Cairo FillPath inside the scaled child.
  {
    Path icon_square;
    icon_square.MoveTo({0.0F, 0.0F}).LineTo({20.0F, 0.0F}).LineTo({20.0F, 20.0F}).LineTo({0.0F, 20.0F}).Close();

    RenderNode inner_cached;
    inner_cached.id = 503;
    inner_cached.offset = {0.0F, 10.5F};
    {
      PaintContext paint(inner_cached.content, {0.0F, 0.0F, 40.0F, 24.0F});
      paint.DrawRect({0.0F, 0.0F, 40.0F, 24.0F}, Color::Rgb(30, 160, 210), 4.0F);
      paint.Finish();
    }

    RenderNode scaled_child;
    scaled_child.id = 502;
    scaled_child.offset = {40.0F, 12.0F};
    scaled_child.transform = Transform2D{1.2F, 0.25F, -0.25F, 1.2F, 0.0F, 0.0F};
    scaled_child.child_clips.push_back(PushClipCommand{.rect = {0.0F, 0.0F, 64.0F, 48.0F}});
    scaled_child.children = {&inner_cached};
    {
      PaintContext paint(scaled_child.content, {0.0F, 0.0F, 64.0F, 48.0F});
      paint.DrawRect({0.0F, 0.0F, 56.0F, 36.0F}, Color::Rgb(210, 70, 50), 6.0F);
      paint.Finish();
    }

    RenderNode seq_transform_child;
    seq_transform_child.id = 504;
    seq_transform_child.offset = {130.0F, 12.0F};
    {
      PaintContext paint(seq_transform_child.content, {0.0F, 0.0F, 80.0F, 80.0F});
      paint.PushTransform(Transform2D{0.5F, 0.0F, 0.0F, 0.5F, 12.0F, 6.0F});
      paint.FillPath(icon_square, Color::Rgb(40, 180, 90));
      paint.PopTransform();
      paint.Finish();
    }

    RenderNode fractional_parent;
    fractional_parent.id = 501;
    fractional_parent.offset = {0.0F, 40.5F};
    fractional_parent.children = {&scaled_child, &seq_transform_child};

    RenderNode scene_root;
    scene_root.id = 500;
    scene_root.children = {&fractional_parent};
    {
      PaintContext paint(scene_root.content, {0.0F, 0.0F, viewport.width, viewport.height});
      paint.DrawRect({0.0F, 0.0F, viewport.width, viewport.height}, Color::White());
      paint.Finish();
    }

    GskRenderNode* node = snapshot_and_check(scene_root, 6, 2.0F);
    gsk_render_node_unref(node);

    // Check scaled Cairo path lands at x = 130 + 12..22 = [142..152], y = 40.5 + 12 + 6..16 = [58.5..68.5].
    const auto pixels = RenderBackdropPixels(renderer, scene_root, viewport, 1.0F);
    CHECK(pixels[63 * static_cast<int>(viewport.width) + 147] == 0xFF28B45AU);
  }

  // 5. Fractional-Y BackdropFilter emits no fractional-Y 2D_TRANSLATE transform nodes.
  if (HasGtkGlBackdropDisplay()) {
    RenderNode backdrop_card;
    backdrop_card.id = 601;
    backdrop_card.offset = {20.0F, 40.5F};
    {
      PaintContext paint(backdrop_card.content, {0.0F, 0.0F, 120.0F, 40.0F});
      paint.DrawBackdrop({0.0F, 0.0F, 120.0F, 40.0F}, BackdropFilter::GaussianBlur(4.0F), CornerRadii{8.0F});
      paint.Finish();
    }
    RenderNode root;
    root.id = 600;
    root.children = {&backdrop_card};
    {
      PaintContext paint(root.content, {0.0F, 0.0F, viewport.width, viewport.height});
      paint.DrawRect({0.0F, 0.0F, viewport.width, viewport.height}, Color::Rgb(30, 40, 56));
      paint.Finish();
    }
    GskRenderNode* node = snapshot_and_check(root, 7, 1.0F);
    gsk_render_node_unref(node);
  }

  renderer.Discard();
}

TEST_CASE("LinuxRendererPreservesSubtreeAndDrawingCacheHitsAcrossHorizontalMotionAtFractionalY") {
  detail::LinuxRenderer renderer;
  renderer.Initialize();
  constexpr Size viewport{240.0F, 160.0F};

  RenderNode card_leaf;
  card_leaf.id = 702;
  card_leaf.offset = {8.0F, 8.0F};
  {
    PaintContext paint(card_leaf.content, {0.0F, 0.0F, 80.0F, 36.0F});
    paint.DrawRect({0.0F, 0.0F, 80.0F, 36.0F}, Color::Rgb(50, 120, 220), 6.0F);
    paint.DrawText({8.0F, 8.0F, 64.0F, 20.0F}, "Cached", TextStyle{Font::System(12.0F), Color::White()});
    paint.Finish();
  }

  RenderNode card;
  card.id = 701;
  card.offset = {0.0F, 40.5F};
  card.children = {&card_leaf};
  {
    PaintContext paint(card.content, {0.0F, 0.0F, 100.0F, 56.0F});
    paint.DrawRect({0.0F, 0.0F, 100.0F, 56.0F}, Color::Rgb(235, 240, 248), 8.0F);
    paint.Finish();
  }

  RenderNode badge;
  badge.id = 703;
  badge.offset = {180.0F, 40.5F};
  const auto paint_badge = [&](Color color) {
    PaintContext paint(badge.content, {0.0F, 0.0F, 32.0F, 32.0F});
    paint.DrawRect({0.0F, 0.0F, 32.0F, 32.0F}, color, 4.0F);
    paint.Finish();
  };
  paint_badge(Color::Rgb(220, 40, 40));

  RenderNode root;
  root.id = 700;
  root.children = {&card, &badge};

  auto snap_frame = [&](std::uint64_t rev) {
    GtkSnapshot* snap = gtk_snapshot_new();
    const RenderFrame frame{.scene = {.root = &root}, .damage = {.full = false, .rects = {}}, .revision = rev};
    renderer.Snapshot(snap, frame, nullptr, viewport, 1.0F);
    GskRenderNode* node = gtk_snapshot_free_to_node(snap);
    REQUIRE(node != nullptr);
    AssertNoFractionalY2DTranslateNodes(node);
    return node;
  };

  // Frame 1 populates caches at y = 40.5.
  GskRenderNode* frame1 = snap_frame(1);
  std::vector<GskRenderNode*> nodes1;
  CollectRenderNodes(frame1, nodes1);
  const std::unordered_set<GskRenderNode*> ptrs1(nodes1.begin(), nodes1.end());

  // Frames 2..5: sibling updates and horizontal motion (integer and fractional X) at fixed y = 40.5
  // must preserve subtree cache hits and GskRenderNode* pointer reuse.
  std::uint64_t rev = 2;
  for (const float x : {0.0F, 12.3F, 68.5F, -14.7F}) {
    CAPTURE(x);
    card.offset = {x, 40.5F};
    paint_badge(Color::Rgb(40, static_cast<unsigned char>(100 + rev * 20), 90));
    const auto hits_before = renderer.Stats().subtree_node_hits;
    GskRenderNode* frame = snap_frame(rev);
    REQUIRE(renderer.Stats().subtree_node_hits > hits_before);
    std::vector<GskRenderNode*> nodes;
    CollectRenderNodes(frame, nodes);
    bool reused = false;
    for (GskRenderNode* n : nodes) {
      if (ptrs1.contains(n)) {
        reused = true;
        break;
      }
    }
    REQUIRE(reused);
    gsk_render_node_unref(frame);
    ++rev;
  }

  // Changing vertical subpixel phase (40.5 -> 40.25) invalidates the cached subtree cleanly
  // so no stale 0.5-shifted node is reused.
  card.offset = {0.0F, 40.25F};
  const auto misses_before = renderer.Stats().subtree_node_misses;
  GskRenderNode* phase_changed = snap_frame(rev);
  REQUIRE(renderer.Stats().subtree_node_misses > misses_before);
  std::vector<GskRenderNode*> phase_nodes;
  CollectRenderNodes(phase_changed, phase_nodes);
  for (GskRenderNode* n : phase_nodes) {
    REQUIRE_FALSE(ptrs1.contains(n));
  }
  gsk_render_node_unref(phase_changed);
  gsk_render_node_unref(frame1);
  renderer.Discard();
}

} // namespace huxerui::test
