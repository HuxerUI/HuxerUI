#include "global_shortcut_internal.h"

#include <algorithm>
#include <deque>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "application_internal.h"
#include "io/data_internal.h"
#include "resources/resource_internal.h"
#include "runtime/task_internal.h"
#include "runtime/ui_window_internal.h"

namespace huxerui::detail {

namespace {

void ValidateIdentifier(std::string_view identifier) {
  if (identifier.empty() || identifier.find('\0') != std::string_view::npos || !IsValidUtf8(identifier)) {
    throw std::invalid_argument(
        "HuxerUI global shortcut identifier must contain non-empty valid UTF-8 without null characters");
  }
}

void ValidateDescription(std::string_view description) {
  if (description.empty() || description.find('\0') != std::string_view::npos || !IsValidUtf8(description)) {
    throw std::invalid_argument(
        "HuxerUI global shortcut description must contain non-empty valid UTF-8 without null characters");
  }
}

void InvokeCancellation(std::function<void()> cancellation) noexcept {
  if (!cancellation) {
    return;
  }
  try {
    cancellation();
  } catch (...) {
  }
}

std::vector<GlobalShortcutBinding> MakeUnavailableBindings(const std::vector<ResolvedGlobalShortcut>& shortcuts) {
  std::vector<GlobalShortcutBinding> bindings;
  bindings.reserve(shortcuts.size());
  for (const ResolvedGlobalShortcut& shortcut : shortcuts) {
    bindings.push_back(GlobalShortcutBinding{
        .identifier = shortcut.identifier,
        .status = GlobalShortcutStatus::Unavailable,
        .trigger = std::nullopt,
        .trigger_description = {},
    });
  }
  return bindings;
}

} // namespace

bool IsValidGlobalShortcutKey(Key key) noexcept {
  switch (key) {
  case Key::Backspace:
  case Key::Tab:
  case Key::Enter:
  case Key::Escape:
  case Key::Space:
  case Key::Insert:
  case Key::Delete:
  case Key::Home:
  case Key::End:
  case Key::PageUp:
  case Key::PageDown:
  case Key::ArrowLeft:
  case Key::ArrowRight:
  case Key::ArrowUp:
  case Key::ArrowDown:
  case Key::A:
  case Key::B:
  case Key::C:
  case Key::D:
  case Key::E:
  case Key::F:
  case Key::G:
  case Key::H:
  case Key::I:
  case Key::J:
  case Key::K:
  case Key::L:
  case Key::M:
  case Key::N:
  case Key::O:
  case Key::P:
  case Key::Q:
  case Key::R:
  case Key::S:
  case Key::T:
  case Key::U:
  case Key::V:
  case Key::W:
  case Key::X:
  case Key::Y:
  case Key::Z:
  case Key::Digit0:
  case Key::Digit1:
  case Key::Digit2:
  case Key::Digit3:
  case Key::Digit4:
  case Key::Digit5:
  case Key::Digit6:
  case Key::Digit7:
  case Key::Digit8:
  case Key::Digit9:
  case Key::Backquote:
  case Key::Minus:
  case Key::Equal:
  case Key::BracketLeft:
  case Key::BracketRight:
  case Key::Backslash:
  case Key::Semicolon:
  case Key::Quote:
  case Key::Comma:
  case Key::Period:
  case Key::Slash:
  case Key::IntlBackslash:
  case Key::IntlRo:
  case Key::IntlYen:
  case Key::F1:
  case Key::F2:
  case Key::F3:
  case Key::F4:
  case Key::F5:
  case Key::F6:
  case Key::F7:
  case Key::F8:
  case Key::F9:
  case Key::F10:
  case Key::F11:
  case Key::F12:
  case Key::F13:
  case Key::F14:
  case Key::F15:
  case Key::F16:
  case Key::F17:
  case Key::F18:
  case Key::F19:
  case Key::F20:
  case Key::F21:
  case Key::F22:
  case Key::F23:
  case Key::F24:
  case Key::PrintScreen:
  case Key::Pause:
  case Key::ContextMenu:
  case Key::Help:
  case Key::Numpad0:
  case Key::Numpad1:
  case Key::Numpad2:
  case Key::Numpad3:
  case Key::Numpad4:
  case Key::Numpad5:
  case Key::Numpad6:
  case Key::Numpad7:
  case Key::Numpad8:
  case Key::Numpad9:
  case Key::NumpadDecimal:
  case Key::NumpadDivide:
  case Key::NumpadMultiply:
  case Key::NumpadSubtract:
  case Key::NumpadAdd:
  case Key::NumpadEnter:
  case Key::NumpadEqual:
  case Key::NumpadComma:
  case Key::NumpadClear:
    return true;
  case Key::Unknown:
  case Key::ShiftLeft:
  case Key::ShiftRight:
  case Key::ControlLeft:
  case Key::ControlRight:
  case Key::AltLeft:
  case Key::AltRight:
  case Key::MetaLeft:
  case Key::MetaRight:
  case Key::CapsLock:
  case Key::NumLock:
  case Key::ScrollLock:
    return false;
  }
  return false;
}

std::string FormatKeyCombination(const KeyCombination& combination) {
  std::string label;
  if (combination.modifiers.control) {
    label += "Ctrl+";
  }
  if (combination.modifiers.alt) {
    label += "Alt+";
  }
  if (combination.modifiers.shift) {
    label += "Shift+";
  }
  if (combination.modifiers.meta) {
    label += "Meta+";
  }
  const Key key = combination.key;
  if (key >= Key::A && key <= Key::Z) {
    label.push_back(static_cast<char>('A' + static_cast<int>(key) - static_cast<int>(Key::A)));
    return label;
  }
  if (key >= Key::Digit0 && key <= Key::Digit9) {
    label.push_back(static_cast<char>('0' + static_cast<int>(key) - static_cast<int>(Key::Digit0)));
    return label;
  }
  if (key >= Key::F1 && key <= Key::F24) {
    label += 'F';
    label += std::to_string(1 + static_cast<int>(key) - static_cast<int>(Key::F1));
    return label;
  }
  if (key >= Key::Numpad0 && key <= Key::Numpad9) {
    label += "Numpad";
    label.push_back(static_cast<char>('0' + static_cast<int>(key) - static_cast<int>(Key::Numpad0)));
    return label;
  }
  switch (key) {
  case Key::Backspace: return label + "Backspace";
  case Key::Tab: return label + "Tab";
  case Key::Enter: return label + "Enter";
  case Key::Escape: return label + "Esc";
  case Key::Space: return label + "Space";
  case Key::Insert: return label + "Insert";
  case Key::Delete: return label + "Delete";
  case Key::Home: return label + "Home";
  case Key::End: return label + "End";
  case Key::PageUp: return label + "PageUp";
  case Key::PageDown: return label + "PageDown";
  case Key::ArrowLeft: return label + "Left";
  case Key::ArrowRight: return label + "Right";
  case Key::ArrowUp: return label + "Up";
  case Key::ArrowDown: return label + "Down";
  case Key::Backquote: return label + '`';
  case Key::Minus: return label + '-';
  case Key::Equal: return label + '=';
  case Key::BracketLeft: return label + '[';
  case Key::BracketRight: return label + ']';
  case Key::Backslash: return label + '\\';
  case Key::Semicolon: return label + ';';
  case Key::Quote: return label + '\'';
  case Key::Comma: return label + ',';
  case Key::Period: return label + '.';
  case Key::Slash: return label + '/';
  case Key::IntlBackslash: return label + "IntlBackslash";
  case Key::IntlRo: return label + "IntlRo";
  case Key::IntlYen: return label + "IntlYen";
  case Key::PrintScreen: return label + "PrintScreen";
  case Key::Pause: return label + "Pause";
  case Key::ContextMenu: return label + "ContextMenu";
  case Key::Help: return label + "Help";
  case Key::NumpadDecimal: return label + "NumpadDecimal";
  case Key::NumpadDivide: return label + "NumpadDivide";
  case Key::NumpadMultiply: return label + "NumpadMultiply";
  case Key::NumpadSubtract: return label + "NumpadSubtract";
  case Key::NumpadAdd: return label + "NumpadAdd";
  case Key::NumpadEnter: return label + "NumpadEnter";
  case Key::NumpadEqual: return label + "NumpadEqual";
  case Key::NumpadComma: return label + "NumpadComma";
  case Key::NumpadClear: return label + "NumpadClear";
  default: return {};
  }
}

struct GlobalShortcutService::Impl final : public std::enable_shared_from_this<Impl> {
  class Operation {
  public:
    virtual ~Operation() = default;

