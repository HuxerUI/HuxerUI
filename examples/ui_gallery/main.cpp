#include <huxerui/huxerui.h>

#include <ui_gallery_resources.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace huxerui;

constexpr std::size_t overview_page = 0;
constexpr std::size_t actions_page = 1;
constexpr std::size_t selection_page = 2;
constexpr std::size_t pickers_page = 3;
constexpr std::size_t text_input_page = 4;
constexpr std::size_t feedback_page = 5;
constexpr std::size_t navigation_page = 6;
constexpr std::size_t content_page = 7;
constexpr std::size_t layout_page = 8;
constexpr std::size_t motion_page = 9;

constexpr float gallery_max_content_width = 1080.0F;
constexpr float gallery_grid_gap = 20.0F;
constexpr float gallery_min_column_width = 340.0F;

/// Marks a GalleryGrid child that spans every column.
struct GallerySpan {
  using Value = bool;
};

// Masonry columns keep short specimen cards from stretching across wide windows.
class GalleryGrid final : public Layout<GalleryGrid> {
public:
  using Layout::Layout;

  static LayoutResult Measure(LayoutContext& context, ViewNode& node, Constraints constraints) {
    const float available = constraints.HasBoundedWidth() ? constraints.max_width : gallery_max_content_width;
    const std::size_t columns = available >= gallery_min_column_width * 2.0F + gallery_grid_gap ? 2U : 1U;
    const float column_width =
        (available - gallery_grid_gap * static_cast<float>(columns - 1)) / static_cast<float>(columns);
    std::vector<float> heights(columns, 0.0F);
    LayoutResult result;
    bool placed = false;
    for (ViewNode& child : node.Children()) {
      placed = true;
      if (columns > 1 && child.LayoutValueOr<GallerySpan>(false)) {
        const float top = *std::max_element(heights.begin(), heights.end());
        const Size size = context.Measure(child, Constraints{.min_width = available, .max_width = available});
        result.Place(child, {0.0F, top});
        std::fill(heights.begin(), heights.end(), top + size.height + gallery_grid_gap);
        continue;
      }
      const auto shortest = std::min_element(heights.begin(), heights.end());
      const auto column = static_cast<float>(std::distance(heights.begin(), shortest));
      const Size size = context.Measure(child, Constraints{.min_width = column_width, .max_width = column_width});
      result.Place(child, {column * (column_width + gallery_grid_gap), *shortest});
      *shortest += size.height + gallery_grid_gap;
    }
    const float height = placed ? std::max(0.0F, *std::max_element(heights.begin(), heights.end()) - gallery_grid_gap)
                                : 0.0F;
    return result.SetSize(constraints.Constrain({available, height}));
  }
};

// Caps the readable content width and centers it inside wider viewports.
class GalleryCentered final : public Layout<GalleryCentered> {
public:
  using Layout::Layout;

  static LayoutResult Measure(LayoutContext& context, ViewNode& node, Constraints constraints) {
    const float available = constraints.HasBoundedWidth() ? constraints.max_width : gallery_max_content_width;
    const float width = std::min(available, gallery_max_content_width);
    LayoutResult result;
    float height = 0.0F;
    for (ViewNode& child : node.Children()) {
      const Size size = context.Measure(child, Constraints{.min_width = width, .max_width = width});
      result.Place(child, {(available - width) * 0.5F, 0.0F});
      height = std::max(height, size.height);
    }
    return result.SetSize(constraints.Constrain({available, height}));
  }
};

struct GalleryLiftTransition {
  float distance = 32.0F;

  TransitionFrame Evaluate(const TransitionContext& context) const {
    const float progress = std::clamp(context.progress, 0.0F, 1.0F);
    TransitionFrame frame = FadeTransition{}.Evaluate(context);
    frame.incoming.transform.translate_y = distance * (1.0F - progress);
    frame.incoming.clip = ClipShape::Rectangle(context.bounds);
    return frame;
  }

  bool operator==(const GalleryLiftTransition&) const = default;
};

const char* PageName(std::size_t page) {
  switch (page) {
  case overview_page:
    return "Overview";
  case actions_page:
    return "Actions";
  case selection_page:
    return "Selection";
  case pickers_page:
    return "Pickers";
  case text_input_page:
    return "Text input";
  case feedback_page:
    return "Feedback";
  case navigation_page:
    return "Navigation";
  case content_page:
    return "Content";
  case layout_page:
    return "Layout";
  case motion_page:
    return "Motion";
  default:
    return "Overview";
  }
}

View Tag(std::string label, Color color) {
  Color fill = color;
  fill.alpha *= 0.12F;
  return Text(std::move(label), TextRole::Label).With(
      Padding(EdgeInsets::Symmetric(10.0F, 5.0F)),
      Background(fill),
      Foreground(color),
      CornerRadius(8.0F)
  );
}

constexpr float pi = std::numbers::pi_v<float>;
constexpr float circle_kappa = 0.55228475F;

Color WithAlpha(Color color, float alpha) {
  color.alpha = alpha;
  return color;
}

[[huxerui::composable]]
View PagerPreviewPage(std::string eyebrow, std::string title, Color accent) {
  const ThemeSpec& theme = UseTheme();
  auto activity = UseState<std::size_t>(0);
  return Column {
    Text(std::move(eyebrow), TextRole::Label).With(Foreground(accent)),
    Text(std::move(title), TextRole::Title),
    Spacer(),
    Row {
      Text::Format("Local state: {}", activity).With(Foreground(theme.colors.on_surface_variant)),
      Spacer(),
      Button("Increment").OnClick([activity] { activity += 1; }),
    }.With(CrossAlign(CrossAxisAlignment::Center)),
  }.With(
      Padding(theme.spacing.medium),
      Spacing(theme.spacing.extra_small),
      Background(WithAlpha(accent, 0.10F)),
      Border{WithAlpha(accent, 0.24F), 1.0F},
      CornerRadius(theme.shapes.large),
      CrossAlign(CrossAxisAlignment::Stretch)
  );
}

