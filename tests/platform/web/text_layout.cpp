#include <catch2/catch_amalgamated.hpp>
#include <algorithm>
#include <emscripten/val.h>
#include <emscripten.h>
#include <huxerui/paint.h>
#include <huxerui/web/external_texture.h>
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

TEST_CASE("WebParagraphWordWrapMeasurementMatchesCaretLayoutAcrossBreakKinds") {
  const auto fit_canvas = TextTestCanvas();
  detail::WebRenderer fit_renderer(0, fit_canvas);
  const TextStyle style{Font::Monospace(10.0F), Color::Black()};
  const AttributedText single_line("The quick brown fox jumps over the lazy dog");
  const auto fit_metrics = fit_renderer.MeasureText(single_line, style, 600.0F, {.wrap = TextWrap::Word});
  REQUIRE(fit_metrics.line_count == 1);
  REQUIRE(fit_metrics.size.width == 430.0F);
  REQUIRE(fit_canvas["context"]["calls"]["length"].as<unsigned>() <= 2);

  const AttributedText complex_paragraphs[]{
      AttributedText(""),
      AttributedText("\n"),
      AttributedText(" abc"),
      AttributedText("-abc"),
      AttributedText("alpha beta-gamma\tdelta\r\nsuperlongunbrokenidentifier123456 end\n"),
      AttributedText("ab cd\xEF\xBF\xBC" "ef").WithInlineObjects({
          {.offset = 5, .width = 30.0F, .ascent = 12.0F, .descent = 4.0F},
      }),
      AttributedText("\xEF\xBF\xBC" "abcdef").WithInlineObjects({
          {.offset = 0, .width = 25.0F, .ascent = 10.0F, .descent = 2.0F},
      }),
  };
  for (const AttributedText& paragraph : complex_paragraphs) {
    for (const float width : {5.0F, 15.0F, 25.0F, 55.0F, 75.0F, 85.0F, 120.0F, 400.0F}) {
      const auto canvas = TextTestCanvas();
      detail::WebRenderer renderer(0, canvas);
      CAPTURE(paragraph.PlainText(), width);
      const TextLayoutOptions options{.wrap = TextWrap::Word};
      const auto measured = renderer.MeasureText(paragraph, style, width, options);
      const auto layout = renderer.CreatePlatformTextLayout(paragraph, style, width, options);
      REQUIRE(measured.line_count == layout->LineMetrics().size());
      REQUIRE(measured.size.height == layout->Measure().height);
      REQUIRE(measured.size.width == std::min(layout->Measure().width, width));
    }
  }
}

TEST_CASE("WebRendererCachesFontMetricsUntilInvalidated") {
  const auto canvas = TextTestCanvas();
  detail::WebRenderer renderer(0, canvas);
  const Font font = Font::Monospace(12.0F);
  const TextStyle style{font, Color::Black(), TextDecoration::Underline};

  const FontMetrics first = renderer.Metrics(font);
  const FontMetrics second = renderer.Metrics(font);
  REQUIRE(first == second);
  REQUIRE(renderer.MeasureRun("hello", style).advance == 50.0F);
  REQUIRE(renderer.MeasureText(AttributedText("hello world"), style, 200.0F).line_count == 1);

  const auto calls_before = emscripten::vecFromJSArray<std::string>(canvas["context"]["calls"]);
  REQUIRE(std::ranges::count(calls_before, "Mg") == 1);

  renderer.InvalidateTextMetrics();
  REQUIRE(renderer.Metrics(font) == first);
  const auto calls_after = emscripten::vecFromJSArray<std::string>(canvas["context"]["calls"]);
  REQUIRE(std::ranges::count(calls_after, "Mg") == 2);
}

