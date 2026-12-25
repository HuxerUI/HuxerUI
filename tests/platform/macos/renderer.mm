#include <catch2/catch_amalgamated.hpp>

#include <CoreGraphics/CoreGraphics.h>
#include <Foundation/Foundation.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <vector>

#include <huxerui/paint.h>
#include <huxerui/render_scene.h>

#include "appkit_renderer.h"
#include "text/text_internal.h"

namespace huxerui::test {
namespace {

struct BackingSurface {
  int pixel_width = 0;
  int pixel_height = 0;
  float scale = 1.0F;
  std::vector<std::uint8_t> pixels;
  CGContextRef context = nullptr;

  BackingSurface(int logical_width, int logical_height, float backing_scale)
      : pixel_width(static_cast<int>(std::lround(static_cast<float>(logical_width) * backing_scale))),
        pixel_height(static_cast<int>(std::lround(static_cast<float>(logical_height) * backing_scale))),
        scale(backing_scale),
        pixels(static_cast<std::size_t>(pixel_width) * static_cast<std::size_t>(pixel_height) * 4U, 0) {
    CGColorSpaceRef color_space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    const CGBitmapInfo bitmap_info = static_cast<CGBitmapInfo>(
        static_cast<std::uint32_t>(kCGImageAlphaPremultipliedLast) |
        static_cast<std::uint32_t>(kCGBitmapByteOrder32Big));
    context = CGBitmapContextCreate(
        pixels.data(), static_cast<std::size_t>(pixel_width), static_cast<std::size_t>(pixel_height), 8,
        static_cast<std::size_t>(pixel_width) * 4U, color_space, bitmap_info);
    CGColorSpaceRelease(color_space);
    if (context == nullptr) {
      throw std::runtime_error("HuxerUI test could not create a Core Graphics backing surface");
    }
    CGContextTranslateCTM(context, 0.0, static_cast<CGFloat>(pixel_height));
    CGContextScaleCTM(context, static_cast<CGFloat>(scale), -static_cast<CGFloat>(scale));
  }

  ~BackingSurface() {
    if (context != nullptr) {
      CGContextRelease(context);
    }
  }

  BackingSurface(const BackingSurface&) = delete;
  BackingSurface& operator=(const BackingSurface&) = delete;
};

int MaxChannelDiff(const BackingSurface& left, const BackingSurface& right) {
  REQUIRE(left.pixels.size() == right.pixels.size());
  int max_diff = 0;
  for (std::size_t index = 0; index < left.pixels.size(); ++index) {
    const int diff = std::abs(static_cast<int>(left.pixels[index]) - static_cast<int>(right.pixels[index]));
    max_diff = std::max(max_diff, diff);
  }
  return max_diff;
}

BackdropShader MakeGlassTestShader() {
  const std::array sources{
      BackdropShader::Source{
          BackdropShader::Language::Metal,
          R"(
float4 huxerui_backdrop(HuxerUIBackdropInput input) {
  const float mix_weight = clamp(huxerui_parameter(input, 0), 0.0, 1.0);
  const float2 refract_offset = float2(huxerui_parameter(input, 1), -huxerui_parameter(input, 1));
  const float4 sharp = huxerui_sample_backdrop(input, input.position + refract_offset);
  const float4 blurred = huxerui_sample_blurred_backdrop(input, input.position);
  return mix(sharp, blurred, mix_weight);
}
)",
      },
  };
  return BackdropShader::FromSources(sources, 2);
}

struct BackdropTestScene {
  RenderNode root;
  RenderNode rounded_clip_card;
  RenderNode active_translucent_group;
  RenderNode idle_translucent_group;
  RenderFrame frame;

