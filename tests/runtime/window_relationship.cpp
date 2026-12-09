#include "runtime_test_support.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace huxerui::test {

namespace {

using ModalState = std::pair<bool, bool>;

View RelationshipApp() {
  return Spacer();
}

class RelationshipTestWindow final : public TestPlatform {
public:
  RelationshipTestWindow(std::string title, int& destroyed, std::vector<std::string>& destroyed_titles)
      : title_(std::move(title)), destroyed_(destroyed), destroyed_titles_(destroyed_titles) {}

  ~RelationshipTestWindow() override {
    huxerui::UiWindow::Retire();
    ++destroyed_;
    destroyed_titles_.push_back(title_);
  }

  void Initialize(huxerui::Runtime& runtime, ViewFactory content, const WindowOptions& options) {
    InitializeWindow(runtime, std::move(content), options,
                     ResourceConfiguration{Locale::Default(), 1.0F},
                     WindowLifecycleState::Background);
    SetWindowMetrics({.viewport = options.initial_size});
  }

  void RequestWindowCommand(WindowCommand command) override {
    TestPlatform::RequestWindowCommand(command);
    if (command == WindowCommand::Close) {
      huxerui::UiWindow::CloseWindow();
    }
  }

  void ApplyWindowOwnership(huxerui::UiWindow* owner) override {
    applied_owners.push_back(owner);
  }

  void ApplyWindowModalState(bool modal, bool blocked) override {
    applied_modal_states.emplace_back(modal, blocked);
  }

  [[nodiscard]] bool Initialized() const noexcept {
    return huxerui::UiWindow::IsInitialized();
  }

  std::vector<huxerui::UiWindow*> applied_owners;
  std::vector<ModalState> applied_modal_states;

private:
  std::string title_;
  int& destroyed_;
  std::vector<std::string>& destroyed_titles_;
};

class RelationshipWindowPlatform final : public TestPlatform {
public:
  using TestPlatform::TestPlatform;

  ~RelationshipWindowPlatform() override {
    huxerui::Runtime::Retire();
  }

  bool SupportsMultipleWindows() const noexcept override {
    return true;
  }

  std::unique_ptr<huxerui::UiWindow> CreateUiWindow(ViewFactory content, const WindowOptions& options) override {
    auto window = std::make_unique<RelationshipTestWindow>(options.title, destroyed_windows, destroyed_titles);
    window->Initialize(*this, std::move(content), options);
    created_windows.push_back(window.get());
    return window;
  }

  std::vector<RelationshipTestWindow*> created_windows;
  int destroyed_windows = 0;
  std::vector<std::string> destroyed_titles;
};

[[nodiscard]] bool ReceivedCommand(const TestPlatform& platform, WindowCommand command) {
  return std::find(platform.window_commands.begin(), platform.window_commands.end(), command) !=
         platform.window_commands.end();
}

} // namespace

TEST_CASE("OwnedWindowAppliesOwnershipAndRetiresDeepestFirstWithOwner") {
  RelationshipWindowPlatform platform;
  Application application{RelationshipApp, {.show_debug_overlay = false}};
  RuntimeLifetime lifetime(application, platform);
  const WindowHandle primary = UseApplication().OpenWindow(RelationshipApp, {.title = "primary"});
  const WindowHandle child = UseApplication().OpenWindow(
      RelationshipApp,
      {.title = "child"},
      {.owner = primary, .modal = false}
  );
  const WindowHandle grandchild = UseApplication().OpenWindow(
      RelationshipApp,
      {.title = "grandchild"},
      {.owner = child, .modal = false}
  );

  REQUIRE(platform.created_windows.size() == 3);
  REQUIRE(platform.created_windows[1]->applied_owners == std::vector<huxerui::UiWindow*>{platform.created_windows[0]});
  REQUIRE(platform.created_windows[2]->applied_owners == std::vector<huxerui::UiWindow*>{platform.created_windows[1]});

  primary.Close();
  platform.RunPlatformModuleTasks();

  REQUIRE_FALSE(primary.IsOpen());
  REQUIRE_FALSE(child.IsOpen());
  REQUIRE_FALSE(grandchild.IsOpen());
  REQUIRE(platform.destroyed_windows == 3);
  REQUIRE(platform.destroyed_titles == std::vector<std::string>{"grandchild", "child", "primary"});
}

