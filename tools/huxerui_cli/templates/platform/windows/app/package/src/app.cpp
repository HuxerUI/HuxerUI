#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <cstdint>
#include <iterator>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <installer_resources.h>
#include <huxerui/huxerui.h>
#include <huxerui/windows/installer.h>

using namespace huxerui;
using namespace huxerui::windows;
namespace installer_strings = installer::strings;

std::string InstallPathText(const std::filesystem::path& path) {
  const std::u8string value = path.u8string();
  return {value.begin(), value.end()};
}

std::optional<std::filesystem::path> ParseInstallPath(std::string_view value) {
  if (value.empty()) {
    return std::nullopt;
  }
  try {
    std::filesystem::path path(std::u8string(value.begin(), value.end()));
    return path.is_absolute() ? std::optional<std::filesystem::path>{path.lexically_normal()} : std::nullopt;
  } catch (const std::filesystem::filesystem_error&) {
    return std::nullopt;
  }
}

View InstallerBadge(const ThemeSpec& theme) {
  Color tile = theme.colors.primary;
  tile.alpha = 0.10F;
  Color ring = theme.colors.primary;
  ring.alpha = 0.18F;
  return Canvas([accent = theme.colors.primary](PaintContext& paint, Size) {
    const StrokeStyle stroke{.width = 2.2F, .cap = StrokeCap::Round, .join = StrokeJoin::Round};
    paint.DrawLine({22.0F, 12.5F}, {22.0F, 25.0F}, accent, stroke);
    paint.DrawLine({17.0F, 20.5F}, {22.0F, 25.5F}, accent, stroke);
    paint.DrawLine({27.0F, 20.5F}, {22.0F, 25.5F}, accent, stroke);
    paint.DrawLine({15.0F, 30.5F}, {29.0F, 30.5F}, accent, stroke);
  }).With(
      Frame{.width = 44.0F, .height = 44.0F},
      Background(tile),
      Border(ring),
      CornerRadius(12.0F)
  );
}

View StagePill(StringVariant label, bool is_error, const ThemeSpec& theme) {
  const Color accent = is_error ? theme.colors.error : theme.colors.primary;
  Color fill = accent;
  fill.alpha = 0.10F;
  return Text(std::move(label))
      .Style(TextStyle{Font::System(11.0F).WithWeight(FontWeight::SemiBold), accent})
      .With(
          Padding(EdgeInsets::Symmetric(10.0F, 4.0F)),
          Background(fill),
          CornerRadius(999.0F)
      );
}

std::string DisplaySize(std::uint64_t bytes) {
  constexpr double mib = 1024.0 * 1024.0;
  if (bytes >= 1024 * 1024 * 1024) {
    return std::format("{:.1f} GiB", static_cast<double>(bytes) / (1024.0 * mib));
  }
  if (bytes < 1024 * 1024) {
    return std::format("{} KiB", (bytes + 1023) / 1024);
  }
  return std::format("{:.1f} MiB", static_cast<double>(bytes) / mib);
}

View InstallerHeader(StringVariant stage, bool is_error, const ThemeSpec& theme, const InstallerStatus& status) {
  std::string version = status.target_version;
  if (!status.installed_version.empty() && status.phase == InstallerPhase::Ready &&
      status.installed_version != status.target_version) {
    version = status.installed_version + " → " + status.target_version;
  }
  return Row {
    InstallerBadge(theme),
    Column {
      Text(installer_strings::application_setup)
          .Style(TextStyle{Font::System(11.0F).WithWeight(FontWeight::SemiBold), theme.colors.on_surface_variant}),
      Text("@PROJECT_NAME@  " + version)
          .Style(TextStyle{Font::System(18.0F).WithWeight(FontWeight::SemiBold), theme.colors.on_surface}),
    }.With(Spacing(2.0F), CrossAlign(CrossAxisAlignment::Start), Grow()),
    StagePill(std::move(stage), is_error, theme),
  }.With(Spacing(14.0F), CrossAlign(CrossAxisAlignment::Center));
}