Path CirclePath(Point center, float radius) {
  const float control = radius * circle_kappa;
  return Path{}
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

void PaintOrbit(PaintContext& paint, Size size, const ColorScheme& colors) {
  const float extent = std::min(size.width, size.height);
  if (extent <= 0.0F) {
    return;
  }
  const Point center{size.width * 0.5F, size.height * 0.5F};
  const float radius = extent * 0.34F;
  const Path field = CirclePath(center, radius);

  paint.DrawPathShadow(field, Color::Rgb(0, 0, 0, 0.28F), {}, radius * 0.14F);
  paint.FillPath(field, colors.inverse_surface);
  paint.DrawArc(center, radius * 0.70F, -pi * 0.10F, pi * 1.28F, colors.primary,
                StrokeStyle{.width = radius * 0.055F, .cap = StrokeCap::Round});
  paint.DrawArc(center, radius * 0.46F, pi * 0.80F, pi * 1.12F, colors.secondary_container,
                StrokeStyle{.width = radius * 0.045F, .cap = StrokeCap::Round});
  paint.DrawArc(center, radius * 0.86F, pi * 0.58F, pi * 0.58F, colors.inverse_on_surface,
                StrokeStyle{.width = radius * 0.025F, .cap = StrokeCap::Round});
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
}

void PaintDataGraphic(PaintContext& paint, Size size, const ColorScheme& colors, float progress) {
  const Rect bounds{0.0F, 0.0F, size.width, size.height};
  const float inset = 22.0F;
  const float baseline = size.height - inset;
  const float right = size.width - inset;
  const float final_y = inset + (1.0F - progress) * (size.height - inset * 2.0F);

  paint.DrawRect(
      bounds,
      LinearGradient{
          .start = {0.0F, 0.0F},
          .end = {1.0F, 1.0F},
          .stops = {
              {0.0F, colors.surface_container_high},
              {1.0F, colors.surface_container_low},
          },
      },
      CornerRadii{18.0F}
  );
  for (float fraction : {0.25F, 0.5F, 0.75F}) {
    const float y = inset + (size.height - inset * 2.0F) * fraction;
    paint.DrawLine({inset, y}, {right, y}, WithAlpha(colors.on_surface_variant, 0.18F),
                   StrokeStyle{.width = 1.0F});
  }

  Path line;
  line.MoveTo({inset, baseline * 0.72F})
      .CubicTo(
          {size.width * 0.22F, size.height * 0.25F},
          {size.width * 0.33F, size.height * 0.82F},
          {size.width * 0.48F, size.height * 0.46F}
      )
      .CubicTo(
          {size.width * 0.64F, size.height * 0.08F},
          {size.width * 0.78F, size.height * 0.72F},
          {right, final_y}
      );
  Path area = line;
  area.LineTo({right, baseline}).LineTo({inset, baseline}).Close();

  paint.PushPathClip(area);
  paint.DrawRect(
      bounds,
      LinearGradient{
          .start = {0.0F, 0.0F},
          .end = {0.0F, 1.0F},
          .stops = {
              {0.0F, WithAlpha(colors.primary, 0.62F)},
              {1.0F, WithAlpha(colors.primary, 0.05F)},
          },
      }
  );
  paint.PopClip();
  paint.StrokePath(line, colors.primary,
                   StrokeStyle{.width = 4.0F, .cap = StrokeCap::Round, .join = StrokeJoin::Round});
  paint.DrawCircle({right, final_y}, 7.0F, colors.background);
  paint.DrawCircle({right, final_y}, 4.0F, colors.primary);
}

void PaintPathStudy(PaintContext& paint, Size size, const ColorScheme& colors) {
  const float inset = std::min(size.width, size.height) * 0.10F;
  Path shape;
  shape.MoveTo({inset, size.height * 0.66F})
      .CubicTo(
          {size.width * 0.20F, -8.0F},
          {size.width * 0.72F, size.height + 8.0F},
          {size.width - inset, size.height * 0.34F}
      )
      .LineTo({size.width - inset, size.height - inset})
      .LineTo({inset, size.height - inset})
      .Close();

  paint.DrawPathShadow(shape, Color::Rgb(0, 0, 0, 0.24F), {}, 18.0F);
  paint.PushPathClip(shape);
  paint.DrawRect(
      {0.0F, 0.0F, size.width, size.height},
      RadialGradient{
          .center = {0.28F, 0.22F},
          .radius = {0.85F, 1.10F},
          .stops = {
              {0.0F, colors.secondary_container},
              {0.56F, colors.primary},
              {1.0F, colors.inverse_surface},
          },
      }
  );
  paint.PushTransform(Transform2D{1.0F, 0.0F, 0.0F, 1.0F, size.width * 0.04F, 0.0F});
  paint.StrokePath(
      Path{}
          .MoveTo({size.width * 0.20F, size.height * 0.53F})
          .QuadraticTo({size.width * 0.50F, size.height * 0.16F}, {size.width * 0.76F, size.height * 0.47F}),
      Color::Rgb(255, 255, 255, 0.64F),
      StrokeStyle{.width = 9.0F, .cap = StrokeCap::Round, .join = StrokeJoin::Round}
  );
  paint.PopTransform();
  paint.PopClip();
  paint.StrokePath(shape,
                   LinearGradient{
                       .start = {0.0F, 0.0F},
                       .end = {1.0F, 0.0F},
                       .stops = {{0.0F, colors.on_primary}, {1.0F, colors.secondary_container}},
                   },
                   StrokeStyle{.width = 2.0F, .cap = StrokeCap::Round, .join = StrokeJoin::Round});
}

[[huxerui::composable]]
View OrbitCanvasPreview() {
  const ThemeSpec& theme = UseTheme();
  auto started = UseState(false);
  Lifecycle([started] { started = true; });
  const ColorScheme colors = theme.colors;
  const bool animated = started && !theme.motion.reduced_motion;
  return Canvas([colors](PaintContext& paint, Size size) { PaintOrbit(paint, size, colors); })
      .With(
          Grow(),
          Rotation(
              animated
                  ? AnimateTo(
                        -360.0F,
                        TweenSpec{3.15, Easing::Linear},
                        AnimationPlayback{.iterations = std::nullopt}
                    )
                  : AnimateTo(0.0F, SnapSpec{})
          )
      );
}

[[huxerui::composable]]
View DataCanvasPreview() {
  const ThemeSpec& theme = UseTheme();
  auto progress = UseState(0.68F);
  const ColorScheme colors = theme.colors;
  const float value = progress;
  return Column {
    Canvas([colors, value](PaintContext& paint, Size size) { PaintDataGraphic(paint, size, colors, value); })
        .With(Grow()),
    Row {
      Slider(progress).OnChanged([progress](float next) { progress = next; }),
      Text::Format("{}%", static_cast<int>(value * 100.0F)),
    }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Center)),
  }.With(Spacing(theme.spacing.small), CrossAlign(CrossAxisAlignment::Stretch));
}

[[huxerui::composable]]
View PathCanvasPreview() {
  const ColorScheme colors = UseTheme().colors;
  return Canvas([colors](PaintContext& paint, Size size) { PaintPathStudy(paint, size, colors); }).With(Grow());
}

[[huxerui::composable]]
View CanvasStudio() {
  const ThemeSpec& theme = UseTheme();
  auto selected = UseState<std::size_t>(0);
  return Column {
    SegmentedButton({"Orbit", "Data", "Path"}, selected)
        .OnChanged([selected](std::size_t index) { selected = index; }),
    IndexedPages(
        {
            OrbitCanvasPreview(),
            DataCanvasPreview(),
            PathCanvasPreview(),
        },
        selected
    ).With(
        Frame{.height = 280.0F},
        Padding(theme.spacing.small),
        Background(theme.colors.surface_container),
        CornerRadius(theme.shapes.large)
    ),
  }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Stretch));
}

[[huxerui::composable]]
View GallerySurface(View content) {
  const ThemeSpec& theme = UseTheme();
  return View(content).With(
      Background(theme.colors.surface_container_low),
      CornerRadius(theme.shapes.extra_large),
      UseEnvironment<SurfaceStyle>()
  );
}

[[huxerui::composable]]
View GallerySection(const char* title, const char* description, View content, bool wide = false) {
  const ThemeSpec& theme = UseTheme();
  View card = GallerySurface(
      Column {
        Column {
          Text(title, TextRole::Title).With(FontSize(15.5F)),
          Text(description).With(FontSize(13.0F), Foreground(theme.colors.on_surface_variant)),
        }.With(Spacing(4.0F), CrossAlign(CrossAxisAlignment::Stretch)),
        std::move(content),
      }.With(
          Padding(EdgeInsets::All(22.0F)),
          Spacing(20.0F),
          CrossAlign(CrossAxisAlignment::Stretch)
      )
  );
  if (wide) {
    return std::move(card).LayoutValue<GallerySpan>(true);
  }
  return card;
}

[[huxerui::composable]]
View GallerySectionWide(const char* title, const char* description, View content) {
  return GallerySection(title, description, std::move(content), true);
}

[[huxerui::composable]]
View ActionsDemo() {
  const ThemeSpec& theme = UseTheme();
  const auto clipboard = UseApplication().Clipboard();
  auto chip_selected = UseState(false);
  return GalleryGrid {
    GallerySection(
        "Buttons",
        "Typed click events, indication, focus, disabled state, and tooltips.",
        Flow {
          Button("Copy HuxerUI")
              .OnClick([clipboard] { clipboard->WriteText("HuxerUI"); })
              .With(Enabled(clipboard->SupportsSynchronousText())),
          Button("Disabled").OnClick([] {}).With(Enabled(false)),
          IconButton(ui_gallery::images::link, "Open link").OnClick([] {}).With(Tooltip("Open link")),
          IconButton(ui_gallery::images::lock, "Unavailable secure action")
              .OnClick([] {})
              .With(Enabled(false), Tooltip("Secure actions are unavailable")),
        }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Center))
    ),
    GallerySection(
        "Chips",
        "Action and selectable chips that follow the active Theme.",
        Flow {
          Chip(ui_gallery::images::list, "Action").OnClick([] {}),
          Chip(chip_selected ? "Selected" : "Selectable", chip_selected)
              .OnChanged([chip_selected](bool selected) { chip_selected = selected; }),
          Chip("Disabled", false).OnChanged([](bool) {}).With(Enabled(false)),
        }.With(Spacing(theme.spacing.small), CrossAlign(CrossAxisAlignment::Center))
    ),
    GallerySection(
        "Pointer cursors",
        "Hover each region to preview portable cursors.",
        Flow {
          Tag("Hand", theme.colors.primary).With(PointerCursor(PointerCursorKind::Hand)),
          Tag("Crosshair", theme.colors.primary).With(PointerCursor(PointerCursorKind::Crosshair)),
          Tag("Grab", theme.colors.primary).With(PointerCursor(PointerCursorKind::Grab)),
          Tag("Horizontal resize", theme.colors.primary)
              .With(PointerCursor(PointerCursorKind::ResizeHorizontal)),
        }.With(Spacing(theme.spacing.small), CrossAlign(CrossAxisAlignment::Center))
    ),
  }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Stretch));
}

