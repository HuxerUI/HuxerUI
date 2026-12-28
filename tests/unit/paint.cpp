#include <catch2/catch_amalgamated.hpp>

#include <huxerui/paint.h>
#include <huxerui/render_scene.h>

#include <algorithm>
#include <array>
#include <concepts>
#include <exception>
#include <limits>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <variant>
#include <vector>

#include "external_texture_test_support.h"
#include "image_test_support.h"
#include "graphics/paint_internal.h"
#include "graphics/shadow_internal.h"

namespace huxerui::test {

namespace {

ImageAsset TestImage() {
  return ImageAsset::FromEncoded(MakeTestPng(40, 20), 2.0F);
}

std::shared_ptr<ExternalTexture> TestExternalTexture() {
  return MakeTestExternalTexture({20.0F, 10.0F});
}

} // namespace

static_assert(std::equality_comparable<Color>);

TEST_CASE("Bitmap::Render validates the output before painting and finishes the recording") {
  int calls = 0;
  const CanvasPainter painter = [&](PaintContext& paint, Size) {
    ++calls;
    paint.PushClip(paint.Bounds());
  };
  const Size size{8, 4};
  REQUIRE_THROWS_AS(Bitmap::Render(size, {}), std::invalid_argument);
  REQUIRE_THROWS_AS(Bitmap::Render({}, painter), std::invalid_argument);
  REQUIRE_THROWS_AS(Bitmap::Render(size, 0.0F, painter), std::invalid_argument);
  REQUIRE_THROWS_AS(Bitmap::Render(size, 4096.0F, painter), std::invalid_argument);
  CHECK(calls == 0);
  REQUIRE_THROWS_AS(Bitmap::Render(size, painter), std::logic_error);
  CHECK(calls == 1);
}

#if !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
TEST_CASE("Bitmap::Render preserves logical coordinates and transparent pixels at both scales") {
  const Size size{8, 4};
  int calls = 0;
  const CanvasPainter painter = [&](PaintContext& paint, Size logical_size) {
    ++calls;
    CHECK(logical_size == size);
    CHECK(paint.Bounds() == Rect{0, 0, size.width, size.height});
    paint.DrawRect({0, 0, size.width / 2, size.height}, Color::Black());
  };
  const auto normal = Bitmap::Render(size, painter);
  REQUIRE(normal.Succeeded());
  CHECK(normal->Scale() == 1.0F);
  CHECK(normal->IntrinsicSize() == size);
  const auto scaled = Bitmap::Render(size, 2.0F, painter);
  REQUIRE(scaled.Succeeded());
  CHECK(calls == 2);
  CHECK(scaled->Scale() == 2.0F);
  CHECK(scaled->PixelWidth() == 16);
  CHECK(scaled->PixelHeight() == 8);
  CHECK(scaled->Pixels()[7 * 4 + 3] == std::byte{255});
  CHECK(scaled->Pixels()[8 * 4 + 3] == std::byte{0});
}

TEST_CASE("Bitmap::Render preserves source regions and alpha when reusing raster images") {
  const auto image = ImageAsset::FromEncoded(MakeTestPng(2, 2, {255, 0, 0, 128}));
  const auto bitmap = Bitmap::FromRgba8(2, 1, {
      std::byte{0}, std::byte{255}, std::byte{0}, std::byte{255},
      std::byte{0}, std::byte{0}, std::byte{96}, std::byte{128},
  }, 2.0F);
  const auto result = Bitmap::Render({16, 4}, [&](PaintContext& paint, Size) {
    paint.DrawImage(image, {0, 0, 4, 4}, ImageSampling::Linear, 0.5F);
    paint.DrawImageRect(bitmap, {0.5F, 0, 0.5F, 0.5F}, {4, 0, 4, 4}, ImageSampling::Nearest);
    paint.DrawImage(image, {8, 0, 4, 4});
    paint.DrawImageRect(bitmap, {0, 0, 0.5F, 0.5F}, {12, 0, 4, 4}, ImageSampling::Nearest);
  });
  REQUIRE(result.Succeeded());
  const auto pixels = result->Pixels();
  const auto channel = [&](int x, int c) { return std::to_integer<int>(pixels[(2 * 16 + x) * 4 + c]); };
  CHECK(channel(2, 0) >= 253);
  CHECK(channel(2, 3) == Catch::Approx(64).margin(1));
  CHECK(channel(6, 2) == Catch::Approx(96).margin(2));
  CHECK(channel(6, 3) == Catch::Approx(128).margin(1));
  CHECK(channel(10, 0) >= 253);
  CHECK(channel(10, 3) == Catch::Approx(128).margin(1));
  CHECK(channel(14, 1) == 255);
  CHECK(channel(14, 3) == 255);
}

TEST_CASE("Outer shadows meet the original silhouette without filling it or adding a light fringe") {
  const float blur = GENERATE(0.0F, 9.0F);
  const Rect box{16, 12, 48, 24};
  const Color shadow = Color::Rgb(0, 0, 0, 0.5F);
  const Color background = Color::Rgb(64, 64, 64);
  const auto image = Bitmap::Render({80, 64}, [&](PaintContext& paint, Size) {
    paint.DrawRect(paint.Bounds(), background);
    SECTION("Rounded rectangle") {
      paint.DrawShadow(box, shadow, {0, 6}, blur, 0, CornerRadii{8});
    }
    SECTION("Path") {
      paint.DrawPathShadow(Path::RoundedRect(box, CornerRadii{8}), shadow, {0, 6}, blur);
    }
    SECTION("Overlapping contours with nonzero winding") {
      Path path;
      path.MoveTo({16, 12}).LineTo({48, 12}).LineTo({48, 36}).LineTo({16, 36}).Close();
      path.MoveTo({32, 12}).LineTo({64, 12}).LineTo({64, 36}).LineTo({32, 36}).Close();
      paint.DrawPathShadow(path, shadow, {0, 6}, blur, PathFillRule::NonZero);
    }
    SECTION("Asymmetric corners with spread") {
      paint.DrawShadow(box, shadow, {0, 6}, blur, 3, CornerRadii::Top(8));
    }
  });
  REQUIRE(image.Succeeded());
  const auto pixels = image->Pixels();
  const auto red = [&](int x, int y) { return std::to_integer<int>(pixels[(y * 80 + x) * 4]); };
  CHECK(red(40, 14) == 64);
  CHECK(red(40, 35) == 64);
  CHECK(red(40, 36) < 55);
  CHECK(red(40, 40) < 55);
  int brightest = 0;
  for (std::size_t i = 0; i < pixels.size(); i += 4) {
    brightest = std::max(brightest, std::to_integer<int>(pixels[i]));
  }
  CHECK(brightest <= 65);
}

TEST_CASE("Opacity layers include transformed children and unclipped content and foreground") {
  const Rect viewport{0, 0, 40, 32};
  RenderNode group, child;
  group.opacity = 0.5F;
  group.offset = {8, 4};
  group.transform = {.m11 = 1.5F, .m22 = 1.5F};
  group.children_transform = {.translate_x = 3, .translate_y = 2};
  group.children = {&child};
  child.offset = {1, 2};
  child.transform = {.m11 = 2};
  child.opacity = 0.5F;
  const auto fill = [&](Drawing& drawing, Rect rect) {
    PaintContext paint(drawing, viewport);
    paint.DrawRect(rect, Color::Black());
    paint.Finish();
  };
  fill(group.content, {-2, 2, 10, 6});
  fill(child.content, {0, 0, 12, 8});
  fill(group.foreground, {10, 8, 2, 8});
  CHECK(detail::OpacityGroupBounds(group) == Rect{-2, 2, 30, 14});
  group.child_clips = {PushClipCommand{{6, 6, 10, 5}}};
  CHECK(detail::OpacityGroupBounds(group) == Rect{-2, 2, 18, 14});

  const RenderFrame frame{.scene = {.root = &group}, .damage = {.full = true, .rects = {}}};
  const auto image = detail::OffscreenRenderer::Create()->RenderBitmap(frame, viewport, 2.0F);
  REQUIRE(image.Succeeded());
  const auto alpha = [&](int x, int y) {
    // Apply the group's 1.5x scale and offset, then the 2x output scale.
    const int pixel = (8 + 3 * y) * image->PixelWidth() + 16 + 3 * x;
    return std::to_integer<int>(image->Pixels()[pixel * 4 + 3]);
  };
  CHECK(alpha(-1, 4) == Catch::Approx(128).margin(1));
  CHECK(alpha(7, 7) == Catch::Approx(128).margin(1));
  CHECK(alpha(14, 7) == Catch::Approx(64).margin(1));
  CHECK(alpha(18, 7) == 0);
  CHECK(alpha(11, 14) == Catch::Approx(128).margin(1));
}

TEST_CASE("Backdrop fades interpolate the parent and filtered pixels without accumulating alpha") {
  const Rect bounds{0, 0, 128, 80};
  RenderNode root, group, panel;
  root.children = {&group};
  group.children = {&panel};
  PaintContext background(root.content, bounds);
  for (int x = 0; x < 128; ++x) {
    const int gray = x % 2 ? 0 : 255;
    background.DrawRect({static_cast<float>(x), 0, 1, 80}, Color::Rgb(gray, gray, gray, 0.5F));
  }
  background.Finish();
  PaintContext paint(panel.content, bounds);
  paint.DrawBackdrop({32, 16, 64, 48}, BackdropFilter::GaussianBlur(3.0F));
  paint.Finish();

  auto renderer = detail::OffscreenRenderer::Create();
  RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true, .rects = {}}};
  const auto render = [&](float outer, float inner) {
    group.opacity = outer;
    panel.opacity = inner;
    ++frame.revision;
    const auto image = renderer->RenderBitmap(frame, bounds, 1.0F);
    REQUIRE(image.Succeeded());
    const auto pixels = image->Pixels();
    const auto channel = [&](int x, int c) { return std::to_integer<int>(pixels[(40 * 128 + x) * 4 + c]); };
    for (const int x : {8, 30, 64}) CHECK(channel(x, 3) == Catch::Approx(128).margin(3));
    return channel(64, 0) - channel(65, 0);
  };
  // Use the full-opacity result as the reference even on hosts without a readable filter backend.
  const int filtered = render(1.0F, 1.0F);
  CHECK(render(0.999F, 1.0F) == Catch::Approx(filtered).margin(5));
  CHECK(render(0.5F, 1.0F) == Catch::Approx((255 + filtered) * 0.5F).margin(5));
  CHECK(render(0.5F, 0.5F) == Catch::Approx((765 + filtered) * 0.25F).margin(6));
}