View CompletionMark(const ThemeSpec& theme) {
  Color background = theme.colors.primary;
  background.alpha = 0.12F;
  return Canvas([background, foreground = theme.colors.primary](PaintContext& paint, Size) {
    paint.DrawCircle({14.0F, 14.0F}, 14.0F, background);
    const StrokeStyle stroke{.width = 2.4F, .cap = StrokeCap::Round, .join = StrokeJoin::Round};
    paint.DrawLine({8.5F, 14.5F}, {12.5F, 18.5F}, foreground, stroke);
    paint.DrawLine({12.5F, 18.5F}, {19.5F, 10.5F}, foreground, stroke);
  }).With(Frame{.width = 28.0F, .height = 28.0F});
}

View SecondaryAction(View action, const ThemeSpec& theme) {
  return std::move(action).With(SurfaceStyle{
      .background = theme.colors.secondary_container,
      .foreground = theme.colors.on_secondary_container,
      .shadow = Shadow{Color::Transparent()},
  });
}

std::vector<View> PromptActions(const InstallerHandle& installer, const InstallerPrompt& prompt,
                                const ThemeSpec& theme) {
  std::vector<View> actions;
  for (const InstallerPromptChoice choice : prompt.choices) {
    StringVariant label = installer_strings::continue_action;
    switch (choice) {
    case InstallerPromptChoice::Ok:
      label = prompt.kind == InstallerPromptKind::FilesInUse ? installer_strings::close_apps : installer_strings::ok;
      break;
    case InstallerPromptChoice::Cancel:
      label = installer_strings::cancel;
      break;
    case InstallerPromptChoice::Abort:
      label = installer_strings::abort;
      break;
    case InstallerPromptChoice::Retry:
      label = installer_strings::retry;
      break;
    case InstallerPromptChoice::TryAgain:
      label = installer_strings::try_again;
      break;
    case InstallerPromptChoice::Ignore:
      label = installer_strings::ignore;
      break;
    case InstallerPromptChoice::Yes:
      if (prompt.kind == InstallerPromptKind::CloseApplications) {
        label = installer_strings::close_apps;
      } else if (prompt.kind == InstallerPromptKind::ForceCloseApplications) {
        label = installer_strings::force_close_apps;
      } else {
        label = prompt.kind == InstallerPromptKind::Restart ? installer_strings::restart_now : installer_strings::yes;
      }
      break;
    case InstallerPromptChoice::No:
      label = prompt.kind == InstallerPromptKind::Restart ? installer_strings::restart_later : installer_strings::no;
      break;
    case InstallerPromptChoice::Continue:
      label = installer_strings::continue_action;
      break;
    }
    View action = Button(std::move(label)).OnClick([installer, id = prompt.id, choice] {
      installer.Respond(id, choice);
    });
    if (!prompt.recommended || choice != *prompt.recommended) {
      action = SecondaryAction(std::move(action), theme);
    }
    actions.push_back(std::move(action));
  }
  return actions;
}

[[huxerui::composable]]
View RestartDialog(const InstallerHandle& installer, const InstallerPrompt& prompt) {
  const ThemeSpec& theme = UseTheme();
  return Column {
    Text(installer_strings::restart_title, TextRole::Title),
    Text(installer_strings::restart_confirmation).With(Foreground(theme.colors.on_surface_variant)),
    Row(PromptActions(installer, prompt, theme)).With(Spacing(10.0F), MainAlign(MainAxisAlignment::End)),
  }.With(
      Frame{.width = 420.0F},
      Padding(24.0F),
      Spacing(16.0F),
      Background(theme.colors.surface_container_high),
      CornerRadius(theme.shapes.large)
  );
}