[[huxerui::composable]]
View SelectionDemo() {
  const ThemeSpec& theme = UseTheme();
  auto checkbox_checked = UseState(true);
  auto radio_choice = UseState(0);
  auto switch_checked = UseState(false);
  auto segment = UseState<std::size_t>(0);
  auto tab = UseState<std::size_t>(0);
  auto density = UseState<std::size_t>(1);
  auto value = UseState(0.35F);
  auto range_start = UseState(20.0F);
  auto range_end = UseState(80.0F);
  auto font_size = UseState(16.0);
  auto scale_percent = UseState(100.0);
  const std::vector<std::string> density_options{"Compact", "Comfortable", "Spacious"};

  return GalleryGrid {
    GallerySection(
        "Toggles",
        "Checkbox, RadioButton, and Switch with controlled values.",
        Column {
          Flow {
            Checkbox(checkbox_checked ? "Checked" : "Unchecked", checkbox_checked)
                .OnChanged([checkbox_checked](bool checked) { checkbox_checked = checked; }),
            Switch(switch_checked ? "On" : "Off", switch_checked)
                .OnChanged([switch_checked](bool checked) { switch_checked = checked; }),
          }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Center)),
          Flow {
            RadioButton("Option A", radio_choice == 0).OnChanged([radio_choice](bool selected) {
              if (selected) {
                radio_choice = 0;
              }
            }),
            RadioButton("Option B", radio_choice == 1).OnChanged([radio_choice](bool selected) {
              if (selected) {
                radio_choice = 1;
              }
            }),
          }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Center)),
        }.With(Spacing(theme.spacing.small), CrossAlign(CrossAxisAlignment::Stretch))
    ),
    GallerySection(
        "Grouped selection",
        "SegmentedButton, Tabs, and Select.",
        Column {
          SegmentedButton(
              {
                  SegmentedButtonItem("Day"),
                  SegmentedButtonItem(ui_gallery::images::list, "Week"),
                  SegmentedButtonItem::IconOnly(ui_gallery::images::grid, "Month"),
              },
              segment
          ).OnChanged([segment](std::size_t index) { segment = index; }),
          Tabs(
              {
                  TabItem(ui_gallery::images::content, "Overview"),
                  TabItem(ui_gallery::images::feedback, "Activity"),
                  std::move(TabItem("Disabled")).Enabled(false),
              },
              tab
          ).OnChanged([tab](std::size_t index) { tab = index; }),
          Select(density_options, density, [](const std::string& label) {
            return Text(label).Key(label);
          }).Label("Density")
            .OnChanged([density](std::size_t index) { density = index; }),
          Text::Format(
              "Selected segment: {} · selected tab: {} · density: {}",
              segment + 1, tab + 1, density_options[density]
          ),
        }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Stretch))
    ),
    GallerySection(
        "Continuous value",
        "Slider and RangeSlider with step and separation.",
        Column {
          Row {
            Slider(value).Step(0.05F).OnChanged([value](float next) { value = next; }),
            Text::Format("{}%", static_cast<int>(value * 100.0F)),
          }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Center)),
          Row {
            RangeSlider(range_start, range_end)
                .Range(0.0F, 100.0F)
                .Step(5.0F)
                .MinSeparation(10.0F)
                .OnChanged([range_start, range_end](float start, float end) {
                  range_start = start;
                  range_end = end;
                }),
            Text::Format("{} - {}", static_cast<int>(float{range_start}), static_cast<int>(float{range_end})),
          }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Center)),
        }.With(Spacing(theme.spacing.small))
    ),
    GallerySection(
        "Numeric stepper",
        "SpinBox with stepping, keyboard input, and affixes.",
        Flow {
          SpinBox(font_size)
              .Label("Font size")
              .Range(8.0, 72.0)
              .Step(1.0)
              .Decimals(0)
              .Suffix("px")
              .OnChanged([font_size](double next) { font_size = next; })
              .With(Frame{.width = 160.0F}),
          SpinBox(scale_percent)
              .Label("Zoom")
              .Range(25.0, 400.0)
              .Step(5.0)
              .Decimals(0)
              .Suffix("%")
              .ButtonPlacement(SpinBoxButtonPlacement::Split)
              .OnChanged([scale_percent](double next) { scale_percent = next; })
              .With(Frame{.width = 180.0F}),
        }.With(Spacing(theme.spacing.medium))
    ),
  }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Stretch));
}

[[huxerui::composable]]
View PickersDemo() {
  const ThemeSpec& theme = UseTheme();
  auto date = UseState(
      std::chrono::year_month_day{std::chrono::year{2026}, std::chrono::September, std::chrono::day{4}}
  );
  auto time = UseState(std::chrono::minutes{13 * 60 + 30});

  return GalleryGrid {
    GallerySectionWide(
        "Date and time",
        "Localized DatePicker and TimePicker sharing one controlled value.",
        Flow {
          ProvideEnvironment(
              Locale::FromLanguageTag("en-US"),
              Column {
                Text("English (United States)", TextRole::Label),
                DatePicker(date)
                    .Range(
                        std::chrono::year_month_day{
                            std::chrono::year{2026},
                            std::chrono::January,
                            std::chrono::day{1},
                        },
                        std::chrono::year_month_day{
                            std::chrono::year{2026},
                            std::chrono::December,
                            std::chrono::day{31},
                        }
                    )
                    .Label("Travel date")
                    .OnChanged([date](std::chrono::year_month_day next) { date = next; }),
                TimePicker(time)
                    .Step(std::chrono::minutes{5})
                    .Label("Departure time")
                    .OnChanged([time](std::chrono::minutes next) { time = next; }),
              }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Start))
          ),
          ProvideEnvironment(
              Locale::FromLanguageTag("zh-CN"),
              Column {
                Text("\xE7\xAE\x80\xE4\xBD\x93\xE4\xB8\xAD\xE6\x96\x87", TextRole::Label),
                DatePicker(date)
                    .Range(
                        std::chrono::year_month_day{
                            std::chrono::year{2026},
                            std::chrono::January,
                            std::chrono::day{1},
                        },
                        std::chrono::year_month_day{
                            std::chrono::year{2026},
                            std::chrono::December,
                            std::chrono::day{31},
                        }
                    )
                    .Label("\xE5\x87\xBA\xE8\xA1\x8C\xE6\x97\xA5\xE6\x9C\x9F")
                    .OnChanged([date](std::chrono::year_month_day next) { date = next; }),
                TimePicker(time)
                    .Step(std::chrono::minutes{5})
                    .Label("\xE5\x87\xBA\xE5\x8F\x91\xE6\x97\xB6\xE9\x97\xB4")
                    .OnChanged([time](std::chrono::minutes next) { time = next; }),
              }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Start))
          ),
        }.With(Spacing(theme.spacing.large), CrossAlign(CrossAxisAlignment::Start))
    ),
  }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Stretch));
}

[[huxerui::composable]]
View TextInputDemo() {
  const ThemeSpec& theme = UseTheme();
  auto repository_url = UseState(TextEditingValue::FromText("https://github.com/HuxerUI/HuxerUI"));
  auto display_name = UseState(TextEditingValue::FromText("HuxerUI"));
  auto password = UseState(TextEditingValue::FromText(""));
  auto password_visible = UseState(false);
  auto message = UseState(TextEditingValue::FromText(""));
  auto city_query = UseState(TextEditingValue::FromText(""));
  const bool password_is_visible = password_visible;
  const auto password_visibility_icon =
      password_is_visible ? ui_gallery::images::visibility_off : ui_gallery::images::visibility;
  const char* password_visibility_label = password_is_visible ? "Hide password" : "Show password";
  const std::vector<std::string> cities{"Amsterdam", "Berlin", "London", "Paris", "Tokyo"};
  const std::string& query = city_query->text;
  std::vector<std::string> matching_cities;
  std::ranges::copy_if(cities, std::back_inserter(matching_cities), [&query](const std::string& city) {
    return city.find(query) != std::string::npos;
  });

  return GalleryGrid {
    GallerySection(
        "Field variants",
        "Outlined, standard, secure, and validated fields.",
        Column {
          TextField(display_name)
              .Align(TextAlign::Center)
              .Label("Display name")
              .Placeholder("Your name")
              .OnChanged([display_name](const TextEditingValue& value) { display_name = value; }),
          TextField(repository_url)
              .Label("HTTPS URL")
              .Placeholder("https://github.com/owner/repo")
              .LeadingIcon(ui_gallery::images::link)
              .Variant(TextFieldVariant::Standard)
              .OnChanged([repository_url](const TextEditingValue& value) { repository_url = value; }),
          TextField(password)
              .Secure(!password_is_visible)
              .MaxLength(64)
              .Label("Password")
              .Placeholder("Enter password")
              .LeadingIcon(ui_gallery::images::lock)
              .TrailingIcon(password_visibility_icon, password_visibility_label)
              .Variant(TextFieldVariant::Outlined)
              .Validation(Validate(password->text, Required("Password is required")))
              .OnTrailingIconClick([password_visible] { password_visible = !password_visible; })
              .OnChanged([password](const TextEditingValue& value) { password = value; }),
        }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Stretch))
    ),
    GallerySection(
        "Editable suggestions",
        "ComboBox with application-owned filtering.",
        ComboBox(city_query, matching_cities)
            .Label("City")
            .Placeholder("Filter cities")
            .EmptyContent([] { return Text("No matching cities").With(Padding(12.0F)); })
            .OnChanged([city_query](const TextEditingValue& value) { city_query = value; })
            .OnSelected([city_query](std::size_t, const TextEditingValue& value) { city_query = value; })
    ),
    GallerySection(
        "Multiline editing",
        "Line limits and maximum length.",
        TextField(message)
            .LineLimits(TextFieldLineLimits::MultiLine(3, 5))
            .MaxLength(240)
            .Label("Message")
            .Placeholder("Write a message")
            .LeadingIcon(ui_gallery::images::message)
            .Variant(TextFieldVariant::Outlined)
            .OnChanged([message](const TextEditingValue& value) { message = value; })
    ),
  }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Stretch));
}

