#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <huxerui/app.h>
#include <huxerui/system.h>

namespace huxerui::detail {

class ExternalOpenTransport;
class GlobalShortcutTransport;
class PermissionTransport;
class LocalNotificationTransport;
struct ResolvedLocalNotification;
struct Win32NotificationInbox;

// The process owns COM activation; adapters only borrow its notification transport.
class Win32LocalNotificationHost final {
public:
  explicit Win32LocalNotificationHost(UiThreadDispatcher dispatcher);
  ~Win32LocalNotificationHost();
  Win32LocalNotificationHost(const Win32LocalNotificationHost&) = delete;
  Win32LocalNotificationHost& operator=(const Win32LocalNotificationHost&) = delete;

  std::shared_ptr<LocalNotificationTransport> Transport() const;

  std::optional<NotificationActivation> WaitForActivation();

  void SetActivationHandler(std::function<void(NotificationActivation)> handler);

private:
  std::shared_ptr<Win32NotificationInbox> inbox_;
  std::shared_ptr<LocalNotificationTransport> transport_;
  unsigned long registration_ = 0;
  bool apartment_initialized_ = false;
};

std::wstring EncodeWin32NotificationActivation(const ResolvedLocalNotification& notification);

std::optional<NotificationActivation> DecodeWin32NotificationActivation(std::wstring_view arguments);

std::optional<std::wstring> BuildWin32NotificationXml(const ResolvedLocalNotification& notification,
    const windows::LocalNotificationTemplateProvider& template_provider = {});
inline constexpr std::wstring_view win32_notification_launch_flag = L"--huxerui-notification-activate";
inline constexpr std::wstring_view win32_notification_payload_flag = L"--huxerui-notification-payload";

inline constexpr std::uintptr_t win32_application_activation_data_id = 0x48555841U;
inline constexpr std::size_t win32_application_activation_max_characters = 32768;

struct Win32StartupInput {
  std::vector<std::wstring> arguments;
  ApplicationActivation activation;
  bool notification_server = false;
};

ApplicationActivation ParseWin32ApplicationActivation(std::span<const std::wstring> arguments);

std::vector<std::wstring> NormalizeWin32ForwardedArguments(std::span<const std::wstring> arguments);

std::vector<wchar_t> EncodeWin32ApplicationArguments(std::span<const std::wstring> arguments, bool allow_empty = false);

std::optional<ApplicationActivation> DecodeWin32ApplicationActivation(std::span<const wchar_t> payload,
                                                                      bool allow_launch = false) noexcept;

Win32StartupInput CurrentWin32StartupInput();

std::wstring Win32ApplicationWindowClassName();

bool TryForwardWin32ApplicationActivation(std::wstring_view window_class_name, std::span<const std::wstring> arguments,
                                          bool allow_launch = false);

class Win32SingleInstanceLock final {
public:
  Win32SingleInstanceLock() = default;
  ~Win32SingleInstanceLock();
  Win32SingleInstanceLock(const Win32SingleInstanceLock&) = delete;
  Win32SingleInstanceLock& operator=(const Win32SingleInstanceLock&) = delete;
  Win32SingleInstanceLock(Win32SingleInstanceLock&& other) noexcept;
  Win32SingleInstanceLock& operator=(Win32SingleInstanceLock&& other) noexcept;

  bool TryAcquire(std::wstring_view mutex_name) noexcept;

  bool IsOwned() const noexcept { return owned_; }

  void Release() noexcept;

private:
  void* handle_ = nullptr;
  bool owned_ = false;
};

std::wstring Win32SingleInstanceMutexName(std::wstring_view window_class_name);

std::optional<unsigned int> MapWin32GlobalShortcutVirtualKey(Key key) noexcept;

unsigned int MapWin32GlobalShortcutModifiers(const KeyModifiers& modifiers) noexcept;

std::shared_ptr<ExternalOpenTransport> CreateWin32ExternalOpenTransport();

std::shared_ptr<GlobalShortcutTransport> CreateWin32GlobalShortcutTransport();

std::shared_ptr<PermissionTransport> CreateWin32PermissionTransport();

} // namespace huxerui::detail
