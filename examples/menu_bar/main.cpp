#include <huxerui/huxerui.h>

#include <menu_bar_resources.h>

using namespace huxerui;

namespace {

constexpr auto sample_note =
    "Design review\n\nBring the latest layouts and the open questions to Tuesday's meeting.";

const WindowOptions note_window_options{
    .title = "HuxerUI Menu Bar",
    .initial_size = {640.0F, 380.0F},
    .minimum_size = Size{420.0F, 300.0F},
    .chrome_mode = WindowChromeMode::Custom,
    .title_bar_height = 44.0F,
};

[[huxerui::composable]]
View NoteEditor(State<TextEditingValue> note) {
  return TextField(note)
      .Label("Note")
      .Placeholder("Write a note")
      .Variant(TextFieldVariant::Outlined)
      .LineLimits(TextFieldLineLimits::MultiLine(6))
      .OnChanged([note](const TextEditingValue& value) { note = value; });
}

[[huxerui::composable]]
View MenuBarExample() {
  const ThemeSpec& theme = UseTheme();
  const WindowHandle window = UseWindow();
  auto note = UseState(TextEditingValue::FromText(sample_note));
  auto menu_style = UseEnvironment<MenuStyle>();
  menu_style.separator_mode = MenuSeparatorMode::BetweenSections;
#if defined(__APPLE__) && TARGET_OS_OSX
  constexpr KeyModifiers command{.meta = true};
#else
  constexpr KeyModifiers command{.control = true};
#endif

  return Column {
    Theme(
        ThemeDefinition{}.Set(std::move(menu_style)),
        WindowTitleBar {
          MenuBar({
              MenuItem("File", {
                  MenuItem(menu_bar::images::new_note, "New Note", [note] { note = TextEditingValue{}; })
                      .Shortcut(Key::N, command),
                  MenuItem(menu_bar::images::restore_sample, "Restore Sample", [note] {
                    note = TextEditingValue::FromText(sample_note);
                  }),
                  MenuSection{},
                  MenuItem(menu_bar::images::close_window, "Close Window", [window] { window.Close(); })
                      .Shortcut(Key::W, command),
              }),
              MenuItem("Edit", {
                  MenuItem(TextEditingAction::Cut),
                  MenuItem(TextEditingAction::Copy),
                  MenuItem(TextEditingAction::Paste),
                  MenuSection{},
                  MenuItem(TextEditingAction::SelectAll),
              }),
          }),
          Spacer().With(Grow(1.0F)),
        }.With(
            Padding(EdgeInsets::Symmetric(theme.spacing.medium, 0.0F)),
            Background(theme.colors.surface_container_low)
        )
    ),
    NoteEditor(note).With(Padding(theme.spacing.large), Grow(1.0F)),
  }.With(CrossAlign(CrossAxisAlignment::Stretch), Background(theme.colors.surface));
}

View App() {
  return MaterialTheme {MenuBarExample()};
}

} // namespace

const Application application{
    App,
    {
        .window = note_window_options,
        .show_debug_overlay = false,
#if defined(__APPLE__) && TARGET_OS_OSX
        .quit_on_last_window_closed = false,
        .menu_bar = {
            MenuItem("File", {
                MenuItem("New Window", [] { UseApplication().OpenWindow(App, note_window_options); })
                    .Shortcut(Key::N, {.meta = true}),
            }),
        },
#endif
    },
};
