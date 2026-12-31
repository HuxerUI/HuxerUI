# Fundamentals

## C++ conventions

- Prefer `Impl` or a role-specific name for a PImpl. Avoid `State` as a generic implementation name to prevent confusion with `State<T>`.
- Group constructors, the destructor, and copy/move assignment operators together in declarations and definitions. Separate functions with a blank line. Within this group, consecutive declarations, `= default` or `= delete` members, and simple one-line definitions need no blank lines unless individually documented.
- Document public APIs with `///` Doxygen comments. Include a short `@code` / `@endcode` example when it clarifies usage. Self-explanatory operators such as a defaulted `operator==` need no comment.
- For `Result<T, ErrorT>` (including `IoResult<T>` and `HttpResult<T>`), check `.Succeeded()` first, prefer `result->Member()` directly when calling methods or reading fields on the success value, use `.Value()` / `std::move(result).Value()` only when extracting or moving the whole value (or reading a scalar/enum), and read `.Error()` on failure.

## Components and composition

A component is an ordinary function returning `View` by value. The application root passed to `Application(Root, AppOptions)` already owns a scope—do not annotate it.

- **`hcg` root detection & `Application` non-movability**: `Application` deletes copy and move constructors (construct with a named variable `const Application app{App, AppOptions{.window = ...}};` or return a prvalue from factory functions). Crucially, `hcg` only exempts an unannotated root function from `[[huxerui::composable]]` when it sees a **named** `Application <var>{Root, ...}` / `Application <var>(Root, ...)` declaration in the **same `.cpp` file**. If the root lives in another `.cpp` or is returned as an unnamed temporary (`return Application{AppRoot, ...};` in a test/factory helper), keep the unannotated root thin (`View AppRoot() { return AppShell(); }`) and place `UseState()` / `UseTheme()` inside `[[huxerui::composable]]` children.
- Mark a reusable function `[[huxerui::composable]]` when it calls composition-bound hooks (`UseState`, `UseEnvironment`, `UseTheme`, `UseEvents`, `UseTaskScope`, `UseNavigation`, presentation hooks) or needs an independent recomposition boundary. Do not annotate every component by default. Parameters of a `[[huxerui::composable]]` function are captured into a lazy `Scope`, so pass copyable values (`State<T>`, `std::shared_ptr<T>`, small structs/strings by value or `const T&` copied by value) rather than move-only types or dangling non-owning references.
- `UseApplication()` works in ordinary app-thread functions without composition.
- Place `[[huxerui::composable]]` only on the function definition in a codegen-processed `.cpp`, `.cc`, or `.cxx` file (or mcpp module unit; see [cpp-modules-and-mcpp.md](cpp-modules-and-mcpp.md)), never on header declarations, forward declarations, or header-only inline functions. Keep header declarations plain (`View MyPanel();`) because `hcg` only transforms function definitions in compiled source units and strips the marker there.
- Custom `UseXxx()` hooks returning non-`View` values share their composable caller's scope; do not wrap them in a `View`-returning composable.

## View value semantics and DSL style

`View` is a copyable copy-on-write declaration. Pass `View`s into functions and containers by value and return local `View`s by value without routine `std::move` (never write `return std::move(view);` or `std::move(Button("..."))`). Fluent methods (`.With`, `.On`, `.OnClick`, `.Key`, component methods) are rvalue-qualified: chain directly on temporaries, or consume a named local once with `std::move(content).With(...)` without reusing it afterward.

### DSL style

