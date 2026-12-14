#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <huxerui/app.h>
#include <huxerui/system.h>
#include <huxerui/task.h>

namespace huxerui::detail {

class AppResources;

struct ResolvedGlobalShortcut {
  std::string identifier;
  std::string description;
  std::optional<KeyCombination> preferred_trigger;
};

using GlobalShortcutSetCompletion = std::function<void(std::vector<GlobalShortcutBinding>)>;
using GlobalShortcutClearCompletion = std::function<void()>;

struct GlobalShortcutTransportCallbacks {
  std::function<void(std::string identifier)> on_activated;
  std::function<void(std::vector<GlobalShortcutBinding> bindings)> on_bindings_changed;
};

class GlobalShortcutTransport {
public:
  virtual ~GlobalShortcutTransport() = default;

  virtual GlobalShortcutCapabilities Capabilities() const noexcept = 0;

  virtual void SetCallbacks(GlobalShortcutTransportCallbacks callbacks) = 0;

  // An empty cancellation callback means an in-flight operation must finish before the ordered queue advances.
  virtual std::function<void()> SetShortcuts(std::vector<ResolvedGlobalShortcut> shortcuts,
                                             GlobalShortcutSetCompletion completion) = 0;

  virtual std::function<void()> Clear(GlobalShortcutClearCompletion completion) = 0;

  virtual void Disconnect() noexcept {}
};

bool IsValidGlobalShortcutKey(Key key) noexcept;

std::string FormatKeyCombination(const KeyCombination& combination);

class GlobalShortcutService final {
public:
  struct Impl;

  static std::shared_ptr<GlobalShortcutService> Create(std::shared_ptr<GlobalShortcutTransport> transport,
                                                       UiThreadDispatcher dispatch_to_ui_thread,
                                                       std::shared_ptr<AppResources> resources);

  ~GlobalShortcutService();
  GlobalShortcutService(const GlobalShortcutService&) = delete;
  GlobalShortcutService& operator=(const GlobalShortcutService&) = delete;
  GlobalShortcutService(GlobalShortcutService&&) = delete;
  GlobalShortcutService& operator=(GlobalShortcutService&&) = delete;

  GlobalShortcutCapabilities Capabilities() const;

  std::vector<GlobalShortcutBinding> Bindings() const;

  Task<std::vector<GlobalShortcutBinding>> SetShortcuts(std::vector<GlobalShortcut> shortcuts) const;

  Task<void> Clear() const;

  void OnActivated(std::function<void(const GlobalShortcutActivation&)> handler) const;

  void Disconnect() noexcept;

private:
  GlobalShortcutService(std::shared_ptr<GlobalShortcutTransport> transport, UiThreadDispatcher dispatch_to_ui_thread,
                        std::shared_ptr<AppResources> resources);

  std::vector<ResolvedGlobalShortcut> Resolve(std::vector<GlobalShortcut> shortcuts) const;

  std::shared_ptr<Impl> impl_;
  std::shared_ptr<AppResources> resources_;
};

} // namespace huxerui::detail