TEST_CASE("ModalWindowBlocksItsOwnerAndReactivatesOnClose") {
  RelationshipWindowPlatform platform;
  Application application{RelationshipApp, {.show_debug_overlay = false}};
  RuntimeLifetime lifetime(application, platform);
  const WindowHandle primary = UseApplication().OpenWindow(RelationshipApp, {.title = "primary"});
  const WindowHandle settings = UseApplication().OpenWindow(
      RelationshipApp,
      {.title = "settings"},
      {.owner = primary, .modal = true}
  );

  REQUIRE(platform.created_windows.size() == 2);
  REQUIRE(platform.created_windows[0]->applied_modal_states.back() == ModalState{false, true});
  REQUIRE(platform.created_windows[1]->applied_modal_states.back() == ModalState{true, false});

  settings.Close();
  platform.RunPlatformModuleTasks();

  REQUIRE(platform.created_windows[0]->applied_modal_states.back() == ModalState{false, false});
  REQUIRE(ReceivedCommand(*platform.created_windows[0], WindowCommand::Activate));
  REQUIRE(platform.destroyed_windows == 1);
}

TEST_CASE("ApplicationModalBlocksEveryOtherWindowIncludingLaterWindows") {
  RelationshipWindowPlatform platform;
  Application application{RelationshipApp, {.show_debug_overlay = false}};
  RuntimeLifetime lifetime(application, platform);
  const WindowHandle primary = UseApplication().OpenWindow(RelationshipApp, {.title = "primary"});
  const WindowHandle secondary = UseApplication().OpenWindow(RelationshipApp, {.title = "secondary"});
  const WindowHandle dialog = UseApplication().OpenWindow(
      RelationshipApp,
      {.title = "dialog"},
      {.owner = std::nullopt, .modal = true}
  );
  const WindowHandle later = UseApplication().OpenWindow(RelationshipApp, {.title = "later"});
  static_cast<void>(primary);
  static_cast<void>(secondary);
  static_cast<void>(later);

  REQUIRE(platform.created_windows.size() == 4);
  REQUIRE(platform.created_windows[0]->applied_modal_states.back() == ModalState{false, true});
  REQUIRE(platform.created_windows[1]->applied_modal_states.back() == ModalState{false, true});
  REQUIRE(platform.created_windows[2]->applied_modal_states.back() == ModalState{true, false});
  REQUIRE(platform.created_windows[3]->applied_modal_states.back() == ModalState{false, true});

  dialog.Close();
  platform.RunPlatformModuleTasks();

  REQUIRE(platform.created_windows[0]->applied_modal_states.back() == ModalState{false, false});
  REQUIRE(platform.created_windows[1]->applied_modal_states.back() == ModalState{false, false});
  REQUIRE(platform.created_windows[3]->applied_modal_states.back() == ModalState{false, false});
}

TEST_CASE("OwnedModalKeepsItsOwnChainAndUnrelatedWindowsInteractive") {
  RelationshipWindowPlatform platform;
  Application application{RelationshipApp, {.show_debug_overlay = false}};
  RuntimeLifetime lifetime(application, platform);
  const WindowHandle primary = UseApplication().OpenWindow(RelationshipApp, {.title = "primary"});
  const WindowHandle unrelated = UseApplication().OpenWindow(RelationshipApp, {.title = "unrelated"});
  const WindowHandle settings = UseApplication().OpenWindow(
      RelationshipApp,
      {.title = "settings"},
      {.owner = primary, .modal = true}
  );
  const WindowHandle helper = UseApplication().OpenWindow(
      RelationshipApp,
      {.title = "helper"},
      {.owner = settings, .modal = false}
  );
  static_cast<void>(unrelated);
  static_cast<void>(helper);

  REQUIRE(platform.created_windows.size() == 4);
  REQUIRE(platform.created_windows[0]->applied_modal_states.back() == ModalState{false, true});
  REQUIRE(platform.created_windows[1]->applied_modal_states.back() == ModalState{false, false});
  REQUIRE(platform.created_windows[2]->applied_modal_states.back() == ModalState{true, false});
  REQUIRE(platform.created_windows[3]->applied_modal_states.back() == ModalState{false, false});
}

