#include "runtime_test_support.h"

#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace huxerui::test {
namespace {

class FakeGlobalShortcutTransport final : public huxerui::detail::GlobalShortcutTransport {
public:
  struct PendingSet {
    std::vector<huxerui::detail::ResolvedGlobalShortcut> shortcuts;
    huxerui::detail::GlobalShortcutSetCompletion completion;
    bool canceled = false;
  };

  struct PendingClear {
    huxerui::detail::GlobalShortcutClearCompletion completion;
    bool canceled = false;
  };

  GlobalShortcutCapabilities Capabilities() const noexcept override {
    return capabilities;
  }

  void SetCallbacks(huxerui::detail::GlobalShortcutTransportCallbacks value) override {
    ++callback_updates;
    callbacks = std::move(value);
  }

  std::function<void()> SetShortcuts(std::vector<huxerui::detail::ResolvedGlobalShortcut> shortcuts,
                                     huxerui::detail::GlobalShortcutSetCompletion completion) override {
    ++set_calls;
    if (defer_operations) {
      auto pending = std::make_shared<PendingSet>(PendingSet{
          .shortcuts = std::move(shortcuts),
          .completion = std::move(completion),
          .canceled = false,
      });
      pending_sets.push_back(pending);
      return [pending]() { pending->canceled = true; };
    }
    std::vector<GlobalShortcutBinding> bindings;
    bindings.reserve(shortcuts.size());
    for (const auto& item : shortcuts) {
      if (!item.preferred_trigger.has_value()) {
        bindings.push_back(GlobalShortcutBinding{
            .identifier = item.identifier,
            .status = GlobalShortcutStatus::Unbound,
            .trigger = std::nullopt,
            .trigger_description = {},
        });
      } else if (conflict_identifier.has_value() && *conflict_identifier == item.identifier) {
        bindings.push_back(GlobalShortcutBinding{
            .identifier = item.identifier,
            .status = GlobalShortcutStatus::Conflict,
            .trigger = std::nullopt,
            .trigger_description = {},
        });
      } else {
        bindings.push_back(GlobalShortcutBinding{
            .identifier = item.identifier,
            .status = GlobalShortcutStatus::Bound,
            .trigger = capabilities.system_managed_bindings ? std::nullopt : item.preferred_trigger,
            .trigger_description = huxerui::detail::FormatKeyCombination(*item.preferred_trigger),
        });
      }
    }
    completion(std::move(bindings));
    return {};
  }

  std::function<void()> Clear(huxerui::detail::GlobalShortcutClearCompletion completion) override {
    ++clear_calls;
    if (defer_operations) {
      auto pending = std::make_shared<PendingClear>(PendingClear{
          .completion = std::move(completion),
          .canceled = false,
      });
      pending_clears.push_back(pending);
      return [pending]() { pending->canceled = true; };
    }
    completion();
    return {};
  }

  void Disconnect() noexcept override {
    ++disconnect_calls;
  }

  GlobalShortcutCapabilities capabilities{
      .available = true,
      .system_managed_bindings = false,
  };
  bool defer_operations = false;
  std::optional<std::string> conflict_identifier;
  int callback_updates = 0;
  int set_calls = 0;
  int clear_calls = 0;
  int disconnect_calls = 0;
  huxerui::detail::GlobalShortcutTransportCallbacks callbacks;
  std::vector<std::shared_ptr<PendingSet>> pending_sets;
  std::vector<std::shared_ptr<PendingClear>> pending_clears;
};

View ApplicationOnlyApp() {
  UseApplication();
  return {};
}

int binding_observer_compositions = 0;
std::vector<GlobalShortcutBinding> observed_bindings;
std::optional<GlobalShortcutHandle> observed_handle;
std::optional<TaskScope> observed_app_tasks;

View BindingObserverApp() {
  const auto shortcuts = UseApplication().GlobalShortcuts();
  observed_handle = shortcuts;
  observed_app_tasks = UseApplicationTaskScope();
  observed_bindings = shortcuts.Bindings();
  ++binding_observer_compositions;
  return Text(std::to_string(observed_bindings.size()));
}

} // namespace

TEST_CASE("Global shortcuts report unavailable cleanly when host supplies no transport") {
  TestPlatform platform;
  Application application(ApplicationOnlyApp, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);

  const auto shortcuts = UseApplication().GlobalShortcuts();
  REQUIRE(shortcuts.Capabilities() == GlobalShortcutCapabilities{false, false});
  REQUIRE(shortcuts.Bindings().empty());

  std::optional<std::vector<GlobalShortcutBinding>> result;
  bool cleared = false;
  UseApplicationTaskScope().Launch([&]() -> Task<void> {
    std::vector<GlobalShortcut> items;
    items.push_back(GlobalShortcut{
        .identifier = "capture",
        .description = "Capture screen",
        .preferred_trigger = KeyCombination{.key = Key::K, .modifiers = {.shift = true, .control = true}},
    });
    result = co_await shortcuts.SetShortcutsAsync(std::move(items));
    co_await shortcuts.ClearAsync();
    cleared = true;
  });
  platform.RunPlatformModuleTasks();

  REQUIRE(result.has_value());
  REQUIRE(result->size() == 1);
  REQUIRE((*result)[0].identifier == "capture");
  REQUIRE((*result)[0].status == GlobalShortcutStatus::Unavailable);
  REQUIRE_FALSE((*result)[0].trigger.has_value());
  REQUIRE((*result)[0].trigger_description.empty());
  REQUIRE(cleared);
  REQUIRE(shortcuts.Bindings().empty());
}