StringVariant ProgressMessage(InstallerStep step) {
  switch (step) {
  case InstallerStep::Preparing:
    return installer_strings::preparing_files;
  case InstallerStep::ClosingApplications:
    return installer_strings::waiting_for_apps;
  case InstallerStep::ForceClosingApplications:
    return installer_strings::ending_apps;
  case InstallerStep::Retrying:
    return installer_strings::retrying;
  case InstallerStep::Acquiring:
    return installer_strings::acquiring_files;
  case InstallerStep::Extracting:
    return installer_strings::extracting_files;
  case InstallerStep::Verifying:
    return installer_strings::verifying_files;
  case InstallerStep::Executing:
    return installer_strings::applying_changes;
  case InstallerStep::Validating:
    return installer_strings::checking_requirements;
  case InstallerStep::RemovingPreviousVersion:
    return installer_strings::removing_previous;
  case InstallerStep::InstallingFiles:
    return installer_strings::installing_files;
  case InstallerStep::RemovingFiles:
    return installer_strings::removing_files;
  case InstallerStep::UpdatingShortcuts:
    return installer_strings::updating_shortcuts;
  case InstallerStep::UpdatingRegistry:
    return installer_strings::updating_registry;
  case InstallerStep::Finalizing:
    return installer_strings::finalizing_changes;
  case InstallerStep::RollingBack:
    return installer_strings::rolling_back;
  case InstallerStep::WaitingForResult:
    return installer_strings::waiting_for_result;
  case InstallerStep::None:
    return installer_strings::operation_may_take_a_moment;
  }
  return installer_strings::operation_may_take_a_moment;
}