- One space before `{` on braced containers (`Column {`, `Row {`, `Stack {`, `Flow {`, `SplitLayout {`); 2-space child indent; start fluent chains on the closing brace line (`}.With(...)`). Note that `DrawerLayout(content, StartDrawer(...))` takes parenthesized arguments, not braced children.
- Put component-specific fluent methods **before** `.With(...)` / `.On<...>()`—this is mandatory for controls that inherit `View` directly rather than `TypedView` (`Text`'s `.Style`/`.Align`/`.LineLimit`/`.Overflow`, `Image`'s `.Fit`/`.Align`/`.Sampling`/`.Tint`, and `SelectionArea`'s `.Source`), because `.With(...)` returns `View`.
- Remember property modifiers edit `ViewSpec` fields in place without creating wrapper nodes: `Background`, `Border`, `CornerRadius`, `Shadow`, and `Backdrop` always paint on the full `Bounds()` outside `Padding`, regardless of argument order inside `.With(...)`; repeating the same property modifier overwrites the earlier value left to right. Use parent `Spacing`/`Padding` or an outer container for outer margins.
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

- `UseState(index)` deduces the stored type. `UseState<std::size_t>(index)` names it explicitly. Both can copy a variable's initial value. Pass an rvalue for a move-only value. State identity depends on scope, source location and occurrence.
- Reads subscribe the current scope. Passing a copyable `State<T>` handle by value leaves the caller unsubscribed until it reads the value. [Defer reads to leaf components](performance-and-recomposition.md). Writes skip equal values when `T` supports equality. For `State<std::vector<Item>>`, make `Item` comparable so vector equality can compare its elements.
- Pass `State<T>` directly where `T`, `const T&`, or `State<T>` is accepted (including `Text::Format("Count: {}", count)`—note `Text::Format` supports bare `{}` placeholders only, not `std::format` specifiers like `{:.1f}`, which throw `std::invalid_argument`; format floats with `std::format` / `snprintf` first). Use `state->member` / `state->Method()` for read-only access.
- Avoid `state.Get()` in application code; prefer implicit reads and `state->member` / `state->Method()` (both delegate to `Get()` and subscribe the active scope). When template deduction, overload resolution, or ternary branches need `T`, bind a typed local value or reference (`const int value = count;` or `const Model& current = model;`). Note `auto copy = count;` copies the `State<T>` handle without reading or subscribing.
- Write with `=`, supported compound assignments (`+=`, `-=`, etc.), `++`/`--`, or `state.Update([](T& v) { ... })`. Copy one `State` into another through a typed local.
- Update `State` directly inside UI event callbacks (recomposition runs on a later frame; do not wrap plain writes in `Launch`, `Post`, or `Delay(0)`).
- `StateList<T>` (created only via `UseStateList(...)` during composition—not directly constructible outside composition; use `State<std::vector<T>>` in app-level services installed by `ApplicationHook`) supports `PushBack`, `Insert`, `Set`, `Erase`, `Move`, `PopBack`, `Clear`. `ForEach` expands ranges into `Views`; attach stable `.Key(...)` to dynamic stateful siblings that insert, remove, or reorder.
- App models may hold `State<T>` and share it across windows on the app thread (always value-initialize member handles such as `State<std::vector<Item>> items{std::vector<Item>{}};` because a default-constructed `State<T>` holds no cell and throws `"HuxerUI state is empty"` on read or assignment); workers return plain data. Store the latest accumulated result in the model (hidden UIs skip frames; `State` is not event history or persistence).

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

`Lifecycle(setup, deps...)` runs setup while mounted and its returned cleanup on dep change (`value`, `State`, `StateList`) or unmount. If `setup` returns a cleanup callable, it must be non-empty (returning a null `std::function<void()>` terminates on cleanup; return `void` when no cleanup is needed). Inactive mounted pages keep their `TaskScope` alive; pause nonessential polling via visibility state.

- `UseTaskScope()`: composition-bound; canceled on unmount, replacement, virtual eviction, or window teardown.
- `UseApplicationTaskScope()`: app-thread, survives window close, canceled at Runtime shutdown, no window Environment or presentation.
- Launch from event handlers, committed `Lifecycle` setup, or app hooks—never during composition. Prefer `Launch(factory)` for coroutine lambdas so captures stay owned. Discarding `TaskHandle` keeps the task owned by its scope. Use duration literals with `Delay` (`co_await Delay(200ms);`).
- Workers: `RunWorker()` / `WorkerExecutor::Default()` for synchronous CPU/blocking work; `WorkerExecutor::ThreadPool(n)` for a dedicated pool (retain and reuse); `WorkerSequence::Run()` (leading `std::stop_token`, optional custom executor) to serialize one blocking resource without pinning a thread; `WorkerExecutor::FromSubmitter()` for an external thread-safe nonblocking scheduler (return `true` to accept, `false`/throw to reject; keep scheduler alive until accepted jobs finish). Web without worker support reports worker execution unavailable.
- After `co_await`, continuations resume on the app thread—update `State` directly. Use `TaskScope::Post()` only from external threads/callbacks outside a running Task (closed scopes drop late posts).
- `UseApplication()` returns `ApplicationHandle`: `StartupActivation()` (cold-start), `ApplicationContext::OnActivation()` (subsequent activations; startup is not replayed; see [navigation-and-window.md](navigation-and-window.md#activation)), `LifecycleState()` (subscribes in composition), `OnLifecycleChanged()` (also on `ApplicationContext`), `CreateOffscreenSession(...)` (headless offscreen rendering/automation; see [canvas-paint-and-images.md](canvas-paint-and-images.md#bitmaps-snapshots-and-offscreen-sessions)), and `LocalNotifications()` ([local-notifications.md](local-notifications.md)).
- `AppOptions` also configures `viewport_breakpoints`, `show_debug_overlay`, `system_task_stop_timeout`, and `show_composition_error_details`.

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
