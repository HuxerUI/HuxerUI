# Fundamentals

## C++ conventions

- Prefer `Impl` or a role-specific name for a PImpl. Avoid `State` as a generic implementation name to prevent confusion with `State<T>`.
- Group constructors, the destructor, and copy/move assignment operators together in declarations and definitions. Separate functions with a blank line. Within this group, consecutive declarations, `= default` or `= delete` members, and simple one-line definitions need no blank lines unless individually documented.
- Document public APIs with `///` Doxygen comments. Include a short `@code` / `@endcode` example when it clarifies usage. Self-explanatory operators such as a defaulted `operator==` need no comment.

## Components and composition

A component is an ordinary function returning `View` by value. The application root passed to `Application` already owns a scope—do not annotate it.

- Mark a reusable function `[[huxerui::composable]]` when it calls composition-bound hooks (`UseState`, `UseEnvironment`, `UseTheme`, `UseEvents`, `UseTaskScope`, `UseNavigation`, presentation hooks) or needs an independent recomposition boundary. Do not annotate every component by default.
- `UseApplication()` works in ordinary app-thread functions without composition.
- Place `[[huxerui::composable]]` only on the function definition in a codegen-processed `.cpp`, `.cc`, or `.cxx` file (or mcpp module unit; see [cpp-modules-and-mcpp.md](cpp-modules-and-mcpp.md)), never on header declarations, forward declarations, or header-only inline functions. Keep header declarations plain (`View MyPanel();`) because `hcg` only transforms function definitions in compiled source units and strips the marker there.
- Custom `UseXxx()` hooks returning non-`View` values share their composable caller's scope; do not wrap them in a `View`-returning composable.

## View value semantics and DSL style

`View` is a copyable copy-on-write declaration. Pass `View`s into functions and containers by value and return local `View`s by value without routine `std::move` (never write `return std::move(view);` or `std::move(Button("..."))`). Fluent methods (`.With`, `.On`, `.OnClick`, `.Key`, component methods) are rvalue-qualified: chain directly on temporaries, or consume a named local once with `std::move(content).With(...)` without reusing it afterward.

### DSL style

- One space before `{` on braced containers (`Column {`, `Row {`, `Stack {`, `DrawerLayout {`); 2-space child indent; start fluent chains on the closing brace line (`}.With(...)`).
- Keep short `.With(...)` on one line; split multiline `.With(...)` cleanly with the closing `)` aligned to the call, and stack component fluent calls vertically. Close nesting one level per line (never `}}})))`).
- Keep trailing commas where local style permits. Distinguish `Column { ... }` containers from `Frame{.width = 320.0F}` aggregate init. Write `Type* value` and `Type& value`.
- Do not add wrappers, lambdas, or temporaries to hide formatting. Format only touched UI blocks; treat `.clang-format` as baseline and restore DSL layout afterward.

```cpp
return Column {
  Text("Account", TextRole::Title),
  Row {
    Button("Cancel"),
    Button("Save"),
  }.With(Spacing(8.0F)),
}.With(
    Padding(16.0F),
    CrossAlign(CrossAxisAlignment::Stretch)
);
```

## State

- `UseState(initial)` returns copyable `State<T>`. Reads subscribe the current scope; writes compare `==` before invalidating subscribers, so custom structs (and nested member structs) stored in `State<T>` or `State<std::vector<T>>` must define `operator==` (`bool operator==(const T&) const = default;`). Identity depends on scope, source location, and occurrence.
- Pass `State<T>` directly where `T`, `const T&`, or `State<T>` is accepted (including `Text::Format("Count: {}", count)`). Use `state->member` / `state->Method()` for read-only access.
- Avoid `state.Get()` in examples. When template deduction or overload resolution needs `T`, bind a typed local value or reference (`const int value = count;`). `auto copy = count;` copies the handle, sharing the cell.
- Write with `=`, supported compound assignments (`+=`, `-=`, etc.), `++`/`--`, or `state.Update([](T& v) { ... })`. Copy one `State` into another through a typed local.
- Update `State` directly inside UI event callbacks (recomposition runs on a later frame; do not wrap plain writes in `Launch`, `Post`, or `Delay(0)`).
- `StateList<T>` supports `PushBack`, `Insert`, `Set`, `Erase`, `Move`, `PopBack`, `Clear`. `ForEach` expands ranges into `Views`; attach stable `.Key(...)` to dynamic stateful siblings that insert, remove, or reorder.
- App models may hold `State<T>` and share it across windows on the app thread; workers return plain data. Store the latest accumulated result in the model (hidden UIs skip frames; `State` is not event history or persistence).

## Events