TEST_CASE("WebRendererCommandBufferDeduplicatesStylesAndRestoresNestedState") {
  const auto make_spy = emscripten::val::global("Function").new_(std::string(R"js(
    let fillValue = "#000";
    let strokeValue = "#000";
    let fontValue = "10px sans-serif";
    const stack = [];
    const context = {
      fillWrites: [],
      strokeWrites: [],
      fontWrites: [],
      dashCalls: [],
      saveCount: 0,
      restoreCount: 0,
      transformCount: 0,
      draws: [],
      globalAlpha: 1,
      get fillStyle() { return fillValue; },
      set fillStyle(v) { fillValue = v; this.fillWrites.push(v); },
      get strokeStyle() { return strokeValue; },
      set strokeStyle(v) { strokeValue = v; this.strokeWrites.push(v); },
      get font() { return fontValue; },
      set font(v) { fontValue = v; this.fontWrites.push(v); },
      save() {
        ++this.saveCount;
        stack.push({fillValue, strokeValue, fontValue, globalAlpha: this.globalAlpha});
      },
      restore() {
        ++this.restoreCount;
        const prev = stack.pop();
        if (prev) {
          fillValue = prev.fillValue;
          strokeValue = prev.strokeValue;
          fontValue = prev.fontValue;
          this.globalAlpha = prev.globalAlpha;
        }
      },
      setTransform() {},
      transform() { ++this.transformCount; },
      beginPath() {},
      closePath() {},
      rect() {},
      roundRect() {},
      moveTo() {},
      lineTo() {},
      arc() {},
      clip() {},
      clearRect() {},
      fill() { this.draws.push("fill:" + fillValue); },
      stroke() { this.draws.push("stroke:" + strokeValue); },
      fillRect() { this.draws.push("fillRect:" + fillValue); },
      fillText(text) { this.draws.push("fillText:" + text + ":" + fillValue + ":" + fontValue); },
      setLineDash(dashes) { this.dashCalls.push(Array.from(dashes)); },
      measureText(text) {
        return {width: Array.from(text).length * 8, fontBoundingBoxAscent: 8, fontBoundingBoxDescent: 2};
      }
    };
    return {width: 200, height: 100, context, getContext() { return context; }};
  )js"));

  const auto canvas = make_spy();
  detail::WebRenderer renderer(0, canvas);
  renderer.SetViewport({200.0F, 100.0F}, 1.0F, 200U, 100U);

  const Color red = Color::Rgb(220, 40, 40);
  const Color blue = Color::Rgb(30, 90, 210);
  const Font mono = Font::Monospace(12.0F);

  RenderNode identity_child;
  {
    PaintContext paint(identity_child.content, {0.0F, 0.0F, 200.0F, 100.0F});
    paint.DrawRect({0.0F, 0.0F, 20.0F, 10.0F}, red);
    paint.DrawRect({24.0F, 0.0F, 20.0F, 10.0F}, red, CornerRadii{4.0F});
    paint.DrawCircle({60.0F, 10.0F}, 5.0F, red);
    paint.PushClip({0.0F, 0.0F, 100.0F, 50.0F});
    paint.DrawRect({0.0F, 20.0F, 20.0F, 10.0F}, blue);
    paint.PopClip();
    // After PopClip restores the red fill state on the canvas, drawing red again requires no redundant write,
    // while switching back from an inner blue fill if unpopped would fail unless the JS state stack popped cleanly.
    paint.DrawRect({30.0F, 20.0F, 20.0F, 10.0F}, red);
    paint.DrawTextRun({0.0F, 40.0F, 80.0F, 16.0F}, {0.0F, 52.0F}, "one", {mono, red});
    paint.DrawTextRun({0.0F, 56.0F, 80.0F, 16.0F}, {0.0F, 68.0F}, "two", {mono, red});
    paint.DrawLine({0.0F, 75.0F}, {50.0F, 75.0F}, blue, StrokeStyle{.width = 1.0F});
    paint.DrawLine({0.0F, 80.0F}, {50.0F, 80.0F}, blue, StrokeStyle{.width = 1.0F, .dash_pattern = {6.0F, 3.0F}});
    paint.Finish();
  }

  RenderNode root;
  root.children.push_back(&identity_child);
  const RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true, .rects = {}}, .revision = 1};
  renderer.DrawSlice(canvas, frame, 0, 100, false, true);

  const auto context = canvas["context"];
  REQUIRE(context["saveCount"].as<int>() == context["restoreCount"].as<int>());
  // Identity RenderNodes with unit opacity elide redundant save/transform/restore wrappers.
  REQUIRE(context["transformCount"].as<int>() == 0);
  REQUIRE(context["fillWrites"]["length"].as<unsigned>() == 2);
  REQUIRE(context["fontWrites"]["length"].as<unsigned>() == 1);
  // Solid strokes skip setLineDash([]) when no dash pattern was active.
  REQUIRE(context["dashCalls"]["length"].as<unsigned>() == 1);
  REQUIRE(context["dashCalls"][0]["length"].as<unsigned>() == 2);

  // Popping an inner clip must pop the JS fill tracker so an outer draw with that inner color re-applies fillStyle.
  const auto canvas2 = make_spy();
  detail::WebRenderer renderer2(0, canvas2);
  renderer2.SetViewport({200.0F, 100.0F}, 1.0F, 200U, 100U);
  RenderNode root2;
  {
    PaintContext paint(root2.content, {0.0F, 0.0F, 200.0F, 100.0F});
    paint.DrawRect({0.0F, 0.0F, 20.0F, 10.0F}, red);
    paint.PushClip({0.0F, 0.0F, 100.0F, 50.0F});
    paint.DrawRect({0.0F, 10.0F, 20.0F, 10.0F}, blue);
    paint.PopClip();
    paint.DrawRect({0.0F, 20.0F, 20.0F, 10.0F}, blue);
    paint.Finish();
  }
  const RenderFrame frame2{.scene = {.root = &root2}, .damage = {.full = true, .rects = {}}, .revision = 1};
  renderer2.DrawSlice(canvas2, frame2, 0, 100, false, true);
  const auto draws2 = emscripten::vecFromJSArray<std::string>(canvas2["context"]["draws"]);
  REQUIRE(draws2.size() == 3);
  REQUIRE(draws2[0] == "fillRect:rgb(220,40,40)");
  REQUIRE(draws2[1] == "fillRect:rgb(30,90,210)");
  REQUIRE(draws2[2] == "fillRect:rgb(30,90,210)");
}