    virtual void Start(const std::shared_ptr<GlobalShortcutTransport>& transport,
                       const std::weak_ptr<Impl>& controller) = 0;

    virtual void Fail() noexcept = 0;

    virtual std::function<void()> Detach() noexcept = 0;
  };

  Impl(std::shared_ptr<GlobalShortcutTransport> transport, UiThreadDispatcher dispatch_to_ui_thread)
      : transport(std::move(transport)), dispatch_to_ui_thread(std::move(dispatch_to_ui_thread)),
        bindings(std::make_shared<StateCell<std::vector<GlobalShortcutBinding>>>(
            std::vector<GlobalShortcutBinding>{})) {
    if (this->transport && !this->dispatch_to_ui_thread) {
      throw std::logic_error("HuxerUI global shortcut transport requires a UiThreadDispatcher");
    }
  }

  ~Impl() {
    Disconnect();
  }

  void EnsureInitialized() {
    if (initialized || !connected || !transport) {
      return;
    }
    initialized = true;
    std::weak_ptr<Impl> weak = weak_from_this();
    try {
      transport->SetCallbacks(GlobalShortcutTransportCallbacks{
          .on_activated =
              [weak](std::string identifier) {
                if (const std::shared_ptr<Impl> active = weak.lock()) {
                  active->Post([weak, identifier = std::move(identifier)]() mutable {
                    if (const std::shared_ptr<Impl> current = weak.lock()) {
                      current->HandleActivated(std::move(identifier));
                    }
                  });
                }
              },
          .on_bindings_changed =
              [weak](std::vector<GlobalShortcutBinding> updated) {
                if (const std::shared_ptr<Impl> active = weak.lock()) {
                  active->Post([weak, updated = std::move(updated)]() mutable {
                    if (const std::shared_ptr<Impl> current = weak.lock()) {
                      current->PublishBindings(std::move(updated));
                    }
                  });
                }
              },
      });
    } catch (...) {
      initialized = false;
      throw;
    }
  }

