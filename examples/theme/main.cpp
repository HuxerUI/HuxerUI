#include <huxerui/huxerui.h>

#include <string>
#include <utility>

using namespace huxerui;

[[huxerui::composable]]
View Preview(std::string name, State<TextEditingValue> title, State<bool> reminders) {
  const auto& theme = UseTheme();
  auto reset = UseEnvironment<ButtonStyle>();
  reset.normal.background = theme.colors.surface;
  reset.normal.foreground = theme.colors.error;
  reset.normal.corner_radii = CornerRadii{6.0F};

  return Column {
    Text(name, TextRole::Title),
    TextField(title).Label("Event name").OnChanged([=](const TextEditingValue& text) { title = text; }),
    Switch("Remind me", reminders).OnChanged([=](bool on) { reminders = on; }),
    Button("Use suggestion").OnClick([=] { title = TextEditingValue::FromText("Design review"); }),
    Theme {
      ThemeDefinition{}.Set(std::move(reset)),
      Button("Clear").OnClick([=] {
        title = TextEditingValue{};
        reminders = false;
      }),
    },
    Text("Only Clear overrides the inherited button style.").With(Foreground(theme.colors.on_surface_variant)),
  }.With(
      Padding(18), Spacing(14), CornerRadius(18), Background(theme.colors.surface_container_low),
      CrossAlign(CrossAxisAlignment::Stretch)
  );
}

View App() {
  auto dark = UseState(false);
  auto title = UseState(TextEditingValue::FromText("Studio visit"));
  auto reminders = UseState(true);
  const bool compact = UseViewportClass() == ViewportClass::Compact;
  auto huxer = Theme(dark ? HuxerDarkThemeDefinition() : HuxerThemeDefinition(),
                     Preview("Huxer Design", title, reminders).With(Grow()));
  auto material = Theme(dark ? MaterialDarkThemeDefinition() : MaterialThemeDefinition(),
                        Preview("Material 3", title, reminders).With(Grow()));
  View comparison;
  if (compact) {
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
      Switch("Dark previews", dark).OnChanged([=](bool on) { dark = on; }),
      std::move(comparison),
    }.With(Padding(18), Spacing(16), CrossAlign(CrossAxisAlignment::Stretch)),
  }.With(ScrollBar(), Background(UseTheme().colors.background));
}

const Application application{App, {.window = {.title = "Themes", .initial_size = {780.0F, 540.0F}}}};