TEST_CASE("Bitmap::Render reports unsupported live content") {
  const auto image = Bitmap::Render({20, 10}, [](PaintContext& paint, Size) {
    paint.DrawImage(TestExternalTexture(), paint.Bounds());
  });
  REQUIRE_FALSE(image.Succeeded());
  CHECK(image.Error() == SnapshotError::UnsupportedContent);
}
#endif

#if defined(__OHOS__)
TEST_CASE("OHOS minimum line height keeps paragraph painting and editing geometry aligned") {
  const auto measurer = TextMeasurer::Create();
  const AttributedText text("Hello\nHello");
  const TextStyle normal{Font::System(16.0F), Color::Black()};
  const auto natural = measurer->CreateTextLayout(text, normal, 160.0F);
  REQUIRE(natural.Lines().size() == 2);
  const auto original = natural.Lines().front();
  const float height = original.bounds.height + 12.0F;
  for (const auto policy : {LineHeight::AtLeast(height), LineHeight::Multiple(height / 16.0F)}) {
    auto style = normal;
    style.line_height = policy;
    const auto layout = measurer->CreateTextLayout(text, style, 160.0F);
    REQUIRE(layout.Lines().size() == 2);
    CHECK(layout.Metrics().size.height == Catch::Approx(2.0F * height));
    CHECK(layout.Lines()[0].baseline == Catch::Approx(original.baseline + 6.0F));
    CHECK(layout.Lines()[1].baseline == Catch::Approx(original.baseline + height + 6.0F));
    CHECK(layout.CaretRect({6}).y == Catch::Approx(height));
    CHECK(layout.HitTest({0, height + 1.0F}).offset == 6);
    const auto selection = layout.RangeRects({6, 11});
    REQUIRE(selection.size() == 1);
    CHECK(selection.front().height == Catch::Approx(height));
    const auto actual = Bitmap::Render({160, 96}, [&](PaintContext& paint, Size) {
      paint.DrawText({0, 0}, layout);
    });
    const auto direct = Bitmap::Render({160, 96}, [&](PaintContext& paint, Size) {
      paint.DrawText(paint.Bounds(), text, style);
    });
    const auto expected = Bitmap::Render({160, 96}, [&](PaintContext& paint, Size) {
      paint.DrawText({0, 6, 160, height}, "Hello", normal);
      paint.DrawText({0, height + 6, 160, height}, "Hello", normal);
    });
    REQUIRE(actual.Succeeded());
    REQUIRE(direct.Succeeded());
    REQUIRE(expected.Succeeded());
    CHECK(std::ranges::equal(actual->Pixels(), expected->Pixels()));
    CHECK(std::ranges::equal(direct->Pixels(), expected->Pixels()));
  }
}

TEST_CASE("OHOS inline objects can exceed a paragraph's minimum line height") {
  const auto measurer = TextMeasurer::Create();
  const auto text = AttributedText("A\n\uFFFC").WithInlineObjects({{2, 30.0F, 44.0F, 12.0F}});
  const TextStyle style{.font = Font::System(16.0F), .line_height = LineHeight::AtLeast(32.0F)};
  const auto layout = measurer->CreateTextLayout(text, style, 160.0F);
  REQUIRE(layout.Lines().size() == 2);
  CHECK(layout.Lines()[0].bounds.height == Catch::Approx(32.0F));
  CHECK(layout.Lines()[1].bounds.height >= 56.0F);
  const auto object = layout.InlineObjectRect(2);
  REQUIRE(object.has_value());
  CHECK(object->y >= 32.0F);
  CHECK(object->y + object->height <= layout.Metrics().size.height + 0.5F);
}

TEST_CASE("OHOS large path fills preserve changing holes, brush bounds and the parent clip") {
  for (const float hole : {48.0F, 112.0F}) {
    const auto image = Bitmap::Render({208, 144}, [hole](PaintContext& paint, Size) {
      paint.PushTransform({.translate_x = 8});
      paint.PushClip({16, 0, 160, 136});
      Path path;
      path.MoveTo({0, 0}).LineTo({192, 0}).LineTo({192, 112}).LineTo({0, 112}).Close();
      path.MoveTo({hole, 24}).LineTo({hole + 32, 24}).LineTo({hole + 32, 88}).LineTo({hole, 88}).Close();
      const LinearGradient gradient{
          .start = {0, 0},
          .end = {1, 0},
          .stops = {{0, Color::Black()}, {1, Color::White()}},
      };
      paint.FillPath(path, gradient, {32, 0, 128, 112}, PathFillRule::EvenOdd);
      paint.DrawRect({0, 120, 192, 8}, Color::White());
      paint.PopClip();
      paint.PopTransform();
    });
    REQUIRE(image.Succeeded());
    const auto channel = [&](int x, int y, int c) {
      return std::to_integer<int>(image->Pixels()[(y * image->PixelWidth() + x) * 4 + c]);
    };
    CHECK(channel(72, 56, 3) == (hole == 48 ? 0 : 255));
    CHECK(channel(136, 56, 3) == (hole == 112 ? 0 : 255));
    CHECK(channel(40, 56, 0) < 4);
    CHECK(channel(168, 56, 0) > 251);
    CHECK(channel(20, 56, 3) == 0);
    CHECK(channel(20, 124, 3) == 0);
    CHECK(channel(104, 124, 3) == 255);
  }
}

TEST_CASE("OHOS backdrop replay samples outside the output clip and includes intervening paint") {
  const auto image = Bitmap::Render({96, 48}, 2.0F, [](PaintContext& paint, Size) {
    paint.DrawRect(paint.Bounds(), Color::Black());
    paint.DrawRect({0, 0, 16, 48}, Color::White());
    paint.PushClip({16, 4, 72, 40}, CornerRadii{10});
    paint.DrawBackdrop(paint.Bounds(), BackdropFilter::GaussianBlur(4));
    paint.DrawRect({46, 4, 4, 40}, Color::Rgb(0, 0, 255));
    paint.DrawBackdrop({32, 12, 32, 24}, BackdropFilter::GaussianBlur(3), CornerRadii{6});
    paint.PopClip();
    paint.DrawRect({76, 20, 4, 4}, Color::White());
  });
  REQUIRE(image.Succeeded());
  const auto channel = [&](int x, int y, int c) {
    return std::to_integer<int>(image->Pixels()[(y * 2 * image->PixelWidth() + x * 2) * 4 + c]);
  };
  CHECK(channel(15, 24, 0) == 255);
  CHECK(channel(16, 4, 0) == 0);
  CHECK(channel(16, 24, 0) > 75);
  CHECK(channel(16, 24, 0) < 160);
  CHECK(channel(48, 8, 2) == 255);
  CHECK(channel(48, 24, 2) > 60);
  CHECK(channel(48, 24, 2) < 210);
  CHECK(channel(52, 24, 2) > 15);
  CHECK(channel(77, 21, 0) == 255);
}

TEST_CASE("OHOS overlapping bitmap filters sample the most recent pixels") {
  const auto image = Bitmap::Render({64, 32}, [](PaintContext& paint, Size) {
    paint.DrawRect(paint.Bounds(), Color::Black());
    paint.DrawRect({32, 0, 32, 32}, Color::White());
    // Replaying the whole prefix recursively would double the work at each overlapping filter.
    for (int i = 0; i < 16; ++i) {
      paint.DrawBackdrop({8.25F, 4.5F, 48, 23}, BackdropFilter::GaussianBlur(1.5F));
    }
    paint.DrawRect({30, 2, 4, 4}, Color::White());
  });
  REQUIRE(image.Succeeded());
  const auto red = [&](int x, int y) { return std::to_integer<int>(image->Pixels()[(y * 64 + x) * 4]); };
  CHECK(red(26, 16) > 15);
  CHECK(red(26, 16) < 100);
  CHECK(red(37, 16) == Catch::Approx(255 - red(26, 16)).margin(5));
  CHECK(red(30, 5) == 255);
  CHECK(red(30, 29) == 0);
}