  void HandleActivated(std::string identifier) {
    if (!connected || !activation_handler_) {
      return;
    }
    ExecutionGuard guard(application_source);
    auto handler = activation_handler_;
    handler(GlobalShortcutActivation{.identifier = std::move(identifier)});
  }

  void PublishBindings(std::vector<GlobalShortcutBinding> updated) {
    if (!connected) {
      return;
    }
    if (bindings->value == updated) {
      return;
    }
    bindings->value = std::move(updated);
    ++bindings->version;
    NotifyState(bindings);
  }

  void Submit(const std::shared_ptr<Operation>& operation) {
    if (!connected || !transport) {
      operation->Fail();
      return;
    }
    EnsureInitialized();
    queued.push_back(operation);
    StartNext();
  }

  void Cancel(const std::shared_ptr<Operation>& operation) noexcept {
    std::function<void()> cancellation = operation->Detach();
    if (active == operation) {
      if (!cancellation) {
        return;
      }
      active.reset();
      InvokeCancellation(std::move(cancellation));
      StartNext();
      return;
    }
    const auto found = std::find(queued.begin(), queued.end(), operation);
    if (found != queued.end()) {
      queued.erase(found);
      return;
    }
    InvokeCancellation(std::move(cancellation));
  }

  void Finish(const std::shared_ptr<Operation>& operation) {
    if (active != operation) {
      return;
    }
    active.reset();
    StartNext();
  }

  void Post(std::function<void()> operation) noexcept {
    if (!dispatch_to_ui_thread) {
      return;
    }
    try {
      dispatch_to_ui_thread(std::move(operation));
    } catch (...) {
      std::terminate();
    }
  }

  void Disconnect() noexcept {
    if (!connected) {
      return;
    }
    const bool was_initialized = initialized;
    connected = false;
    initialized = false;
    activation_handler_ = {};
    if (!bindings->value.empty()) {
      bindings->value.clear();
      ++bindings->version;
    }
    if (active) {
      InvokeCancellation(active->Detach());
      active.reset();
    }
    for (const std::shared_ptr<Operation>& operation : queued) {
      operation->Detach();
    }
    queued.clear();
    if (transport) {
      if (was_initialized) {
        try {
          transport->SetCallbacks({});
        } catch (...) {
        }
      }
      transport->Disconnect();
      transport.reset();
    }
  }

  void StartNext() {
    while (connected && !active && !queued.empty()) {
      active = std::move(queued.front());
      queued.pop_front();
      const std::shared_ptr<Operation> operation = active;
      try {
        operation->Start(transport, weak_from_this());
      } catch (...) {
        operation->Fail();
        if (active == operation) {
          active.reset();
        }
      }
    }
  }