  void Build(
      const BackdropShader& shader, Color top_band_tint, float top_card_mix, float indicator_x, Color clipped_fill,
      float translucent_opacity, Color button_color) {
    root = {};
    rounded_clip_card = {};
    active_translucent_group = {};
    idle_translucent_group = {};

    constexpr float kWidth = 320.0F;
    constexpr float kHeight = 220.0F;
    {
      PaintContext paint(root.content, {0.0F, 0.0F, kWidth, kHeight});
      paint.DrawRect({0.0F, 0.0F, kWidth, kHeight}, Color::Rgb(24, 30, 44));
      paint.DrawRect({0.0F, 0.0F, kWidth, 72.0F}, top_band_tint);
      for (int stripe = 0; stripe < 16; ++stripe) {
        const float x = static_cast<float>(stripe) * 20.0F;
        paint.DrawRect({x, 0.0F, 10.0F, kHeight}, Color::Rgb(255, 190, 92, 0.38F));
      }

      // Isolated top-left glass card.
      const auto top_filter = BackdropFilter::FromShader(
          shader, std::array{top_card_mix, 3.0F}, {.outsets = EdgeInsets::All(6.0F), .blur_sigma = 6.0F});
      paint.DrawBackdrop({16.0F, 14.0F, 92.0F, 44.0F}, top_filter, CornerRadii{10.0F});
      paint.DrawBorder(
          {16.0F, 14.0F, 92.0F, 44.0F}, Color::Rgb(255, 255, 255, 0.55F), StrokeStyle{.width = 1.0F},
          CornerRadii{10.0F});

      // Stacked bottom bar and sliding indicator reading the bar's filtered output.
      const auto bar_filter = BackdropFilter::FromShader(
          shader, std::array{0.75F, 2.0F}, {.outsets = EdgeInsets::All(8.0F), .blur_sigma = 8.0F});
      const auto pill_filter = BackdropFilter::FromShader(
          shader, std::array{0.35F, 4.0F}, {.outsets = EdgeInsets::All(6.0F), .blur_sigma = 4.0F});
      paint.DrawBackdrop({16.0F, 152.0F, 184.0F, 48.0F}, bar_filter, CornerRadii{16.0F});
      paint.DrawRect({24.0F, 168.0F, 168.0F, 16.0F}, Color::Rgb(60, 140, 255, 0.35F), 8.0F);
      paint.DrawBackdrop({indicator_x, 158.0F, 56.0F, 36.0F}, pill_filter, CornerRadii{12.0F});

      // Right-hand ordinary controls with exterior rectangle and path shadows.
      paint.DrawShadow(
          {228.0F, 18.0F, 72.0F, 36.0F}, Color::Rgb(0, 0, 0, 0.55F), {0.0F, 3.0F}, 8.0F, 0.0F, CornerRadii{8.0F});
      paint.DrawRect({228.0F, 18.0F, 72.0F, 36.0F}, button_color, 8.0F);
      const Path badge = Path::RoundedRect({236.0F, 72.0F, 56.0F, 28.0F}, CornerRadii{8.0F});
      paint.DrawPathShadow(badge, Color::Rgb(0, 0, 0, 0.47F), {0.0F, 2.0F}, 6.0F);
      paint.FillPath(badge, button_color);
      paint.Finish();
    }

    rounded_clip_card.offset = {124.0F, 14.0F};
    rounded_clip_card.child_clips.push_back(PushClipCommand{{0.0F, 0.0F, 84.0F, 52.0F}, 12.0F});
    {
      PaintContext paint(rounded_clip_card.foreground, {0.0F, 0.0F, 84.0F, 52.0F});
      paint.PushClip({0.0F, 0.0F, 84.0F, 52.0F}, 12.0F);
      paint.DrawRect({0.0F, 0.0F, 84.0F, 52.0F}, clipped_fill);
      paint.DrawBackdrop({6.0F, 6.0F, 72.0F, 40.0F}, BackdropFilter::GaussianBlur(5.0F), CornerRadii{8.0F});
      paint.PopClip();
      paint.Finish();
    }

    active_translucent_group.offset = {16.0F, 82.0F};
    active_translucent_group.opacity = translucent_opacity;
    {
      PaintContext paint(active_translucent_group.content, {0.0F, 0.0F, 88.0F, 52.0F});
      paint.DrawRect({0.0F, 0.0F, 88.0F, 52.0F}, Color::Rgb(40, 200, 170, 0.70F), 10.0F);
      paint.DrawRect({10.0F, 10.0F, 32.0F, 32.0F}, Color::Rgb(240, 90, 120), 6.0F);
      paint.DrawBackdrop({18.0F, 8.0F, 60.0F, 36.0F}, BackdropFilter::GaussianBlur(4.0F), CornerRadii{8.0F});
      paint.Finish();
    }

    idle_translucent_group.offset = {124.0F, 82.0F};
    idle_translucent_group.opacity = 0.7F;
    {
      PaintContext paint(idle_translucent_group.content, {0.0F, 0.0F, 84.0F, 52.0F});
      paint.DrawRect({0.0F, 0.0F, 84.0F, 52.0F}, Color::Rgb(120, 110, 230, 0.70F), 10.0F);
      paint.DrawBackdrop({12.0F, 8.0F, 60.0F, 36.0F}, BackdropFilter::GaussianBlur(4.0F), CornerRadii{8.0F});
      paint.Finish();
    }

    root.children = {&rounded_clip_card, &active_translucent_group, &idle_translucent_group};
    frame = {};
    frame.scene.root = &root;
  }
};

} // namespace