TEST_CASE("OHOS backdrop shaders use local coordinates, per-draw parameters and the parent clip") {
  const std::array sources{BackdropShader::Source{BackdropShader::Language::GlslEs300, R"(
    vec4 huxerui_backdrop(HuxerUIBackdropInput d) {
      return huxerui_sample_backdrop(d, d.position - vec2(huxerui_parameter(d, 0), 0.0));
    }
  )"}};
  const auto shader = BackdropShader::FromSources(sources, 1);
  const auto image = Bitmap::Render({64, 40}, 2.0F, [&](PaintContext& paint, Size) {
    paint.DrawRect(paint.Bounds(), Color::Black());
    paint.DrawRect({8, 0, 8, 40}, Color::White());
    paint.PushClip({16, 4, 32, 32}, CornerRadii{8});
    for (const float shift : {8.0F, 16.0F}) {
      const auto filter = BackdropFilter::FromShader(shader, std::array{shift}, {.outsets = EdgeInsets::All(8)});
      paint.DrawBackdrop({16, shift == 8 ? 0.0F : 20.0F, 40, 20}, filter);
    }
    paint.PopClip();
    paint.DrawRect({28, 28, 4, 4}, Color::Black());
  });
  REQUIRE(image.Succeeded());
  const auto red = [&](int x, int y) {
    return std::to_integer<int>(image->Pixels()[(y * 2 * image->PixelWidth() + x * 2) * 4]);
  };
  CHECK(red(16, 4) == 0);
  CHECK(red(19, 14) == 255);
  CHECK(red(26, 14) == 0);
  CHECK(red(26, 26) == 255);
  CHECK(red(29, 29) == 0);
  CHECK(red(26, 38) == 0);
}

TEST_CASE("OHOS mixed filters replace translucent pixels and apply group opacity once") {
  const std::array sources{BackdropShader::Source{BackdropShader::Language::GlslEs100, R"(
    vec4 huxerui_backdrop(HuxerUIBackdropInput d) {
      return huxerui_sample_blurred_backdrop(d, d.position).bgra;
    }
  )"}};
  const auto filter = BackdropFilter::FromShader(BackdropShader::FromSources(sources, 0), {}, {.blur_sigma = 1});
  const Rect bounds{0, 0, 64, 32};
  RenderNode root, group, outside;
  root.children = {&group};
  group.opacity = 0.5F;
  // Skipping a fully offscreen child must still close and composite its enclosing opacity group.
  group.children = {&outside};
  outside.offset = {128, 0};
  outside.opacity = 0.5F;
  PaintContext hidden(outside.content, bounds);
  hidden.DrawBackdrop(bounds, filter);
  hidden.Finish();
  PaintContext background(root.content, bounds);
  background.DrawRect(bounds, Color::Rgb(255, 0, 0, 0.5F));
  background.Finish();
  PaintContext content(group.content, bounds);
  content.DrawBackdrop({0, 0, 32, 32}, filter);
  content.DrawBackdrop(bounds, BackdropFilter::GaussianBlur(2));
  content.Finish();
  auto renderer = detail::OffscreenRenderer::Create();
  RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true, .rects = {}}};
  const auto image = renderer->RenderBitmap(frame, bounds, 1);
  REQUIRE(image.Succeeded());
  const auto channel = [&](int x, int c) { return std::to_integer<int>(image->Pixels()[(16 * 64 + x) * 4 + c]); };
  CHECK(channel(16, 0) == Catch::Approx(128).margin(2));
  CHECK(channel(16, 2) == Catch::Approx(128).margin(2));
  CHECK(channel(16, 3) == Catch::Approx(128).margin(2));
  CHECK(channel(31, 2) > 50);
  CHECK(channel(31, 2) < 100);
  CHECK(channel(48, 2) == 0);
}

TEST_CASE("OHOS unavailable backdrop shaders preserve the background and later paint") {
  const std::array sources{BackdropShader::Source{BackdropShader::Language::GlslEs100, "effect"}};
  const auto filter = BackdropFilter::FromShader(BackdropShader::FromSources(sources, 0));
  const auto image = Bitmap::Render({32, 16}, [&](PaintContext& paint, Size) {
    paint.DrawRect(paint.Bounds(), Color::Rgb(255, 0, 0, 0.5F));
    paint.DrawBackdrop(paint.Bounds(), filter);
    paint.DrawRect({16, 0, 16, 16}, Color::White());
  });
  REQUIRE(image.Succeeded());
  const auto pixels = image->Pixels();
  CHECK(std::to_integer<int>(pixels[0]) == 255);
  CHECK(std::to_integer<int>(pixels[3]) == Catch::Approx(128).margin(1));
  CHECK(std::to_integer<int>(pixels[24 * 4 + 1]) == 255);
  CHECK(std::to_integer<int>(pixels[24 * 4 + 3]) == 255);
}

TEST_CASE("OHOS filters inherit the current background and fade together with their foreground") {
  const Rect bounds{0, 0, 64, 32};
  RenderNode root, group;
  root.children = {&group};
  group.offset = {12, 4};
  group.opacity = 0.5F;
  PaintContext content(group.content, {0, 0, 40, 24});
  content.DrawBackdrop(content.Bounds(), BackdropFilter::GaussianBlur(3));
  content.DrawRect({16, 0, 8, 24}, Color::White());
  content.DrawBackdrop({8, 0, 24, 24}, BackdropFilter::GaussianBlur(4));
  content.Finish();
  PaintContext foreground(group.foreground, {0, 0, 40, 24});
  foreground.DrawRect({28, 4, 8, 16}, Color::White());
  foreground.Finish();

  auto renderer = detail::OffscreenRenderer::Create();
  RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true, .rects = {}}};
  for (const bool bright_edge : {true, false}) {
    PaintContext background(root.content, bounds);
    background.DrawRect(bounds, Color::Black());
    if (bright_edge) background.DrawRect({0, 0, 12, 32}, Color::White());
    background.Finish();
    ++frame.revision;
    const auto image = renderer->RenderBitmap(frame, bounds, 1.0F);
    REQUIRE(image.Succeeded());
    const auto red = [&](int x) { return std::to_integer<int>(image->Pixels()[(16 * 64 + x) * 4]); };
    CHECK(red(12) == Catch::Approx(bright_edge ? 55 : 0).margin(10));
    CHECK(red(32) > 55);
    CHECK(red(32) < 110);
    CHECK(red(45) == Catch::Approx(128).margin(1));
    CHECK(red(52) == 0);
  }
}
#endif

#if defined(_WIN32) || (defined(__linux__) && !defined(__ANDROID__))
TEST_CASE("A worker can measure and replay a prepared paragraph at two scales") {
  std::optional<Result<Bitmap, SnapshotError>> normal;
  std::optional<Result<Bitmap, SnapshotError>> scaled;
  std::exception_ptr failure;
  std::jthread worker([&] {
    try {
      auto measurer = TextMeasurer::Create();
      auto layout = measurer->CreateTextLayout(AttributedText("Report\n"), TextStyle::Default(), 100.0F);
      Drawing paint;
      PaintContext context(paint, {0, 0, 100, 48});
      context.DrawRect({0, 0, 6, 4}, Color::Rgb(255, 0, 0));
      context.DrawText({10, 0}, layout);
      context.Finish();
      normal = paint.RenderBitmap({100, 48});
      scaled = paint.RenderBitmap({100, 48}, 2.0F);
    } catch (...) {
      failure = std::current_exception();
    }
  });
  worker.join();
  if (failure) std::rethrow_exception(failure);
  REQUIRE(normal->Succeeded());
  CHECK(normal->Value().PixelWidth() == 100);
  CHECK(normal->Value().PixelHeight() == 48);
  REQUIRE(scaled->Succeeded());
  const auto& image = scaled->Value();
  REQUIRE(image.PixelWidth() == 200);
  REQUIRE(image.PixelHeight() == 96);
  REQUIRE(image.Pixels()[0] == std::byte{255});
  REQUIRE(image.Pixels()[3] == std::byte{255});
  REQUIRE(image.Pixels().back() == std::byte{0});
  const auto text = image.Crop(20, 0, image.PixelWidth() - 20, image.PixelHeight());
  CHECK(std::ranges::any_of(text.Pixels(), [](std::byte channel) { return channel != std::byte{0}; }));
}
#endif
static_assert(std::equality_comparable<Rect>);
static_assert(std::equality_comparable<PaintCommand>);

TEST_CASE("ColorDecodesPackedRgbaAndArgbChannels") {
  STATIC_REQUIRE(std::is_aggregate_v<Color>);
  constexpr Color expected = Color::Rgb(0x12, 0x34, 0x56, static_cast<float>(0x78) / 255.0F);
  STATIC_REQUIRE(Color::Rgba32(0x12345678U) == expected);
  STATIC_REQUIRE(Color::Argb32(0x78123456U) == expected);
  STATIC_REQUIRE(Color::Rgba32(0x00000000U) == Color::Transparent());
  STATIC_REQUIRE(Color::Argb32(0xFF000000U) == Color::Black());
  STATIC_REQUIRE(Color::Rgba32(0xFFFFFFFFU) == Color::White());
}

TEST_CASE("WithAlpha replaces the alpha channel without changing RGB") {
  constexpr Color color = Color::Rgb(10, 20, 30, 0.5F);
  STATIC_REQUIRE(color.WithAlpha(0.25F) == Color::Rgb(10, 20, 30, 0.25F));
  STATIC_REQUIRE(color.WithAlpha(0.0F).WithAlpha(1.0F) == Color::Rgb(10, 20, 30));
  STATIC_REQUIRE(color.WithAlpha(1.25F).alpha == 1.25F);
}

TEST_CASE("PaintAggregatesPreserveOmittedImageAndStrokeDefaults") {
  STATIC_REQUIRE(std::is_aggregate_v<ImageFill>);
  STATIC_REQUIRE(std::is_aggregate_v<StrokeStyle>);

  const ImageFill fill{.source = TestImage()};
  REQUIRE_FALSE(fill.tint.has_value());
  REQUIRE(fill.fit == ImageFit::Fill);
  REQUIRE(fill.opacity == 1.0F);

  const StrokeStyle stroke{.width = 2.0F};
  REQUIRE(stroke.width == 2.0F);
  REQUIRE(stroke.dash_pattern.empty());
  REQUIRE(stroke.cap == StrokeCap::Butt);
  REQUIRE(stroke.join == StrokeJoin::Miter);

  const std::vector<GradientStop> stops{{0.0F, Color::Black()}, {1.0F, Color::White()}};
  REQUIRE(LinearGradient{.stops = stops}.transform == Transform2D{});
  REQUIRE(RadialGradient{.stops = stops}.transform == Transform2D{});
}

TEST_CASE("PaintCommandsCompareByValue") {
  const PaintCommand left = DrawRectCommand{
      {1.0F, 2.0F, 3.0F, 4.0F},
      Color::White(),
      5.0F,
  };
  const PaintCommand equal = DrawRectCommand{
      {1.0F, 2.0F, 3.0F, 4.0F},
      Color::White(),
      5.0F,
  };
  const PaintCommand different = DrawRectCommand{
      {1.0F, 2.0F, 3.0F, 4.0F},
      Color::Black(),
      5.0F,
  };

  REQUIRE(left == equal);
  REQUIRE(left != different);
}