[[huxerui::composable]]
View GalleryDialogCard(State<bool> visible) {
  const ThemeSpec& theme = UseTheme();
  const DialogStyle& style = UseEnvironment<DialogStyle>();
  return Column {
    Text("Declarative dialog", TextRole::Title),
    Text("The Dialog retained modifier follows application state."),
    Button("Close").OnClick([visible] { visible = false; }),
  }.With(
      Frame{.min_width = style.minimum_width, .max_width = style.maximum_width},
      Padding(theme.spacing.large),
      Spacing(theme.spacing.medium),
      style.surface
  );
}

[[huxerui::composable]]
View GalleryBottomSheet(BottomSheetContext bottom_sheet) {
  const ThemeSpec& theme = UseTheme();
  return Column {
    Text("Bottom sheet", TextRole::Title),
    Text("Drag the handle or use the action below to dismiss this sheet."),
    Button("Close").OnClick([bottom_sheet] { bottom_sheet.Dismiss(); }),
  }.With(Padding(theme.spacing.large), Spacing(theme.spacing.medium));
}

[[huxerui::composable]]
View GalleryPopup(PopupContext popup) {
  const ThemeSpec& theme = UseTheme();
  return Column {
    Text("Anchored popup", TextRole::Title),
    Text("Popup placement follows the final bounds of its anchor."),
    Button("Close").OnClick([popup] { popup.Dismiss(); }),
  }.With(
      Frame{.min_width = 240.0F},
      Padding(theme.spacing.medium),
      Spacing(theme.spacing.small),
      Background(theme.colors.surface_container_high),
      CornerRadius(theme.shapes.large)
  );
}

[[huxerui::composable]]
View FeedbackDemo(MenuHandle menu) {
  const ThemeSpec& theme = UseTheme();
  auto progress = UseState(0.35F);
  auto declarative_dialog_visible = UseState(false);
  auto toast = UseToast();
  auto dialog = UseDialog();
  auto bottom_sheet = UseBottomSheet();
  auto popup = UsePopup();
  auto popup_target = UseViewHandle();
  auto menu_target = UseViewHandle();

  return GalleryGrid {
    Text(
        "Right-click anywhere on this page, or press Shift+F10, to open the context menu.",
        TextRole::Label
    ).With(
        Padding(EdgeInsets::Symmetric(theme.spacing.medium, 12.0F)),
        Foreground(theme.colors.on_secondary_container),
        Background(theme.colors.secondary_container),
        CornerRadius(theme.shapes.large)
    ).LayoutValue<GallerySpan>(true),
    GallerySection(
        "Progress",
        "Determinate and indeterminate indicators.",
        Column {
          Flow {
            ProgressCircle(),
            Text("Indeterminate"),
            ProgressCircle(progress),
            Text::Format("{}%", static_cast<int>(progress * 100.0F)),
            Button("Advance").OnClick([progress] {
              progress.Update([](float& value) { value = value >= 0.95F ? 0.15F : value + 0.2F; });
            }),
          }.With(Spacing(theme.spacing.small), CrossAlign(CrossAxisAlignment::Center)),
          Row {
            ProgressBar(),
            Text("Indeterminate"),
          }.With(Spacing(theme.spacing.small), CrossAlign(CrossAxisAlignment::Center)),
          Row {
            ProgressBar(progress),
            Text::Format("{}%", static_cast<int>(progress * 100.0F)),
          }.With(Spacing(theme.spacing.small), CrossAlign(CrossAxisAlignment::Center)),
        }.With(Spacing(theme.spacing.small), CrossAlign(CrossAxisAlignment::Stretch))
    ),
    GallerySection(
        "Window-level presentation",
        "Toast, Dialog, and BottomSheet layers.",
        Flow {
          Button("Show toast").OnClick([toast] { toast.Show("Changes saved"); }),
          Button("Open alert").OnClick([dialog] {
            dialog.Show("Save changes?", "The current document has unsaved changes.", "Save", "Cancel");
          }),
          Button("Open declarative dialog").OnClick([declarative_dialog_visible] {
            declarative_dialog_visible = true;
          }),
          Button("Open bottom sheet").OnClick([bottom_sheet] { bottom_sheet.Show(GalleryBottomSheet); }),
        }.With(Spacing(theme.spacing.small), CrossAlign(CrossAxisAlignment::Center))
    ),
    GallerySection(
        "Anchored presentation",
        "Popup and Menu anchored to a view or point.",
        Flow {
          Button("Show popup").With(popup_target).OnClick([popup, popup_target] {
            popup.Show(popup_target, GalleryPopup);
          }),
          Button("Show menu").With(menu_target).OnClick([menu, menu_target] {
            menu.Show(menu_target, {
                MenuItem(ui_gallery::images::content, "Open", [] {}),
                MenuItem("Duplicate", [] {}),
                MenuItem(
                    "Move to",
                    {
                        MenuItem("Archive", [] {}),
                        MenuItem("Trash", [] {}),
                    }
                ),
                MenuSection{},
                std::move(MenuItem("Delete", [] {})).Enabled(false),
            });
          }),
        }.With(Spacing(theme.spacing.small), CrossAlign(CrossAxisAlignment::Center))
    ),
  }.With(
      Spacing(theme.spacing.medium),
      CrossAlign(CrossAxisAlignment::Stretch),
      Dialog {
          .visible = declarative_dialog_visible,
          .content = [declarative_dialog_visible] { return GalleryDialogCard(declarative_dialog_visible); },
          .dismiss_on_outside_press = true,
          .dismiss_on_cancel = true,
          .on_dismiss_request = [declarative_dialog_visible] { declarative_dialog_visible = false; },
      }
  );
}

[[huxerui::composable]]
View GalleryStackDetails() {
  const ThemeSpec& theme = UseTheme();
  const NavigationController navigation = UseNavigation();
  const TransitionSpec enter{GalleryLiftTransition{}, TweenSpec{theme.motion.normal}};
  return Column {
    Text("Details", TextRole::Title),
    Text::Format("Retained stack depth: {}", navigation.Depth()),
    Button("Back").OnClick([navigation] { navigation.Pop(); }),
  }.With(
      Padding(theme.spacing.medium),
      Spacing(theme.spacing.small),
      Background(theme.colors.surface_container),
      PageTransition{enter, enter.Reversed(), enter}
  );
}

[[huxerui::composable]]
View GalleryStackRoot() {
  const ThemeSpec& theme = UseTheme();
  const NavigationController navigation = UseNavigation();
  return Column {
    Text("Root destination", TextRole::Title),
    Text::Format("Retained stack depth: {}", navigation.Depth()),
    Button("Push details").OnClick([navigation] { navigation.Push(GalleryStackDetails); }),
  }.With(
      Padding(theme.spacing.medium),
      Spacing(theme.spacing.small),
      Background(theme.colors.surface_container)
  );
}

[[huxerui::composable]]
View NavigationDemo() {
  const ThemeSpec& theme = UseTheme();
  auto destination = UseState<std::size_t>(0);
  auto trail_depth = UseState<std::size_t>(5);
  const std::vector<BreadcrumbItem> full_trail{
      BreadcrumbItem(ui_gallery::images::actions, "Workspace"),
      BreadcrumbItem("Projects"),
      BreadcrumbItem(ui_gallery::images::content, "HuxerUI"),
      BreadcrumbItem("Components"),
      BreadcrumbItem("Breadcrumb"),
  };
  const std::size_t depth = std::clamp<std::size_t>(trail_depth, 1, full_trail.size());
  std::vector<BreadcrumbItem> active_trail(full_trail.begin(), full_trail.begin() + static_cast<std::ptrdiff_t>(depth));

  return GalleryGrid {
    GallerySectionWide(
        "Breadcrumb",
        "Hierarchical trails that collapse into an overflow menu.",
        Column {
          Breadcrumb(active_trail)
              .Label("Workspace path")
              .OnSelected([trail_depth](std::size_t index) { trail_depth = index + 1; }),
          Breadcrumb(full_trail)
              .MaxVisibleItems(3)
              .Separator("/")
              .Label("Collapsed path")
              .OnSelected([trail_depth](std::size_t index) { trail_depth = index + 1; }),
          Row {
            Text::Format("Current depth: {} of {}", depth, full_trail.size())
                .With(Foreground(theme.colors.on_surface_variant)),
            Spacer(),
            Button("Reset path")
                .OnClick([trail_depth, full_size = full_trail.size()] { trail_depth = full_size; })
                .With(Enabled(depth < full_trail.size())),
          }.With(CrossAlign(CrossAxisAlignment::Center)),
        }.With(Spacing(theme.spacing.small), CrossAlign(CrossAxisAlignment::Stretch))
    ),
    GallerySectionWide(
        "Destination selection",
        "NavigationBar with a controlled destination.",
        Column {
          NavigationBar(
              {
                  NavigationItem(ui_gallery::images::actions, "Home"),
                  NavigationItem(ui_gallery::images::content, "Library"),
                  NavigationItem(ui_gallery::images::feedback, "Activity"),
              },
              destination
          ).OnChanged([destination](std::size_t index) { destination = index; }),
          Text::Format("Selected destination: {}", destination + 1),
        }.With(Spacing(theme.spacing.small), CrossAlign(CrossAxisAlignment::Stretch))
    ),
    GallerySection(
        "History navigation",
        "NavigationStack with retained push and pop history.",
        NavigationStack(GalleryStackRoot).With(Frame{.height = 180.0F})
    ),
  }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Stretch));
}