Bind typed events with `view.On<Key>(handler)`; `.OnClick`, `.OnChanged`, `.OnSubmitted` map to built-in keys. Declare custom keys with `Event<Result(Args...)>` (`void` for notifications; non-`void` is a synchronous decision returning `std::optional<Result>` from `Emit<Key>(...)`). Use `UseEvents()` for app-component emission, and `NodeExtension::EmitEvent<Key>(...)` in retained modifiers ([modifiers.md](modifiers.md#typed-output)).

### Keyboard routing

Order: `ViewEvents::KeyIntercept` (root-to-target along active focus scope; stops at first `true`, no bubbling) → built-in control → `ViewEvents::KeyDown` / `KeyUp` (return `true` only if consumed) → window defaults → platform. Prefer `OnClick` for control activation (covers keyboard and accessibility). `KeyEvent::key` is layout-independent (`Key::Unknown` still dispatches); release has empty `text` and `repeat == false`.

## Environment and theme

`UseEnvironment<T>()` reads the nearest `ProvideEnvironment(value, content)` or `T::Default()`. `UseTheme()` reads `ThemeSpec`. `UseViewportClass()` reads compact/medium/expanded classification. Read inside a composable and never retain returned references past composition. Never attach `.With(...)` or `.On<...>()` directly to `ProvideEnvironment` or `Theme`—they are transparent Environment boundaries and throw at runtime if given view behavior; attach modifiers/events to their inner content View instead.

## Application and window ownership

One `Runtime` owns app services, timers, event dispatch, and app tasks. Each `UiWindow` owns its composition, Environment, interaction, and presentation services. All windows and `State` share one application thread.

- Install app services with `ApplicationContext::Provide()` in `AppOptions::application_hooks`; install window services with `WindowContext::Provide()` in `window_hooks`. App hooks run once in declaration order, then services and factories freeze. Do not install the same type at both levels.
- `UseService<T>()` allocates no composition slot. Frozen app services are acquirable outside composition (including workers; methods keep their own threading rules). Window services require their live window context. Retained handles do not rebind after shutdown.

## Lifecycle and tasks

`Lifecycle(setup, deps...)` runs setup while mounted and its returned cleanup on dep change (`value`, `State`, `StateList`) or unmount. Inactive mounted pages keep their `TaskScope` alive; pause nonessential polling via visibility state.

- `UseTaskScope()`: composition-bound; canceled on unmount, replacement, virtual eviction, or window teardown.
- `UseApplicationTaskScope()`: app-thread, survives window close, canceled at Runtime shutdown, no window Environment or presentation.
- Launch from event handlers, committed `Lifecycle` setup, or app hooks—never during composition. Prefer `Launch(factory)` for coroutine lambdas so captures stay owned. Discarding `TaskHandle` keeps the task owned by its scope. Use duration literals with `Delay` (`co_await Delay(200ms);`).
- Workers: `RunWorker()` / `WorkerExecutor::Default()` for synchronous CPU/blocking work; `WorkerExecutor::ThreadPool(n)` for a dedicated pool (retain and reuse); `WorkerSequence::Run()` (leading `std::stop_token`, optional custom executor) to serialize one blocking resource without pinning a thread; `WorkerExecutor::FromSubmitter()` for an external thread-safe nonblocking scheduler (return `true` to accept, `false`/throw to reject; keep scheduler alive until accepted jobs finish). Web without worker support reports worker execution unavailable.
- After `co_await`, continuations resume on the app thread—update `State` directly. Use `TaskScope::Post()` only from external threads/callbacks outside a running Task (closed scopes drop late posts).
- `UseApplication()` returns `ApplicationHandle`: `StartupActivation()` (cold-start), `ApplicationContext::OnActivation()` (subsequent activations; startup is not replayed; see [navigation-and-window.md](navigation-and-window.md#activation)), `LifecycleState()` (subscribes in composition), `OnLifecycleChanged()`, and `LocalNotifications()` ([local-notifications.md](local-notifications.md)).

### Permissions

Call `CheckPermissionAsync()`, `RequestPermissionAsync()`, and `OpenPermissionSettingsAsync(permission[, PermissionSettingsTarget::System])` on `ApplicationHandle` (`<huxerui/system.h>`) from a `TaskScope`. Pick the narrowest `Permission` (e.g., `Location` vs `PreciseLocation`). Handle `PermissionStatus::Limited`, `SystemDisabled`, and `Unavailable`. Manifests, usage descriptions, and entitlements belong in platform shells. Recheck permission on return to the active app.

## System tasks

Declare all system tasks in `AppOptions::system_tasks` (`<huxerui/system_task.h>`) with unique IDs matching platform config:

| Work | Type | Entry |
| --- | --- | --- |
| System-scheduled maintenance | `BackgroundTask` | `co_await ScheduleAsync()` |
| Finite user-started work (export, agent turn) | `ContinuedTask` | `Start(instance_id, presentation)` |
| Eligible user-started ongoing session | `OngoingTask` | `Start(presentation)` |

- Call `Start()` directly inside the user action before it returns. Check `GetCapabilities()` and the submission result (an accepted request may stay `Pending`). Keep submission, stop, and removal outside composition.
- Handlers run on the app thread as Tasks: update `State` directly, let UI read `GetState()`, pass copied stop tokens to workers.
- `RequestStop()` stops cooperatively. `WaitAsync()` binds to the current request (canceling the observer leaves work running). For async release, catch `TaskStopped` and await one `context.Cleanup(...)` after the catch block within the remaining budget. Persist inputs/checkpoints needed across process death.

## Callback integration

Use `AwaitCallback<T>(start)` for one awaited result from a callback API (use `TaskScope::Post()` for notifications, `RunWorker()` for blocking work). Capture owned inputs. The starter receives copyable `CallbackCompletion<T>` (`Complete(v)`/`Complete()`/`Fail(non_null_exception_ptr)` from any thread; first valid call wins) and returns a non-throwing `std::function<void()>` cancel action (empty if unsupported). Cancellation while pending invokes the cancel action at most once on the owning thread and never resumes business code. Resumption runs on the Task's thread/context without manual `Post`. Host closure must complete or fail live Tasks; dropping the callback leaves them suspended.

## Reconciliation

`View` is transient; retained mutable behavior lives in `State`, controllers, or `NodeExtension`s. Unkeyed siblings reconcile by position. Never retain raw node, child, or platform pointers across reconciliation.