TEST_CASE("BackdropDrawRetainsShaderSourceAndPerDrawParameters") {
  using Language = BackdropShader::Language;
  std::string code = "vec4 huxerui_backdrop(HuxerUIBackdropInput sample_data) { return vec4(0.0); }";
  const std::array sources{BackdropShader::Source{Language::GlslEs100, code}};
  const auto shader = BackdropShader::FromSources(sources, 1);
  code.clear();
  std::array parameters{8.0F};
  const auto filter = BackdropFilter::FromShader(shader, parameters, {
      .outsets = EdgeInsets::Symmetric(3.0F, 4.0F),
      .blur_sigma = 2.0F,
  });
  parameters[0] = 12.0F;

  Drawing drawing;
  PaintContext context{drawing, {0.0F, 0.0F, 100.0F, 80.0F}};
  context.DrawBackdrop({2.0F, 3.0F, 25.0F, 20.0F}, BackdropFilter::GaussianBlur(0.0F));
  context.DrawBackdrop({2.0F, 3.0F, 25.0F, 20.0F}, filter, CornerRadii{4.0F});
  context.Finish();

  REQUIRE(drawing.Commands().size() == 1);
  const auto& command = std::get<DrawBackdropCommand>(drawing.Commands().front());
  REQUIRE(command.corner_radii == CornerRadii{4.0F});
  REQUIRE(command.filter == filter);
  REQUIRE(drawing.Bounds() == command.rect);
  REQUIRE(detail::BackdropAccess::SampleBounds(command) == Rect{-7.0F, -7.0F, 43.0F, 40.0F});
  REQUIRE(detail::BackdropAccess::Parameters(command.filter).front() == 8.0F);
  REQUIRE(detail::BackdropAccess::Source(shader, Language::GlslEs100).starts_with("vec4 huxerui_backdrop"));
  REQUIRE_THROWS_AS(context.DrawBackdrop({}, filter), std::logic_error);
}

TEST_CASE("BackdropRejectsInvalidShaderAndSamplingConfiguration") {
  using Language = BackdropShader::Language;
  const BackdropShader::Source glsl{Language::GlslEs100, "effect"};
  const std::array duplicate{glsl, glsl};
  const std::array sources{glsl};
  const auto shader = BackdropShader::FromSources(sources, 1);
  const std::array parameters{0.0F};
  REQUIRE_THROWS_AS(BackdropShader::FromSources({}, 0), std::invalid_argument);
  REQUIRE_THROWS_AS(BackdropShader::FromSources(duplicate, 1), std::invalid_argument);
  REQUIRE_THROWS_AS(BackdropFilter::GaussianBlur(-1.0F), std::invalid_argument);
  REQUIRE_THROWS_AS(BackdropFilter::FromShader(shader), std::invalid_argument);
  REQUIRE_THROWS_AS(
      BackdropFilter::FromShader(shader, parameters, {.outsets = EdgeInsets::All(-1.0F)}), std::invalid_argument
  );
}

TEST_CASE("BackdropBatchesAcrossNodesWithoutSkippingInterveningWrites") {
  RenderNode first;
  first.offset = {10, 0};
  RenderNode middle;
  RenderNode last;
  last.offset = {60, 0};
  RenderNode root;
  root.children = {&first, &middle, &last};
  const auto filter = BackdropFilter::GaussianBlur(2.0F);

  const auto record_effect = [&](RenderNode& node) {
    PaintContext paint(node.content, {0, 0, 24, 24});
    paint.DrawBackdrop({0, 0, 24, 24}, filter);
    paint.Finish();
  };
  const auto record_middle = [&](Rect rect) {
    PaintContext paint(middle.content, {0, 0, 100, 100});
    paint.DrawRect(rect, Color::Black());
    paint.Finish();
  };
  record_effect(first);
  record_effect(last);
  record_middle({40, 0, 5, 5});

  auto batches = detail::PlanBackdropBatches(root, 0, 3, 1.0F);
  REQUIRE(batches.size() == 1);
  REQUIRE(batches[0].size() == 2);
  CHECK(batches[0][0].command_index == 0);
  CHECK(batches[0][1].command_index == 2);
  CHECK(batches[0][1].transform.translate_x == 60.0F);

  record_middle({51, 0, 8, 10});
  batches = detail::PlanBackdropBatches(root, 0, 3, 1.0F);
  REQUIRE(batches.size() == 2);
  CHECK(batches[0].size() == 1);
  CHECK(batches[1].size() == 1);

  record_middle({40, 0, 5, 5});
  last.opacity = 0.5F;
  batches = detail::PlanBackdropBatches(root, 0, 3, 1.0F);
  REQUIRE(batches.size() == 2);
  batches = detail::PlanBackdropBatches(root, 1, 2, 1.0F);
  REQUIRE(batches.size() == 1);
  REQUIRE(batches[0].size() == 1);
  CHECK(batches[0][0].command_index == 2);
}

TEST_CASE("BackdropReplayRetainsRectangularClipsAndMarksIsolation") {
  RenderNode root;
  RenderNode child;
  constexpr Rect clip{4.0F, 5.0F, 28.0F, 24.0F};
  constexpr Rect bounds{0.0F, 0.0F, 40.0F, 40.0F};
  root.children = {&child};
  root.child_clips = {PushClipCommand{clip}};
  PaintContext background(root.content, bounds);
  background.DrawRect(bounds, Color::White());
  background.Finish();
  PaintContext effect(child.content, bounds);
  effect.DrawBackdrop(bounds, BackdropFilter::GaussianBlur(2.0F));
  effect.Finish();

  detail::BackdropReplayBounds replay;
  auto batches = detail::PlanBackdropBatches(root, 0, 2, 1.0F, &replay);
  REQUIRE(batches.size() == 1);
  REQUIRE(batches[0].size() == 1);
  CHECK(batches[0][0].clip == clip);
  CHECK_FALSE(batches[0][0].complex_clip_or_isolated);
  REQUIRE(replay.leading_fills.size() == 1);
  CHECK(replay.leading_fills[0].command_index == 0);
  CHECK(replay.leading_fills[0].bounds == bounds);

  root.child_clips = {PushClipCommand{clip, 3.0F}};
  detail::BackdropReplayBounds rounded_replay;
  batches = detail::PlanBackdropBatches(root, 0, 2, 1.0F, &rounded_replay);
  REQUIRE(batches.size() == 1);
  CHECK_FALSE(batches[0][0].complex_clip_or_isolated);
  REQUIRE(batches[0][0].rounded_clip_count == 1);
  CHECK(batches[0][0].rounded_clips[0] == detail::BackdropRoundedClip{clip, 3.0F});
  // Callers that omit replay skip rounded-clip geometry recording without changing fallback classification.
  const auto without_replay = detail::PlanBackdropBatches(root, 0, 2, 1.0F);
  REQUIRE(without_replay.size() == 1);
  CHECK_FALSE(without_replay[0][0].complex_clip_or_isolated);
  CHECK(without_replay[0][0].rounded_clips[0] == detail::BackdropRoundedClip{});
  // Solid fills behind the root clip remain eligible, while fills inside a rounded clip are excluded.
  CHECK(rounded_replay.leading_fills.size() == 1);
  {
    RenderNode rounded_root;
    rounded_root.child_clips = {PushClipCommand{clip, 3.0F}};
    RenderNode inner_bg;
    PaintContext inner_paint(inner_bg.content, bounds);
    inner_paint.DrawRect(bounds, Color::White());
    inner_paint.Finish();
    rounded_root.children = {&inner_bg, &child};
    detail::BackdropReplayBounds inner_replay;
    const auto inner_batches = detail::PlanBackdropBatches(rounded_root, 0, 2, 1.0F, &inner_replay);
    REQUIRE(inner_batches.size() == 1);
    CHECK(inner_replay.leading_fills.empty());
  }

  // More than two nested rounded clips or an arbitrary path clip falls back to complex_clip_or_isolated.
  root.child_clips = {
      PushClipCommand{clip, 3.0F},
      PushClipCommand{clip, 4.0F},
      PushClipCommand{clip, 5.0F},
  };
  CHECK(detail::PlanBackdropBatches(root, 0, 2, 1.0F)[0][0].complex_clip_or_isolated);
  root.child_clips = {PushClipCommand{clip, {0.0F, 6.0F, 2.0F, 0.0F}}};
  CHECK(detail::PlanBackdropBatches(root, 0, 2, 1.0F)[0][0].complex_clip_or_isolated);
  root.child_clips = {PushPathClipCommand{Path::RoundedRect(clip, {2.0F, 6.0F, 2.0F, 6.0F})}};
  CHECK(detail::PlanBackdropBatches(root, 0, 2, 1.0F)[0][0].complex_clip_or_isolated);

  // A single-backdrop translucent subtree preserves its resolved opacity without forcing software isolation, whereas
  // multi-backdrop or nested translucent subtrees mark complex_clip_or_isolated.
  root.child_clips.clear();
  child.opacity = 0.5F;
  batches = detail::PlanBackdropBatches(root, 0, 2, 1.0F);
  REQUIRE(batches.size() == 1);
  CHECK_FALSE(batches[0][0].complex_clip_or_isolated);
  CHECK(batches[0][0].opacity == Catch::Approx(0.5F));
  CHECK(detail::BackdropGroupBounds(root, batches, 1.0F).IsEmpty());
  CHECK(detail::BackdropGroupBounds(child, batches, 1.0F).Contains({-4, -4}));

  RenderNode second_effect;
  {
    PaintContext second_paint(second_effect.content, bounds);
    second_paint.DrawBackdrop({8.0F, 8.0F, 16.0F, 16.0F}, BackdropFilter::GaussianBlur(4.0F));
    second_paint.Finish();
  }
  child.children = {&second_effect};
  batches = detail::PlanBackdropBatches(root, 0, 3, 1.0F);
  REQUIRE(batches.size() == 2);
  CHECK(batches[0][0].complex_clip_or_isolated);
  CHECK(batches[1][0].complex_clip_or_isolated);

  second_effect.opacity = 0.5F;
  batches = detail::PlanBackdropBatches(root, 2, 1, 1.0F);
  REQUIRE(batches.size() == 1);
  const auto sample = detail::BackdropGroupBounds(second_effect, batches, 2.0F);
  CHECK_FALSE(sample.IsEmpty());
  CHECK(detail::BackdropGroupBounds(child, batches, 2.0F) == sample);
}

