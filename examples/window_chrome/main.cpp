#include <huxerui/huxerui.h>

#include <window_chrome_resources.h>

#include <memory>
#include <optional>
#include <utility>

using namespace huxerui;

namespace {

constexpr auto sample_note =
    "Design review\n\nBring the latest layouts and the open questions to Tuesday's meeting.";

const WindowOptions note_window_options{
    .title = "HuxerUI Notes",
    .initial_size = {640.0F, 380.0F},
    .minimum_size = Size{480.0F, 300.0F},
    .chrome_mode = WindowChromeMode::Custom,
    .title_bar_height = 48.0F,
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

struct WindowChromeViewModel {
  std::optional<WindowHandle> window;

  void ShowWindow() const {
    if (window && window->IsOpen()) window->Activate();
  }
};

void InstallWindowChrome(ApplicationContext& context) {
  auto model = std::make_shared<WindowChromeViewModel>();
  context.Provide(model);
  const auto application = UseApplication();
  const auto tray = application.SystemTray();
  tray.OnActivate([model] { model->ShowWindow(); });
  tray.Show(window_chrome::images::tray, {
      .tooltip = "HuxerUI Notes",
      .menu = {
          MenuItem("Show window", [model] { model->ShowWindow(); }),
          MenuSection{},
          MenuItem("Quit", [application] { application.Quit(); }),
      },
  });
}

[[huxerui::composable]]
View WindowChromeDemo() {
  const ThemeSpec& theme = UseTheme();
  const ApplicationHandle application = UseApplication();
  const WindowHandle window = UseWindow();
  const auto model = UseService<WindowChromeViewModel>();
  Lifecycle([model, window] {
    model->window = window;
    return [model] { model->window.reset(); };
  });
  const SystemTrayHandle tray = application.SystemTray();
  const bool tray_available = tray.IsAvailable();
  auto exit_dialog_open = UseState(false);
  auto dialog = UseDialog();

  Lifecycle([window, tray_available] {
    if (!tray_available) {
      window.Show();
    }
  }, tray_available);
  window.OnMinimizeRequest(
      [window, tray_available] {
        if (!tray_available) {
          return false;
        }
        window.Hide();
        return true;
      },
      tray_available
  );
  window.OnCloseRequest(
      [application, dialog, exit_dialog_open, tray_available, window]() mutable {
        if (!tray_available) {
          return false;
        }
        if (exit_dialog_open) {
          return true;
        }
        exit_dialog_open = true;
        dialog.Show(
            "Exit HuxerUI?",
            "Would you like to exit or keep the application running in the system tray?",
            "Exit",
            "Minimize to tray",
            [application, exit_dialog_open]() mutable {
              exit_dialog_open = false;
              application.Quit();
            },
            [exit_dialog_open, window]() mutable {
              exit_dialog_open = false;
              window.Hide();
            },
            DialogOptions{
                .dismiss_on_outside_press = false,
                .dismiss_on_cancel = false,
            }
        );
        return true;
      },
      tray_available
  );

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
                  MenuItem(window_chrome::images::new_note, "New Note", [note] { note = TextEditingValue{}; })
                      .Shortcut(Key::N, command),
                  MenuItem(window_chrome::images::restore_sample, "Restore Sample", [note] {
                    note = TextEditingValue::FromText(sample_note);
                  }),
                  MenuSection{},
                  MenuItem(window_chrome::images::close_window, "Close Window", [window] { window.Close(); })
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
          Spacer().With(Grow()),
          Button("Hide to tray").OnClick([window] { window.Hide(); }).With(Enabled(tray_available)),
        }.With(
            Padding(EdgeInsets::Symmetric(theme.spacing.medium, 0.0F)),
            Background(theme.colors.surface_container_low)
        )
    ),
    NoteEditor(note).With(Padding(18.0F), Grow()),
    Text(tray_available ? "Minimize to keep this note in the system tray." : "System tray unavailable.")
        .With(Padding(EdgeInsets::Symmetric(18, 10)), Foreground(theme.colors.on_surface_variant)),
  }.With(CrossAlign(CrossAxisAlignment::Stretch), Background(theme.colors.background));
}

View App() { return WindowChromeDemo(); }

} // namespace

const Application application{
    App,
    {
        .window = note_window_options,
        .show_debug_overlay = false,
#if defined(__APPLE__) && TARGET_OS_OSX
        .quit_on_last_window_closed = false,
#endif
        .application_hooks = {InstallWindowChrome},
#if defined(__APPLE__) && TARGET_OS_OSX
        .menu_bar = {
            MenuItem("File", {
                MenuItem("New Window", [] { UseApplication().OpenWindow(App, note_window_options); })
                    .Shortcut(Key::N, {.meta = true}),
            }),
        },
#endif
    },
};
