# System Tasks

Include `<huxerui/system_task.h>` (or `<huxerui/huxerui.h>` / `import huxerui;`) and register all task declarations together in `AppOptions::system_tasks`. Each declaration's identifier must be unique and match any required platform manifest or plist configuration.

| Work | Declaration | Entry |
| --- | --- | --- |
| Maintenance or refresh at a system-selected opportunity | `BackgroundTask` | Await `ScheduleAsync()` |
| Finite user-initiated work (e.g., export or one Agent turn) | `ContinuedTask` | Call `Start(instance_id, presentation)` in the user action |
| User-started open-ended activity (e.g., an eligible device session) | `OngoingTask` | Call `Start(presentation)` in the user action |

`Start()` submits to the platform host before returning, while `ScheduleAsync()` submits when awaited. Check `Succeeded()` on `SystemTaskResult`, then read members with `->` or failures with `Error()`; accepted requests may stay `Pending` until granted execution. Call `GetCapabilities()` to check host support and cold-launch capability.

Handlers return ordinary `Task`s running on the application thread with full access to application services and `State`. Views observe lifecycle and progress via `GetState()` during composition, `WaitAsync()` tracks the request active when called (canceling detaches only the waiter), `RequestStop()` withdraws or stops execution, and `ContinuedTask::Forget()` clears a terminal instance record.