[[huxerui::composable]]
View ContentDemo() {
  const ThemeSpec& theme = UseTheme();
  return GalleryGrid {
    GallerySection(
        "Text and selection",
        "Theme text roles inside a SelectionArea.",
        SelectionArea(
            Column {
              Text("Title role", TextRole::Title),
              Text("Body role supports selectable application content."),
              Text("Label role", TextRole::Label).With(Foreground(theme.colors.on_surface_variant)),
            }.With(Spacing(theme.spacing.small))
        )
    ),
    GallerySection(
        "Images",
        "Vector resources with fitting and tint.",
        Flow {
          Image(ui_gallery::images::content)
              .Fit(ImageFit::Contain)
              .Tint(theme.colors.primary)
              .With(Frame{.width = 72.0F, .height = 72.0F}),
          Image(ui_gallery::images::motion)
              .Fit(ImageFit::Contain)
              .Tint(theme.colors.error)
              .With(Frame{.width = 72.0F, .height = 72.0F}),
          Image(ui_gallery::images::grid)
              .Fit(ImageFit::Contain)
              .Tint(theme.colors.on_secondary_container)
              .With(
                  Frame{.width = 72.0F, .height = 72.0F},
                  Padding(18.0F),
                  Background(theme.colors.secondary_container),
                  CornerRadius(theme.shapes.large)
              ),
        }.With(Spacing(theme.spacing.large), CrossAlign(CrossAxisAlignment::Center))
    ),
    GallerySectionWide(
        "Canvas studio",
        "Paths, clipping, shadows, transforms, and animation.",
        CanvasStudio()
    ),
  }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Stretch));
}

[[huxerui::composable]]
View LayoutDemo() {
  const ThemeSpec& theme = UseTheme();
  auto preview_page = UseState<std::size_t>(0);
  return GalleryGrid {
    GallerySection(
        "Linear and wrapping layout",
        "Row, Flow, Grow, and Divider.",
        Column {
          Row {
            Tag("Fixed", theme.colors.error),
            Text("Grow").With(
                Padding(EdgeInsets::Symmetric(10.0F, 6.0F)),
                Background(theme.colors.primary),
                Foreground(theme.colors.on_primary),
                CornerRadius(theme.shapes.medium),
                Grow()
            ),
            Tag("Trailing", theme.colors.secondary),
          }.With(Spacing(theme.spacing.small), CrossAlign(CrossAxisAlignment::Center)),
          Row {
            Text("Horizontal"),
            Divider(Axis::Vertical).With(Frame{.height = 24.0F}),
            Text("Vertical"),
          }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Center)),
          Flow {
            Tag("Android", theme.colors.primary),
            Tag("iOS", theme.colors.error),
            Tag("macOS", theme.colors.secondary),
            Tag("Windows", theme.colors.secondary),
            Tag("Linux", theme.colors.primary),
            Tag("Web", theme.colors.error),
          }.With(Spacing(theme.spacing.small), CrossAlign(CrossAxisAlignment::Center)),
        }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Stretch))
    ),
    GallerySection(
        "Shape geometry",
        "Full radii resolve to circles and capsules.",
        Column {
          Row {
            Text("Full")
                .Align(TextAlign::Center)
                .VerticalAlign(TextVerticalAlign::Center)
                .With(
                    Frame{.width = 48.0F, .height = 48.0F},
                    Foreground(theme.colors.on_primary),
                    Background(theme.colors.primary),
                    CornerRadius(theme.shapes.full)
                ),
            Text("Adaptive capsule")
                .VerticalAlign(TextVerticalAlign::Center)
                .With(
                    Frame{.height = 48.0F},
                    Padding(EdgeInsets::Symmetric(theme.spacing.medium, 0.0F)),
                    Foreground(theme.colors.on_secondary_container),
                    Background(theme.colors.secondary_container),
                    CornerRadius(theme.shapes.full),
                    Grow()
                ),
          }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Center)),
          Row {
            Text("SECURE SESSION").With(Foreground(theme.colors.primary)),
            Spacer().With(Grow()),
            Text("256-bit encrypted").With(Foreground(theme.colors.on_surface_variant)),
          }.With(
              Frame{.height = 40.0F},
              Padding(EdgeInsets::Symmetric(theme.spacing.medium, theme.spacing.small)),
              Background(theme.colors.surface_container_low),
              Border{theme.colors.outline, 1.0F},
              CornerRadius(theme.shapes.full),
              CrossAlign(CrossAxisAlignment::Center)
          ),
        }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Stretch))
    ),
    GallerySection(
        "Stack",
        "Overlaid children with independent alignment.",
        Stack {
          Column {}.With(
              Frame{.height = 112.0F},
              Background(theme.colors.secondary_container),
              CornerRadius(theme.shapes.large)
          ),
          Tag("Centered overlay", theme.colors.primary)
              .With(Align(HorizontalAlignment::Center, VerticalAlignment::Center)),
        }
    ),
    GallerySection(
        "Retained paging",
        "Swipe between pages that keep local state.",
        Column {
          Row {
            Text::Format(TextRole::Label, "Page {} of 3", preview_page + 1),
            Spacer(),
            Text("Drag horizontally").With(Foreground(theme.colors.on_surface_variant)),
          }.With(CrossAlign(CrossAxisAlignment::Center)),
          Pager(
              {
                  PagerPreviewPage("EXPLORE", "First retained page", theme.colors.primary),
                  PagerPreviewPage("FOCUS", "Second retained page", theme.colors.secondary),
                  PagerPreviewPage("SHIP", "Third retained page", theme.colors.error),
              },
              preview_page
          )
              .OnChanged([preview_page](std::size_t index) { preview_page = index; })
              .With(Frame{.height = 152.0F}),
          Flow {
            Button("Previous")
                .OnClick([preview_page] { preview_page -= 1; })
                .With(Enabled(preview_page > 0)),
            Button("Next")
                .OnClick([preview_page] { preview_page += 1; })
                .With(Enabled(preview_page < 2)),
          }.With(Spacing(theme.spacing.small)),
        }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Stretch))
    ),
    GallerySection(
        "Virtual scrolling",
        "VirtualList and VirtualGrid realize only visible items.",
        Column {
          VirtualList(20, [theme](std::size_t index) {
            return Text::Format("Virtual row {}", index + 1)
                .With(
                    Padding(theme.spacing.small),
                    Background(index % 2 == 0 ? theme.colors.surface_container : theme.colors.surface_container_high)
                )
                .Key(index);
          })
              .ItemExtent(42.0F)
              .With(Frame{.height = 168.0F}, ScrollBar()),
          VirtualGrid(18, [theme](std::size_t index) {
            return Text::Format("{}", index + 1)
                .With(
                    Padding(theme.spacing.small),
                    Background(theme.colors.secondary_container),
                    CornerRadius(theme.shapes.medium)
                )
                .Key(index);
          })
              .Columns(GridColumns::Adaptive(96.0F))
              .RowExtent(52.0F)
              .With(Frame{.height = 180.0F}, ScrollBar()),
        }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Stretch))
    ),
  }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Stretch));
}

