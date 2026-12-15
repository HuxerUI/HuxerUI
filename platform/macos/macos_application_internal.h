#pragma once

#include <memory>
#include <optional>
#include <vector>

#include <huxerui/app.h>
#include <huxerui/gesture.h>

#ifdef __OBJC__
#import <UserNotifications/UserNotifications.h>

@class NSArray;
#endif

namespace huxerui::detail {

class ExternalOpenTransport;
class GlobalShortcutTransport;
class LocalNotificationTransport;
class PermissionTransport;
struct ResolvedLocalNotification;

GestureSettings MacGestureDefaults() noexcept;

std::shared_ptr<ExternalOpenTransport> CreateMacExternalOpenTransport();

std::shared_ptr<GlobalShortcutTransport> CreateMacGlobalShortcutTransport();

std::shared_ptr<LocalNotificationTransport> CreateMacLocalNotificationTransport();

std::shared_ptr<PermissionTransport> CreateMacPermissionTransport();

std::shared_ptr<SystemTaskTransport> CreateMacSystemTaskTransport();

#ifdef __OBJC__
std::optional<std::vector<ApplicationActivation>> DecodeMacApplicationActivations(NSArray* urls);

NSString* MacLocalNotificationMarkerKey() noexcept;

UNMutableNotificationContent* MakeMacLocalNotificationContent(const ResolvedLocalNotification& notification) noexcept;

PermissionStatus ResolveMacNotificationAuthorizationStatus(UNAuthorizationStatus status) noexcept;

UNNotificationPresentationOptions MacLocalNotificationPresentationOptions(UNNotificationRequest* request) noexcept;

std::optional<NotificationActivation>
DecodeMacLocalNotificationActivation(UNNotificationRequest* request, NSString* action_identifier) noexcept;
#endif

} // namespace huxerui::detail