  std::shared_ptr<ExecutionContext> application_source = CurrentApplicationRuntime()->execution;
  std::shared_ptr<GlobalShortcutTransport> transport;
  UiThreadDispatcher dispatch_to_ui_thread;
  std::shared_ptr<StateCell<std::vector<GlobalShortcutBinding>>> bindings;
  std::function<void(const GlobalShortcutActivation&)> activation_handler_;
  std::deque<std::shared_ptr<Operation>> queued;
  std::shared_ptr<Operation> active;
  bool initialized = false;
  bool connected = true;
};

namespace {

class SetShortcutsOperation final : public GlobalShortcutService::Impl::Operation,
                                    public std::enable_shared_from_this<SetShortcutsOperation> {
public:
  explicit SetShortcutsOperation(std::vector<ResolvedGlobalShortcut> shortcuts)
      : shortcuts_(std::move(shortcuts)), failure_(MakeUnavailableBindings(shortcuts_)) {}

  void Suspend(TaskContinuation continuation) {
    std::scoped_lock lock(mutex_);
    continuation_ = std::move(continuation);
  }

  void Start(const std::shared_ptr<GlobalShortcutTransport>& transport,
             const std::weak_ptr<GlobalShortcutService::Impl>& controller) override {
    if (!transport) {
      Fail();
      return;
    }
    std::weak_ptr<SetShortcutsOperation> weak = shared_from_this();
    std::function<void()> cancellation = transport->SetShortcuts(
        shortcuts_,
        [weak, controller](std::vector<GlobalShortcutBinding> result) mutable {
          if (const std::shared_ptr<GlobalShortcutService::Impl> owner = controller.lock()) {
            owner->Post([weak, controller, result = std::move(result)]() mutable {
              const std::shared_ptr<SetShortcutsOperation> operation = weak.lock();
              const std::shared_ptr<GlobalShortcutService::Impl> active_controller = controller.lock();
              if (!operation || !active_controller) {
                return;
              }
              active_controller->PublishBindings(result);
              operation->Complete(std::move(result));
              active_controller->Finish(operation);
            });
          }
        }
    );

    bool cancel_started_operation = false;
    {
      std::scoped_lock lock(mutex_);
      if (canceled_) {
        cancel_started_operation = static_cast<bool>(cancellation);
      } else if (!result_.has_value()) {
        cancellation_ = std::move(cancellation);
      }
    }
    if (cancel_started_operation) {
      InvokeCancellation(std::move(cancellation));
      if (const std::shared_ptr<GlobalShortcutService::Impl> owner = controller.lock()) {
        owner->Finish(shared_from_this());
      }
    }
  }

  void Fail() noexcept override {
    Complete(std::move(failure_));
  }

  std::function<void()> Detach() noexcept override {
    std::scoped_lock lock(mutex_);
    canceled_ = true;
    continuation_ = {};
    return std::move(cancellation_);
  }

  std::vector<GlobalShortcutBinding> TakeResult() {
    std::scoped_lock lock(mutex_);
    if (!result_.has_value()) {
      throw std::logic_error("HuxerUI global shortcut operation resumed without a result");
    }
    return std::move(*result_);
  }

private:
  void Complete(std::vector<GlobalShortcutBinding> result) noexcept {
    TaskContinuation continuation;
    {
      std::scoped_lock lock(mutex_);
      if (canceled_ || result_.has_value()) {
        return;
      }
      result_.emplace(std::move(result));
      cancellation_ = {};
      continuation = std::exchange(continuation_, {});
    }
    continuation.Resume();
  }

  std::mutex mutex_;
  std::vector<ResolvedGlobalShortcut> shortcuts_;
  std::vector<GlobalShortcutBinding> failure_;
  TaskContinuation continuation_;
  std::function<void()> cancellation_;
  std::optional<std::vector<GlobalShortcutBinding>> result_;
  bool canceled_ = false;
};

class ClearShortcutsOperation final : public GlobalShortcutService::Impl::Operation,
                                      public std::enable_shared_from_this<ClearShortcutsOperation> {
public:
  void Suspend(TaskContinuation continuation) {
    std::scoped_lock lock(mutex_);
    continuation_ = std::move(continuation);
  }

  void Start(const std::shared_ptr<GlobalShortcutTransport>& transport,
             const std::weak_ptr<GlobalShortcutService::Impl>& controller) override {
    if (!transport) {
      Fail();
      return;
    }
    std::weak_ptr<ClearShortcutsOperation> weak = shared_from_this();
    std::function<void()> cancellation = transport->Clear([weak, controller]() {
      if (const std::shared_ptr<GlobalShortcutService::Impl> owner = controller.lock()) {
        owner->Post([weak, controller]() {
          const std::shared_ptr<ClearShortcutsOperation> operation = weak.lock();
          const std::shared_ptr<GlobalShortcutService::Impl> active_controller = controller.lock();
          if (!operation || !active_controller) {
            return;
          }
          active_controller->PublishBindings({});
          operation->Complete();
          active_controller->Finish(operation);
        });
      }
    });

    bool cancel_started_operation = false;
    {
      std::scoped_lock lock(mutex_);
      if (canceled_) {
        cancel_started_operation = static_cast<bool>(cancellation);
      } else if (!completed_) {
        cancellation_ = std::move(cancellation);
      }
    }
    if (cancel_started_operation) {
      InvokeCancellation(std::move(cancellation));
      if (const std::shared_ptr<GlobalShortcutService::Impl> owner = controller.lock()) {
        owner->Finish(shared_from_this());
      }
    }
  }

  void Fail() noexcept override {
    Complete();
  }

  std::function<void()> Detach() noexcept override {
    std::scoped_lock lock(mutex_);
    canceled_ = true;
    continuation_ = {};
    return std::move(cancellation_);
  }

  void TakeResult() {
    std::scoped_lock lock(mutex_);
    if (!completed_) {
      throw std::logic_error("HuxerUI global shortcut clear operation resumed before completion");
    }
  }

private:
  void Complete() noexcept {
    TaskContinuation continuation;
    {
      std::scoped_lock lock(mutex_);
      if (canceled_ || completed_) {
        return;
      }
      completed_ = true;
      cancellation_ = {};
      continuation = std::exchange(continuation_, {});
    }
    continuation.Resume();
  }

  std::mutex mutex_;
  TaskContinuation continuation_;
  std::function<void()> cancellation_;
  bool completed_ = false;
  bool canceled_ = false;
};

class SetShortcutsAwaiter final {
public:
  SetShortcutsAwaiter(std::shared_ptr<GlobalShortcutService::Impl> controller,
                      std::vector<ResolvedGlobalShortcut> shortcuts)
      : controller_(std::move(controller)),
        operation_(std::make_shared<SetShortcutsOperation>(std::move(shortcuts))) {}