[[huxerui::composable]]
View InstallerContent() {
  const InstallerHandle installer = UseInstaller();
  const WindowHandle window = UseWindow();
  const TaskScope tasks = UseTaskScope();
  const ThemeSpec& theme = UseTheme();
  const InstallerStatus status = installer.Status();
  const auto clipboard = UseApplication().Clipboard();
  auto copied = UseState(false);
  auto diagnostic_error = UseState(false);
  auto destination = UseState<std::optional<TextEditingValue>>(std::nullopt);
  auto launch_failed = UseState(false);
  auto desktop_shortcut = UseState<std::optional<bool>>(std::nullopt);
  StringVariant eyebrow;
  StringVariant heading;
  std::vector<View> details;
  std::vector<View> leading_actions;
  std::vector<View> actions;
  bool is_completed = false;
  bool is_error_stage = false;

  const bool restart_prompt = status.prompt && status.prompt->kind == InstallerPromptKind::Restart;
  if (status.phase == InstallerPhase::Ready && status.recovering) {
    details.push_back(Text(installer_strings::recovered).With(Foreground(theme.colors.primary)));
  }
  if (status.prompt && !restart_prompt) {
    eyebrow = installer_strings::action_required;
    heading = installer_strings::setup_needs_attention;
    if (status.prompt->kind == InstallerPromptKind::CloseApplications) {
      details.push_back(Text(installer_strings::apps_running));
    } else if (status.prompt->kind == InstallerPromptKind::ForceCloseApplications) {
      details.push_back(Text(installer_strings::force_close_warning).With(Foreground(theme.colors.error)));
    } else if (status.prompt->kind == InstallerPromptKind::FilesInUse) {
      details.push_back(Text(installer_strings::files_in_use));
    }
    if (!status.prompt->message.empty()) {
      details.push_back(ScrollView {
        Text(status.prompt->message).With(Foreground(theme.colors.on_surface_variant)),
      }.With(Grow()));
    }
    actions = PromptActions(installer, *status.prompt, theme);
  } else if (status.phase == InstallerPhase::Detecting) {
    eyebrow = installer_strings::welcome;
    heading = installer_strings::preparing_setup;
    details.push_back(
        Text(installer_strings::checking_installed_version).With(Foreground(theme.colors.on_surface_variant))
    );
    details.push_back(ProgressBar());
  } else if (status.phase == InstallerPhase::Ready &&
             status.product == InstallerProductState::NewerVersion) {
    eyebrow = installer_strings::version_check;
    heading = installer_strings::newer_version_installed;
    details.push_back(Text(installer_strings::remove_newer_version)
                          .With(Foreground(theme.colors.on_surface_variant)));
    actions.push_back(
        Button(installer_strings::close).OnClick([window] { window.Close(); }).With(Frame{.min_width = 104.0F})
    );
  } else if (status.phase == InstallerPhase::Ready && status.product == InstallerProductState::SameVersion) {
    eyebrow = installer_strings::maintenance;
    heading = installer_strings::manage_installation;
    details.push_back(
        Text(installer_strings::already_installed).With(Foreground(theme.colors.on_surface_variant))
    );
    leading_actions.push_back(SecondaryAction(
        Button(installer_strings::uninstall).OnClick([installer] { installer.Uninstall(); }), theme
    ));
    actions.push_back(
        SecondaryAction(Button(installer_strings::cancel).OnClick([window] { window.Close(); }), theme)
    );
    actions.push_back(
        Button(installer_strings::repair)
            .OnClick([installer] { installer.Repair(); })
            .With(Frame{.min_width = 104.0F})
    );
  } else if (status.phase == InstallerPhase::Ready &&
             (status.product == InstallerProductState::Absent || status.product == InstallerProductState::Present)) {
    const bool is_update = status.product == InstallerProductState::Present;
    const TextEditingValue destination_value = destination->value_or(
        TextEditingValue::FromText(InstallPathText(status.default_destination))
    );
    const std::optional<std::filesystem::path> destination_path = ParseInstallPath(destination_value.text);
    const std::filesystem::path browse_initial = destination_path.value_or(status.default_destination);
    const bool create_desktop_shortcut =
        desktop_shortcut->value_or(status.default_create_desktop_shortcut);
    eyebrow = is_update ? installer_strings::update_stage : installer_strings::installation;
    heading = is_update ? installer_strings::ready_to_update : installer_strings::ready_to_install;
    details.push_back(
        Text(is_update ? installer_strings::update_options : installer_strings::installation_options)
            .With(Foreground(theme.colors.on_surface_variant))
    );
    details.push_back(Row {
      TextField(destination_value)
          .Label(installer_strings::installation_folder)
          .Variant(TextFieldVariant::Outlined)
          .Validation(
              destination_path ? ValidationResult::None()
                               : ValidationResult::Invalid(installer_strings::invalid_installation_folder)
          )
          .OnChanged([destination](const TextEditingValue& value) { destination = value; })
          .With(Grow()),
      SecondaryAction(
          Button(installer_strings::browse).OnClick([installer, destination, browse_initial, tasks] {
            tasks.Launch([installer, destination, browse_initial]() -> Task<void> {
              const std::optional<std::filesystem::path> selected =
                  co_await installer.ChooseDestinationAsync(browse_initial);
              if (selected) {
                destination = TextEditingValue::FromText(InstallPathText(*selected));
              }
            });
          }),
          theme
      ),
    }.With(
        Spacing(10.0F),
        CrossAlign(destination_path ? CrossAxisAlignment::End : CrossAxisAlignment::Center)
    ));
    if (status.installed_size) {
      std::vector<View> sizes{
          Text(installer_strings::estimated_size),
          Text(DisplaySize(*status.installed_size)),
      };
      if (destination_path) {
        if (const auto available = InstallerHandle::AvailableSpace(*destination_path)) {
          sizes.push_back(Text(installer_strings::free_space));
          sizes.push_back(Text(DisplaySize(*available)).With(
              Foreground(*available < *status.installed_size ? theme.colors.error : theme.colors.on_surface_variant)
          ));
        }
      }
      details.push_back(Row(std::move(sizes)).With(Spacing(8.0F), Foreground(theme.colors.on_surface_variant)));
    }
    details.push_back(Row {
      Checkbox(installer_strings::create_desktop_shortcut, create_desktop_shortcut)
          .OnChanged([desktop_shortcut](bool enabled) { desktop_shortcut = enabled; }),
    }.With(CrossAlign(CrossAxisAlignment::Center)));
    actions.push_back(
        SecondaryAction(Button(installer_strings::cancel).OnClick([window] { window.Close(); }), theme)
    );
    actions.push_back(
        Button(is_update ? installer_strings::update : installer_strings::install)
            .OnClick([installer, destination_path, create_desktop_shortcut] {
              if (destination_path) {
                installer.Install({
                    .destination = *destination_path,
                    .create_desktop_shortcut = create_desktop_shortcut,
                });
              }
            })
            .With(Enabled(destination_path.has_value()), Frame{.min_width = 104.0F})
    );
  } else if (status.phase == InstallerPhase::Ready) {
    eyebrow = installer_strings::setup;
    heading = installer_strings::setup_could_not_continue;
    is_error_stage = true;
    details.push_back(
        Text(installer_strings::installed_version_unknown).With(Foreground(theme.colors.on_surface_variant))
    );
    actions.push_back(
        Button(installer_strings::close).OnClick([window] { window.Close(); }).With(Frame{.min_width = 104.0F})
    );
  } else if (status.phase == InstallerPhase::Planning || status.phase == InstallerPhase::Applying ||
             status.phase == InstallerPhase::Canceling) {
    eyebrow = installer_strings::installing;
    heading = installer_strings::installing_product;
    if (status.phase == InstallerPhase::Canceling) {
      eyebrow = installer_strings::rollback;
      heading = installer_strings::canceling_and_rolling_back;
    } else if (status.action == InstallerAction::Repair) {
      eyebrow = installer_strings::repairing;
      heading = installer_strings::repairing_product;
    } else if (status.action == InstallerAction::Uninstall) {
      eyebrow = installer_strings::removing;
      heading = installer_strings::uninstalling_product;
    } else if (status.product == InstallerProductState::Present) {
      eyebrow = installer_strings::update_stage;
      heading = installer_strings::updating_product;
    }
    const bool canceling = status.phase == InstallerPhase::Canceling;
    StringVariant message = ProgressMessage(canceling ? InstallerStep::RollingBack : status.step);
    if (status.awaiting_elevation && !canceling) {
      message = installer_strings::approving;
    }
    if (status.busy_retry && !canceling) {
      details.push_back(Row {
        Text(installer_strings::retry_busy),
        Text(std::to_string(status.busy_retry)),
      }.With(Spacing(6.0F)));
      details.push_back(ProgressBar());
    } else if (status.progress_known && !canceling) {
      const int percent = std::min(99, static_cast<int>(std::lround(status.progress * 100.0F)));
      details.push_back(Row {
        Text(std::move(message)).With(Foreground(theme.colors.on_surface_variant), Grow()),
        Text(std::to_string(percent) + "%").With(Foreground(theme.colors.on_surface_variant)),
      }.With(Spacing(12.0F), CrossAlign(CrossAxisAlignment::Center)));
      details.push_back(ProgressBar(status.progress));
    } else {
      details.push_back(Text(std::move(message)).With(Foreground(theme.colors.on_surface_variant)));
      details.push_back(ProgressBar());
    }
    if (!canceling && status.step != InstallerStep::RollingBack && status.step != InstallerStep::WaitingForResult) {
      actions.push_back(
          SecondaryAction(Button(installer_strings::cancel).OnClick([installer] { installer.Cancel(); }), theme)
      );
    }
  } else if (status.phase == InstallerPhase::Completed) {
    eyebrow = installer_strings::complete;
    heading = status.action == InstallerAction::Uninstall ? installer_strings::application_removed
                                                          : installer_strings::installation_complete;
    is_completed = true;
    StringVariant message;
    if (status.action == InstallerAction::Uninstall) {
      message = status.restart == InstallerRestart::Required ? installer_strings::application_removed_restart_message
                                                              : installer_strings::application_removed_message;
    } else {
      message = status.restart == InstallerRestart::Required
                    ? installer_strings::installation_complete_restart_message
                    : installer_strings::installation_complete_message;
    }
    details.push_back(Text(std::move(message)).With(Foreground(theme.colors.on_surface_variant)));
    actions.push_back(
        Button(installer_strings::close).OnClick([window] { window.Close(); }).With(Frame{.min_width = 104.0F})
    );
    if (launch_failed) {
      details.push_back(Text(installer_strings::launch_failed).With(Foreground(theme.colors.error)));
    } else if (status.can_launch) {
      actions.back() = SecondaryAction(std::move(actions.back()), theme);
      actions.push_back(Button(installer_strings::launch_app).OnClick([installer, window, launch_failed] {
        if (installer.LaunchApplication()) {
          window.Close();
        } else {
          launch_failed = true;
        }
      }));
    }
  } else if (status.phase == InstallerPhase::Canceled) {
    eyebrow = installer_strings::canceled;
    heading = installer_strings::installation_canceled;
    details.push_back(
        Text(status.elevation_canceled ? installer_strings::approval_canceled : installer_strings::no_further_changes)
            .With(Foreground(theme.colors.on_surface_variant))
    );
    actions.push_back(
        Button(installer_strings::close).OnClick([window] { window.Close(); }).With(Frame{.min_width = 104.0F})
    );
  } else if (status.failure) {
    eyebrow = installer_strings::setup_error;
    heading = installer_strings::installation_failed;
    is_error_stage = true;
    const bool busy = status.failure->code == 1618 || status.failure->code == 0x80070652U;
    StringVariant message = busy ? StringVariant(installer_strings::installer_busy)
                                 : StringVariant(status.failure->message);
    const auto code = std::format("0x{:08X}", status.failure->code);
    details.push_back(Text(code).With(Foreground(theme.colors.error)));
    details.push_back(ScrollView {
      Text(std::move(message)).With(Foreground(theme.colors.error)),
    }.With(Grow()));
    if (diagnostic_error) {
      details.push_back(Text(installer_strings::diagnostics_failed));
    }
    if (!status.bundle_log.empty()) {
      leading_actions.push_back(SecondaryAction(
          Button(installer_strings::show_log).OnClick([installer, diagnostic_error] {
            diagnostic_error = !installer.RevealLog();
          }), theme
      ));
    }
    if (clipboard) {
      leading_actions.push_back(SecondaryAction(
          Button(copied ? installer_strings::copied : installer_strings::copy_details)
              .OnClick([clipboard, copied, diagnostic_error, code, status] {
                const bool ok = clipboard->WriteText(code + "\n" + status.failure->message + "\n" +
                                                     InstallPathText(status.bundle_log) + "\n" +
                                                     InstallPathText(status.package_log));
                copied = ok;
                diagnostic_error = !ok;
              }), theme
      ));
    }
    actions.push_back(
        Button(installer_strings::close).OnClick([window] { window.Close(); }).With(Frame{.min_width = 104.0F})
    );
  }

  View heading_view = Text(std::move(heading), TextRole::Title).With(FontSize(theme.typography.headline_small));
  if (is_completed) {
    heading_view = Row {
      CompletionMark(theme),
      std::move(heading_view),
    }.With(Spacing(10.0F), CrossAlign(CrossAxisAlignment::Center));
  }

  std::vector<View> panel{
      std::move(heading_view),
  };
  panel.insert(panel.end(), std::make_move_iterator(details.begin()), std::make_move_iterator(details.end()));

  std::vector<View> content{
      InstallerHeader(std::move(eyebrow), is_error_stage, theme, status),
      Divider(),
      Column(std::move(panel)).With(
          Spacing(status.recovering ? 7.0F : 14.0F),
          MainAlign(MainAxisAlignment::Start),
          CrossAlign(CrossAxisAlignment::Stretch),
          Grow()
      ),
  };

  if (!leading_actions.empty() || !actions.empty()) {
    std::vector<View> footer;
    footer.insert(footer.end(), std::make_move_iterator(leading_actions.begin()),
                  std::make_move_iterator(leading_actions.end()));
    footer.push_back(Spacer().With(Grow()));
    footer.insert(footer.end(), std::make_move_iterator(actions.begin()), std::make_move_iterator(actions.end()));
    content.push_back(Divider());
    content.push_back(Row(std::move(footer)).With(
        Spacing(10.0F),
        CrossAlign(CrossAxisAlignment::Center)
    ));
  }

  Dialog restart_dialog;
  if (restart_prompt) {
    restart_dialog = Dialog{
        .visible = true,
        .content = [installer, prompt = *status.prompt] { return RestartDialog(installer, prompt); },
        .dismiss_on_cancel = true,
        .on_dismiss_request = [installer, id = status.prompt->id] { installer.Respond(id, InstallerPromptChoice::No); },
    };
  }

  return Column(std::move(content)).With(
      Padding(EdgeInsets::Symmetric(32.0F, 24.0F)),
      Spacing(20.0F),
      CrossAlign(CrossAxisAlignment::Stretch),
      Background(theme.colors.surface),
      Grow(),
      std::move(restart_dialog)
  );
}

View InstallerPage() {
  return HuxerTheme {
    InstallerContent(),
  };
}

const Application application{
    InstallerPage,
    {
        .window = {
            .title = "@PROJECT_NAME@",
            .initial_size = {660.0F, 476.0F},
            .minimum_size = Size{620.0F, 460.0F},
        },
        .show_debug_overlay = false,
        .window_hooks = {InstallInstallerSession},
    },
};