TEST_CASE("Global shortcuts remain uninitialized until used and serialize mutations with reactive Bindings") {
  binding_observer_compositions = 0;
  observed_bindings.clear();
  observed_handle.reset();
  observed_app_tasks.reset();

  TestPlatform platform;
  auto transport = std::make_shared<FakeGlobalShortcutTransport>();
  transport->capabilities = {.available = true, .system_managed_bindings = true};
  transport->defer_operations = true;
  platform.global_shortcut_transport = transport;

  UiWindow runtime(BindingObserverApp, platform);
  runtime.SetWindowMetrics({.viewport = {320.0F, 240.0F}});
  runtime.BuildFrame();

  REQUIRE(binding_observer_compositions == 1);
  REQUIRE(observed_bindings.empty());
  REQUIRE(transport->callback_updates == 0);
  REQUIRE(observed_handle.has_value());
  REQUIRE(observed_app_tasks.has_value());

  const auto shortcuts = *observed_handle;
  REQUIRE(shortcuts.Capabilities() == GlobalShortcutCapabilities{true, true});
  REQUIRE(transport->callback_updates == 0);

  std::optional<std::vector<GlobalShortcutBinding>> first_result;
  bool clear_done = false;
  observed_app_tasks->Launch([&]() -> Task<void> {
    std::vector<GlobalShortcut> items;
    items.push_back(GlobalShortcut{
        .identifier = "toggle",
        .description = "Toggle Assistant",
        .preferred_trigger = KeyCombination{.key = Key::Space, .modifiers = {.control = true}},
    });
    items.push_back(GlobalShortcut{
        .identifier = "unbound_action",
        .description = "Unbound Action",
    });
    first_result = co_await shortcuts.SetShortcutsAsync(std::move(items));
  });
  observed_app_tasks->Launch([&]() -> Task<void> {
    co_await shortcuts.ClearAsync();
    clear_done = true;
  });
  platform.RunPlatformModuleTasks();

  REQUIRE(transport->callback_updates == 1);
  REQUIRE(transport->set_calls == 1);
  REQUIRE(transport->clear_calls == 0);
  REQUIRE(transport->pending_sets.size() == 1);

  transport->pending_sets[0]->completion({
      GlobalShortcutBinding{
          .identifier = "toggle",
          .status = GlobalShortcutStatus::Bound,
          .trigger = std::nullopt,
          .trigger_description = "Ctrl+Space",
      },
      GlobalShortcutBinding{
          .identifier = "unbound_action",
          .status = GlobalShortcutStatus::Unbound,
          .trigger = std::nullopt,
          .trigger_description = {},
      },
  });
  platform.RunPlatformModuleTasks();

  REQUIRE(first_result.has_value());
  REQUIRE(first_result->size() == 2);
  REQUIRE((*first_result)[0].status == GlobalShortcutStatus::Bound);
  REQUIRE((*first_result)[0].trigger_description == "Ctrl+Space");
  REQUIRE((*first_result)[1].status == GlobalShortcutStatus::Unbound);
  REQUIRE(shortcuts.Bindings() == *first_result);
  REQUIRE(transport->clear_calls == 1);
  REQUIRE_FALSE(clear_done);

  runtime.BuildFrame();
  REQUIRE(binding_observer_compositions == 2);
  REQUIRE(observed_bindings.size() == 2);

  // External system-managed update (e.g. Wayland ShortcutsChanged) notifies reactive Bindings observers.
  transport->callbacks.on_bindings_changed({
      GlobalShortcutBinding{
          .identifier = "toggle",
          .status = GlobalShortcutStatus::Bound,
          .trigger = std::nullopt,
          .trigger_description = "Super+Space",
      },
  });
  platform.RunPlatformModuleTasks();
  runtime.BuildFrame();
  REQUIRE(binding_observer_compositions == 3);
  REQUIRE(observed_bindings.size() == 1);
  REQUIRE(observed_bindings[0].trigger_description == "Super+Space");

  REQUIRE(transport->pending_clears.size() == 1);
  transport->pending_clears[0]->completion();
  platform.RunPlatformModuleTasks();
  REQUIRE(clear_done);
  REQUIRE(shortcuts.Bindings().empty());

  runtime.BuildFrame();
  REQUIRE(binding_observer_compositions == 4);
  REQUIRE(observed_bindings.empty());
}