TEST_CASE("MacAppKitRendererPartialDirtyRectMatchesFullBackdropDraw") {
  @autoreleasepool {
    const BackdropShader shader = MakeGlassTestShader();
    constexpr int kLogicalWidth = 320;
    constexpr int kLogicalHeight = 220;
    const CGRect viewport = CGRectMake(0.0, 0.0, kLogicalWidth, kLogicalHeight);
    constexpr std::size_t kAllCommands = std::numeric_limits<std::size_t>::max();

    for (const float scale : {1.0F, 2.0F}) {
      CAPTURE(scale);
      detail::AppKitRenderer incremental_renderer;
      detail::AppKitRenderer reference_renderer;
      BackingSurface incremental(kLogicalWidth, kLogicalHeight, scale);
      BackingSurface reference(kLogicalWidth, kLogicalHeight, scale);

      Color top_band = Color::Rgb(48, 92, 168);
      float top_mix = 0.65F;
      float indicator_x = 32.0F;
      Color clipped_fill = Color::Rgb(220, 80, 100, 0.59F);
      float translucent_opacity = 0.55F;
      Color button_color = Color::Rgb(70, 160, 110);

      BackdropTestScene scene;
      scene.Build(shader, top_band, top_mix, indicator_x, clipped_fill, translucent_opacity, button_color);
      incremental_renderer.DrawSlice(incremental.context, viewport, &scene.frame, 0, kAllCommands, true, viewport);
      reference_renderer.DrawSlice(reference.context, viewport, &scene.frame, 0, kAllCommands, true, viewport);
      REQUIRE(MaxChannelDiff(incremental, reference) <= 1);

      const auto verify_partial_update = [&](CGRect dirty_rect) {
        scene.Build(shader, top_band, top_mix, indicator_x, clipped_fill, translucent_opacity, button_color);
        incremental_renderer.DrawSlice(incremental.context, dirty_rect, &scene.frame, 0, kAllCommands, true, viewport);
        reference_renderer.DrawSlice(reference.context, viewport, &scene.frame, 0, kAllCommands, true, viewport);
        CHECK(MaxChannelDiff(incremental, reference) <= 2);
      };

      // Non-backdrop control and exterior shadow update skips offscreen backdrop rasterization completely.
      button_color = Color::Rgb(210, 120, 64);
      verify_partial_update(CGRectMake(214.0, 4.0, 102.0, 112.0));

      // Isolated top-left glass card parameter change activates only that batch.
      top_mix = 0.25F;
      verify_partial_update(CGRectMake(16.0, 14.0, 92.0, 44.0));

      // Stacked indicator movement transitively activates the underlying bar batch across its sample bounds.
      indicator_x = 96.0F;
      verify_partial_update(CGRectMake(28.0, 156.0, 132.0, 40.0));

      // Rounded-clip card update preserves clipped backdrop output.
      clipped_fill = Color::Rgb(70, 190, 220, 0.65F);
      verify_partial_update(CGRectMake(124.0, 14.0, 84.0, 52.0));

      // Active translucent backdrop group updates cleanly while the sibling translucent group remains inactive.
      translucent_opacity = 0.85F;
      verify_partial_update(CGRectMake(16.0, 82.0, 88.0, 52.0));
    }
  }
}

