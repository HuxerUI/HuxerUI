#include <huxerui/huxerui.h>

#include <string>
#include <utility>

using namespace huxerui;

[[huxerui::composable]]
View Preview(std::string name, State<TextEditingValue> title, State<bool> reminders) {
  const auto& theme = UseTheme();
  auto reset = UseEnvironment<OutlinedButtonStyle>();
  reset.normal.border = Border{theme.colors.error};
  reset.normal.foreground = theme.colors.error;

  auto feedback = UseState(std::string("Try an enabled button."));
  const auto button_row = [feedback](ButtonVariant variant, std::string label) {
    return Row {
      Button(label)
          .Variant(variant)
          .OnClick([=] { feedback = label + " pressed."; })
          .With(Grow()),
      Button(label).Variant(variant).With(Grow(), Enabled{false}),
    }.With(Spacing(12), CrossAlign(CrossAxisAlignment::Center));
  };

  return Column {
    Text(name, TextRole::Title),
    TextField(title).Label("Event name").OnChanged([=](const TextEditingValue& text) { title = text; }),
    Switch("Remind me", reminders).OnChanged([=](bool on) { reminders = on; }),
    Button("Use suggestion").OnClick([=] { title = TextEditingValue::FromText("Design review"); }),
    Theme {
      ThemeDefinition{}.Set(std::move(reset)),
      Button("Clear")
          .Variant(ButtonVariant::Outlined)
          .OnClick([=] {
            title = TextEditingValue{};
            reminders = false;
          }),
    },
    Text("Clear overrides only the border and label colors.").With(Foreground(theme.colors.on_surface_variant)),
    Divider(),
    Row {
      Text("Enabled", TextRole::Label).Align(TextAlign::Center).With(Grow()),
      Text("Disabled", TextRole::Label).Align(TextAlign::Center).With(Grow()),
    }.With(Spacing(12)),
    button_row(ButtonVariant::Filled, "Filled"),
    button_row(ButtonVariant::Tonal, "Tonal"),
    button_row(ButtonVariant::Outlined, "Outlined"),
    button_row(ButtonVariant::Text, "Text"),
    Text(feedback).Align(TextAlign::Center).With(Foreground(theme.colors.on_surface_variant)),
  }.With(
      Padding(18), Spacing(14), CornerRadius(18), Background(theme.colors.surface_container_low),
      CrossAlign(CrossAxisAlignment::Stretch)
  );
}

View App() {
  auto dark = UseState(false);
  auto compact = UseState(false);
  auto title = UseState(TextEditingValue::FromText("Studio visit"));
  auto reminders = UseState(true);
  const auto density = compact ? ControlDensity::Compact : ControlDensity::Standard;
  auto huxer_spec = dark ? HuxerDarkThemeSpec() : HuxerLightThemeSpec();
  auto material_spec = dark ? MaterialDarkThemeSpec() : MaterialLightThemeSpec();
  huxer_spec.control_density = density;
  material_spec.control_density = density;
  auto huxer = HuxerTheme {
    std::move(huxer_spec),
    Preview("Huxer Design", title, reminders).With(Grow()),
  };
  auto material = MaterialTheme {
    std::move(material_spec),
    Preview("Material 3", title, reminders).With(Grow()),
  };
  View comparison;
  if (UseViewportClass() == ViewportClass::Compact) {
    comparison = Column {
      std::move(huxer),
      std::move(material),
    }.With(Spacing(16), CrossAlign(CrossAxisAlignment::Stretch));
  } else {
    comparison = Row {
      std::move(huxer),
      std::move(material),
    }.With(Spacing(16), CrossAlign(CrossAxisAlignment::Stretch));
  }
  return ScrollView {
    Column {
      Text("One event, two themes", TextRole::Title),
      Flow {
        Switch("Dark previews", dark).OnChanged([=](bool on) { dark = on; }),
        Switch("Compact controls", compact).OnChanged([=](bool on) { compact = on; }),
      }.With(Spacing(16)),
      std::move(comparison),
    }.With(Padding(18), Spacing(16), CrossAlign(CrossAxisAlignment::Stretch)),
  }.With(ScrollBar(), Background(UseTheme().colors.background));
}

const Application application{App, {.window = {.title = "Themes", .initial_size = {840.0F, 780.0F}}}};
