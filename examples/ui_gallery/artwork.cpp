#include "gallery.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <utility>

namespace gallery {

using namespace huxerui;

namespace {

struct Palette {
  Color paper;
  Color ink;
  Color base;
  Color dark;
  Color light;
};

constexpr std::array palettes{
    Palette{Color::Rgb(225, 235, 255), Color::Rgb(16, 35, 85), Color::Rgb(25, 69, 250),
            Color::Rgb(2, 9, 105), Color::Rgb(118, 207, 255)},
    Palette{Color::Rgb(255, 226, 203), Color::Rgb(60, 23, 20), Color::Rgb(255, 77, 28),
            Color::Rgb(143, 8, 46), Color::Rgb(255, 185, 82)},
    Palette{Color::Rgb(23, 40, 32), Color::Rgb(223, 255, 214), Color::Rgb(183, 250, 70),
            Color::Rgb(9, 90, 73), Color::Rgb(248, 255, 145)},
    Palette{Color::Rgb(238, 226, 255), Color::Rgb(50, 21, 82), Color::Rgb(147, 49, 250),
            Color::Rgb(57, 18, 158), Color::Rgb(255, 158, 224)},
    Palette{Color::Rgb(35, 35, 42), Color::Rgb(255, 247, 228), Color::Rgb(216, 215, 222),
            Color::Rgb(70, 70, 89), Color::White()},
};

Color Mix(Color a, Color b, float t) {
  return {std::lerp(a.red, b.red, t), std::lerp(a.green, b.green, t), std::lerp(a.blue, b.blue, t), 1};
}

void Stamp(PaintContext& paint, float x, float y, float size) {
  const auto ivory = Color::Rgb(255, 249, 222);
  paint.PushTransform({size, -0.18F * size, 0.18F * size, size, x, y});
  for (float radius : {29.0F, 32.0F}) {
    const Rect ring{-radius, -radius, 2 * radius, 2 * radius};
    paint.DrawBorder(ring, ivory, StrokeStyle{.width = 1.2F}, CornerRadii{radius});
  }
  Path mountains;
  mountains.MoveTo({-19, 4}).LineTo({-5, -15}).LineTo({5, -2}).LineTo({11, -10}).LineTo({20, 4}).Close();
  paint.StrokePath(mountains, ivory, StrokeStyle{.width = 1.4F});
  paint.DrawText({-24, 8, 48, 16}, "ALPI", {Font::System(10).WithWeight(FontWeight::Bold), ivory},
                 {.align = TextAlign::Center});
  paint.PopTransform();
}

LinearGradient FormGradient(const Palette& colors, float light) {
  return {
      .start = {}, .end = {1, 1},
      .stops = {
          {0, Mix(colors.base, colors.light, 0.2F + light * 0.8F)},
          {0.28F, Mix(colors.base, colors.dark, 0.45F * (1 - light))},
          {0.63F, Mix(colors.base, colors.dark, 0.12F + 0.76F * light)},
          {1, Mix(colors.base, colors.light, 0.7F * (1 - light))},
      },
  };
}

constexpr float tile = 384;

Transform2D FormTransform(Size size) {
  const float scale = std::max(size.width / 960, size.height / 540);
  return {scale, 0, 0, scale, size.width - 960 * scale, (size.height - 540 * scale) / 2};
}

void PaintForm(PaintContext& paint, const FormArt& art, float progress) {
  const auto index = art.index;
  const auto& colors = palettes[art.palette];
  paint.DrawRect({0, 0, 960, 540}, colors.paper);
  constexpr float tau = 2 * std::numbers::pi_v<float>;
  const float phase = progress * 2.6F;
  const CornerRadii corners{index == 2 ? 0.0F : 1.0F};
  const int count = index == 0 ? 134 : index == 1 ? 110 : 72;
  const float angle = index == 0 ? -0.64F : index == 1 ? -0.54F : -0.41F;
  const float scale = index == 0 ? 0.90F : index == 1 ? 0.77F : 0.84F;
  paint.PushTransform({scale, 0, 0, 0.94F, index == 1 ? 816.0F : 767.0F, 273.0F});
  paint.PushTransform({std::cos(angle), std::sin(angle), -std::sin(angle), std::cos(angle)});
  for (int i = 0; i < count; ++i) {
    const float u = static_cast<float>(i) / (count - 1);
    const float a = u * tau + phase;
    float x = 0, y = 0, rotation = 0, w = 0, h = 0;
    if (index == 0) {
      const float v = u * tau + 1.32F;
      x = 218 * std::cos(v);
      y = 162 * std::sin(v);
      rotation = v + 0.54F * std::sin(a * 2 + 0.3F) + 0.45F;
      w = 132 + 23 * std::cos(a * 3);
      h = 50 + 24 * std::sin(a);
    } else if (index == 1) {
      x = -364 + u * 728;
      y = 123 * std::sin(a - 0.6F);
      rotation = -0.4F + 0.78F * std::sin(a * 1.7F);
      w = 67 + 36 * std::cos(a * 1.7F);
      h = 172 + 46 * std::cos(a);
    } else {
      w = h = 280 * (1 - u) + 8;
      rotation = u * 2.85F + phase * 0.3F + 0.25F * std::sin(u * 4 + phase);
    }
    const float light = 0.5F + 0.5F * std::cos(2 * a - 0.7F);
    const float c = std::cos(rotation);
    const float s = std::sin(rotation);
    // Scale the rim separately so it stays thin even on very flat ellipses.
    constexpr float rim = 0.65F;
    const float rx = w + rim;
    const float ry = h + rim;
    paint.PushTransform({c * rx, s * rx, -s * ry, c * ry, x, y});
    paint.DrawRect({-1, -1, 2, 2}, Mix(colors.base, colors.light, 0.45F + light * 0.55F), corners);
    paint.PopTransform();
    w -= rim;
    h -= rim;
    paint.PushTransform({c * w, s * w, -s * h, c * h, x, y});
    constexpr Rect face{-1, -1, 2, 2};
    if (art.lighting.HasValue()) {
      paint.DrawImageRect(art.lighting, {0, 0, tile, tile}, face);
      paint.DrawImageRect(art.lighting, {tile, 0, tile, tile}, face, ImageSampling::Linear, light);
    } else {
      paint.DrawRect(face, FormGradient(colors, light), corners);
    }
    paint.PopTransform();
  }
  paint.PopTransform();
  paint.PopTransform();
}

} // namespace

Poster NewPoster(std::size_t index) {
  const auto& place = places[photos[index].place];
  return {
      .photo = index,
      .title = TextEditingValue::FromText(place.name),
      .kicker = TextEditingValue::FromText(std::string(place.area) + "  /  Italia"),
  };
}

[[huxerui::composable]]
View Print(const Poster& poster, float zoom) {
  const auto image = poster.imported.HasValue() ? poster.imported : UseImage(photos[poster.photo].image);
  auto font = poster.typeface == 1 ? Font::System(100).WithWeight(FontWeight::Bold) : Font::Named(serif, 100);
  if (poster.typeface == 0) font = font.WithSlant(FontSlant::Italic);
  auto& measure = UseTextMeasurer();
  const float title_width = measure.MeasureText(poster.title.text, TextStyle{.font = font}).size.width;
  const auto small = Font::System(100).WithWeight(FontWeight::SemiBold);
  const float kicker_width = measure.MeasureText(poster.kicker.text, TextStyle{.font = small}).size.width;
  return Canvas([=](PaintContext& paint, Size size) {
    if (size.width < 1 || size.height < 1) return;
    const float rim = poster.border ? std::min(size.width, size.height) * 0.04F : 0;
    const float w = size.width - rim * 2;
    const float h = size.height - rim * 2;
    if (rim) paint.DrawRect({0, 0, size.width, size.height}, Color::Rgb(255, 249, 233));
    paint.PushTransform({.translate_x = rim, .translate_y = rim});
    const Rect bounds{0, 0, w, h};
    paint.PushClip(bounds);
    const auto source = image.IntrinsicSize();
    const float scale = std::max(w / source.width, h / source.height) * zoom;
    const float scaled_width = source.width * scale;
    const float scaled_height = source.height * scale;
    paint.DrawImage(image, {(w - scaled_width) / 2, (h - scaled_height) / 2, scaled_width, scaled_height});
    const auto tint = poster.ink == 1 ? Color::Rgb(255, 255, 236, 0.38F) : Color::Rgb(7, 19, 42, 0.32F);
    const float pos = std::clamp(poster.position.y, 0.11F, 0.89F);
    paint.DrawRect(bounds, LinearGradient{
        .start = {}, .end = {0, 1},
        .stops = {
            {0, pos < 0.4F ? tint : Color::Transparent()}, {pos, tint}, {1, pos > 0.6F ? tint : Color::Transparent()},
        },
    });
    const auto ink = inks[poster.ink];
    const float title = std::min(std::min(w, h * 1.16F) * poster.size / 410, 85 * w / std::max(1.0F, title_width));
    const float kicker = std::min(std::min(w, h * 1.25F) * 0.032F, 84 * w / std::max(1.0F, kicker_width));
    const float block = std::max(title_width * title, kicker_width * kicker) / 100 + w * 0.05F;
    const float x = std::clamp(poster.position.x * w - block / 2, w * 0.04F, w * 0.96F - block);
    const float y = std::clamp(pos * h, title * 0.55F + kicker * 1.5F, h - title * 0.6F);
    constexpr std::array align{TextAlign::Leading, TextAlign::Center, TextAlign::Trailing};
    const TextLayoutOptions options{
        .align = align[poster.alignment], .vertical_align = TextVerticalAlign::Center, .wrap = TextWrap::NoWrap,
    };
    const Rect headline{x, y - title * 0.75F, block, title * 1.5F};
    paint.DrawText(headline, poster.title.text, {font.WithSize(title), ink}, options);
    paint.DrawText({x, y - title * 0.55F - kicker * 1.5F, block, kicker * 1.5F}, poster.kicker.text,
                   {small.WithSize(kicker), ink}, options);
    if (poster.stamp) {
      const float unit = std::min(w, h) * 0.0021F;
      Stamp(paint, w - 49 * unit, pos < 0.66F ? h - 49 * unit : 49 * unit, unit);
    }
    paint.PopClip();
    paint.PopTransform();
  });
}

FormArt MakeFormArt(std::size_t index, std::size_t palette) {
  // All four gradient stops vary linearly with light. Blend the two endpoints at playback time.
  const auto result = Bitmap::Render({2 * tile, tile}, [&](PaintContext& paint, Size) {
    const CornerRadii corners{index == 2 ? 0.0F : tile / 2};
    paint.DrawRect({0, 0, tile, tile}, FormGradient(palettes[palette], 0), corners);
    paint.DrawRect({tile, 0, tile, tile}, FormGradient(palettes[palette], 1), corners);
  });
  return {index, palette, result.Succeeded() ? result.Value() : Bitmap{}};
}

[[huxerui::composable]]
View Form(const FormArt& art, const std::string& title, float progress) {
  const auto font = Font::System(100).WithWeight(FontWeight::Bold);
  const float width = UseTextMeasurer().MeasureText(title, TextStyle{.font = font}).size.width;
  const auto palette = palettes[art.palette];
  return Canvas([=](PaintContext& paint, Size size) {
    paint.PushClip({0, 0, size.width, size.height});
    paint.PushTransform(FormTransform(size));
    PaintForm(paint, art, progress);
    const auto headline = font.WithSize(std::min(164.0F, 34800 / std::max(width, 1.0F)));
    const auto counter = "0" + std::to_string(art.index + 1) + "    /    03";
    paint.DrawText({56, 36, 285, 45}, "F O R M   S T U D I E S", {Font::System(17), palette.ink});
    paint.DrawText({49, 145, 380, 236}, title, {headline, palette.ink},
                   {.vertical_align = TextVerticalAlign::Center, .wrap = TextWrap::NoWrap});
    paint.DrawText({56, 470, 180, 42}, counter, {Font::Monospace(19), palette.ink});
    paint.DrawLine({222, 484}, {332, 484}, palette.ink, StrokeStyle{.width = 1.5F});
    paint.DrawCircle({222 + progress * 110, 484}, 5, palette.ink);
    paint.PopTransform();
    paint.PopClip();
  });
}

[[huxerui::composable]]
View FormThumbnail(const FormArt& art) {
  struct Thumbnail {
    Size size;
    std::size_t palette;
    Bitmap image;
  };
  const std::shared_ptr<Thumbnail> thumbnail = UseState(std::make_shared<Thumbnail>());
  const float density = UseService<Resources>()->Configuration().display_scale;
  return Canvas([=](PaintContext& paint, Size size) {
    if (size.width <= 0 || size.height <= 0) return;
    const auto draw = [=](PaintContext& target, Size bounds) {
      target.PushTransform(FormTransform(bounds));
      PaintForm(target, art, 0.35F);
      target.PopTransform();
    };
    if (thumbnail->size != size || thumbnail->palette != art.palette || thumbnail->image.Scale() != density) {
      auto image = Bitmap::Render(size, density, draw);
      if (!image.Succeeded()) {
        draw(paint, size);
        return;
      }
      *thumbnail = {size, art.palette, std::move(image).Value()};
    }
    paint.DrawImage(thumbnail->image, {0, 0, size.width, size.height});
  });
}

} // namespace gallery