TEST_CASE("MacAppKitRendererBackdropPoolHandlesManyDistinctCaptureSizes") {
  @autoreleasepool {
    const BackdropShader shader = MakeGlassTestShader();
    detail::AppKitRenderer renderer;
    RenderNode root;
    {
      PaintContext paint(root.content, {0.0F, 0.0F, 400.0F, 320.0F});
      paint.DrawRect({0.0F, 0.0F, 400.0F, 320.0F}, Color::Rgb(32, 48, 76));
      for (int index = 0; index < 72; ++index) {
        const float col = static_cast<float>(index % 9);
        const float row = static_cast<float>(index / 9);
        const float width = 14.0F + static_cast<float>(index % 19);
        const float height = 10.0F + static_cast<float>((index * 3) % 17);
        const Rect rect{8.0F + col * 42.0F, 8.0F + row * 38.0F, width, height};
        paint.DrawRect(rect, Color::Rgb(static_cast<std::uint8_t>(60 + index * 2), 130, 210));
        const auto filter = BackdropFilter::FromShader(
            shader, std::array{0.5F, 1.0F},
            {.outsets = EdgeInsets::All(2.0F), .blur_sigma = 2.0F + static_cast<float>(index % 10) * 0.5F});
        paint.DrawBackdrop(rect, filter, CornerRadii{4.0F});
      }
      paint.Finish();
    }
    RenderFrame frame;
    frame.scene.root = &root;
    const Bitmap first = renderer.Rasterize(frame, {0.0F, 0.0F, 400.0F, 320.0F}, 1.0F);
    const Bitmap second = renderer.Rasterize(frame, {0.0F, 0.0F, 400.0F, 320.0F}, 1.0F);
    REQUIRE(first.HasValue());
    REQUIRE(std::ranges::equal(first.Pixels(), second.Pixels()));
  }
}

TEST_CASE("MacAppKitRendererCoalescesInlineSpanBackgroundCapsulesWithinLeading") {
  @autoreleasepool {
    detail::AppKitRenderer renderer;
    const Color canvas_bg = Color::White();
    const Color capsule_fill = Color::Rgb(220, 238, 255);
    const Color capsule_border = Color::Rgb(220, 38, 38);
    const TextSpanBackground capsule{
        .color = capsule_fill,
        .border_color = capsule_border,
        .border_width = 2.0F,
        .corner_radius = 4.0F,
        .outset = EdgeInsets::Symmetric(2.0F, 1.0F),
    };
    const TextStyle style{
        Font::Monospace(16.0F),
        Color::Black(),
        TextDecoration::None,
        LineHeight::AtLeast(48.0F),
    };
    // Split "abcd" into two syntax-colored runs sharing the same capsule background.
    const auto split = AttributedText::FromRanges(
        "abcd",
        {
            {{0, 2}, {.foreground = Color::Rgb(15, 23, 42), .background = capsule}},
            {{2, 4}, {.foreground = Color::Rgb(30, 64, 175), .background = capsule}},
        }
    );
    const auto layout = renderer.CreatePlatformTextLayout(split, style, 160.0F, {});
    const auto lines = layout->LineMetrics();
    REQUIRE(lines.size() == 1);
    const Rect join = layout->CaretRect(2, TextAffinity::Downstream);

    RenderNode root;
    {
      PaintContext paint(root.content, {0.0F, 0.0F, 160.0F, 48.0F});
      paint.DrawRect({0.0F, 0.0F, 160.0F, 48.0F}, canvas_bg);
      paint.DrawText({10.0F, 0.0F, 140.0F, 48.0F}, split, style, {});
      paint.Finish();
    }
    RenderFrame frame;
    frame.scene.root = &root;
    const Bitmap bitmap = renderer.Rasterize(frame, {0.0F, 0.0F, 160.0F, 48.0F}, 1.0F);
    REQUIRE(bitmap.HasValue());
    const auto pixel_at = [&](int x, int y) {
      const auto* row = reinterpret_cast<const std::uint8_t*>(bitmap.Pixels().data()) + y * bitmap.PixelWidth() * 4;
      return std::array<std::uint8_t, 4>{row[x * 4], row[x * 4 + 1], row[x * 4 + 2], row[x * 4 + 3]};
    };
    // Half-leading leaves the top of the 48px line box unpainted white (capsule hugs font ascent/descent, not 48px).
    const auto top_leading = pixel_at(20, 1);
    CHECK(top_leading[0] == 255);
    CHECK(top_leading[1] == 255);
    CHECK(top_leading[2] == 255);

    // At the run boundary x = 10 + join.x, there must be no red vertical border seam cutting through the capsule body.
    const int seam_x =
        std::clamp(static_cast<int>(std::lround(10.0F + join.x)), 0, static_cast<int>(bitmap.PixelWidth()) - 1);
    const int mid_y = std::clamp(
        static_cast<int>(std::lround(lines[0].baseline - 4.0F)), 0, static_cast<int>(bitmap.PixelHeight()) - 1);
    const auto seam_pixel = pixel_at(seam_x, mid_y);
    const bool is_red_border_seam = seam_pixel[0] > 190 && seam_pixel[1] < 80 && seam_pixel[2] < 80;
    CHECK_FALSE(is_red_border_seam);
  }
}

} // namespace huxerui::test
