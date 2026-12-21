#include <algorithm>
#include <numbers>
#include <utility>
#include <vector>

#include <huxerui/huxerui.h>
#include <visual_effects_resources.h>

#include "advanced_effects.h"
#include "spotlight_hover.h"

namespace visual_effects {

using namespace huxerui;

namespace {

ThemeDefinition EffectsTheme() {
  ThemeSpec theme = HuxerDarkThemeSpec();
  theme.colors.primary = Color::Rgb(196, 172, 255);
  theme.colors.on_primary = Color::White();
  theme.colors.background = Color::Rgb(7, 8, 13);
  theme.colors.surface = Color::Rgb(17, 20, 31);
  theme.colors.surface_container = Color::Rgb(24, 28, 43);
  theme.colors.on_surface = Color::Rgb(246, 244, 255);
  theme.colors.on_surface_variant = Color::Rgb(173, 177, 197);
  theme.colors.outline = Color::Rgb(255, 255, 255, 0.12F);
  theme.shapes.medium = 14.0F;
  theme.shapes.large = 28.0F;
  theme.motion.fast = 0.18;
  theme.motion.normal = 0.36;
  theme.interactions.focus_ring = FocusRing{Color::Rgb(211, 194, 255), 2.0F, 3.0F};

  ThemeDefinition definition = HuxerThemeDefinition(theme);
  const SpotlightHover spotlight;
  ButtonStyle button = ButtonStyle::Default();
  button.normal.background = Color::Rgb(31, 41, 55);
  button.label_style = TextStyle{Font::System(15.0F).WithWeight(FontWeight::SemiBold), Color::White()};
  button.disabled.background = Color::Rgb(31, 41, 55, 0.45F);
  button.disabled.foreground = Color::Rgb(255, 255, 255, 0.4F);
  button.padding = EdgeInsets::Symmetric(26.0F, 13.0F);
  button.minimum_height = 52.0F;
  button.normal.corner_radii = CornerRadii{spotlight.corner_radius};
  button.indication = Indication{
      .press = IndicationLayer{.fill = Color::Rgb(255, 255, 255, 0.1F)},
  };
  definition.Set(button);
  return definition;
}

View AmbientCanvas(bool active) {
  return Canvas([active](PaintContext& paint, Size size) {
    const Rect bounds{0.0F, 0.0F, size.width, size.height};
    paint.DrawRect(bounds, Color::Rgb(7, 8, 13));
    paint.DrawRect(
        bounds,
        RadialGradient{
            .center = {0.18F, 0.16F},
            .radius = {0.58F, 0.72F},
            .stops = {
                {0.0F, active ? Color::Rgb(242, 112, 89, 0.32F) : Color::Rgb(121, 87, 255, 0.34F)},
                {1.0F, Color::Transparent()},
            },
        }
    );
    paint.DrawRect(
        bounds,
        RadialGradient{
            .center = {0.82F, 0.78F},
            .radius = {0.52F, 0.68F},
            .stops = {
                {0.0F, active ? Color::Rgb(173, 100, 255, 0.3F) : Color::Rgb(255, 105, 180, 0.24F)},
                {1.0F, Color::Transparent()},
            },
        }
    );

    const Point center{size.width * 0.5F, size.height * 0.5F};
    const float orbit = std::min(size.width, size.height) * 0.31F;
    paint.DrawArc(
        center,
        orbit,
        -0.25F * std::numbers::pi_v<float>,
        1.45F * std::numbers::pi_v<float>,
        Color::Rgb(255, 255, 255, 0.09F),
        StrokeStyle{.width = 1.0F, .cap = StrokeCap::Round, .dash_pattern = {8.0F, 12.0F}}
    );
    paint.DrawCircle(
        {center.x + orbit * 0.7F, center.y - orbit * 0.72F},
        active ? 6.0F : 4.0F,
        active ? Color::Rgb(255, 198, 125, 0.9F) : Color::Rgb(205, 186, 255, 0.82F)
    );
  }).With(Semantics{.hidden = true});
}

View SpotlightPreview(State<bool> active, State<int> activation_count, SceneTransitionHandle scene) {
  return Column {
    SpotlightButton(
        active ? StringVariant(visual_effects::strings::button_active)
                     : StringVariant(visual_effects::strings::button_idle)
    )
        .OnClick([scene, active, activation_count] {
          scene.RunFromCurrentInteraction(
              Transition{CircularRevealTransition{}, TweenSpec{0.46, Easing::EaseInOut}},
              [active, activation_count] {
                active = !active;
                activation_count += 1;
              });
        })
        .With(Frame{.min_height = 74.0F}),
    Flow {
      Stack {}.With(
          Background(active ? Color::Rgb(255, 190, 104) : Color::Rgb(151, 117, 255)),
          CornerRadius(5.0F),
          Frame{.width = 10.0F, .height = 10.0F},
          Shadow{
              .color = active ? Color::Rgb(255, 190, 104, 0.5F) : Color::Rgb(151, 117, 255, 0.45F),
              .blur_radius = 12.0F,
          }
      ),
      Text(
          active ? StringVariant(visual_effects::strings::status_active)
                       : StringVariant(visual_effects::strings::status_idle)
      ).Style({Font::System(13.0F).WithWeight(FontWeight::Medium), Color::Rgb(173, 177, 197)}),
      Spacer(),
      Text::Format(visual_effects::strings::activation_count, activation_count)
          .Style({Font::System(12.0F), Color::Rgb(137, 142, 164)}),
    }.With(Spacing(10.0F), CrossAlign(CrossAxisAlignment::Center)),
  }.With(Spacing(16.0F), CrossAlign(CrossAxisAlignment::Stretch));
}

View GradientPreview() {
  return GradientGlowSurface(
      Stack {
        Column {
          Text(visual_effects::strings::gradient_preview_title)
              .Style({Font::System(15.0F).WithWeight(FontWeight::Bold), Color::White()}),
          Text(visual_effects::strings::gradient_preview_detail)
              .Style({Font::System(12.0F), Color::Rgb(181, 186, 207)}),
        }.With(Spacing(5.0F)),
      }.With(
          Padding(EdgeInsets::All(20.0F)),
          Frame{.height = 132.0F},
          Background(Color::Rgb(16, 19, 31)),
          CornerRadius(20.0F),
          Align(HorizontalAlignment::Center, VerticalAlignment::Center)
      )
  );
}

View ShimmerPreview() {
  return ShimmerSurface(
      Row {
        Stack {}.With(
            Background(Color::Rgb(83, 88, 111)),
            CornerRadius(24.0F),
            Frame{.width = 48.0F, .height = 48.0F}
        ),
        Column {
          Stack {}.With(
              Background(Color::Rgb(78, 83, 106)),
              CornerRadius(6.0F),
              Frame{.height = 12.0F}
          ),
          Stack {}.With(
              Background(Color::Rgb(63, 68, 90)),
              CornerRadius(5.0F),
              Frame{.width = 150.0F, .height = 10.0F}
          ),
          Stack {}.With(
              Background(Color::Rgb(63, 68, 90)),
              CornerRadius(5.0F),
              Frame{.width = 104.0F, .height = 10.0F}
          ),
        }.With(Spacing(9.0F), Grow()),
      }.With(
          Spacing(16.0F),
          Padding(EdgeInsets::All(22.0F)),
          Frame{.height = 132.0F},
          Background(Color::Rgb(34, 38, 57)),
          CornerRadius(18.0F),
          CrossAlign(CrossAxisAlignment::Center),
          Semantics{.hidden = true}
      )
  );
}

View ParticlePreview() {
  return ParticleFieldSurface(
      Stack {
        Column {
          Text(visual_effects::strings::particle_preview_title)
              .Style({Font::System(15.0F).WithWeight(FontWeight::Bold), Color::White()}),
          Text(visual_effects::strings::particle_preview_detail)
              .Style({Font::System(12.0F), Color::Rgb(195, 201, 225)}),
        }.With(Spacing(5.0F), CrossAlign(CrossAxisAlignment::Center)),
      }.With(
          Padding(EdgeInsets::All(20.0F)),
          Frame{.height = 150.0F},
          Background(LinearGradient{
              .start = {0.0F, 0.0F},
              .end = {1.0F, 1.0F},
              .stops = {
                  {0.0F, Color::Rgb(14, 17, 31)},
                  {1.0F, Color::Rgb(24, 29, 52)},
              },
          }),
          Border{.color = Color::Rgb(255, 255, 255, 0.12F)},
          CornerRadius(18.0F),
          Align(HorizontalAlignment::Center, VerticalAlignment::Center)
      )
  );
}

View OrbitPreview() {
  return Stack {
    OrbitLoader(),
  }.With(
      Frame{.height = 132.0F},
      Background(Color::Rgb(16, 20, 32)),
      Border{.color = Color::Rgb(255, 255, 255, 0.08F)},
      CornerRadius(18.0F),
      Align(HorizontalAlignment::Center, VerticalAlignment::Center)
  );
}

View AuroraPreview() {
  return LiquidAuroraSurface(
      Stack {
        Column {
          Text(visual_effects::strings::aurora_preview_title)
              .Style({Font::System(15.0F).WithWeight(FontWeight::Bold), Color::White()}),
          Text(visual_effects::strings::aurora_preview_detail)
              .Style({Font::System(12.0F), Color::Rgb(240, 239, 255)}),
        }.With(Spacing(5.0F), CrossAlign(CrossAxisAlignment::Center)),
      }.With(
          Padding(EdgeInsets::All(20.0F)),
          Frame{.height = 150.0F},
          Background(Color::Rgb(14, 17, 30)),
          Border{.color = Color::Rgb(255, 255, 255, 0.1F)},
          CornerRadius(18.0F),
          Align(HorizontalAlignment::Center, VerticalAlignment::Center)
      )
  );
}

struct Demo {
  StringResource label;
  StringResource title;
  StringResource description;
  View (*preview)();
};

[[huxerui::composable]]
View EffectsStage() {
  using namespace strings;
  const auto selected = UseState<std::size_t>(0);
  const auto active = UseState(false);
  const auto count = UseState(0);
  const auto scene = UseSceneTransition();
  const std::vector<Demo> demos{
      {study_spotlight, active ? spotlight_title_active : spotlight_title_idle, spotlight_description, nullptr},
      {study_gradient, gradient_title, gradient_description, GradientPreview},
      {study_shimmer, shimmer_title, shimmer_description, ShimmerPreview},
      {study_particles, particle_title, particle_description, ParticlePreview},
      {study_orbit, orbit_title, orbit_description, OrbitPreview},
      {study_aurora, aurora_title, aurora_description, AuroraPreview},
      {study_taiji, taiji_title, taiji_description, [] { return CanvasPreview(Study::Taiji); }},
      {study_canvas_orbit, canvas_orbit_title, canvas_orbit_description, [] { return CanvasPreview(Study::Orbit); }},
      {study_path, path_title, path_description, [] { return CanvasPreview(Study::Path); }},
  };
  const auto& demo = demos[selected];
  const auto& colors = UseTheme().colors;
  const std::size_t index = selected;
  // Mount one study at a time so inactive simulations stop requesting frames.
  View preview = demo.preview ? demo.preview() : SpotlightPreview(active, count, scene);
  return Stack {
    AmbientCanvas(active),
    ScrollView {
      Stack {
        Column {
          Text(page_eyebrow, TextRole::Label).With(Foreground(colors.primary)),
          Select(demos, index, [](const Demo& item) { return Text(item.label); })
              .OnChanged([selected](std::size_t next) { selected = next; }),
          Column {
            Text(demo.title, TextRole::Title),
            Text(demo.description).With(Foreground(colors.on_surface_variant)),
            std::move(preview).Key(index),
          }.With(
              Padding(20), Spacing(20), CrossAlign(CrossAxisAlignment::Stretch), Background(colors.surface),
              Border{colors.outline, 1.0F}, CornerRadius(22)
          ),
        }.With(Frame{.max_width = 620.0F}, Spacing(18), CrossAlign(CrossAxisAlignment::Stretch)),
      }.With(Padding(18), Align(HorizontalAlignment::Center, VerticalAlignment::Start)),
    }.With(ScrollBar()),
  }.With(Align(HorizontalAlignment::Stretch, VerticalAlignment::Stretch));
}

View ExampleApp() { return Theme(EffectsTheme(), EffectsStage()); }

} // namespace
} // namespace visual_effects

const huxerui::Application application{
    visual_effects::ExampleApp,
    {.window = {
        .title = "Visual Effects",
        .initial_size = {740.0F, 620.0F},
        .content_mode = huxerui::WindowContentMode::SafeArea,
    }}
};
