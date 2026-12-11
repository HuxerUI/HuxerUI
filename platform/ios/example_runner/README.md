# iOS Example Runner

Open `HuxerUIExamples.xcodeproj` to run and debug repository examples on a Simulator or physical device.

The default target is `example_ui_gallery`. To build another example, copy `Config/Local.xcconfig.example` to the ignored `Config/Local.xcconfig` and set `HUXERUI_APP_TARGET` to any `example_*` target under `examples/`. Set `HUXERUI_APP_INFO_PLIST` in the same file to override `App/Info.plist` (relative to the Xcode project directory), and set `DEVELOPMENT_TEAM` when physical-device signing requires it. The Xcode build phase configures the repository for the selected SDK and architecture, builds only the chosen application core, and links it into the shared runner.

When `HUXERUI_APP_TARGET` is `example_application`, open its registered URL scheme on a booted Simulator with:

```bash
xcrun simctl openurl booted "huxerui-example://documents/42"
```

The runner also declares UTF-8 text documents so the Files share sheet can open them in `example_application`. URL schemes and document types are native application metadata declared in `App/Info.plist`.

Multi-window scenes are enabled in the runner. With `HUXERUI_APP_TARGET=example_dock_layout`, touch and hold a document tab on iPad or an eligible multi-window display and choose **Move to new window** (subject to UIKit environment support).

## System tasks example

Set `HUXERUI_APP_TARGET=example_system_tasks` and `HUXERUI_APP_INFO_PLIST=../../../examples/system_tasks/ios/Info.plist` in `Config/Local.xcconfig`. That Info.plist supplies the `processing` background mode and permitted task identifiers using the default `com.huxerui.examples` prefix; update both the task declarations and permitted identifiers if you change the signing bundle identifier. See [System Tasks](../../../docs/guide/system-tasks.md) for platform setup and requirements.

## Download notification example

Select the **HuxerUINotifications** scheme to build the dedicated notification app and its embedded **DownloadNotification** Content Extension. Using only `HUXERUI_APP_TARGET=example_local_notification` on the generic `HuxerUIExamples` scheme does not embed the extension or enable its custom template.

Both notification targets inherit `DEVELOPMENT_TEAM` from `Config/Local.xcconfig`. Set `HUXERUI_NOTIFICATION_BUNDLE_IDENTIFIER` when signing under your team requires a custom bundle ID; the extension uses `<bundle-id>.content` automatically. Xcode owns extension signing and the `PlugIns` copy phase. The extension's SDK build runs before the app build via a shared configuration- and SDK-specific CMake directory, links only the SDK archive (without the app's force-loaded core), and enables extension-only API checks and dead-code stripping.

The extension's [Info.plist](../../../examples/local_notification/ios/Info.plist) declares `huxerui.local-notification.download`, matching the C++ template identifier. Its [view controller](../../../examples/local_notification/ios/notification_view_controller.mm) reads `HUXGetLocalNotificationData()` and renders native UIKit controls without constructing a Runtime, opening files, or starting downloads. The detailed-layout toggle controls extra byte-count text inside the extension and cannot disable system expansion or alter ordinary banners.

Validate on a physical device: request notification authorization, start the 54.8 MB download, expand the delivered notification, and open the app via the notification action to verify `file_name`, byte counts, and `status` in the activation log. Also check cancellation, completion, and cold launch from a retained notification (`OnActivation()`). A delivered notification is a snapshot—opening the extension does not create a live progress subscription, and iOS may suspend downloads when backgrounded.

Build and signing require Xcode on macOS. Physical-device testing is required for delivery, expansion, activation, and background suspension behavior; see Apple's [Content Extension contract](https://developer.apple.com/documentation/usernotificationsui/unnotificationcontentextension).