TEST_CASE("PlanBackdropRepaintPrunesInactiveBatchesAndExpandsTransitiveSamples") {
  constexpr Rect viewport{0.0F, 0.0F, 400.0F, 300.0F};
  RenderNode root;
  RenderNode top_bar;
  RenderNode bottom_bar;
  RenderNode bottom_pill;
  {
    PaintContext p(top_bar.content, {0.0F, 0.0F, 400.0F, 48.0F});
    p.DrawBackdrop({16.0F, 8.0F, 160.0F, 36.0F}, BackdropFilter::GaussianBlur(4.0F));
    p.Finish();
  }
  {
    PaintContext p(bottom_bar.content, {0.0F, 0.0F, 400.0F, 300.0F});
    p.DrawBackdrop({20.0F, 220.0F, 360.0F, 56.0F}, BackdropFilter::GaussianBlur(6.0F));
    p.DrawRect({20.0F, 220.0F, 360.0F, 56.0F}, Color::Rgb(20, 24, 36, 0.25F));
    p.Finish();
  }
  {
    PaintContext p(bottom_pill.content, {0.0F, 0.0F, 400.0F, 300.0F});
    p.DrawBackdrop({40.0F, 228.0F, 96.0F, 40.0F}, BackdropFilter::GaussianBlur(4.0F));
    p.Finish();
  }
  root.children = {&top_bar, &bottom_bar, &bottom_pill};
  const auto planned = detail::PlanBackdropBatches(root, 0, 10, 0.5F);
  REQUIRE(planned.size() == 3);

  // Damage outside all backdrop outputs prunes every batch and returns nullopt.
  auto idle_batches = planned;
  CHECK_FALSE(detail::PlanBackdropRepaint(idle_batches, {100.0F, 100.0F, 40.0F, 40.0F}, viewport, 2.0F).has_value());
  CHECK(idle_batches.empty());

  // Damage touching only the stacked pill transitively retains bottom_bar and bottom_pill while pruning top_bar.
  auto stacked_batches = planned;
  const auto repaint = detail::PlanBackdropRepaint(stacked_batches, {50.0F, 232.0F, 20.0F, 20.0F}, viewport, 2.0F);
  REQUIRE(repaint.has_value());
  REQUIRE(stacked_batches.size() == 2);
  CHECK(stacked_batches[0][0].command_index == planned[1][0].command_index);
  CHECK(stacked_batches[1][0].command_index == planned[2][0].command_index);
  CHECK(repaint->x <= 2.0F);
  CHECK(repaint->y >= 200.0F);
}

TEST_CASE("PlanBackdropBlurUsesCompactPassForSmallSigmaAndDownsamplesLargeRadius") {
  const auto small = detail::PlanBackdropBlur(200, 120, 1.5F, 4.0F);
  REQUIRE(small.downsample.empty());
  CHECK(small.blur_width == 200);
  CHECK(small.blur_height == 120);
  CHECK(small.blur_sigma_x == Catch::Approx(1.5F));
  CHECK(small.blur_sigma_y == Catch::Approx(4.0F));

  const auto large = detail::PlanBackdropBlur(256, 256, 32.0F, 32.0F);
  REQUIRE(large.downsample.size() == 3);
  CHECK(large.downsample[0].width == 128);
  CHECK(large.downsample[0].height == 128);
  CHECK(large.downsample[0].offset_u == Catch::Approx(0.5F / 256.0F));
  CHECK(large.downsample[0].offset_v == Catch::Approx(0.5F / 256.0F));
  CHECK(large.downsample[1].width == 64);
  CHECK(large.downsample[2].width == 32);
  CHECK(large.blur_width == 32);
  CHECK(large.blur_height == 32);
  CHECK(large.blur_sigma_x == Catch::Approx(4.0F));
  CHECK(large.blur_sigma_y == Catch::Approx(4.0F));

  // Non-uniform scale reduces only the axis whose sigma exceeds the compact limit.
  const auto anisotropic = detail::PlanBackdropBlur(200, 100, 16.0F, 2.0F);
  REQUIRE(anisotropic.downsample.size() == 2);
  CHECK(anisotropic.downsample[0].width == 100);
  CHECK(anisotropic.downsample[0].height == 100);
  CHECK(anisotropic.downsample[0].offset_u == Catch::Approx(0.5F / 200.0F));
  CHECK(anisotropic.downsample[0].offset_v == 0.0F);
  CHECK(anisotropic.blur_width == 50);
  CHECK(anisotropic.blur_height == 100);
  CHECK(anisotropic.blur_sigma_x == Catch::Approx(4.0F));
  CHECK(anisotropic.blur_sigma_y == Catch::Approx(2.0F));

  // Odd and tiny dimensions stay >= 1 with residual sigma within the compact kernel bound.
  const auto odd = detail::PlanBackdropBlur(127, 93, 16.0F, 16.0F);
  REQUIRE_FALSE(odd.downsample.empty());
  CHECK(odd.blur_width >= 1);
  CHECK(odd.blur_height >= 1);
  CHECK(odd.blur_sigma_x <= detail::BackdropBlurPlan::kCompactMaxSigma);
  CHECK(odd.blur_sigma_y <= detail::BackdropBlurPlan::kCompactMaxSigma);

  const auto tiny = detail::PlanBackdropBlur(4, 4, 32.0F, 32.0F);
  CHECK(tiny.downsample.empty());
  CHECK(tiny.blur_width == 4);
  CHECK(tiny.blur_height == 4);
  CHECK(tiny.blur_sigma_x == Catch::Approx(4.0F));
  CHECK(tiny.blur_sigma_y == Catch::Approx(4.0F));
}

TEST_CASE("PaintContextRecordsALocalDrawing") {
  Drawing drawing;
  REQUIRE(drawing.Revision() == 0);
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  context.DrawRect({10.0F, 20.0F, 30.0F, 15.0F}, Color::White(), 4.0F);
  context.DrawBorder({5.0F, 10.0F, 20.0F, 20.0F}, Color::Black(), StrokeStyle{.width = 2.0F});
  context.Finish();

  REQUIRE(drawing.Revision() == 1);
  REQUIRE_FALSE(drawing.HasExternalTextureCommands());
  REQUIRE(drawing.Commands().size() == 2);
  REQUIRE(std::holds_alternative<DrawRectCommand>(drawing.Commands()[0]));
  REQUIRE(std::holds_alternative<DrawBorderCommand>(drawing.Commands()[1]));
  REQUIRE(drawing.Bounds().x == 4.0F);
  REQUIRE(drawing.Bounds().y == 9.0F);
  REQUIRE(drawing.Bounds().width == 36.0F);
  REQUIRE(drawing.Bounds().height == 26.0F);
  REQUIRE_THROWS_AS(context.DrawRect({}, Color::White()), std::logic_error);
}

TEST_CASE("PaintContextKeepsTextParagraphOffsetsInsideFixedCommandBounds") {
  const Rect bounds{10.0F, 20.0F, 80.0F, 24.0F};
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  context.DrawText(bounds, "Scrollable text", TextStyle{}, {}, {-12.0F, 0.0F});
  REQUIRE_THROWS_AS(
      context.DrawText(bounds, "Invalid", TextStyle{}, {}, {std::numeric_limits<float>::infinity(), 0.0F}),
      std::invalid_argument
  );
  context.Finish();

  REQUIRE(drawing.Commands().size() == 1);
  const DrawTextCommand& command = std::get<DrawTextCommand>(drawing.Commands().front());
  REQUIRE(command.rect == bounds);
  REQUIRE(command.paragraph_offset == (Point{-12.0F, 0.0F}));
  REQUIRE(drawing.Bounds() == bounds);
}

TEST_CASE("IndependentPaintContextLeavesDefaultTextShapingLocaleEmpty") {
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  context.DrawText({0.0F, 0.0F, 80.0F, 20.0F}, "paragraph", TextStyle{});
  context.DrawTextRun({0.0F, 20.0F, 40.0F, 20.0F}, {0.0F, 35.0F}, "run", TextStyle{});
  context.DrawTextRuns({
      TextRun{{0.0F, 40.0F, 40.0F, 20.0F}, {0.0F, 55.0F}, "batch", TextStyle{}, {}},
  });
  context.Finish();

  REQUIRE(drawing.Commands().size() == 2);
  REQUIRE(std::get<DrawTextCommand>(drawing.Commands()[0]).options.shaping.locale.empty());
  const auto& runs = std::get<DrawTextRunsCommand>(drawing.Commands()[1]).runs;
  REQUIRE(runs.size() == 2);
  REQUIRE(runs[0].shaping.locale.empty());
  REQUIRE(runs[1].shaping.locale.empty());
}

TEST_CASE("PaintContextNormalizesRoundedGeometryAgainstConcreteBounds") {
  const Rect pill{10.0F, 20.0F, 120.0F, 20.0F};
  const LinearGradient linear{
      .stops = {{0.0F, Color::Black()}, {1.0F, Color::White()}},
  };
  const RadialGradient radial{
      .radius = {0.5F, 0.5F},
      .stops = {{0.0F, Color::White()}, {1.0F, Color::Black()}},
  };
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 160.0F, 80.0F}};
  context.DrawRect(pill, Color::White(), CornerRadii{10000.0F});
  context.DrawRect(pill, linear, CornerRadii{10000.0F});
  context.DrawRect(pill, radial, CornerRadii{10000.0F});
  context.DrawBorder(pill, Color::Black(), StrokeStyle{.width = 2.0F}, CornerRadii{10000.0F});
  context.DrawShadow(pill, Color::Black(), {}, 4.0F, 2.0F, CornerRadii{10000.0F});
  context.PushClip(pill, CornerRadii{10000.0F});
  context.PopClip();
  context.Finish();

  REQUIRE(drawing.Commands().size() == 7);
  REQUIRE(std::get<DrawRectCommand>(drawing.Commands()[0]).corner_radii == 10.0F);
  REQUIRE(std::get<DrawRectCommand>(drawing.Commands()[1]).corner_radii == 10.0F);
  REQUIRE(std::get<DrawRectCommand>(drawing.Commands()[2]).corner_radii == 10.0F);
  REQUIRE(std::get<DrawBorderCommand>(drawing.Commands()[3]).corner_radii == 10.0F);
  REQUIRE(detail::ResolveShadow(std::get<DrawShadowCommand>(drawing.Commands()[4])).corner_radii == 12.0F);
  REQUIRE(std::get<PushClipCommand>(drawing.Commands()[5]).corner_radii == 10.0F);
  REQUIRE(std::holds_alternative<PopClipCommand>(drawing.Commands()[6]));
}