[[huxerui::composable]]
View MotionDemo() {
  const ThemeSpec& theme = UseTheme();
  auto transformed = UseState(false);
  auto alternate_scene = UseState(false);
  auto scene_transition = UseSceneTransition();

  return GalleryGrid {
    GallerySection(
        "View motion",
        "Animated presentation that respects reduced motion.",
        Column {
          Button(transformed ? "Reset" : "Animate").OnClick([transformed] { transformed = !transformed; }),
          Flow {
            Tag("Scale + rotation", theme.colors.primary).With(
                Scale(AnimateTo(transformed ? 1.16F : 1.0F, TweenSpec(theme.motion.normal, Easing::EaseOut))),
                Rotation(AnimateTo(transformed ? 8.0F : 0.0F, SpringSpec()))
            ),
            Tag("Offset + opacity", theme.colors.error).With(
                Offset(AnimateTo(Point{transformed ? 20.0F : 0.0F, 0.0F}, SpringSpec())),
                Opacity(AnimateTo(transformed ? 0.55F : 1.0F, TweenSpec(theme.motion.normal, Easing::EaseInOut)))
            ),
          }.With(Spacing(theme.spacing.extra_large), CrossAlign(CrossAxisAlignment::Center)),
        }.With(Spacing(theme.spacing.large), CrossAlign(CrossAxisAlignment::Stretch))
    ),
    GallerySection(
        "Scene transition",
        "Transitions around an application state change.",
        Column {
          Button("Change scene").OnClick([alternate_scene, scene_transition] {
            scene_transition.RunFromCurrentInteraction(
                TransitionSpec{CircularRevealTransition{}, TweenSpec{0.36, Easing::EaseInOut}},
                [alternate_scene] { alternate_scene = !alternate_scene; }
            );
          }),
          Button("Custom lift").OnClick([alternate_scene, scene_transition] {
            scene_transition.Run(
                TransitionSpec{GalleryLiftTransition{48.0F}, TweenSpec{0.32}},
                [alternate_scene] { alternate_scene = !alternate_scene; }
            );
          }),
          Text(alternate_scene ? "Alternate scene" : "Initial scene", TextRole::Title).With(
              Frame{.height = 120.0F},
              Padding(theme.spacing.large),
              Background(
                  alternate_scene ? theme.colors.surface_container_highest : theme.colors.secondary_container
              ),
              CornerRadius(theme.shapes.extra_large),
              Align(HorizontalAlignment::Center, VerticalAlignment::Center)
          ),
        }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Stretch))
    ),
    GallerySection(
        "Surface effects",
        "Border, radius, and shadow modifiers.",
        Flow {
          Text("Border").With(
              Padding(theme.spacing.medium),
              Border{theme.colors.primary, 2.0F},
              CornerRadius(theme.shapes.medium)
          ),
          Text("Shadow").With(
              Padding(theme.spacing.medium),
              Background(theme.colors.surface_container_high),
              CornerRadius(theme.shapes.medium),
              Shadow{Color::Rgb(0, 0, 0, 0.28F), {0.0F, 5.0F}, 14.0F, 0.0F}
          ),
        }.With(Spacing(theme.spacing.large), CrossAlign(CrossAxisAlignment::Center))
    ),
  }.With(Spacing(theme.spacing.medium), CrossAlign(CrossAxisAlignment::Stretch));
}

View HuxerUIBrandMark() {
  return Canvas([](PaintContext& paint, Size size) {
    const float sx = size.width / 240.0F;
    const float sy = size.height / 240.0F;
    const auto pt = [sx, sy](float x, float y) -> Point { return {x * sx, y * sy}; };
    const Rect full{0.0F, 0.0F, size.width, size.height};

    const Brush blue_grad = LinearGradient{
        .start = {0.0F, 0.0F},
        .end = {1.0F, 1.0F},
        .stops = {{0.0F, Color::Rgb(56, 189, 248)}, {1.0F, Color::Rgb(37, 99, 235)}},
    };
    const Brush aqua_grad = LinearGradient{
        .start = {0.0F, 1.0F},
        .end = {1.0F, 0.0F},
        .stops = {
            {0.0F, Color::Rgb(52, 211, 153)},
            {0.52F, Color::Rgb(34, 211, 238)},
            {1.0F, Color::Rgb(56, 189, 248)},
        },
    };
    const Brush sky_grad = LinearGradient{
        .start = {1.0F, 0.0F},
        .end = {0.0F, 1.0F},
        .stops = {{0.0F, Color::Rgb(14, 165, 233)}, {1.0F, Color::Rgb(125, 211, 252)}},
    };

    paint.FillPath(
        Path{}.MoveTo(pt(28, 81)).LineTo(pt(88, 21)).LineTo(pt(88, 81)).LineTo(pt(28, 141)).Close(),
        blue_grad, full
    );
    paint.FillPath(
        Path{}.MoveTo(pt(212, 159)).LineTo(pt(152, 219)).LineTo(pt(152, 159)).LineTo(pt(212, 99)).Close(),
        blue_grad, full
    );
    paint.FillPath(
        Path{}.MoveTo(pt(28, 155)).LineTo(pt(88, 95)).LineTo(pt(138, 95)).LineTo(pt(28, 205)).Close(),
        aqua_grad, full
    );
    paint.FillPath(
        Path{}.MoveTo(pt(212, 85)).LineTo(pt(152, 145)).LineTo(pt(102, 145)).LineTo(pt(212, 35)).Close(),
        aqua_grad, full
    );
    paint.FillPath(
        Path{}.MoveTo(pt(28, 219)).LineTo(pt(88, 159)).LineTo(pt(88, 219)).Close(),
        sky_grad, full
    );
    paint.FillPath(
        Path{}.MoveTo(pt(212, 21)).LineTo(pt(152, 81)).LineTo(pt(152, 21)).Close(),
        sky_grad, full
    );
  }).With(Frame{.width = 28.0F, .height = 28.0F});
}

class GalleryEqualColumns final : public Layout<GalleryEqualColumns> {
public:
  using Layout::Layout;

  static LayoutResult Measure(LayoutContext& context, ViewNode& node, Constraints constraints) {
    const float available = constraints.HasBoundedWidth() ? constraints.max_width : gallery_max_content_width;
    const std::size_t count = node.ChildCount();
    LayoutResult result;
    if (count == 0) {
      return result.SetSize(constraints.Constrain({available, 0.0F}));
    }
    const std::size_t columns = available >= gallery_min_column_width * 1.5F ? count : 1U;
    const float width =
        (available - gallery_grid_gap * static_cast<float>(columns - 1)) / static_cast<float>(columns);
    float row_height = 0.0F;
    for (ViewNode& child : node.Children()) {
      const Size size = context.Measure(child, Constraints{.min_width = width, .max_width = width});
      row_height = std::max(row_height, size.height);
    }
    float y = 0.0F;
    std::size_t index = 0;
    for (ViewNode& child : node.Children()) {
      const std::size_t column = index % columns;
      if (index > 0 && column == 0) {
        y += row_height + gallery_grid_gap;
      }
      context.Measure(child, Constraints{
          .min_width = width, .max_width = width, .min_height = row_height, .max_height = row_height,
      });
      result.Place(child, {static_cast<float>(column) * (width + gallery_grid_gap), y});
      ++index;
    }
    return result.SetSize(constraints.Constrain({available, y + row_height}));
  }
};

[[huxerui::composable]]
View OverviewStat(const char* label, const char* value, const char* delta, bool positive, float progress) {
  const ThemeSpec& theme = UseTheme();
  const Color delta_color = positive ? Color::Rgb(22, 163, 74) : theme.colors.error;
  return GallerySurface(
      Column {
        Text(label, TextRole::Label).With(Foreground(theme.colors.on_surface_variant)),
        Row {
          Text(value, TextRole::Title).With(FontSize(28.0F)),
          Spacer(),
          Tag(delta, delta_color),
        }.With(CrossAlign(CrossAxisAlignment::Center)),
        ProgressBar(progress),
      }.With(
          Padding(EdgeInsets::All(20.0F)),
          Spacing(14.0F),
          CrossAlign(CrossAxisAlignment::Stretch)
      )
  );
}

View OverviewSettingRow(const ThemeSpec& theme, const char* title, const char* detail, View control) {
  return Row {
    Column {
      Text(title),
      Text(detail).With(FontSize(12.5F), Foreground(theme.colors.on_surface_variant)),
    }.With(Spacing(2.0F), Grow()),
    std::move(control),
  }.With(Spacing(16.0F), CrossAlign(CrossAxisAlignment::Center));
}

[[huxerui::composable]]
View OverviewAccountCard() {
  const ThemeSpec& theme = UseTheme();
  auto push = UseState(true);
  auto digest = UseState(false);
  auto cellular = UseState(true);
  return GallerySurface(
      Column {
        Row {
          Text("AL")
              .Align(TextAlign::Center)
              .VerticalAlign(TextVerticalAlign::Center)
              .With(
                  Frame{.width = 44.0F, .height = 44.0F},
                  FontSize(15.0F),
                  Foreground(theme.colors.on_primary_container),
                  Background(theme.colors.primary_container),
                  CornerRadius(theme.shapes.full)
              ),
          Column {
            Text("Ada Lin", TextRole::Title).With(FontSize(15.5F)),
            Text("ada@huxerui.dev").With(FontSize(13.0F), Foreground(theme.colors.on_surface_variant)),
          }.With(Spacing(2.0F), Grow()),
          Button("Edit profile").OnClick([] {}),
        }.With(Spacing(14.0F), CrossAlign(CrossAxisAlignment::Center)),
        Divider(),
        OverviewSettingRow(
            theme, "Push notifications", "Mentions and direct messages",
            Switch(push).OnChanged([push](bool checked) { push = checked; })
        ),
        OverviewSettingRow(
            theme, "Weekly digest", "A summary every Monday morning",
            Switch(digest).OnChanged([digest](bool checked) { digest = checked; })
        ),
        OverviewSettingRow(
            theme, "Sync over cellular", "May use mobile data",
            Switch(cellular).OnChanged([cellular](bool checked) { cellular = checked; })
        ),
      }.With(
          Padding(EdgeInsets::All(22.0F)),
          Spacing(18.0F),
          CrossAlign(CrossAxisAlignment::Stretch)
      )
  );
}

