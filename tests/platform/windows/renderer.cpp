#include <catch2/catch_amalgamated.hpp>

#include <d2d1_1.h>
#include <objbase.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>

#include <huxerui/text.h>

#include "win32_renderer.h"
#include "text/text_internal.h"
#include "font_test_support.h"

namespace huxerui::test {

TEST_CASE("Win32UnboundedTextMeasurementIgnoresParagraphAlignment") {
  const HRESULT com_result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  REQUIRE(SUCCEEDED(com_result));
  detail::Win32Renderer renderer;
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
  CoUninitialize();
}

TEST_CASE("Win32AutomaticDirectionUsesTheFirstStrongCharacter") {
  REQUIRE(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
  struct ComLifetime { ~ComLifetime() { CoUninitialize(); } } com;
  detail::Win32Renderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(20.0F), Color::Black()};
  const AttributedText text("\U0001F642 \u05E9\u05DC\u05D5\u05DD");
  constexpr float width = 240.0F;
  const auto automatic = renderer.CreatePlatformTextLayout(text, style, width, {});
  const auto rtl = renderer.CreatePlatformTextLayout(text, style, width,
      {.shaping = {.direction = TextDirection::RightToLeft}});
  const auto ltr = renderer.CreatePlatformTextLayout(text, style, width,
      {.shaping = {.direction = TextDirection::LeftToRight}});
  const auto rtl_x = rtl->LineMetrics().front().bounds.x;
  CHECK(rtl_x > ltr->LineMetrics().front().bounds.x);
  CHECK(automatic->LineMetrics().front().bounds.x == Catch::Approx(rtl_x));
}

TEST_CASE("Win32RunMeasurementRejectsUnicodeLineBreaks") {
  REQUIRE(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
  struct ComLifetime { ~ComLifetime() { CoUninitialize(); } } com;
  detail::Win32Renderer renderer;
  renderer.Initialize();

  const TextStyle style{Font::System(14.0F), Color::Black()};
  for (const auto* text : {"a\u0085b", "a\u2028b", "a\u2029b"}) {
    CHECK_THROWS_AS(renderer.MeasureRun(text, style, {}), std::invalid_argument);
  }
  CHECK(renderer.MeasureRun("\u2026", style, {}).advance > 0.0F);
}

TEST_CASE("Win32AttributedParagraphSharesNativeMeasurementAndSelectionMetrics") {
  const HRESULT com_result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  REQUIRE(SUCCEEDED(com_result));
  detail::Win32Renderer renderer;
  renderer.Initialize();
  const TextStyle style{Font::System(14.0F), Color::Black()};
  const AttributedText text{
    TextSpan("small "),
    TextSpan("LARGE").Style({.font_size = 36.0F, .font_weight = FontWeight::Bold}),
    TextSpan(" small"),
  };
  const auto metrics = renderer.MeasureText(text, style, 240.0F, {});
  const auto plain = renderer.MeasureText(text.PlainText(), style, 240.0F, {});
  const auto layout = renderer.CreatePlatformTextLayout(text, style, 240.0F, {});
  REQUIRE(metrics.size.height > plain.size.height);
  REQUIRE(layout->Measure().height == metrics.size.height);
  const auto ranges = layout->RangeRects({6, 11});
  REQUIRE_FALSE(ranges.empty());
  REQUIRE(ranges.front().width > 70.0F);
  const auto caret = layout->CaretRect(8, TextAffinity::Downstream);
  REQUIRE(layout->HitTest({caret.x, caret.y + caret.height * 0.5F}).offset == 8);
  const auto wrapped = renderer.MeasureText(text, style, 85.0F, {.wrap = TextWrap::Word});
  REQUIRE(wrapped.line_count > metrics.line_count);
  const auto combining = renderer.CreatePlatformTextLayout(
      AttributedText::FromRanges("a\u0301b", {{{1, 2}, {.foreground = Color::White()}}}), style, 200.0F, {});
  REQUIRE(combining->NextCaretOffset(0) == 2);
  REQUIRE(combining->PreviousCaretOffset(2) == 0);
  const auto styled_combining = renderer.CreatePlatformTextLayout(
      AttributedText::FromRanges("a\u0301b", {{{1, 2}, {.font_size = 24.0F}}}), style, 200.0F, {});
  REQUIRE(styled_combining->NextCaretOffset(0) == 2);
  REQUIRE(styled_combining->PreviousCaretOffset(2) == 0);
  const auto emoji = renderer.CreatePlatformTextLayout(
      AttributedText::FromRanges("\U0001F469\u200D\U0001F4BB!", {{{2, 3}, {.font_size = 24.0F}}}), style, 200.0F, {});
  REQUIRE(emoji->NextCaretOffset(0) == 5);
  REQUIRE(emoji->PreviousCaretOffset(5) == 0);
  renderer.Discard();
  CoUninitialize();
}

TEST_CASE("Win32CustomFontsKeepExactFaceAndLoaderLifetimeAcrossRendererDiscard") {
  REQUIRE(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
  struct ComLifetime { ~ComLifetime() { CoUninitialize(); } } com;
  detail::Win32Renderer renderer;
  renderer.Initialize();
  const auto font = Font::FromFamily(TestFontFamily(), 20.0F);
  const TextStyle regular{font, Color::Black()};
  REQUIRE(renderer.MeasureRun("AA", regular, {}).advance == Catch::Approx(20.0F));
  REQUIRE(renderer.MeasureRun("AA", {font.WithWeight(FontWeight::Bold), Color::Black()}, {}).advance == Catch::Approx(32.0F));
  const auto rich = AttributedText::FromRanges("AA", {{{1, 2}, {.font_weight = FontWeight::Bold}}});
  auto layout = renderer.CreatePlatformTextLayout(rich, regular, 200.0F, {.wrap = TextWrap::NoWrap});
  REQUIRE(layout->CaretRect(2, TextAffinity::Upstream).x == Catch::Approx(26.0F));
  const auto system = Font::System(20.0F);
  const auto mixed = AttributedText::FromRanges("AA", {{{1, 2}, {.font = system}}});
  const auto mixed_layout = renderer.CreatePlatformTextLayout(mixed, regular, 200.0F, {.wrap = TextWrap::NoWrap});
  const float system_advance = renderer.MeasureRun("A", {system, Color::Black()}, {}).advance;
  REQUIRE(mixed_layout->CaretRect(2, TextAffinity::Upstream).x == Catch::Approx(10.0F + system_advance));
  renderer.Discard();
  REQUIRE(layout->Measure().width == Catch::Approx(26.0F));
  REQUIRE(layout->HitTest({20.0F, 10.0F}).offset == 2);
}

namespace {

struct PaintFixture {
  struct Apartment {
    Apartment() { REQUIRE(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))); }
    ~Apartment() { CoUninitialize(); }
  } apartment;

  struct Window {
    HWND handle = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, nullptr, nullptr);
    ~Window() {
      if (handle) DestroyWindow(handle);
    }
  } window;

  detail::Win32Renderer renderer;
  float dpi = 96.0F;

  PaintFixture() {
    REQUIRE(window.handle != nullptr);
    renderer.Initialize();
  }

  std::vector<std::uint32_t> Draw(const RenderNode& node) {
    RECT client{};
    REQUIRE(GetClientRect(window.handle, &client));
    const RenderFrame frame{.scene = {&node}, .damage = {.full = true}};
    REQUIRE(renderer.Render(window.handle, dpi, frame, client) == detail::Win32RenderResult::Presented);

    Microsoft::WRL::ComPtr<ID2D1Bitmap1> bitmap;
    REQUIRE(SUCCEEDED(renderer.CopySceneForReadback(bitmap.GetAddressOf())));
    const auto size = bitmap->GetPixelSize();
    REQUIRE(size.width == static_cast<UINT>(client.right));
    REQUIRE(size.height == static_cast<UINT>(client.bottom));
    std::vector<std::uint32_t> pixels(static_cast<std::size_t>(size.width) * size.height);
    D2D1_MAPPED_RECT mapped{};
    REQUIRE(SUCCEEDED(bitmap->Map(D2D1_MAP_OPTIONS_READ, &mapped)));
    for (UINT y = 0; y < size.height; ++y) {
      std::memcpy(pixels.data() + static_cast<std::size_t>(y) * size.width,
                  mapped.bits + static_cast<std::size_t>(y) * mapped.pitch, size.width * sizeof(pixels[0]));
    }
    REQUIRE(SUCCEEDED(bitmap->Unmap()));
    return pixels;
  }
};

} // namespace