TEST_CASE("PaintContextPreservesAsymmetricCornersInRectangleCommands") {
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  const Rect rect{10.0F, 10.0F, 60.0F, 40.0F};
  const CornerRadii corners{0.0F, 16.0F, 10.0F, 2.0F};
  context.DrawShadow(rect, Color::Black(), {0.0F, 6.0F}, 4.0F, -4.0F, corners);
  context.DrawRect(rect, Color::White(), corners);
  context.DrawBorder(rect, Color::Black(), StrokeStyle{.width = 1.0F}, corners);
  context.PushClip(rect, corners);
  context.PopClip();
  context.Finish();

  REQUIRE(drawing.Commands().size() == 5);
  const auto& shadow = std::get<DrawShadowCommand>(drawing.Commands()[0]);
  REQUIRE(shadow.corner_radii == corners);
  const auto resolved = detail::ResolveShadow(shadow);
  CHECK(resolved.caster == Rect{14.0F, 20.0F, 52.0F, 32.0F});
  CHECK(resolved.corner_radii == CornerRadii{0.0F, 12.0F, 6.0F, 0.0F});
  REQUIRE(std::get<DrawRectCommand>(drawing.Commands()[1]).corner_radii == corners);
  REQUIRE(std::get<DrawBorderCommand>(drawing.Commands()[2]).corner_radii == corners);
  REQUIRE(std::get<PushClipCommand>(drawing.Commands()[3]).corner_radii == corners);
  REQUIRE(std::holds_alternative<PopClipCommand>(drawing.Commands()[4]));
}

TEST_CASE("PaintContextRecordsPlatformNeutralBrushes") {
  const LinearGradient linear{
      .start = {0.0F, 0.0F},
      .end = {1.0F, 1.0F},
      .stops = {{0.0F, Color::Black()}, {1.0F, Color::White()}},
      .transform = {0.8F, 0.2F, -0.3F, 1.1F, 0.1F, -0.2F},
  };
  const RadialGradient radial{
      .center = {0.5F, 0.5F},
      .radius = {0.5F, 0.25F},
      .stops = {{0.0F, Color::White()}, {1.0F, Color::Transparent()}},
      .transform = {0.0F, 1.0F, -1.0F, 0.0F, 1.0F, 0.0F},
  };
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  context.DrawRect({10.0F, 12.0F, 40.0F, 20.0F}, linear, CornerRadii{6.0F});
  context.DrawRect({20.0F, 30.0F, 50.0F, 30.0F}, radial, CornerRadii{8.0F});
  context.Finish();

  REQUIRE(drawing.Commands().size() == 2);
  const auto& linear_command = std::get<DrawRectCommand>(drawing.Commands()[0]);
  const auto& radial_command = std::get<DrawRectCommand>(drawing.Commands()[1]);
  REQUIRE(std::get<LinearGradient>(linear_command.brush.Get()) == linear);
  REQUIRE(linear_command.corner_radii == 6.0F);
  REQUIRE(std::get<RadialGradient>(radial_command.brush.Get()) == radial);
  REQUIRE(radial_command.corner_radii == 8.0F);
  REQUIRE(drawing.Bounds() == Rect{10.0F, 12.0F, 60.0F, 48.0F});
}

TEST_CASE("PaintContextPreservesAsymmetricGradientRectangle") {
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  context.DrawRect(
      {10.0F, 12.0F, 40.0F, 20.0F},
      LinearGradient{.stops = {{0.0F, Color::Black()}, {1.0F, Color::White()}}},
      CornerRadii{8.0F, 4.0F, 2.0F, 0.0F}
  );
  context.Finish();

  REQUIRE(drawing.Commands().size() == 1);
  const auto& command = std::get<DrawRectCommand>(drawing.Commands()[0]);
  REQUIRE(command.corner_radii == CornerRadii{8.0F, 4.0F, 2.0F, 0.0F});
  REQUIRE(command.rect == Rect{10.0F, 12.0F, 40.0F, 20.0F});
  REQUIRE(std::holds_alternative<LinearGradient>(command.brush.Get()));
}

TEST_CASE("GradientTransformsResolveThroughOneNormalizedDestinationMapping") {
  const Rect destination{10.0F, 20.0F, 100.0F, 50.0F};
  const LinearGradient linear{
      .transform = {0.0F, 1.0F, -1.0F, 0.0F, 1.0F, 0.0F},
  };
  REQUIRE(detail::ResolveGradientTransform(destination, linear) ==
          Transform2D{0.0F, 50.0F, -100.0F, 0.0F, 110.0F, 20.0F});

  const RadialGradient radial{
      .center = {0.25F, 0.75F},
      .radius = {0.5F, 0.25F},
  };
  REQUIRE(detail::ResolveGradientTransform(destination, radial) ==
          Transform2D{100.0F, 0.0F, 0.0F, 25.0F, 10.0F, 38.75F});
}