TEST_CASE("Global shortcuts deliver activations on application thread and survive without a window") {
  TestPlatform platform;
  auto transport = std::make_shared<FakeGlobalShortcutTransport>();
  platform.global_shortcut_transport = transport;
  Application application(ApplicationOnlyApp, {.show_debug_overlay = false});
  RuntimeLifetime runtime(application, platform);

  const auto shortcuts = UseApplication().GlobalShortcuts();
  std::vector<std::string> activated;
  shortcuts.OnActivated([&](const GlobalShortcutActivation& activation) {
    activated.push_back(activation.identifier);
  });

  REQUIRE_THROWS_AS(shortcuts.OnActivated([](const GlobalShortcutActivation&) {}), std::logic_error);

  transport->callbacks.on_activated("quick_capture");
  transport->callbacks.on_activated("toggle_overlay");
  platform.RunPlatformModuleTasks();

  REQUIRE(activated == std::vector<std::string>{"quick_capture", "toggle_overlay"});
}

TEST_CASE("Global shortcuts validate inputs, enforce application thread, and clean up on disconnect") {
  TestPlatform platform;
  auto transport = std::make_shared<FakeGlobalShortcutTransport>();
  platform.global_shortcut_transport = transport;
  Application application(ApplicationOnlyApp, {.show_debug_overlay = false});

  std::optional<GlobalShortcutHandle> retained;
  {
    RuntimeLifetime runtime(application, platform);
    const auto shortcuts = UseApplication().GlobalShortcuts();
    retained = shortcuts;

    REQUIRE_THROWS_AS(shortcuts.OnActivated({}), std::invalid_argument);
    REQUIRE_THROWS_AS(
        shortcuts.SetShortcutsAsync({GlobalShortcut{.identifier = "", .description = "Empty id"}}),
        std::invalid_argument
    );
    REQUIRE_THROWS_AS(
        shortcuts.SetShortcutsAsync({GlobalShortcut{.identifier = "a", .description = ""}}),
        std::invalid_argument
    );
    REQUIRE_THROWS_AS(
        shortcuts.SetShortcutsAsync({
            GlobalShortcut{.identifier = "dup", .description = "First"},
            GlobalShortcut{.identifier = "dup", .description = "Second"},
        }),
        std::invalid_argument
    );
    REQUIRE_THROWS_AS(
        shortcuts.SetShortcutsAsync({
            GlobalShortcut{
                .identifier = "bad_key",
                .description = "Modifier only",
                .preferred_trigger = KeyCombination{.key = Key::ControlLeft},
            },
        }),
        std::invalid_argument
    );
    REQUIRE_THROWS_AS(
        shortcuts.SetShortcutsAsync({
            GlobalShortcut{
                .identifier = "unknown_key",
                .description = "Unknown key",
                .preferred_trigger = KeyCombination{.key = Key::Unknown},
            },
        }),
        std::invalid_argument
    );

#if !defined(__EMSCRIPTEN__)
    auto off_thread_caps = std::async(std::launch::async, [&] { return shortcuts.Capabilities(); });
    REQUIRE_THROWS_AS(off_thread_caps.get(), std::logic_error);
    auto off_thread_bindings = std::async(std::launch::async, [&] { return shortcuts.Bindings(); });
    REQUIRE_THROWS_AS(off_thread_bindings.get(), std::logic_error);
    auto off_thread_handler = std::async(std::launch::async, [&] {
      shortcuts.OnActivated([](const GlobalShortcutActivation&) {});
    });
    REQUIRE_THROWS_AS(off_thread_handler.get(), std::logic_error);
    auto off_thread_clear = std::async(std::launch::async, [&] { return shortcuts.ClearAsync(); });
    REQUIRE_THROWS_AS(off_thread_clear.get(), std::logic_error);
#endif

    std::optional<std::vector<GlobalShortcutBinding>> bound;
    UseApplicationTaskScope().Launch([&]() -> Task<void> {
      std::vector<GlobalShortcut> items;
      items.push_back(GlobalShortcut{
          .identifier = "ok",
          .description = "OK",
          .preferred_trigger = KeyCombination{.key = Key::F9, .modifiers = {.control = true, .alt = true}},
      });
      bound = co_await shortcuts.SetShortcutsAsync(std::move(items));
    });
    platform.RunPlatformModuleTasks();
    REQUIRE(bound.has_value());
    REQUIRE(bound->size() == 1);
    REQUIRE((*bound)[0].status == GlobalShortcutStatus::Bound);
    REQUIRE((*bound)[0].trigger_description == "Ctrl+Alt+F9");
    REQUIRE(shortcuts.Bindings().size() == 1);
  }

  REQUIRE(transport->disconnect_calls == 1);
  REQUIRE(retained->Capabilities() == GlobalShortcutCapabilities{false, false});
  REQUIRE(retained->Bindings().empty());
  REQUIRE_THROWS_AS(retained->OnActivated([](const GlobalShortcutActivation&) {}), std::logic_error);
}

} // namespace huxerui::test