  ~SetShortcutsAwaiter() {
    if (operation_) {
      controller_->Cancel(operation_);
    }
  }

  void Suspend(TaskContinuation continuation) {
    operation_->Suspend(std::move(continuation));
    controller_->Submit(operation_);
  }

  std::vector<GlobalShortcutBinding> TakeResult() {
    std::vector<GlobalShortcutBinding> result = operation_->TakeResult();
    operation_.reset();
    return result;
  }

private:
  std::shared_ptr<GlobalShortcutService::Impl> controller_;
  std::shared_ptr<SetShortcutsOperation> operation_;
};

class ClearShortcutsAwaiter final {
public:
  explicit ClearShortcutsAwaiter(std::shared_ptr<GlobalShortcutService::Impl> controller)
      : controller_(std::move(controller)), operation_(std::make_shared<ClearShortcutsOperation>()) {}

  ~ClearShortcutsAwaiter() {
    if (operation_) {
      controller_->Cancel(operation_);
    }
  }

  void Suspend(TaskContinuation continuation) {
    operation_->Suspend(std::move(continuation));
    controller_->Submit(operation_);
  }

  void TakeResult() {
    operation_->TakeResult();
    operation_.reset();
  }

private:
  std::shared_ptr<GlobalShortcutService::Impl> controller_;
  std::shared_ptr<ClearShortcutsOperation> operation_;
};

Task<std::vector<GlobalShortcutBinding>> RunSetShortcuts(std::shared_ptr<GlobalShortcutService::Impl> controller,
                                                         std::vector<ResolvedGlobalShortcut> shortcuts) {
  ValidateApplicationCall(controller->application_source);
  co_return co_await TaskAwaiter<SetShortcutsAwaiter>(std::move(controller), std::move(shortcuts));
}

Task<void> RunClearShortcuts(std::shared_ptr<GlobalShortcutService::Impl> controller) {
  ValidateApplicationCall(controller->application_source);
  co_await TaskAwaiter<ClearShortcutsAwaiter>(std::move(controller));
}

} // namespace

std::shared_ptr<GlobalShortcutService> GlobalShortcutService::Create(std::shared_ptr<GlobalShortcutTransport> transport,
                                                                     UiThreadDispatcher dispatch_to_ui_thread,
                                                                     std::shared_ptr<AppResources> resources) {
  return std::shared_ptr<GlobalShortcutService>(
      new GlobalShortcutService(std::move(transport), std::move(dispatch_to_ui_thread), std::move(resources)));
}

GlobalShortcutService::GlobalShortcutService(std::shared_ptr<GlobalShortcutTransport> transport,
                                             UiThreadDispatcher dispatch_to_ui_thread,
                                             std::shared_ptr<AppResources> resources)
    : impl_(std::make_shared<Impl>(std::move(transport), std::move(dispatch_to_ui_thread))),
      resources_(std::move(resources)) {
  if (!resources_) {
    throw std::invalid_argument("HuxerUI global shortcut resource service must not be empty");
  }
}

GlobalShortcutService::~GlobalShortcutService() {
  Disconnect();
}

GlobalShortcutCapabilities GlobalShortcutService::Capabilities() const {
  ValidateApplicationCall(impl_->application_source);
  if (!impl_->connected || !impl_->transport) {
    return {};
  }
  return impl_->transport->Capabilities();
}

std::vector<GlobalShortcutBinding> GlobalShortcutService::Bindings() const {
  ValidateApplicationCall(impl_->application_source);
  ObserveState(impl_->bindings);
  return impl_->bindings->value;
}

Task<std::vector<GlobalShortcutBinding>> GlobalShortcutService::SetShortcuts(std::vector<GlobalShortcut> shortcuts) const {
  return RunSetShortcuts(impl_, Resolve(std::move(shortcuts)));
}

Task<void> GlobalShortcutService::Clear() const {
  ValidateApplicationCall(impl_->application_source);
  return RunClearShortcuts(impl_);
}

void GlobalShortcutService::OnActivated(std::function<void(const GlobalShortcutActivation&)> handler) const {
  ValidateApplicationCall(impl_->application_source);
  if (!impl_->connected || impl_->application_source->application.expired()) {
    throw std::logic_error("HuxerUI global shortcuts application is disconnected");
  }
  if (!handler) {
    throw std::invalid_argument("HuxerUI global shortcut activation handler must not be empty");
  }
  if (impl_->activation_handler_) {
    throw std::logic_error("HuxerUI global shortcut activation handler is already connected");
  }
  impl_->EnsureInitialized();
  impl_->activation_handler_ = std::move(handler);
}

void GlobalShortcutService::Disconnect() noexcept {
  impl_->Disconnect();
}

std::vector<ResolvedGlobalShortcut> GlobalShortcutService::Resolve(std::vector<GlobalShortcut> shortcuts) const {
  ValidateApplicationCall(impl_->application_source);
  const Locale locale = resources_->EffectiveConfiguration(false).locale;
  std::unordered_set<std::string> seen;
  seen.reserve(shortcuts.size());
  std::vector<ResolvedGlobalShortcut> resolved;
  resolved.reserve(shortcuts.size());
  for (GlobalShortcut& shortcut : shortcuts) {
    ValidateIdentifier(shortcut.identifier);
    if (!seen.insert(shortcut.identifier).second) {
      throw std::invalid_argument("HuxerUI global shortcut identifiers must be unique");
    }
    if (shortcut.preferred_trigger.has_value() && !IsValidGlobalShortcutKey(shortcut.preferred_trigger->key)) {
      throw std::invalid_argument("HuxerUI global shortcut trigger key must be a valid non-modifier key");
    }
    std::string description = ResolveString(std::move(shortcut.description), *resources_, locale);
    ValidateDescription(description);
    resolved.push_back(ResolvedGlobalShortcut{
        .identifier = std::move(shortcut.identifier),
        .description = std::move(description),
        .preferred_trigger = shortcut.preferred_trigger,
    });
  }
  return resolved;
}

} // namespace huxerui::detail

namespace huxerui {

GlobalShortcutCapabilities GlobalShortcutHandle::Capabilities() const {
  return service_->Capabilities();
}

std::vector<GlobalShortcutBinding> GlobalShortcutHandle::Bindings() const {
  return service_->Bindings();
}

Task<std::vector<GlobalShortcutBinding>>
GlobalShortcutHandle::SetShortcutsAsync(std::vector<GlobalShortcut> shortcuts) const {
  return service_->SetShortcuts(std::move(shortcuts));
}

Task<void> GlobalShortcutHandle::ClearAsync() const {
  return service_->Clear();
}

void GlobalShortcutHandle::OnActivated(std::function<void(const GlobalShortcutActivation&)> handler) const {
  service_->OnActivated(std::move(handler));
}

} // namespace huxerui