TEST_CASE("WebRendererFlushesBufferedCommandsAroundDirectExternalTextureDraws") {
  EM_ASM({
    Module.videoFrameTestSaved = ({
      had: Object.prototype.hasOwnProperty.call(globalThis, "VideoFrame"),
      value: globalThis.VideoFrame,
    });
    globalThis.VideoFrame = class VideoFrame {
      constructor(_, {timestamp}) {
        this.timestamp = timestamp;
        this.displayWidth = 16;
        this.displayHeight = 9;
      }
      clone() { return new VideoFrame(null, {timestamp: this.timestamp}); }
      close() { this.displayWidth = 0; this.displayHeight = 0; }
    };
  });
  struct Cleanup {
    ~Cleanup() {
      EM_ASM({
        if (Module.videoFrameTestSaved.had) {
          globalThis.VideoFrame = Module.videoFrameTestSaved.value;
        } else {
          delete globalThis.VideoFrame;
        }
        delete Module.videoFrameTestSaved;
      });
    }
  } cleanup;
  const auto frame_handle = emscripten::val::global("Function").new_(std::string(R"js(
    return new VideoFrame(new Uint8Array(4), {format: "RGBA", codedWidth: 1, codedHeight: 1, timestamp: 7});
  )js"))();

  auto texture = std::make_shared<web::VideoFrameTexture>(Size{16.0F, 9.0F});
  texture->Publish(frame_handle);
  frame_handle.call<void>("close");

  const auto canvas = emscripten::val::global("Function").new_(std::string(R"js(
    const context = {
      events: [],
      depth: 0,
      globalAlpha: 1,
      imageSmoothingEnabled: true,
      save() { ++this.depth; },
      restore() { --this.depth; },
      setTransform() {},
      transform() {},
      beginPath() {},
      rect() {},
      clip() {},
      clearRect() {},
      fillRect(x) { this.events.push("rect:" + x); },
      drawImage(img, sx, sy, sw, sh, dx) { this.events.push("video:" + img.timestamp + ":" + dx); },
      fillText(text) { this.events.push("text:" + text); },
      measureText(text) {
        return {width: Array.from(text).length * 10, fontBoundingBoxAscent: 8, fontBoundingBoxDescent: 2};
      }
    };
    return {width: 100, height: 50, context, getContext() { return context; }};
  )js"))();

  detail::WebRenderer renderer(0, canvas);
  renderer.SetViewport({100.0F, 50.0F}, 1.0F, 100U, 50U);
  renderer.BeginFrame();

  RenderNode root;
  PaintContext paint(root.content, {0.0F, 0.0F, 100.0F, 50.0F});
  paint.DrawRect({10.0F, 0.0F, 20.0F, 10.0F}, Color::Black());
  paint.DrawImage(texture, {30.0F, 0.0F, 16.0F, 9.0F});
  paint.DrawRect({50.0F, 0.0F, 20.0F, 10.0F}, Color::White());
  paint.DrawTextRun({70.0F, 0.0F, 20.0F, 12.0F}, {70.0F, 10.0F}, "ok", {Font::System(12.0F), Color::Black()});
  paint.Finish();

  const RenderFrame frame{.scene = {.root = &root}, .damage = {.full = true, .rects = {}}, .revision = 1};
  renderer.DrawSlice(canvas, frame, 0, 100, false, true);

  REQUIRE(canvas["context"]["depth"].as<int>() == 0);
  const auto events = emscripten::vecFromJSArray<std::string>(canvas["context"]["events"]);
  REQUIRE(events == std::vector<std::string>{"rect:10", "video:7:30", "rect:50", "text:ok"});
  texture->Finish();
}

} // namespace
