#include <catch2/catch_amalgamated.hpp>
#include <algorithm>
#include <emscripten/val.h>
#include <emscripten.h>
#include <huxerui/paint.h>
#include "web_renderer.h"
#include "text/text_internal.h"
#include "font_test_support.h"

using namespace huxerui;

namespace {

emscripten::val TextTestCanvas() {
  const auto factory = emscripten::val::global("Function").new_(std::string(R"js(
    const context = {
      calls: [],
      draws: [],
      globalAlpha: 1,
      save() {}, restore() {}, setTransform() {}, beginPath() {}, clearRect() {}, rect() {}, clip() {},
      transform() {},
      fillText(text, x, y) { this.draws.push({text, x, y}); },
      measureText(text) {
        this.calls.push(text);
        const advance = this.font && this.font.includes("huxerui_font_") ? 20 : 10;
        return {width: Array.from(text).length * advance, fontBoundingBoxAscent: 8, fontBoundingBoxDescent: 2};
      }
    };
    return {context, getContext() {return context;}};
  )js"));
  return factory();
}

TEST_CASE("WebParagraphPreservesHardBreakOffsets") {
  const auto canvas = TextTestCanvas();
  detail::WebRenderer renderer(0, canvas);
  const TextStyle style{Font::Monospace(10.0F), Color::Black()};
  for (const std::string separator : {"\n", "\r\n", "\r"}) {
    const AttributedText text("ab" + separator + "cd");
    const auto metrics = renderer.MeasureText(text, style, 200.0F, {.wrap = TextWrap::NoWrap});
    REQUIRE(metrics.line_count == 2);
    const auto layout = renderer.CreatePlatformTextLayout(text, style, 200.0F, {.wrap = TextWrap::NoWrap});
    const TextOffset second_start = 2 + static_cast<TextOffset>(separator.size());
    const Rect second = layout->CaretRect(second_start, TextAffinity::Downstream);
    REQUIRE(second.y > 0.0F);
    REQUIRE(layout->HitTest({second.x, second.y + second.height * 0.5F}).offset == second_start);
    REQUIRE(layout->NextCaretOffset(2) == second_start);
    REQUIRE(layout->RangeRects({second_start, text.Length()}).size() == 1);
  }
}

TEST_CASE("WebParagraphMeasurementDoesNotBuildEveryCaret") {
  const auto canvas = TextTestCanvas();
  detail::WebRenderer renderer(0, canvas);
  const AttributedText text(std::string(1024, 'a'));
  const auto metrics = renderer.MeasureText(text, {Font::Monospace(10.0F), Color::Black()},
      20000.0F, {.wrap = TextWrap::NoWrap});
  REQUIRE(metrics.line_count == 1);
  REQUIRE(canvas["context"]["calls"]["length"].as<unsigned>() < 8);
}

TEST_CASE("WebParagraphDrawingReusesMeasuredLinesAndFillsMissingFragmentPositions") {
  const auto canvas = TextTestCanvas();
  detail::WebRenderer renderer(0, canvas);
  const auto text = AttributedText::FromRanges("abcd", {{{1, 3}, {.foreground = Color::White()}}});
  const TextStyle style{Font::Monospace(10.0F), Color::Black()};
  const TextLayoutOptions options{.align = TextAlign::Center, .wrap = TextWrap::NoWrap};
  const Rect bounds{0.0F, 0.0F, 80.0F, 24.0F};
  const auto metrics = renderer.MeasureText(text, style, bounds.width, options);

  RenderNode root;
  PaintContext paint(root.content, bounds);
  paint.DrawText(bounds, text, style, options);
  paint.Finish();
  const RenderFrame frame{.scene = {.root = &root}, .damage = {.rects = {bounds}}, .revision = 1};
  renderer.DrawSlice(canvas, frame, 0, 1, false, false);
  renderer.DrawSlice(canvas, frame, 0, 1, false, false);

  const auto context = canvas["context"];
  const auto draws = context["draws"];
  REQUIRE(draws["length"].as<unsigned>() == 6);
  REQUIRE(draws[0]["x"].as<float>() == 20.0F);
  REQUIRE(draws[1]["x"].as<float>() == 30.0F);
  REQUIRE(draws[2]["x"].as<float>() == 50.0F);
  REQUIRE(draws[1]["y"].as<float>() == metrics.first_baseline);
  const auto calls = emscripten::vecFromJSArray<std::string>(context["calls"]);
  REQUIRE(std::ranges::count(calls, "abcd") == 1);
  REQUIRE(std::ranges::count(calls, "a") == 1);
  REQUIRE(std::ranges::count(calls, "abc") == 1);
  REQUIRE(renderer.MeasureText(text, style, bounds.width, options) == metrics);
}

TEST_CASE("WebParagraphMeasurementConstrainsWidthWithoutChangingNaturalGeometry") {
  const auto canvas = TextTestCanvas();
  detail::WebRenderer renderer(0, canvas);
  const AttributedText text("abcdefghij");
  const TextStyle style{Font::Monospace(10.0F), Color::Black()};
  for (const auto wrap : {TextWrap::NoWrap, TextWrap::Word}) {
    for (const float width : {35.0F, 35.5F, 5.5F, 200.0F}) {
      CAPTURE(wrap, width);
      const TextLayoutOptions options{.wrap = wrap};
      const auto metrics = renderer.MeasureText(text, style, width, options);
      const auto layout = renderer.CreatePlatformTextLayout(text, style, width, options);
      REQUIRE(metrics.size.width <= width);
      REQUIRE(metrics.size.height == layout->Measure().height);
      if (wrap == TextWrap::NoWrap) {
        REQUIRE(metrics.size.width == std::min(100.0F, width));
        REQUIRE(metrics.line_count == 1);
        REQUIRE(layout->Measure().width == 100.0F);
        REQUIRE(layout->CaretRect(text.Length(), TextAffinity::Upstream).x == 100.0F);
        const auto fragments = layout->RangeRects({0, text.Length()});
        REQUIRE(fragments.size() == 1);
        REQUIRE(fragments.front().width == 100.0F);
      } else {
        REQUIRE((metrics.line_count > 1) == (width < 100.0F));
      }
    }
    for (const float width : {0.0F, -1.0F}) {
      const auto metrics = renderer.MeasureText(text, style, width, {.wrap = wrap});
      REQUIRE(metrics.size == Size{});
      REQUIRE(metrics.line_count == 0);
    }
  }
}

TEST_CASE("WebParagraphWrapSkipsAnOverwideBreakOpportunity") {
  const auto canvas = TextTestCanvas();
  detail::WebRenderer renderer(0, canvas);
  const auto layout = renderer.CreatePlatformTextLayout(
      AttributedText("ab cdef-gh"), {Font::Monospace(10.0F), Color::Black()}, 75.0F, {});
  const auto lines = layout->LineMetrics();
  REQUIRE(lines.size() == 2);
  CHECK(lines[0].range == TextRange{0, 3});
  CHECK(lines[0].bounds.width == 30.0F);
  CHECK(lines[1].range == TextRange{3, 10});
  CHECK(lines[1].bounds.width == 70.0F);
}

TEST_CASE("WebParagraphReusesWrapMeasurementsForCaretGeometry") {
  const auto canvas = TextTestCanvas();
  detail::WebRenderer renderer(0, canvas);
  const auto layout = renderer.CreatePlatformTextLayout(
      AttributedText("abcdef"), {Font::Monospace(10.0F), Color::Black()}, 35.0F, {});
  REQUIRE(layout->Measure().height > 12.0F);
  const auto calls = emscripten::vecFromJSArray<std::string>(canvas["context"]["calls"]);
  for (const std::string prefix : {"a", "ab", "abc", "d", "de", "def"}) {
    REQUIRE(std::count(calls.begin(), calls.end(), prefix) == 1);
  }
  for (TextOffset offset = 0; offset <= 6; ++offset) {
    const Rect caret = layout->CaretRect(offset, TextAffinity::Downstream);
    REQUIRE(layout->HitTest({caret.x, caret.y + caret.height * 0.5F}).offset == offset);
  }
}

TEST_CASE("WebCustomFontReadinessRebuildsCachedParagraphAndCaretGeometry") {
  EM_ASM({
    Module.fontTestSaved = ({document: globalThis.document, fontFace: globalThis.FontFace});
    globalThis.document = {fonts: new Set()};
    globalThis.FontFace = class {
      load() { return {then(callback) { Module.fontTestComplete = callback; return {catch() {}}; }}; }
    };
  });
  struct Cleanup {
    ~Cleanup() {
      detail::ResetWebFonts();
      EM_ASM({
        globalThis.document = Module.fontTestSaved.document;
        globalThis.FontFace = Module.fontTestSaved.fontFace;
        delete Module.fontTestSaved;
        delete Module.fontTestComplete;
      });
    }
  } cleanup;
  const auto canvas = TextTestCanvas();
  detail::WebRenderer renderer(0, canvas);
  const TextStyle style{Font::FromBytes(huxerui::test::TestFontBytes(), 20.0F), Color::Black()};
  const AttributedText text("AA");
  const auto before = renderer.CreatePlatformTextLayout(text, style, 200.0F, {.wrap = TextWrap::NoWrap});
  REQUIRE(before->CaretRect(2, TextAffinity::Upstream).x == 20.0F);
  EM_ASM({ Module.fontTestComplete(); });
  renderer.InvalidateTextMetrics();
  const auto after = renderer.CreatePlatformTextLayout(text, style, 200.0F, {.wrap = TextWrap::NoWrap});
  REQUIRE(renderer.MeasureText(text, style, 200.0F).size.width == 40.0F);
  REQUIRE(after->CaretRect(2, TextAffinity::Upstream).x == 40.0F);
  REQUIRE(after->HitTest({30.0F, 5.0F}).offset == 2);
  REQUIRE(before->CaretRect(2, TextAffinity::Upstream).x == 20.0F);
}

TEST_CASE("WebViewportMetricsAlignsFractionalDprAndDevicePixelBoxes") {
  // 1001 * 1.25 = 1251.25: rounded fallback picks 1251 (avoiding 1252 ceil overscale) and maps [0, 1001] -> [0, 1251].
  const detail::WebViewportMetrics fallback = detail::ResolveWebViewportMetrics({1001.0F, 600.0F}, 1.25F);
  REQUIRE(fallback.viewport == Size{1001.0F, 600.0F});
  REQUIRE(fallback.display_scale == 1.25F);
  REQUIRE(fallback.pixel_width == 1251U);
  REQUIRE(fallback.pixel_height == 750U);
  REQUIRE(fallback.scale_x == Catch::Approx(1251.0 / 1001.0).epsilon(1e-12));
  REQUIRE(fallback.scale_y == Catch::Approx(1.25).epsilon(1e-12));
  REQUIRE(static_cast<double>(fallback.viewport.width) * fallback.scale_x == Catch::Approx(1251.0).epsilon(1e-9));

  // Subpixel DOM offset can snap a 1001px CSS box across 1252 device pixels via ResizeObserver.
  const detail::WebViewportMetrics snapped = detail::ResolveWebViewportMetrics({1001.0F, 600.0F}, 1.25F, 1252U, 750U);
  REQUIRE(snapped != fallback);
  REQUIRE(snapped.pixel_width == 1252U);
  REQUIRE(snapped.pixel_height == 750U);
  REQUIRE(static_cast<double>(snapped.viewport.width) * snapped.scale_x == Catch::Approx(1252.0).epsilon(1e-9));

  // Fractional CSS iframe box at 150% DPR maps both axes to exact integer backing dimensions.
  const detail::WebViewportMetrics iframe_box = detail::ResolveWebViewportMetrics({800.4F, 600.2F}, 1.5F);
  REQUIRE(iframe_box.pixel_width == 1201U);
  REQUIRE(iframe_box.pixel_height == 900U);
  REQUIRE(static_cast<double>(iframe_box.viewport.width) * iframe_box.scale_x == Catch::Approx(1201.0).epsilon(1e-6));
  REQUIRE(static_cast<double>(iframe_box.viewport.height) * iframe_box.scale_y == Catch::Approx(900.0).epsilon(1e-6));

  const detail::WebViewportMetrics tiny = detail::ResolveWebViewportMetrics({0.2F, 0.2F}, 0.5F);
  REQUIRE(tiny.display_scale == 1.0F);
  REQUIRE(tiny.pixel_width == 1U);
  REQUIRE(tiny.pixel_height == 1U);

  const detail::WebViewportMetrics collapsed = detail::ResolveWebViewportMetrics({800.0F, 0.0F}, 1.5F, 1200U, 0U);
  REQUIRE(collapsed.pixel_width == 0U);
  REQUIRE(collapsed.pixel_height == 0U);
  REQUIRE(collapsed.scale_x == Catch::Approx(1.5));
  REQUIRE(collapsed.scale_y == Catch::Approx(1.5));
}

TEST_CASE("WebRendererUsesOpaqueBaseContextAndDefersPhysicalBackingResizeToDraw") {
  const auto make_canvas = emscripten::val::global("Function").new_(std::string(R"js(
    const context = {
      transforms: [],
      fills: [],
      clears: [],
      globalAlpha: 1,
      save() {}, restore() {}, beginPath() {}, rect() {}, clip() {}, transform() {},
      setTransform(a, b, c, d, e, f) { this.transforms.push([a, b, c, d, e, f]); },
      fillRect(x, y, w, h) { this.fills.push([x, y, w, h]); },
      clearRect(x, y, w, h) { this.clears.push([x, y, w, h]); },
      fillText() {},
      measureText(text) {
        return {width: Array.from(text).length * 10, fontBoundingBoxAscent: 8, fontBoundingBoxDescent: 2};
      }
    };
    return {
      width: 300,
      height: 150,
      context,
      contextRequests: [],
      getContext(type, options) {
        this.contextRequests.push({type, alpha: options ? options.alpha : null});
        return context;
      }
    };
  )js"));

  const auto base_canvas = make_canvas();
  const auto offscreen_canvas = make_canvas();
  const auto slice_canvas = make_canvas();

  detail::WebRenderer offscreen(0, offscreen_canvas);
  REQUIRE(offscreen_canvas["contextRequests"]["length"].as<unsigned>() == 1);
  REQUIRE(offscreen_canvas["contextRequests"][0]["alpha"].isNull());

  detail::WebRenderer live(1, base_canvas);
  REQUIRE(base_canvas["contextRequests"]["length"].as<unsigned>() == 1);
  REQUIRE(base_canvas["contextRequests"][0]["alpha"].as<bool>() == false);

  // SetViewport must not resize (and clear) an opaque canvas before the next animation frame draws.
  live.SetViewport({1001.0F, 600.0F}, 1.25F, 1252U, 750U);
  REQUIRE(base_canvas["width"].as<unsigned>() == 300U);
  REQUIRE(base_canvas["height"].as<unsigned>() == 150U);

  RenderNode root;
  PaintContext paint(root.content, {0.0F, 0.0F, 100.0F, 24.0F});
  paint.DrawRect({0.0F, 0.0F, 100.0F, 24.0F}, Color::Black());
  paint.Finish();
  const RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true, .rects = {}}, .revision = 1};

  live.Draw(frame);
  REQUIRE(base_canvas["width"].as<unsigned>() == 1252U);
  REQUIRE(base_canvas["height"].as<unsigned>() == 750U);
  REQUIRE(base_canvas["contextRequests"]["length"].as<unsigned>() == 1);
  REQUIRE(base_canvas["context"]["clears"]["length"].as<unsigned>() == 0);
  REQUIRE(base_canvas["context"]["fills"]["length"].as<unsigned>() == 2);
  REQUIRE(base_canvas["context"]["fills"][0][2].as<double>() == 1252.0);
  REQUIRE(base_canvas["context"]["fills"][0][3].as<double>() == 750.0);
  const auto transforms = base_canvas["context"]["transforms"];
  REQUIRE(transforms["length"].as<unsigned>() == 2);
  REQUIRE(transforms[1][0].as<double>() == Catch::Approx(1252.0 / 1001.0).epsilon(1e-12));
  REQUIRE(transforms[1][3].as<double>() == Catch::Approx(1.25).epsilon(1e-12));

  // Overlay PlatformView slices keep transparent alpha: true and synchronize their physical backing size on draw.
  live.DrawSlice(slice_canvas, frame, 0, 1, false, false);
  REQUIRE(slice_canvas["contextRequests"]["length"].as<unsigned>() == 1);
  REQUIRE(slice_canvas["contextRequests"][0]["alpha"].isNull());
  REQUIRE(slice_canvas["width"].as<unsigned>() == 1252U);
  REQUIRE(slice_canvas["height"].as<unsigned>() == 750U);
  REQUIRE(slice_canvas["context"]["clears"]["length"].as<unsigned>() == 1);
  REQUIRE(slice_canvas["context"]["clears"][0][2].as<double>() == 1252.0);
  REQUIRE(slice_canvas["context"]["clears"][0][3].as<double>() == 750.0);
  REQUIRE(slice_canvas["context"]["fills"]["length"].as<unsigned>() == 1);
}

} // namespace