TEST_CASE("SetRelationshipSupportsDynamicReparentingDetachingAndModalityChanges") {
  RelationshipWindowPlatform platform;
  Application application{RelationshipApp, {.show_debug_overlay = false}};
  RuntimeLifetime lifetime(application, platform);
  const WindowHandle first = UseApplication().OpenWindow(RelationshipApp, {.title = "first"});
  const WindowHandle second = UseApplication().OpenWindow(RelationshipApp, {.title = "second"});
  const WindowHandle tool = UseApplication().OpenWindow(
      RelationshipApp,
      {.title = "tool"},
      {.owner = first, .modal = false}
  );

  REQUIRE(platform.created_windows[2]->applied_owners.back() == platform.created_windows[0]);
  REQUIRE(platform.created_windows[0]->applied_modal_states.back() == ModalState{false, false});
  REQUIRE(platform.created_windows[1]->applied_modal_states.back() == ModalState{false, false});

  tool.SetRelationship({.owner = second, .modal = true});
  REQUIRE(platform.created_windows[2]->applied_owners.back() == platform.created_windows[1]);
  REQUIRE(platform.created_windows[0]->applied_modal_states.back() == ModalState{false, false});
  REQUIRE(platform.created_windows[1]->applied_modal_states.back() == ModalState{false, true});
  REQUIRE(platform.created_windows[2]->applied_modal_states.back() == ModalState{true, false});

  tool.SetRelationship({.owner = std::nullopt, .modal = false});
  REQUIRE(platform.created_windows[2]->applied_owners.back() == nullptr);
  REQUIRE(platform.created_windows[1]->applied_modal_states.back() == ModalState{false, false});
  REQUIRE(platform.created_windows[2]->applied_modal_states.back() == ModalState{false, false});

  // Closing the former owners leaves the detached window open.
  first.Close();
  second.Close();
  platform.RunPlatformModuleTasks();
  REQUIRE_FALSE(first.IsOpen());
  REQUIRE_FALSE(second.IsOpen());
  REQUIRE(tool.IsOpen());
}

TEST_CASE("RelationshipRejectsSelfOwnershipAndCycles") {
  RelationshipWindowPlatform platform;
  Application application{RelationshipApp, {.show_debug_overlay = false}};
  RuntimeLifetime lifetime(application, platform);
  const WindowHandle primary = UseApplication().OpenWindow(RelationshipApp, {.title = "primary"});
  const WindowHandle first = UseApplication().OpenWindow(
      RelationshipApp,
      {.title = "first"},
      {.owner = primary, .modal = false}
  );
  const WindowHandle second = UseApplication().OpenWindow(
      RelationshipApp,
      {.title = "second"},
      {.owner = first, .modal = false}
  );

  REQUIRE_THROWS_AS(first.SetRelationship({.owner = first, .modal = false}), std::invalid_argument);
  REQUIRE_THROWS_AS(primary.SetRelationship({.owner = second, .modal = false}), std::invalid_argument);
}

TEST_CASE("RelationshipRejectsRetiredWindows") {
  RelationshipWindowPlatform platform;
  Application application{RelationshipApp, {.show_debug_overlay = false}};
  RuntimeLifetime lifetime(application, platform);
  const WindowHandle primary = UseApplication().OpenWindow(RelationshipApp, {.title = "primary"});
  const WindowHandle retired = UseApplication().OpenWindow(RelationshipApp, {.title = "retired"});
  detail::InternalAccess::RetireWindow(*platform.created_windows[1]);
  const WindowHandle live = UseApplication().OpenWindow(RelationshipApp, {.title = "live"});
  static_cast<void>(primary);

  REQUIRE_THROWS_AS(live.SetRelationship({.owner = retired, .modal = false}), std::logic_error);
  REQUIRE_THROWS_AS(retired.SetRelationship({.owner = live, .modal = false}), std::logic_error);
  REQUIRE_THROWS_AS(
      UseApplication().OpenWindow(RelationshipApp, {.title = "invalid"}, {.owner = retired, .modal = false}),
      std::logic_error
  );
  REQUIRE(platform.created_windows.size() == 3);
}

TEST_CASE("RelationshipRejectsHandlesFromAnotherRuntime") {
  RelationshipWindowPlatform platform;
  Application application{RelationshipApp, {.show_debug_overlay = false}};
  RuntimeLifetime runtime(application, platform);
  const auto app = UseApplication();
  const auto primary = app.OpenWindow(RelationshipApp, {.title = "primary"});

  RelationshipWindowPlatform foreign;
  detail::InternalAccess::InitializeRuntime(foreign, application, LaunchActivation{}, false);
  std::optional<WindowHandle> foreign_handle;
  const auto foreign_window = foreign.CreateUiWindow([&] {
    foreign_handle = UseWindow();
    return Spacer();
  }, {.title = "foreign"});
  foreign_window->BuildFrame();
  REQUIRE(foreign_handle.has_value());

  REQUIRE_THROWS_AS(primary.SetRelationship({.owner = foreign_handle}), std::logic_error);
  REQUIRE_THROWS_AS(foreign_handle->SetRelationship({.owner = primary}), std::logic_error);
  REQUIRE_THROWS_AS(app.OpenWindow(RelationshipApp, {}, {.owner = foreign_handle}), std::logic_error);
  REQUIRE(platform.created_windows.size() == 1);
  REQUIRE(primary.IsOpen());
  REQUIRE(foreign_handle->IsOpen());
}

