#include "advanced_effects.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <utility>

namespace visual_effects {

using namespace huxerui;

namespace {

constexpr float pi = std::numbers::pi_v<float>;
constexpr float circle_kappa = 0.55228475F;

Path CirclePath(Point center, float radius) {
  const float control = radius * circle_kappa;
  return Path()
      .MoveTo({center.x, center.y - radius})
      .CubicTo(
          {center.x + control, center.y - radius},
          {center.x + radius, center.y - control},
          {center.x + radius, center.y}
      )
      .CubicTo(
          {center.x + radius, center.y + control},
          {center.x + control, center.y + radius},
          {center.x, center.y + radius}
      )
      .CubicTo(
          {center.x - control, center.y + radius},
          {center.x - radius, center.y + control},
          {center.x - radius, center.y}
      )
      .CubicTo(
          {center.x - radius, center.y - control},
          {center.x - control, center.y - radius},
          {center.x, center.y - radius}
      )
      .Close();
}

Path LeftSemicirclePath(Point center, float radius) {
  const float control = radius * circle_kappa;
  return Path()
      .MoveTo({center.x, center.y - radius})
      .CubicTo(
          {center.x - control, center.y - radius},
          {center.x - radius, center.y - control},
          {center.x - radius, center.y}
      )
      .CubicTo(
          {center.x - radius, center.y + control},
          {center.x - control, center.y + radius},
          {center.x, center.y + radius}
      )
      .Close();
}

void PaintTaiji(PaintContext& paint, Size size, const ColorScheme& colors) {
  const float extent = std::min(size.width, size.height);
  if (extent <= 0.0F) {
    return;
  }
  const Point center{size.width * 0.5F, size.height * 0.5F};
  const float radius = extent * 0.34F;
  const float half_radius = radius * 0.5F;
  const Path outline = CirclePath(center, radius);

  paint.DrawPathShadow(outline, Color::Rgb(0, 0, 0, 0.26F), {}, radius * 0.12F);
  paint.FillPath(outline, colors.surface_container_highest);
  paint.PushPathClip(outline);
  paint.FillPath(LeftSemicirclePath(center, radius), colors.on_surface);
  paint.DrawCircle({center.x, center.y - half_radius}, half_radius, colors.on_surface);
  paint.DrawCircle({center.x, center.y + half_radius}, half_radius, colors.surface_container_highest);
  paint.DrawCircle({center.x, center.y - half_radius}, radius * 0.105F, colors.surface_container_highest);
  paint.DrawCircle({center.x, center.y + half_radius}, radius * 0.105F, colors.on_surface);
  paint.PopClip();
  paint.StrokePath(outline, colors.primary,
                   StrokeStyle{
                       .width = std::max(2.0F, radius * 0.025F),
                       .cap = StrokeCap::Round,
                       .join = StrokeJoin::Round,
                   });
}

void PaintOrbit(PaintContext& paint, Size size, const ColorScheme& colors) {
  const float extent = std::min(size.width, size.height);
  if (extent <= 0.0F) {
    return;
  }
  const Point center{size.width * 0.5F, size.height * 0.5F};
  const float radius = extent * 0.35F;
  const Path field = CirclePath(center, radius);

  paint.DrawPathShadow(field, Color::Rgb(0, 0, 0, 0.24F), {}, radius * 0.12F);
  paint.FillPath(field, colors.inverse_surface);
  paint.DrawArc(center, radius * 0.70F, -pi * 0.10F, pi * 1.28F, colors.primary,
                StrokeStyle{.width = radius * 0.055F, .cap = StrokeCap::Round});
  paint.DrawArc(center, radius * 0.46F, pi * 0.80F, pi * 1.12F, colors.secondary_container,
                StrokeStyle{.width = radius * 0.045F, .cap = StrokeCap::Round});
  paint.DrawArc(
      center, radius * 0.86F, pi * 0.58F, pi * 0.58F, colors.inverse_on_surface,
      StrokeStyle{
          .width = radius * 0.025F,
          .cap = StrokeCap::Round,
          .dash_pattern = {radius * 0.08F, radius * 0.05F},
          .dash_offset = radius * 0.03F,
      });
  paint.DrawCircle(center, radius * 0.14F, colors.primary);
  paint.DrawCircle(
      {center.x + std::cos(-pi * 0.10F) * radius * 0.70F, center.y + std::sin(-pi * 0.10F) * radius * 0.70F},
      radius * 0.09F,
      colors.on_primary
  );
  paint.DrawCircle(
      {center.x + std::cos(pi * 0.80F) * radius * 0.46F, center.y + std::sin(pi * 0.80F) * radius * 0.46F},
      radius * 0.065F,
      colors.secondary_container
  );
  paint.DrawCircle(
      {center.x + std::cos(pi * 0.58F) * radius * 0.86F, center.y + std::sin(pi * 0.58F) * radius * 0.86F},
      radius * 0.045F,
      colors.inverse_on_surface
  );
}

void PaintPathStudy(PaintContext& paint, Size size, const ColorScheme& colors) {
  const float extent = std::min(size.width, size.height);
  if (extent <= 0.0F) {
    return;
  }
  const float inset = extent * 0.10F;
  Path shape;
  shape.MoveTo({inset, size.height * 0.65F})
      .CubicTo(
          {size.width * 0.20F, -8.0F},
          {size.width * 0.72F, size.height + 8.0F},
          {size.width - inset, size.height * 0.35F}
      )
      .LineTo({size.width - inset, size.height - inset})
      .LineTo({inset, size.height - inset})
      .Close();

  paint.DrawPathShadow(shape, Color::Rgb(0, 0, 0, 0.24F), {}, 18.0F);
  paint.FillPath(shape, colors.primary);
  paint.StrokePath(shape, colors.on_primary,
                   StrokeStyle{
                       .width = 3.0F,
                       .cap = StrokeCap::Round,
                       .join = StrokeJoin::Round,
                       .dash_pattern = {12.0F, 7.0F},
                       .dash_offset = 3.0F,
                   });

  paint.DrawBorder(
      {inset * 0.5F, inset * 0.5F, size.width - inset, size.height - inset},
      Color::Rgb(255, 255, 255, 0.32F),
      StrokeStyle{.width = 2.0F, .cap = StrokeCap::Round, .dash_pattern = {7.0F, 5.0F}},
      CornerRadii{12.0F});
  paint.DrawLine({inset, size.height * 0.18F}, {size.width - inset, size.height * 0.18F},
                 Color::Rgb(255, 255, 255, 0.54F),
                 StrokeStyle{.width = 4.0F, .cap = StrokeCap::Round, .dash_pattern = {0.0F, 10.0F}});

  Path highlight;
  highlight.MoveTo({size.width * 0.22F, size.height * 0.52F})
      .QuadraticTo({size.width * 0.50F, size.height * 0.18F}, {size.width * 0.78F, size.height * 0.48F});
  paint.PushPathClip(shape);
  paint.StrokePath(highlight, Color::Rgb(255, 255, 255, 0.60F),
                   StrokeStyle{.width = 8.0F, .cap = StrokeCap::Round, .join = StrokeJoin::Round});
  paint.PopClip();
}

} // namespace

[[huxerui::composable]]
View CanvasPreview(Study study) {
  const auto& theme = UseTheme();
  const auto started = UseState(false);
  Lifecycle([started] { started = true; });
  const bool animate = started && !theme.motion.reduced_motion;
  const AnimationPlayback loop{.iterations = std::nullopt};

  // Animate the recorded canvas as a whole. Only changing the drawing itself needs new commands.
  auto art = Canvas([study, colors = theme.colors](PaintContext& paint, Size size) {
    switch (study) {
    case Study::Taiji: PaintTaiji(paint, size, colors); break;
    case Study::Orbit: PaintOrbit(paint, size, colors); break;
    case Study::Path: PaintPathStudy(paint, size, colors); break;
    }
  }).With(Frame{.height = 248.0F});
  if (study == Study::Taiji) {
    const KeyframeSpec spin{8.5, {
        {0.0F, 0.0F, Easing::EaseIn},
        {3.0F / 8.5F, 2.0F / 9.0F, Easing::Linear},
        {5.5F / 8.5F, 7.0F / 9.0F, Easing::EaseOut},
        {1.0F, 1.0F, Easing::Linear},
    }};
    return std::move(art).With(Rotation(animate ? AnimateTo(6480.0F, spin, loop) : AnimateTo(0.0F, SnapSpec{})));
  }
  if (study == Study::Orbit) {
    const AnimationPlayback pulse{.iterations = std::nullopt, .repeat_mode = RepeatMode::Reverse};
    return std::move(art).With(
        Rotation(animate ? AnimateTo(-360.0F, TweenSpec{3.15, Easing::Linear}, loop) : AnimateTo(0.0F, SnapSpec{})),
        Scale(animate ? AnimateTo(1.035F, TweenSpec{1.05, Easing::EaseInOut}, pulse) : AnimateTo(1.0F, SnapSpec{}))
    );
  }
  return art;
}

} // namespace visual_effects