[[huxerui::composable]]
View OverviewSignInCard() {
  const ThemeSpec& theme = UseTheme();
  auto email = UseState(TextEditingValue::FromText("ada@huxerui.dev"));
  auto password = UseState(TextEditingValue::FromText("huxerui"));
  auto remember = UseState(true);
  return GallerySurface(
      Column {
        Column {
          Text("Welcome back", TextRole::Title).With(FontSize(21.0F)),
          Text("Sign in to continue to your workspace.")
              .With(FontSize(13.5F), Foreground(theme.colors.on_surface_variant)),
        }.With(Spacing(4.0F), CrossAlign(CrossAxisAlignment::Stretch)),
        TextField(email)
            .Label("Email")
            .LeadingIcon(ui_gallery::images::message)
            .OnChanged([email](const TextEditingValue& value) { email = value; }),
        TextField(password)
            .Secure(true)
            .Label("Password")
            .LeadingIcon(ui_gallery::images::lock)
            .OnChanged([password](const TextEditingValue& value) { password = value; }),
        Row {
          Checkbox("Remember me", remember).OnChanged([remember](bool checked) { remember = checked; }),
          Spacer(),
          Text("Forgot password?").With(FontSize(13.0F), Foreground(theme.colors.primary)),
        }.With(CrossAlign(CrossAxisAlignment::Center)),
        Button("Sign in").OnClick([] {}),
      }.With(
          Padding(EdgeInsets::All(24.0F)),
          Spacing(16.0F),
          CrossAlign(CrossAxisAlignment::Stretch)
      )
  );
}

View OverviewTaskRow(const char* label, State<bool> done, const char* tag, Color tag_color) {
  return Row {
    Checkbox(label, done).OnChanged([done](bool checked) { done = checked; }),
    Spacer(),
    Tag(tag, tag_color),
  }.With(CrossAlign(CrossAxisAlignment::Center));
}

[[huxerui::composable]]
View OverviewTasksCard() {
  const ThemeSpec& theme = UseTheme();
  auto filter = UseState<std::size_t>(0);
  auto design = UseState(true);
  auto docs = UseState(true);
  auto tests = UseState(false);
  auto release = UseState(false);
  auto draft = UseState(TextEditingValue::FromText(""));
  const int completed = (design ? 1 : 0) + (docs ? 1 : 0) + (tests ? 1 : 0) + (release ? 1 : 0);
  return GallerySurface(
      Column {
        Row {
          Column {
            Text("Release checklist", TextRole::Title).With(FontSize(15.5F)),
            Text::Format("v0.8.0 · {} of 4 done", completed)
                .With(FontSize(13.0F), Foreground(theme.colors.on_surface_variant)),
          }.With(Spacing(2.0F), Grow()),
          SegmentedButton({"All", "Open", "Done"}, filter)
              .OnChanged([filter](std::size_t index) { filter = index; }),
        }.With(Spacing(12.0F), CrossAlign(CrossAxisAlignment::Center)),
        OverviewTaskRow("Finalize theme tokens", design, "Design", theme.colors.primary),
        OverviewTaskRow("Update installation guide", docs, "Docs", Color::Rgb(147, 51, 234)),
        OverviewTaskRow("Run platform test matrix", tests, "QA", Color::Rgb(217, 119, 6)),
        OverviewTaskRow("Publish release notes", release, "Ship", Color::Rgb(22, 163, 74)),
        Row {
          TextField(draft)
              .Placeholder("Add a task")
              .OnChanged([draft](const TextEditingValue& value) { draft = value; })
              .With(Grow()),
          Button("Add").OnClick([draft] { draft = TextEditingValue::FromText(""); }),
        }.With(Spacing(10.0F), CrossAlign(CrossAxisAlignment::Center)),
      }.With(
          Padding(EdgeInsets::All(22.0F)),
          Spacing(14.0F),
          CrossAlign(CrossAxisAlignment::Stretch)
      )
  );
}

[[huxerui::composable]]
View OverviewDeployCard() {
  const ThemeSpec& theme = UseTheme();
  auto tab = UseState<std::size_t>(0);
  auto progress = UseState(0.64F);
  return GallerySurface(
      Column {
        Row {
          Column {
            Text("Deploying to production", TextRole::Title).With(FontSize(15.5F)),
            Text("huxerui-web · main · a1f3c9e")
                .With(FontSize(13.0F), Foreground(theme.colors.on_surface_variant)),
          }.With(Spacing(2.0F), Grow()),
          Tag("In progress", theme.colors.primary),
        }.With(Spacing(12.0F), CrossAlign(CrossAxisAlignment::Center)),
        Tabs(
            {
                TabItem("Build"),
                TabItem("Logs"),
                TabItem("Settings"),
            },
            tab
        ).OnChanged([tab](std::size_t index) { tab = index; }),
        Row {
          Text("Uploading assets"),
          Spacer(),
          Text::Format("{}%", static_cast<int>(progress * 100.0F))
              .With(Foreground(theme.colors.on_surface_variant)),
        }.With(CrossAlign(CrossAxisAlignment::Center)),
        ProgressBar(progress),
        Row {
          Text("Started 2 minutes ago").With(FontSize(13.0F), Foreground(theme.colors.on_surface_variant)),
          Spacer(),
          Button("Advance").OnClick([progress] {
            progress.Update([](float& value) { value = value >= 0.95F ? 0.2F : value + 0.12F; });
          }),
        }.With(CrossAlign(CrossAxisAlignment::Center)),
      }.With(
          Padding(EdgeInsets::All(22.0F)),
          Spacing(16.0F),
          CrossAlign(CrossAxisAlignment::Stretch)
      )
  );
}

[[huxerui::composable]]
View OverviewDemo() {
  return GalleryGrid {
    GalleryEqualColumns {
      OverviewStat("Monthly active users", "48.2k", "+12.4%", true, 0.72F),
      OverviewStat("Median frame time", "6.1 ms", "-0.8 ms", true, 0.38F),
      OverviewStat("Crash-free sessions", "99.2%", "-0.1%", false, 0.92F),
    }.LayoutValue<GallerySpan>(true),
    OverviewAccountCard(),
    OverviewSignInCard(),
    OverviewDeployCard(),
    OverviewTasksCard(),
  };
}

[[huxerui::composable]]
View AppearanceControls(State<std::size_t> theme_family, State<std::optional<ThemeBrightness>> theme_override) {
  auto family_transition = UseSceneTransition();
  auto brightness_transition = UseSceneTransition();
  const std::optional<ThemeBrightness>& selected_brightness = theme_override;
  return Row {
    SegmentedButton({"Huxer", "Material"}, theme_family)
        .OnChanged([family_transition, theme_family](std::size_t index) {
          family_transition.RunFromCurrentInteraction(
              TransitionSpec{CircularRevealTransition{}, TweenSpec{0.36, Easing::EaseInOut}},
              [theme_family, index] { theme_family = index; }
          );
        })
        .With(Frame{.width = 180.0F}),
    SegmentedButton(
        {"System", "Light", "Dark"},
        selected_brightness ? (*selected_brightness == ThemeBrightness::Dark ? 2U : 1U) : 0U
    ).OnChanged([brightness_transition, theme_override](std::size_t index) {
      brightness_transition.RunFromCurrentInteraction(
          TransitionSpec{CircularRevealTransition{}, TweenSpec{0.36, Easing::EaseInOut}},
          [theme_override, index] {
            theme_override = index == 0 ? std::nullopt
                : std::optional{index == 2 ? ThemeBrightness::Dark : ThemeBrightness::Light};
          }
      );
    }).With(Frame{.width = 228.0F}),
  }.With(Spacing(10.0F), CrossAlign(CrossAxisAlignment::Center));
}

[[huxerui::composable]]
View GalleryNavigation(State<std::size_t> selected_page, State<bool> start_open, State<bool> glass, bool huxer) {
  const ThemeSpec& theme = UseTheme();
  View nav = Column {
    Row {
      HuxerUIBrandMark(),
      Column {
        Text("HuxerUI", TextRole::Title).With(FontSize(18.0F)),
        Text("UI Gallery", TextRole::Label).With(FontSize(12.0F), Foreground(theme.colors.on_surface_variant)),
      }.With(Spacing(1.0F)),
    }.With(
        Padding(EdgeInsets{22.0F, theme.spacing.large, 22.0F, theme.spacing.large}),
        Spacing(12.0F),
        CrossAlign(CrossAxisAlignment::Center)
    ),
    NavigationPane(
        {
            NavigationItem(ui_gallery::images::grid, "Overview"),
            NavigationItem(ui_gallery::images::actions, "Actions")
                .SelectedIcon(ui_gallery::images::actions_selected),
            NavigationItem(ui_gallery::images::selection, "Selection")
                .SelectedIcon(ui_gallery::images::selection_selected),
            NavigationItem(ui_gallery::images::pickers, "Pickers")
                .SelectedIcon(ui_gallery::images::pickers_selected),
            NavigationItem(ui_gallery::images::text_input, "Text input")
                .SelectedIcon(ui_gallery::images::text_input_selected),
            NavigationItem(ui_gallery::images::feedback, "Feedback")
                .SelectedIcon(ui_gallery::images::feedback_selected),
            NavigationItem(ui_gallery::images::navigation, "Navigation")
                .SelectedIcon(ui_gallery::images::navigation_selected),
            NavigationItem(ui_gallery::images::content, "Content")
                .SelectedIcon(ui_gallery::images::content_selected),
            NavigationItem(ui_gallery::images::layout, "Layout")
                .SelectedIcon(ui_gallery::images::layout_selected),
            NavigationItem(ui_gallery::images::motion, "Motion")
                .SelectedIcon(ui_gallery::images::motion_selected),
        },
        selected_page,
        true
    ).OnChanged([selected_page, start_open](std::size_t index) {
      selected_page = index;
      start_open = false;
    }).With(Grow()),
  }.With(CrossAlign(CrossAxisAlignment::Stretch));
  if (huxer) {
    return Column {
      std::move(nav).With(Grow()),
      Row {
        Text("Glass", TextRole::Label),
        Spacer().With(Grow()),
        Switch(glass).OnChanged([glass](bool enabled) { glass = enabled; }),
      }.With(Padding(20.0F), CrossAlign(CrossAxisAlignment::Center)),
    }.With(CrossAlign(CrossAxisAlignment::Stretch));
  }
  return std::move(nav).With(Background(theme.colors.surface_container_low));
}