TEST_CASE("WindowHandleCloseRetiresOwnedChainAndHonorsQuitPolicy") {
  RelationshipWindowPlatform platform;
  Application application{RelationshipApp, {.show_debug_overlay = false, .quit_on_last_window_closed = false}};
  RuntimeLifetime lifetime(application, platform);
  const WindowHandle primary = UseApplication().OpenWindow(RelationshipApp, {.title = "primary"});
  const WindowHandle settings = UseApplication().OpenWindow(
      RelationshipApp,
      {.title = "settings"},
      {.owner = primary, .modal = true}
  );
  const WindowHandle helper = UseApplication().OpenWindow(
      RelationshipApp,
      {.title = "helper"},
      {.owner = settings, .modal = false}
  );

  REQUIRE(platform.created_windows.size() == 3);
  primary.Close();
  platform.RunPlatformModuleTasks();

  REQUIRE_FALSE(primary.IsOpen());
  REQUIRE_FALSE(settings.IsOpen());
  REQUIRE_FALSE(helper.IsOpen());
  REQUIRE(platform.destroyed_windows == 3);
  REQUIRE(platform.application_quit_requests == 0);

  const WindowHandle again = UseApplication().OpenWindow(RelationshipApp, {.title = "again"});
  static_cast<void>(again);
  REQUIRE(platform.created_windows.size() == 4);
  REQUIRE(platform.created_windows[3]->Initialized());
}

TEST_CASE("SiblingModalWindowsStackAndOnlyReactivateOwnerWhenLastModalCloses") {
  RelationshipWindowPlatform platform;
  Application application{RelationshipApp, {.show_debug_overlay = false}};
  RuntimeLifetime lifetime(application, platform);
  const WindowHandle primary = UseApplication().OpenWindow(RelationshipApp, {.title = "primary"});
  const WindowHandle first = UseApplication().OpenWindow(
      RelationshipApp,
      {.title = "first"},
      {.owner = primary, .modal = true}
  );
  const WindowHandle second = UseApplication().OpenWindow(
      RelationshipApp,
      {.title = "second"},
      {.owner = primary, .modal = true}
  );

  // The owner stays blocked and the older sibling yields to the newer one, which stays interactive.
  REQUIRE(platform.created_windows.size() == 3);
  REQUIRE(platform.created_windows[0]->applied_modal_states.back() == ModalState{false, true});
  REQUIRE(platform.created_windows[1]->applied_modal_states.back() == ModalState{true, true});
  REQUIRE(platform.created_windows[2]->applied_modal_states.back() == ModalState{true, false});

  platform.created_windows[0]->window_commands.clear();
  second.Close();
  platform.RunPlatformModuleTasks();

  // Closing the newer sibling unblocks the older modal while keeping the owner blocked and unactivated.
  REQUIRE(platform.created_windows[0]->applied_modal_states.back() == ModalState{false, true});
  REQUIRE(platform.created_windows[1]->applied_modal_states.back() == ModalState{true, false});
  REQUIRE_FALSE(ReceivedCommand(*platform.created_windows[0], WindowCommand::Activate));

  first.Close();
  platform.RunPlatformModuleTasks();

  REQUIRE(platform.created_windows[0]->applied_modal_states.back() == ModalState{false, false});
  REQUIRE(ReceivedCommand(*platform.created_windows[0], WindowCommand::Activate));
}

TEST_CASE("ApplicationModalWindowsStackSoNewestStaysInteractive") {
  RelationshipWindowPlatform platform;
  Application application{RelationshipApp, {.show_debug_overlay = false}};
  RuntimeLifetime lifetime(application, platform);
  const WindowHandle primary = UseApplication().OpenWindow(RelationshipApp, {.title = "primary"});
  const WindowHandle first = UseApplication().OpenWindow(
      RelationshipApp,
      {.title = "first"},
      {.owner = std::nullopt, .modal = true}
  );
  const WindowHandle second = UseApplication().OpenWindow(
      RelationshipApp,
      {.title = "second"},
      {.owner = std::nullopt, .modal = true}
  );
  static_cast<void>(primary);

  REQUIRE(platform.created_windows.size() == 3);
  REQUIRE(platform.created_windows[0]->applied_modal_states.back() == ModalState{false, true});
  REQUIRE(platform.created_windows[1]->applied_modal_states.back() == ModalState{true, true});
  REQUIRE(platform.created_windows[2]->applied_modal_states.back() == ModalState{true, false});

  second.Close();
  platform.RunPlatformModuleTasks();

  REQUIRE(platform.created_windows[0]->applied_modal_states.back() == ModalState{false, true});
  REQUIRE(platform.created_windows[1]->applied_modal_states.back() == ModalState{true, false});

  first.Close();
  platform.RunPlatformModuleTasks();

  REQUIRE(platform.created_windows[0]->applied_modal_states.back() == ModalState{false, false});
}

} // namespace huxerui::test