TEST_CASE("Win32BackdropGaussianBlurEliminatesLargeRadiusAliasingAndPreservesShaderContract", "[paint-resources]") {
  PaintFixture fixture;
  constexpr int width = 240;
  constexpr int height = 160;
  REQUIRE(SetWindowPos(fixture.window.handle, nullptr, 0, 0, width, height, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));

  for (const float dpi : {96.0F, 192.0F}) {
    CAPTURE(dpi);
    fixture.dpi = dpi;
    fixture.renderer.DpiChanged(fixture.window.handle, dpi);
    const float scale = dpi / 96.0F;
    const float logical_w = static_cast<float>(width) / scale;
    const float logical_h = static_cast<float>(height) / scale;
    const Rect panel{logical_w * 0.2F, logical_h * 0.2F, logical_w * 0.6F, logical_h * 0.6F};

    // High-frequency 1px physical stripes covered by sigma=16pt GaussianBlur.
    RenderNode root;
    {
      PaintContext paint(root.content, {0.0F, 0.0F, logical_w, logical_h});
      paint.DrawRect({0.0F, 0.0F, logical_w, logical_h}, Color::Black());
      for (int x = 0; x < width; x += 2) {
        paint.DrawRect({static_cast<float>(x) / scale, 0.0F, 1.0F / scale, logical_h}, Color::White());
      }
      paint.DrawBackdrop(panel, BackdropFilter::GaussianBlur(16.0F));
      paint.Finish();
    }
    const auto blurred = fixture.Draw(root);
    const int x0 = static_cast<int>((panel.x + panel.width * 0.25F) * scale);
    const int x1 = static_cast<int>((panel.x + panel.width * 0.75F) * scale);
    const int y0 = static_cast<int>((panel.y + panel.height * 0.25F) * scale);
    const int y1 = static_cast<int>((panel.y + panel.height * 0.75F) * scale);

    double sum = 0.0;
    double sum_sq = 0.0;
    double max_grad = 0.0;
    int count = 0;
    for (int y = y0; y < y1; ++y) {
      for (int x = x0; x < x1; ++x) {
        const double v = static_cast<double>((blurred[static_cast<std::size_t>(y) * width + x] >> 16U) & 0xFFU);
        sum += v;
        sum_sq += v * v;
        ++count;
        if (x + 1 < x1) {
          const double right =
              static_cast<double>((blurred[static_cast<std::size_t>(y) * width + (x + 1)] >> 16U) & 0xFFU);
          max_grad = std::max(max_grad, std::abs(right - v));
        }
      }
    }
    const double mean = sum / count;
    const double stddev = std::sqrt(std::max(0.0, sum_sq / count - mean * mean));
    CHECK(mean == Catch::Approx(127.5).margin(5.0));
    CHECK(stddev <= 2.5);
    CHECK(max_grad <= 2.0);

    // Custom HLSL BackdropShader sampling both sharp and blurred inputs.
    const std::array sources{
        BackdropShader::Source{
            BackdropShader::Language::Hlsl,
            R"(
float4 huxerui_backdrop(HuxerUIBackdropInput data) {
  if (data.position.x < data.size.x * huxerui_parameter(data, 0)) {
    return huxerui_sample_backdrop(data, data.position);
  }
  return huxerui_sample_blurred_backdrop(data, data.position);
}
)",
        },
    };
    const auto shader = BackdropShader::FromSources(sources, 1);
    const auto custom_filter = BackdropFilter::FromShader(shader, std::array{0.5F}, {.blur_sigma = 16.0F});
    RenderNode custom;
    {
      PaintContext paint(custom.content, {0.0F, 0.0F, logical_w, logical_h});
      paint.DrawRect({0.0F, 0.0F, logical_w, logical_h}, Color::Black());
      for (int x = 0; x < width; x += 2) {
        paint.DrawRect({static_cast<float>(x) / scale, 0.0F, 1.0F / scale, logical_h}, Color::White());
      }
      paint.DrawBackdrop(panel, custom_filter);
      paint.Finish();
    }
    const auto custom_pixels = fixture.Draw(custom);
    const int mid_y = (y0 + y1) / 2;
    const unsigned sharp_a = (custom_pixels[static_cast<std::size_t>(mid_y) * width + x0] >> 16U) & 0xFFU;
    const unsigned sharp_b = (custom_pixels[static_cast<std::size_t>(mid_y) * width + x0 + 1] >> 16U) & 0xFFU;
    CHECK(std::abs(static_cast<int>(sharp_a) - static_cast<int>(sharp_b)) >= 240);
    const unsigned blurred_right = (custom_pixels[static_cast<std::size_t>(mid_y) * width + x1 - 4] >> 16U) & 0xFFU;
    CHECK(blurred_right == Catch::Approx(127.5).margin(5.0));

    // Device reset recreates pyramid textures cleanly.
    fixture.renderer.ResetDeviceResources();
    REQUIRE(fixture.Draw(custom) == custom_pixels);
  }

  // Tiny 4x4 control with large sigma renders without failure.
  REQUIRE(SetWindowPos(fixture.window.handle, nullptr, 0, 0, 4, 4, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE));
  fixture.dpi = 96.0F;
  fixture.renderer.Resize(fixture.window.handle, fixture.dpi);
  RenderNode tiny;
  {
    PaintContext paint(tiny.content, {0.0F, 0.0F, 4.0F, 4.0F});
    paint.DrawRect({0.0F, 0.0F, 4.0F, 4.0F}, Color::Rgb(40, 120, 200));
    paint.DrawBackdrop({0.0F, 0.0F, 4.0F, 4.0F}, BackdropFilter::GaussianBlur(32.0F));
    paint.Finish();
  }
  const auto tiny_pixels = fixture.Draw(tiny);
  REQUIRE(tiny_pixels.size() == 16);
  CHECK(((tiny_pixels[5] >> 16U) & 0xFFU) == Catch::Approx(40).margin(2));
}

} // namespace huxerui::test