View GalleryPage(
    const char* title,
    const char* description,
    View content,
    View header_trailing,
    bool wide_header,
    const ThemeSpec& theme,
    float top_extra = 0.0F
) {
  View title_block = Column {
    Text(title, TextRole::Title).With(FontSize(30.0F)),
    Text(description).With(FontSize(14.5F), Foreground(theme.colors.on_surface_variant)),
  }.With(Spacing(6.0F), CrossAlign(CrossAxisAlignment::Stretch));
  View header = wide_header ? View(
                                  Row {
                                    std::move(title_block).With(Grow()),
                                    std::move(header_trailing),
                                  }.With(Spacing(24.0F), CrossAlign(CrossAxisAlignment::Center))
                              )
                            : View(
                                  Column {
                                    std::move(title_block),
                                    std::move(header_trailing),
                                  }.With(Spacing(16.0F), CrossAlign(CrossAxisAlignment::Start))
                              );
  return ScrollView {
    GalleryCentered {
      Column {
        std::move(header),
        std::move(content),
      }.With(
          Padding(EdgeInsets{36.0F + top_extra, 28.0F, 48.0F, 28.0F}),
          Spacing(28.0F),
          CrossAlign(CrossAxisAlignment::Stretch)
      ),
    }
  }.With(ScrollBar());
}

[[huxerui::composable]]
View FeedbackPage(View header_trailing, bool wide_header, float top_extra = 0.0F) {
  auto menu = UseMenu();
  return GalleryPage(
      "Feedback",
      "Progress indicators and window-level presentation.",
      FeedbackDemo(menu),
      std::move(header_trailing),
      wide_header,
      UseTheme(),
      top_extra
  ).On<ViewEvents::ContextMenuRequested>([menu](Point position) {
    menu.ShowAt(position, {
        MenuItem("Refresh", [] {}),
        MenuItem("Inspect", [] {}),
        MenuItem("Share", [] {}),
    });
  });
}

[[huxerui::composable]]
View GalleryMain(
    State<std::size_t> selected_page,
    State<std::size_t> theme_family,
    State<std::optional<ThemeBrightness>> theme_override,
    State<bool> start_open
) {
  const ThemeSpec& theme = UseTheme();
  const ViewportClass viewport_class = UseViewportClass();
  const bool expanded = viewport_class == ViewportClass::Expanded;
  const TopAppBarStyle& top_bar_style = UseEnvironment<TopAppBarStyle>();
  const float top_extra =
      !expanded && top_bar_style.floating ? top_bar_style.height + top_bar_style.outer_margin.top : 0.0F;
  const auto controls = [theme_family, theme_override] { return AppearanceControls(theme_family, theme_override); };

  View pages = IndexedPages(
      {
          GalleryPage(
              "Overview",
              "Everyday screens composed from HuxerUI components.",
              OverviewDemo(), controls(), expanded, theme, top_extra
          ),
          GalleryPage(
              "Actions",
              "Buttons, icon actions, chips, and pointer cursors.",
              ActionsDemo(), controls(), expanded, theme, top_extra
          ),
          GalleryPage(
              "Selection",
              "Toggles, grouped choices, continuous values, and steppers.",
              SelectionDemo(), controls(), expanded, theme, top_extra
          ),
          GalleryPage(
              "Pickers",
              "Localized date and time selection.",
              PickersDemo(), controls(), expanded, theme, top_extra
          ),
          GalleryPage(
              "Text input",
              "Single-line, secure, validated, and multiline editing.",
              TextInputDemo(), controls(), expanded, theme, top_extra
          ),
          FeedbackPage(controls(), expanded, top_extra),
          GalleryPage(
              "Navigation",
              "Breadcrumbs, destination bars, and retained history.",
              NavigationDemo(), controls(), expanded, theme, top_extra
          ),
          GalleryPage(
              "Content",
              "Text, images, and custom canvas drawing.",
              ContentDemo(), controls(), expanded, theme, top_extra
          ),
          GalleryPage(
              "Layout",
              "Linear, overlay, paging, and virtualized layout.",
              LayoutDemo(), controls(), expanded, theme, top_extra
          ),
          GalleryPage(
              "Motion",
              "View animation, scene transitions, and surface effects.",
              MotionDemo(), controls(), expanded, theme, top_extra
          ),
      },
      selected_page
  );

  View body = std::move(pages);
  if (!expanded) {
    std::optional<View> leading;
    if (viewport_class == ViewportClass::Compact) {
      leading = IconButton(ui_gallery::images::menu, "Open navigation")
                    .OnClick([start_open] { start_open = true; })
                    .With(Tooltip("Open navigation"));
    }
    View bar = TopAppBar("HuxerUI", std::move(leading));
    if (top_bar_style.floating) {
      body = Stack {
        std::move(body),
        Stack {
          std::move(bar),
        }.With(
            Padding(top_bar_style.outer_margin),
            Align(HorizontalAlignment::Stretch, VerticalAlignment::Start)
        ),
      }.With(Align(HorizontalAlignment::Stretch, VerticalAlignment::Stretch));
    } else {
      body = Column {
        std::move(bar),
        std::move(body).With(Grow()),
      }.With(CrossAlign(CrossAxisAlignment::Stretch));
    }
  }
  return std::move(body).With(Background(theme.colors.background));
}

[[huxerui::composable]]
View GalleryShell(
    State<std::size_t> selected_page,
    State<std::size_t> theme_family,
    State<std::optional<ThemeBrightness>> theme_override,
    State<bool> start_open,
    State<bool> glass
) {
  const ThemeSpec& theme = UseTheme();
  DrawerStyle drawer_style = UseEnvironment<DrawerStyle>();
  drawer_style.preferred_width = 264.0F;
  drawer_style.minimum_width = 232.0F;
  drawer_style.minimum_content_width = 560.0F;
  View layout = DrawerLayout(
      GalleryMain(selected_page, theme_family, theme_override, start_open),
      StartDrawer {
        GalleryNavigation(selected_page, start_open, glass, theme_family == 0),
      }.Open(start_open).OnOpenChanged([start_open](bool open) { start_open = open; })
  );
  layout = std::move(layout).With(Background(theme.colors.background));
  return ProvideEnvironment(std::move(drawer_style), std::move(layout));
}

View App() {
  auto selected_page = UseState<std::size_t>(0);
  auto theme_family = UseState<std::size_t>(0);
  auto theme_override = UseState(std::optional<ThemeBrightness>{});
  const std::optional<ThemeBrightness> selected = theme_override;
  const auto brightness = selected ? *selected : UseSystemThemeBrightness();
  auto start_open = UseState(false);

  auto glass = UseState(true);
  if (theme_family == 0) {
    auto spec = brightness == ThemeBrightness::Dark ? HuxerDarkThemeSpec() : HuxerLightThemeSpec();
    return Theme {
      HuxerThemeDefinition(std::move(spec), {.glass = glass}),
      GalleryShell(selected_page, theme_family, theme_override, start_open, glass),
    };
  }

  if (brightness == ThemeBrightness::Dark) {
    return MaterialDarkTheme {GalleryShell(selected_page, theme_family, theme_override, start_open, glass)};
  }
  return MaterialTheme {GalleryShell(selected_page, theme_family, theme_override, start_open, glass)};
}

const Application application{
    App,
    {
        .window = {
            .title = "HuxerUI UI Gallery",
            .initial_size = {1200.0F, 760.0F},
            .content_mode = WindowContentMode::EdgeToEdge,
        },
        .viewport_breakpoints = ViewportBreakpoints{720.0F, 1040.0F},
#if defined(HUXERUI_ENABLE_PROFILING) && HUXERUI_ENABLE_PROFILING
        .show_debug_overlay = true,
#endif
    }
};