TEST_CASE("PaintContextValidatesGradientGeometryAndStops") {
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  REQUIRE_THROWS_AS(context.DrawRect({}, LinearGradient{}), std::invalid_argument);
  REQUIRE_THROWS_AS(
      context.DrawRect(
          {},
          LinearGradient{.stops = {{0.8F, Color::White()}, {0.2F, Color::Black()}}}
      ),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(
      context.DrawRect(
          {},
          RadialGradient{.radius = {0.0F, 0.5F}, .stops = {{0.0F, Color::White()}}}
      ),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(
      context.DrawRect(
          {},
          LinearGradient{
              .stops = {{0.0F, Color::Black()}, {1.0F, Color::White()}},
              .transform = {0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F},
          }
      ),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(
      context.DrawRect(
          {},
          RadialGradient{
              .stops = {{0.0F, Color::Black()}, {1.0F, Color::White()}},
              .transform = {1.0F, 0.0F, 0.0F, 1.0F, std::numeric_limits<float>::infinity(), 0.0F},
          }
      ),
      std::invalid_argument
  );
  REQUIRE(drawing.Commands().empty());
}

TEST_CASE("PaintContextRejectsUnbalancedCommandStacks") {
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  REQUIRE_THROWS_AS(context.PopClip(), std::logic_error);
  context.PushClip({0.0F, 0.0F, 10.0F, 10.0F});
  REQUIRE_THROWS_AS(context.Finish(), std::logic_error);
}

TEST_CASE("PaintContextRejectsCrossedCommandStacks") {
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  context.PushClip({0.0F, 0.0F, 10.0F, 10.0F});
  context.PushTransform(Transform2D{});
  REQUIRE_THROWS_AS(context.PopClip(), std::logic_error);
}

TEST_CASE("PaintContextCoalescesAdjacentTextRuns") {
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  const TextStyle style{Font::Monospace(14.0F), Color::White(), TextDecoration::Underline};
  context.DrawTextRun({10.0F, 12.0F, 20.0F, 16.0F}, {10.0F, 24.0F}, "first", style);
  context.DrawTextRun({30.0F, 12.0F, 24.0F, 16.0F}, {30.0F, 24.0F}, "second", style);
  context.DrawTextRuns({TextRun{{54.0F, 12.0F, 12.0F, 16.0F}, {54.0F, 24.0F}, "third", style, {}}});
  context.Finish();

  REQUIRE(drawing.Commands().size() == 1);
  const auto* command = std::get_if<DrawTextRunsCommand>(&drawing.Commands().front());
  REQUIRE(command != nullptr);
  REQUIRE(command->runs.size() == 3);
  REQUIRE(command->runs[0].baseline_origin == Point{10.0F, 24.0F});
  REQUIRE(command->runs[1].bounds == Rect{30.0F, 12.0F, 24.0F, 16.0F});
  REQUIRE(drawing.Bounds() == Rect{10.0F, 12.0F, 56.0F, 16.0F});
}

TEST_CASE("PaintContextRecordsResolvedImageGeometry") {
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  context
      .DrawImageRect(TestImage(), {2.0F, 1.0F, 8.0F, 4.0F}, {10.0F, 20.0F, 40.0F, 20.0F}, ImageSampling::Nearest, 0.5F);
  context.Finish();

  REQUIRE(drawing.Commands().size() == 1);
  const auto& command = std::get<DrawImageCommand>(drawing.Commands().front());
  REQUIRE(command.source == Rect{2.0F, 1.0F, 8.0F, 4.0F});
  REQUIRE(command.destination == Rect{10.0F, 20.0F, 40.0F, 20.0F});
  REQUIRE(command.sampling == ImageSampling::Nearest);
  REQUIRE(command.opacity == 0.5F);
  REQUIRE(drawing.Bounds() == command.destination);
}

TEST_CASE("PaintContextRecordsBitmapUsingLogicalSourceGeometry") {
  const auto bitmap = Bitmap::FromRgba8(4, 2, Bytes(32), 2.0F);
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 40.0F, 20.0F}};
  context.DrawImage(bitmap, {0.0F, 0.0F, 40.0F, 20.0F});
  context.Finish();

  REQUIRE(drawing.Commands().size() == 1);
  const auto& command = std::get<DrawImageCommand>(drawing.Commands().front());
  REQUIRE(std::get<Bitmap>(command.image) == bitmap);
  REQUIRE(command.source == Rect{0.0F, 0.0F, 2.0F, 1.0F});
}

TEST_CASE("PaintContextValidatesImageSourceAndOpacity") {
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  REQUIRE_THROWS_AS(context.DrawImageRect(TestImage(), {19.0F, 0.0F, 2.0F, 2.0F}, {}), std::invalid_argument);
  REQUIRE_THROWS_AS(
      context.DrawImage(TestImage(), {0.0F, 0.0F, 10.0F, 10.0F}, ImageSampling::Linear, 1.1F),
      std::invalid_argument
  );
}

TEST_CASE("PaintContextRecordsExternalTexturesWithoutFlatteningThemToImages") {
  const std::shared_ptr<ExternalTexture> texture = TestExternalTexture();
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  context.DrawImageRect(
      texture,
      {2.0F, 1.0F, 8.0F, 4.0F},
      {10.0F, 20.0F, 40.0F, 20.0F},
      ImageSampling::Nearest,
      0.5F
  );
  context.Finish();

  REQUIRE(drawing.Commands().size() == 1);
  REQUIRE(drawing.HasExternalTextureCommands());
  const auto& command = std::get<DrawExternalTextureCommand>(drawing.Commands().front());
  REQUIRE(command.texture == texture);
  REQUIRE(command.source == Rect{2.0F, 1.0F, 8.0F, 4.0F});
  REQUIRE(command.destination == Rect{10.0F, 20.0F, 40.0F, 20.0F});
  REQUIRE(command.sampling == ImageSampling::Nearest);
  REQUIRE(command.opacity == 0.5F);
  REQUIRE(drawing.Bounds() == command.destination);
}

TEST_CASE("PaintContextValidatesExternalTextureAndOpacity") {
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  REQUIRE_THROWS_AS(
      context.DrawImageRect(TestExternalTexture(), {19.0F, 0.0F, 2.0F, 2.0F}, {}),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(
      context.DrawImage(TestExternalTexture(), {0.0F, 0.0F, 10.0F, 10.0F}, ImageSampling::Linear, 1.1F),
      std::invalid_argument
  );
  REQUIRE_THROWS_AS(context.DrawImage(std::shared_ptr<ExternalTexture>{}, {}), std::invalid_argument);
}

TEST_CASE("PaintContextRejectsMandatoryLineBreaksInTextRuns") {
  Drawing drawing;
  const Rect bounds{0.0F, 0.0F, 100.0F, 80.0F};
  const Point baseline{0.0F, 24.0F};
  const TextStyle style{};
  PaintContext context{drawing, bounds};
  for (const auto* text : {"a\rb", "a\nb", "a\r\nb", "a\vb", "a\fb", "a\u0085b", "a\u2028b", "a\u2029b"}) {
    const TextRun run{bounds, baseline, text, style, {}};
    CHECK_THROWS_AS(context.DrawTextRun(bounds, baseline, text, style), std::invalid_argument);
    CHECK_THROWS_AS(context.DrawTextRuns({run}), std::invalid_argument);
  }
  CHECK(drawing.Commands().empty());

  const std::string text = "\u00A9 \u2026 \U0001F642 \u4E2D";
  context.DrawTextRun(bounds, baseline, text, style);
  context.Finish();
  REQUIRE(drawing.Commands().size() == 1);
  CHECK(std::get<DrawTextRunsCommand>(drawing.Commands().front()).runs.front().text == text);
}

TEST_CASE("PaintContextOmitsTextRunsWithoutVisibleBounds") {
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  const TextStyle style{Font::Monospace(14.0F), Color::White()};
  context.DrawTextRun({}, {10.0F, 24.0F}, "hidden", style);
  context.DrawTextRuns({
      TextRun{{10.0F, 12.0F, 20.0F, 16.0F}, {10.0F, 24.0F}, "visible", style, {}},
      TextRun{{30.0F, 12.0F, 0.0F, 16.0F}, {30.0F, 24.0F}, "hidden", style, {}},
  });
  context.Finish();

  REQUIRE(drawing.Commands().size() == 1);
  const auto& command = std::get<DrawTextRunsCommand>(drawing.Commands().front());
  REQUIRE(command.runs.size() == 1);
  REQUIRE(command.runs.front().text == "visible");
  REQUIRE(drawing.Bounds() == Rect{10.0F, 12.0F, 20.0F, 16.0F});
}

TEST_CASE("PaintContextTracksTransformedAndClippedBounds") {
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  context.PushTransform(Transform2D{1.0F, 0.0F, 0.0F, 1.0F, 40.0F, 20.0F});
  context.PushClip({0.0F, 0.0F, 20.0F, 20.0F});
  context.DrawRect({10.0F, 10.0F, 30.0F, 30.0F}, Color::White());
  context.PopClip();
  context.PopTransform();
  context.Finish();

  REQUIRE(drawing.Bounds() == Rect{50.0F, 30.0F, 10.0F, 10.0F});
}

TEST_CASE("PaintContextIncludesSquareArcCapsInBounds") {
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  context.DrawArc({50.0F, 40.0F}, 10.0F, 0.0F, std::numbers::pi_v<float> * 0.5F, Color::White(),
                  StrokeStyle{.width = 4.0F, .cap = StrokeCap::Square});
  context.Finish();

  REQUIRE(drawing.Bounds().x < 38.0F);
  REQUIRE(drawing.Bounds().y < 28.0F);
  REQUIRE(drawing.Bounds().x + drawing.Bounds().width > 62.0F);
  REQUIRE(drawing.Bounds().y + drawing.Bounds().height > 52.0F);
}

TEST_CASE("PaintContextRecordsShadowOverflowBounds") {
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  context.DrawShadow({10.0F, 20.0F, 30.0F, 15.0F}, Color::Rgb(0, 0, 0, 0.25F), {4.0F, 6.0F}, 8.0F, 2.0F, 5.0F);
  context.Finish();

  REQUIRE(drawing.Commands().size() == 1);
  const auto* shadow = std::get_if<DrawShadowCommand>(&drawing.Commands().front());
  REQUIRE(shadow != nullptr);
  REQUIRE(shadow->offset == Point{4.0F, 6.0F});
  REQUIRE(drawing.Bounds() == Rect{4.0F, 16.0F, 50.0F, 35.0F});
}

TEST_CASE("PaintContextAllowsNegativeShadowSpread") {
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  context.DrawShadow({10.0F, 20.0F, 30.0F, 15.0F}, Color::Black(), {4.0F, 6.0F}, 8.0F, -2.0F, 5.0F);
  context.Finish();

  REQUIRE(drawing.Bounds() == Rect{8.0F, 20.0F, 42.0F, 27.0F});
}

TEST_CASE("ShadowResolutionClampsCornerRadiusAndRejectsCollapsedCasters") {
  const detail::ResolvedShadow expanded = detail::ResolveShadow(
      DrawShadowCommand{
          .rect = {10.0F, 20.0F, 20.0F, 10.0F},
          .color = Color::Black(),
          .blur_radius = 6.0F,
          .spread = 3.0F,
          .corner_radii = 4.0F,
      }
  );
  REQUIRE(expanded.caster == Rect{7.0F, 17.0F, 26.0F, 16.0F});
  REQUIRE(expanded.corner_radii == 7.0F);
  REQUIRE(expanded.standard_deviation == 2.0F);

  const detail::ResolvedShadow collapsed = detail::ResolveShadow(
      DrawShadowCommand{
          .rect = {0.0F, 0.0F, 10.0F, 10.0F},
          .color = Color::Black(),
          .spread = -5.0F,
          .corner_radii = 8.0F,
      }
  );
  REQUIRE(collapsed.IsEmpty());
  REQUIRE(collapsed.bounds.IsEmpty());
}

TEST_CASE("PaintContextRejectsInvalidDrawingParameters") {
  const float nan = std::numeric_limits<float>::quiet_NaN();

  Drawing drawing;
  REQUIRE_THROWS_AS(PaintContext(drawing, Rect{0.0F, 0.0F, -1.0F, 20.0F}), std::invalid_argument);

  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  REQUIRE_THROWS_AS(context.DrawRect({0.0F, 0.0F, nan, 10.0F}, Color::White()), std::invalid_argument);
  REQUIRE_THROWS_AS(Font::System(0.0F), std::invalid_argument);
  REQUIRE_THROWS_AS(context.DrawCircle({}, -1.0F, Color::White()), std::invalid_argument);
  REQUIRE_THROWS_AS(context.DrawLine({nan, 0.0F}, {}, Color::White(), StrokeStyle{}), std::invalid_argument);
  REQUIRE_THROWS_AS(
      context.DrawArc({}, 10.0F, 0.0F, nan, Color::White(), StrokeStyle{.width = 1.0F}), std::invalid_argument);
  REQUIRE_THROWS_AS(context.DrawBorder({}, Color::White(), StrokeStyle{.width = -1.0F}), std::invalid_argument);
  REQUIRE_THROWS_AS(context.DrawShadow({}, Color::Black(), {}, -1.0F), std::invalid_argument);
  REQUIRE_THROWS_AS(context.DrawShadow({}, Color::Black(), {}, nan), std::invalid_argument);
  REQUIRE_THROWS_AS(context.DrawShadow({}, Color::Black(), {nan, 0.0F}, 1.0F), std::invalid_argument);
  REQUIRE_THROWS_AS(context.DrawShadow({}, Color::Black(), {}, 1.0F, nan), std::invalid_argument);
  REQUIRE_THROWS_AS(context.PushClip({}, -1.0F), std::invalid_argument);
  REQUIRE_THROWS_AS(context.PushTransform(Transform2D{1.0F, 0.0F, 0.0F, 1.0F, nan, 0.0F}), std::invalid_argument);
  context.Finish();
}

TEST_CASE("PaintContextRecordsPathCommandsAndBounds") {
  Path path;
  path.MoveTo({10.0F, 20.0F}).LineTo({40.0F, 20.0F}).LineTo({25.0F, 50.0F}).Close();

  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  context.FillPath(path, Color::White(), PathFillRule::EvenOdd);
  context.StrokePath(path, Color::Black(),
                     StrokeStyle{.width = 2.0F, .cap = StrokeCap::Round, .join = StrokeJoin::Round});
  context.DrawPathShadow(path, Color::Rgb(0, 0, 0, 0.25F), {4.0F, 6.0F}, 8.0F);
  context.PushPathClip(path);
  context.DrawRect({0.0F, 0.0F, 100.0F, 80.0F}, Color::White());
  context.PopClip();
  context.Finish();

  REQUIRE(drawing.Commands().size() == 6);
  REQUIRE(std::holds_alternative<FillPathCommand>(drawing.Commands()[0]));
  REQUIRE(std::holds_alternative<StrokePathCommand>(drawing.Commands()[1]));
  REQUIRE(std::holds_alternative<DrawPathShadowCommand>(drawing.Commands()[2]));
  REQUIRE(std::holds_alternative<PushPathClipCommand>(drawing.Commands()[3]));
  REQUIRE(std::holds_alternative<PopClipCommand>(drawing.Commands()[5]));
  REQUIRE(drawing.Bounds() == Rect{6.0F, 18.0F, 46.0F, 46.0F});
}

TEST_CASE("PaintContextRecordsAtomicBrushPathFills") {
  const Path path = Path{}.MoveTo({10.0F, 20.0F}).LineTo({50.0F, 20.0F}).LineTo({30.0F, 60.0F}).Close();
  const LinearGradient linear{
      .start = {0.0F, 0.0F},
      .end = {1.0F, 1.0F},
      .stops = {{0.0F, Color::Black()}, {1.0F, Color::White()}},
      .transform = {1.0F, 0.25F, -0.1F, 1.0F, 0.2F, 0.0F},
  };
  const RadialGradient radial{
      .center = {0.25F, 0.75F},
      .radius = {0.5F, 0.25F},
      .stops = {{0.0F, Color::White()}, {1.0F, Color::Black()}},
      .transform = {0.75F, 0.0F, 0.2F, 1.0F, 0.0F, 0.1F},
  };

  Drawing drawing;
  PaintContext context(drawing, {0.0F, 0.0F, 100.0F, 80.0F});
  context.FillPath(path, linear, PathFillRule::EvenOdd);
  context.FillPath(path, radial, {0.0F, 0.0F, 100.0F, 80.0F});
  context.Finish();

  REQUIRE(drawing.Commands().size() == 2);
  const auto& linear_fill = std::get<FillPathCommand>(drawing.Commands()[0]);
  REQUIRE(linear_fill.brush_bounds == path.Bounds());
  REQUIRE(std::get<LinearGradient>(linear_fill.brush.Get()) == linear);
  REQUIRE(linear_fill.fill_rule == PathFillRule::EvenOdd);
  const auto& radial_fill = std::get<FillPathCommand>(drawing.Commands()[1]);
  REQUIRE(radial_fill.brush_bounds == Rect{0.0F, 0.0F, 100.0F, 80.0F});
  REQUIRE(std::get<RadialGradient>(radial_fill.brush.Get()) == radial);
  REQUIRE(drawing.Bounds() == path.Bounds());
}

TEST_CASE("PaintContextValidatesGradientPathFillsBeforeRecording") {
  const Path path = Path{}.MoveTo({0.0F, 0.0F}).LineTo({20.0F, 0.0F}).LineTo({10.0F, 10.0F}).Close();
  Drawing drawing;
  PaintContext context(drawing, {0.0F, 0.0F, 20.0F, 10.0F});

  REQUIRE_THROWS_AS(context.FillPath(path, LinearGradient{}), std::invalid_argument);
  REQUIRE_THROWS_AS(
      context.FillPath(path,
                       RadialGradient{.radius = {},
                                      .stops = {{0.0F, Color::Black()}, {1.0F, Color::White()}}}),
      std::invalid_argument
  );
  REQUIRE(drawing.Commands().empty());

  context.FillPath(path,
                   LinearGradient{.stops = {{0.0F, Color::Black()}, {1.0F, Color::White()}}},
                   {0.0F, 0.0F, 0.0F, 10.0F});
  context.Finish();
  REQUIRE(drawing.Commands().empty());
  REQUIRE(drawing.Bounds().IsEmpty());
}

TEST_CASE("PaintContextRecordsAtomicBrushPathStrokes") {
  const Path path = Path{}.MoveTo({10.0F, 20.0F}).LineTo({50.0F, 20.0F}).LineTo({30.0F, 60.0F}).Close();
  const LinearGradient linear{
      .start = {0.0F, 0.0F},
      .end = {1.0F, 1.0F},
      .stops = {{0.0F, Color::Black()}, {1.0F, Color::White()}},
      .transform = {1.0F, 0.25F, -0.1F, 1.0F, 0.2F, 0.0F},
  };
  const RadialGradient radial{
      .center = {0.25F, 0.75F},
      .radius = {0.5F, 0.25F},
      .stops = {{0.0F, Color::White()}, {1.0F, Color::Black()}},
      .transform = {0.75F, 0.0F, 0.2F, 1.0F, 0.0F, 0.1F},
  };
  const StrokeStyle style{
      .width = 4.0F,
      .cap = StrokeCap::Round,
      .join = StrokeJoin::Bevel,
      .dash_pattern = {6.0F, 2.0F},
  };

  Drawing drawing;
  PaintContext context(drawing, {0.0F, 0.0F, 100.0F, 80.0F});
  context.StrokePath(path, linear, style);
  context.StrokePath(path, radial, {0.0F, 0.0F, 100.0F, 80.0F}, style);
  context.Finish();

  REQUIRE(drawing.Commands().size() == 2);
  const auto& linear_stroke = std::get<StrokePathCommand>(drawing.Commands()[0]);
  REQUIRE(linear_stroke.brush_bounds == path.Bounds());
  REQUIRE(std::get<LinearGradient>(linear_stroke.brush.Get()) == linear);
  REQUIRE(linear_stroke.style == style);
  const auto& radial_stroke = std::get<StrokePathCommand>(drawing.Commands()[1]);
  REQUIRE(radial_stroke.brush_bounds == Rect{0.0F, 0.0F, 100.0F, 80.0F});
  REQUIRE(std::get<RadialGradient>(radial_stroke.brush.Get()) == radial);
  REQUIRE(radial_stroke.style == style);
  REQUIRE(drawing.Bounds() == Rect{8.0F, 18.0F, 44.0F, 44.0F});
}

TEST_CASE("PaintContextValidatesGradientPathStrokesBeforeRecording") {
  const Path path = Path{}.MoveTo({0.0F, 0.0F}).LineTo({20.0F, 0.0F}).LineTo({10.0F, 10.0F}).Close();
  const LinearGradient gradient{.stops = {{0.0F, Color::Black()}, {1.0F, Color::White()}}};
  Drawing drawing;
  PaintContext context(drawing, {0.0F, 0.0F, 20.0F, 10.0F});

  REQUIRE_THROWS_AS(context.StrokePath(Path{}, LinearGradient{}, StrokeStyle{.width = 1.0F}), std::invalid_argument);
  REQUIRE_THROWS_AS(context.StrokePath(path, gradient, StrokeStyle{.width = -1.0F}), std::invalid_argument);
  REQUIRE_THROWS_AS(
      context.StrokePath(path, gradient, {0.0F, 0.0F, -1.0F, 10.0F}, StrokeStyle{.width = 1.0F}),
      std::invalid_argument
  );
  REQUIRE(drawing.Commands().empty());

  context.StrokePath(path, gradient, {0.0F, 0.0F, 0.0F, 10.0F}, StrokeStyle{.width = 1.0F});
  context.StrokePath(path, gradient, StrokeStyle{.width = 0.0F});
  context.StrokePath(Path{}, gradient, StrokeStyle{.width = 1.0F});
  context.Finish();

  REQUIRE(drawing.Commands().empty());
  REQUIRE(drawing.Bounds().IsEmpty());
}

TEST_CASE("PaintContextNormalizesStrokeStylesAcrossCommands") {
  Path path;
  path.MoveTo({10.0F, 60.0F}).LineTo({70.0F, 60.0F});
  const StrokeStyle style{
      .width = 3.0F,
      .cap = StrokeCap::Round,
      .join = StrokeJoin::Bevel,
      .miter_limit = 2.0F,
      .dash_pattern = {4.0F, 2.0F, 1.0F},
      .dash_offset = -1.0F,
  };

  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};
  context.DrawLine({10.0F, 10.0F}, {90.0F, 10.0F}, Color::White(), style);
  context.DrawArc({30.0F, 30.0F}, 10.0F, 0.0F, std::numbers::pi_v<float>, Color::White(), style);
  context.DrawBorder({50.0F, 20.0F, 30.0F, 20.0F}, Color::White(), style);
  context.StrokePath(path, Color::White(), style);
  context.Finish();

  const StrokeStyle expected{
      .width = 3.0F,
      .cap = StrokeCap::Round,
      .join = StrokeJoin::Bevel,
      .miter_limit = 2.0F,
      .dash_pattern = {4.0F, 2.0F, 1.0F, 4.0F, 2.0F, 1.0F},
      .dash_offset = 13.0F,
  };
  REQUIRE(std::get<DrawLineCommand>(drawing.Commands()[0]).style == expected);
  REQUIRE(std::get<DrawArcCommand>(drawing.Commands()[1]).style == expected);
  REQUIRE(std::get<DrawBorderCommand>(drawing.Commands()[2]).style == expected);
  REQUIRE(std::get<StrokePathCommand>(drawing.Commands()[3]).style == expected);
}

TEST_CASE("PaintContextValidatesAndCanonicalizesStrokeStyles") {
  const float infinity = std::numeric_limits<float>::infinity();
  Drawing drawing;
  PaintContext context{drawing, Rect{0.0F, 0.0F, 100.0F, 80.0F}};

  REQUIRE_THROWS_AS(
      context.DrawLine({}, {}, Color::White(), StrokeStyle{.dash_pattern = {-1.0F, 1.0F}}), std::invalid_argument);
  REQUIRE_THROWS_AS(
      context.DrawLine({}, {}, Color::White(), StrokeStyle{.dash_pattern = {infinity, 1.0F}}),
      std::invalid_argument);
  REQUIRE_THROWS_AS(context.DrawLine({}, {}, Color::White(), StrokeStyle{.dash_offset = infinity}),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(context.DrawLine({}, {}, Color::White(), StrokeStyle{.miter_limit = 0.5F}),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(context.DrawLine({}, {}, Color::White(), StrokeStyle{.cap = static_cast<StrokeCap>(99)}),
                    std::invalid_argument);
  REQUIRE_THROWS_AS(context.DrawLine({}, {}, Color::White(), StrokeStyle{.join = static_cast<StrokeJoin>(99)}),
                    std::invalid_argument);

  context.DrawLine({10.0F, 10.0F}, {20.0F, 10.0F}, Color::White(),
                   StrokeStyle{.miter_limit = 1.0F, .dash_pattern = {0.0F, 0.0F}, .dash_offset = 12.0F});
  context.Finish();
  const StrokeStyle& style = std::get<DrawLineCommand>(drawing.Commands().back()).style;
  REQUIRE(style.miter_limit == 1.0F);
  REQUIRE(style.dash_pattern.empty());
  REQUIRE(style.dash_offset == 0.0F);
}

} // namespace huxerui::test