On stop, participating awaits throw `TaskStopped`; catch it, run one bounded `Context::Cleanup()` after the `try`/`catch` for async release, and pass `Context::StopToken()` to cooperative worker code. Persist inputs and checkpoints in application storage if they must survive process death. Use `UseApplicationTaskScope()` for ordinary app-owned work, and system tasks when platform admission is required. See [System Tasks Design](../design/tasks.md#system-tasks) and the runnable [`example_system_tasks`](../../examples/system_tasks/main.cpp) (file export, discretionary verification, and streaming HTTP receive with Android and iOS configs).

## Platform setup

| Host | Background | Continued | Ongoing |
| --- | --- | --- | --- |
| Android | JobScheduler (cold activation) | Foreground service | Foreground service |
| HarmonyOS API 20+ | WorkScheduler with eligible cold activation | Continuous task for user-started data transfer | Continuous task for an eligible ongoing activity |
| iOS and iPadOS | BGProcessingTask (cold activation) | BGContinuedProcessingTask (iOS 26 SDK+, iOS 26+) | Unsupported |
| macOS | Process-local NSBackgroundActivityScheduler | Process-local | Process-local |
| Windows and Linux | Unsupported | Process-local | Process-local |
| Web | Unsupported | Unsupported | Unsupported |

### Android

Declare `HuxerUIBackgroundJobService` in the manifest (running in the default process) and load the app's C++ library (`BuildConfig.HUXERUI_APP_LIBRARY` in CLI shells) inside `Application.onCreate()` so cold-started jobs initialize HuxerUI before any Activity exists. Add `android.permission.ACCESS_NETWORK_STATE` when using `requires_network = true` on API 34+ ([Android JobScheduler requirements](https://developer.android.com/about/versions/14/behavior-changes-14#jobscheduler-reinforces-callback-and-network-behavior)):

```xml
<service
    android:name="org.huxerui.HuxerUIBackgroundJobService"
    android:exported="true"
    android:permission="android.permission.BIND_JOB_SERVICE" />
```

For user-started tasks, declare `org.huxerui.HuxerUIForegroundTaskService` with the matching `foregroundServiceType` and permissions, and create its notification channel at startup on API 26+:

```xml
<uses-permission android:name="android.permission.FOREGROUND_SERVICE" />
<uses-permission android:name="android.permission.FOREGROUND_SERVICE_DATA_SYNC" />

<application android:name=".DemoApplication">
    <service
        android:name="org.huxerui.HuxerUIForegroundTaskService"
        android:exported="false"
        android:foregroundServiceType="dataSync">
        <meta-data
            android:name="org.huxerui.system_task.identifiers"
            android:value="com.example.export" />
        <meta-data
            android:name="org.huxerui.system_task.channel"
            android:value="exports" />
        <meta-data
            android:name="org.huxerui.system_task.icon"
            android:resource="@drawable/ic_export" />
    </service>
</application>
```

List comma-separated identifiers sharing a service type on one component, or declare subclasses for separate service types. Active instances share the component's foreground notification (Stop targets the displayed instance), subject to Android version limits ([Android foreground service types](https://developer.android.com/develop/background-work/services/fgs/service-types)).

### HarmonyOS

For `BackgroundTask`, add a WorkScheduler extension to the entry module's `extensionAbilities` with `type: "workScheduler"` and `exported: false`. Return its manifest name from `HuxerUIAbility.getBackgroundTaskAbility()`. The extension loads the same application library as the entry ability.

```ts
import { HuxerUIBackgroundTaskExtensionAbility, HuxerUIApplicationModule } from '@huxerui/huxerui';
import applicationModule from 'libmy_app.so';

export default class BackgroundTasks extends HuxerUIBackgroundTaskExtensionAbility {
  protected getApplicationModule(): HuxerUIApplicationModule { return applicationModule; }
}
```

Set `requires_network`, `requires_external_power`, or both. WorkScheduler requires a trigger condition. Specifying an `earliest_start` later than the current time requires API 22 or later. The system chooses when eligible work runs and limits each attempt to two minutes. If your app also registers its own WorkScheduler jobs, reserve IDs from `0x40000000` through `0x7fffffff` for HuxerUI. [HarmonyOS WorkScheduler requirements](https://developer.huawei.com/consumer/en/doc/harmonyos-guides/work-scheduler/)

The extension runs the application's hooks and background handler in its own Runtime without a window. Keep inputs and business results in application storage. An observing Runtime can read task progress and terminal status through `GetState()` or `WaitAsync()`, including after reopening the app. Application `State` remains local to the process that owns it.

Declare `ohos.permission.KEEP_BACKGROUND_RUNNING` in the entry module's `requestPermissions` and list the modes the application uses in its `UIAbility.backgroundModes`. Override `HuxerUIAbility.getSystemTaskModes()` in the entry ability to associate each C++ declaration identifier with its mode.

```ts
import { backgroundTaskManager } from '@kit.BackgroundTasksKit';

// In the entry ability derived from HuxerUIAbility:
protected getSystemTaskModes(): Map<string, backgroundTaskManager.BackgroundMode> {
  return new Map<string, backgroundTaskManager.BackgroundMode>([
    ['com.example.download', backgroundTaskManager.BackgroundMode.DATA_TRANSFER],
    ['com.example.audio', backgroundTaskManager.BackgroundMode.AUDIO_PLAYBACK],
  ]);
}
```

Use `ContinuedTask` for user-started data transfer. Report actual completed units with a known total to update the system notification. Use `OngoingTask` for audio playback or recording, location, Bluetooth interaction, or a multi-device connection that meets the system's requirements. HarmonyOS controls the notifications for ongoing activities. Begin each task from a foreground user action. [HarmonyOS continuous task requirements](https://developer.huawei.com/consumer/en/doc/harmonyos-guides/continuous-task/)

API 20 permits one continuous task at a time per ability, shared by both declarations. Later versions support independent tasks, subject to system limits. When capacity is occupied, `Start()` can return `Busy`. Watch `GetState()` or `WaitAsync()` for the outcome of an accepted request, including rejection or system interruption.

### Apple platforms

On iOS, enable the `processing` background mode and list each `BackgroundTask` identifier in `BGTaskSchedulerPermittedIdentifiers`. For `ContinuedTask`, prefix identifiers with the app bundle ID (e.g., `com.example.app.export`), add `com.example.app.export.*` to the permitted list, start from a foreground user action, and report completed progress units ([Apple background tasks](https://developer.apple.com/documentation/backgroundtasks)).

On macOS, `BackgroundTask` runs while the process is alive and rejects network or external-power constraints with `Unsupported`. On desktop hosts, set `quit_on_last_window_closed = false` to keep running after closing the last window; an explicit Quit triggers bounded system-task shutdown.
