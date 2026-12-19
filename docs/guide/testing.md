# Windowless UI Testing

`HuxerUI::testing` drives an `Application` on the real shared Runtime using a deterministic windowless adapter. Use it to test composition, state, reconciliation, layout, layers, normalized input, text editing, animation timing, accessibility output, and render intent; keep native integration tests for native renderers, font shaping, OS event translation, permissions, IME, native views, and browser DOM content.

## mcpp

In a C++23 application with a source dependency named `huxerui`, run `mcpp test --features huxerui/testing` to enable windowless testing for that invocation. Use `huxerui.huxerui/testing` when the dependency key is `huxerui.huxerui`. A dedicated test package can put `features = ["testing"]` on its dependency to enable it on every build.

In the [counter fixture](../../buildtools/mcpp/testing-consumer/tests/counter.cpp), the test imports the UI and testing APIs without including headers:

```cpp
import std;
import huxerui;
import huxerui.testing;
```

The default framework build omits the testing implementation and module. Use a source dependency when enabling the feature.

## CMake

Include `<huxerui/testing/ui_test.h>` (not included by `<huxerui/huxerui.h>`). From source, set `HUXERUI_BUILD_TESTING_LIBRARY=ON` and link `HuxerUI::testing`; from an installed SDK containing the testing component:

```cmake
find_package(HuxerUI CONFIG REQUIRED COMPONENTS testing)
add_executable(app_tests app_tests.cpp)
target_link_libraries(app_tests PRIVATE HuxerUI::testing)
```

Use `COMPONENTS testing static` or `testing shared` to pick a specific core link form (the first lookup locks the choice; do not mix static and shared core targets in one process, and let `HuxerUI::testing` supply core transitively). The library has no test-runner dependency—your runner owns assertions and reporting. Call `huxerui_enable_codegen(app_tests)` after adding sources if tests define `[[huxerui::composable]]` functions.

```cpp
#include <huxerui/testing/ui_test.h>

using namespace huxerui;
using namespace huxerui::testing;

View Counter() {
  auto count = UseState(0);
  return Column {
    Text(std::to_string(count)).Key("count"),
    Button("Increment").OnClick([count] { ++count; }),
  };
}

int main() {
  Application application(Counter, {.show_debug_overlay = false});
  UiTest ui(application, {.viewport = {390.0F, 844.0F}});
  ui.Find(UiSelector::Text("Increment")).Tap();
  return ui.Find(UiSelector::Key("count")).One().text == "1" ? 0 : 1;
}
```

`UiTest` borrows `application` (which must outlive it), runs root hooks (OS work inside hooks is not sandboxed), and commits the initial frame at virtual time zero. Create, drive, and destroy `UiTest` on one thread (the runner UI thread on mobile). Frame or input exceptions preserve their type and invalidate the session (invalid queries and wait timeouts do not). On destruction or init failure, `UiTest` tears down the Runtime and performs a bounded best-effort UI callback drain (`maximum_callbacks_per_frame`, suppressing cleanup exceptions) so transport cancellations can run cleanly.

## Query mounted content

`UiSelector` queries mounted nodes in preorder (including layers and virtual overscan, excluding unmounted virtual items and native descendants) without needing accessibility labels:

```cpp
auto save = ui.Find(UiSelector::AllOf(UiSelector::Type<Button>(), UiSelector::Text("Save")));
auto remove = ui.Find(UiSelector::Key("account-row")).Find(UiSelector::Text("Remove"));
bool exists = save.Exists();
std::size_t count = save.Count();
UiNodeInfo info = save.One();
std::vector<UiNodeInfo> matches = save.All();
```

- `Text` matches a node's own resolved text (distinct from missing text vs empty string); `Value` reads non-secure `TextField` text without focusing it; `Key` matches `View::Key` (unique among siblings); `Type<T>` supports `Text`, `Button`, `IconButton`, `TextField`, `Checkbox`, `RadioButton`, `Switch`, `Slider`, `Image`, and `Canvas`; combine with `Enabled`, `Focused`, and `AllOf`. Custom functions are not retained node types.
- `One()` and targeted actions throw `UiTestFailure` on missing or ambiguous matches (with redacted editor value predicates). Scoped queries require a unique parent even for `Exists()`.
- Queries evaluate against the last completed frame and expire when `UiTest` is destroyed; returned `UiNodeInfo` values are owning copies with window-local bounds, clipped `visible_bounds`, and a conservative rectangular `in_viewport` flag (not accounting for path clips, opacity, occlusion, or modal barriers).

Query the accessibility tree separately with `FindSemantics()` (`Identifier`, `Label`, `Value`, `Role`, `Enabled`, `Focused`, `Selected`, `Checked`, `AllOf`) and trigger accessibility actions with `PerformSemanticAction()` (`Tap()` never falls back to semantics):

```cpp
auto submit = ui.FindSemantics(UiSemanticSelector::Label("Submit form"));
SemanticNode semantic = submit.One();
```

## Input and controlled editing

`Tap()` dispatches pointer Down and Up (default touch, pointer ID 1; customize with `UiPointerOptions`) at the target's center (or `visible_bounds` center if clipped) and pumps after each event; it requires one enabled visible node and follows normal hit testing and modal routing without retrying or auto-scrolling. `TapAt()` targets a window-local point, `Drag(start, end)` interpolates 10 steps over 200 ms, and `PressKey()` sends key Down and Up (without synthesizing text). High-level helpers reject colliding active pointers and send Cancel on error. Use raw `SendPointer`, `SendScroll`, `SendTransform`, `SendKey`, and `SendTextInput` when testing exact frame boundaries, multi-touch, trackpad pinch/rotation, cancellation, or rejected input without implicit pumping.

```cpp
auto editor = ui.Find(UiSelector::Key("name"));
editor.Tap();
editor.EnterText("A😀B");
editor.SetSelection({1, 3});
editor.EnterText("X");
editor.ReplaceText("replacement");
editor.Submit();
```

Text helpers require the uniquely matched node to own the active input session, use UTF-16 selection offsets, and route through the normal controlled editing protocol (`ReplaceText` finishes composition and replaces the full extent). Secure editors redact text from observations, semantic value matching, and snapshots. Inspect the live session with `ActiveTextInput()` (which updates immediately on raw input) to send IME composition commands:

```cpp
if (auto input = ui.ActiveTextInput()) {
  TextInputCommand command;
  command.kind = TextInputCommandKind::UpdateComposition;
  command.text = "provisional";
  TextInputApplyResult result = ui.SendTextInput({input->session_id, {command}});
  ui.Pump();
}
```

## Scrolling to mounted content

`UiNodeQuery::ScrollBy(delta)` sends one wheel event at the node's visible region, returns the consumed delta, and commits one frame at the same virtual time (use `Drag` for touch scrolling). `ScrollUntil(target, options)` repeats wheel steps and virtual intervals until one strict descendant gains visible viewport geometry (overscan outside the viewport does not satisfy it; fails on ambiguity, container replacement, or step limit):

```cpp
auto list = ui.Find(UiSelector::Key("messages"));
auto item = list.ScrollUntil(UiSelector::Key("message.100"), {
    .step = {0.0F, 240.0F},
    .interval = std::chrono::milliseconds(100),
    .maximum_steps = 30,
});
item.Tap();
```

## Frames and virtual time

`Pump()` commits one frame at the current virtual time after draining a bounded snapshot of queued UI callbacks; `Pump(duration)` jumps virtual time once and commits one frame without intermediate frames. `UiWindow` animations and `Delay` timers both run on the test clock:

```cpp
using namespace std::chrono_literals;
UiSnapshot start = ui.CaptureSnapshot();
ui.Pump(100ms);
UiSnapshot middle = ui.CaptureSnapshot();
ui.PumpUntil([&] { return ui.Find(UiSelector::Text("Done")).Exists(); },
             {.timeout = 2s, .step = 16ms});
```

- `PumpUntil(predicate, options)` evaluates immediately and advances in bounded virtual steps; predicates must only observe (never pump or send input). Because timeouts are virtual and never wait on real workers, HTTP, or OS callbacks, inject controlled test fixtures and enforce a wall-clock timeout in your test runner.
- `PumpAndSettle(options)` pumps until no queued callbacks or scheduled frame deadlines exist, bounded by `timeout` and `maximum_frames`. Caret blinking and repeating animations count as pending work, so prefer `PumpUntil` or `Pump(duration)` when continuous animations are active.
- `UpdateWindowLifecycleState()` injects window lifecycle changes (initial state is `WindowLifecycleState::Background`; call `Pump()` to recompose and deliver distinct queued `OnLifecycleChanged()` notifications in order):

```cpp
ui.UpdateWindowLifecycleState(WindowLifecycleState::Active);
ui.Pump();
ui.UpdateWindowLifecycleState(WindowLifecycleState::Inactive);
ui.Pump();
```

## Resources and reference text

Pass a `PlatformResources` implementation via `UiTestOptions::resource_provider` when tests need images, raw assets, localized catalogs, or built-in icons from your deployed resource package (`UiTestOptions::resources` overrides locale and density; call `UpdateResourceConfiguration()` or `SetWindowMetrics()` followed by `Pump()` to simulate changes).

The deterministic reference text profile assigns each Unicode scalar advance `font.size * 0.6`, ascent `font.size`, and line height `font.size * 1.25` (annotated inline objects use their own dimensions), supporting hard line breaks, scalar wrapping (except `NoWrap`), and UTF-16 scalar-boundary hit/caret positions. It omits native fonts, bidi, ligatures, ellipsis, and complex grapheme navigation—use it for shared logic, not native typography goldens.

## Structural captures

`CaptureSnapshot()` snapshots the last completed frame's semantic hierarchy and render intent without pumping:

```cpp
const UiSnapshot expected = ui.CaptureSnapshot();
ui.Find(UiSelector::Text("Save")).Tap();
const UiSnapshot actual = ui.CaptureSnapshot();
const bool unchanged = actual == expected;
const std::string differences = actual.Diff(expected);
```

`operator==` checks canonical equality, `actual.Diff(expected)` returns an empty string or a bounded human-readable diff (showing expected before actual, aligned by sibling context and semantic identifiers), and `ToString()` renders Schema 2 fixed six-decimal canonical text on demand. Snapshots include transforms, clips, geometry, paint order, semantic state, and encoded images, omit runtime IDs/handles, and do not capture `ExternalTexture` pixels or native `PlatformView` descendants. `HuxerUI::testing` never writes files or updates baselines automatically.

## Android execution

Android windowless tests run via Instrumentation and a JNI library on the UI thread (no visible Activity). Run the repository smoke module from `platform/android`:

```bash
./gradlew :ui_testing:connectedDebugAndroidTest
./gradlew :ui_testing:connectedDebugAndroidTest -PhuxeruiAbis=arm64-v8a -PhuxeruiTestingSdk=/absolute/path/to/sdk
```

An installed SDK must provide matching headers, host tools, resources, `libhuxerui_testing.a`, and `libhuxerui_static.a` for selected ABIs (the published `HuxerUI.aar` is Java-only). For application tests, create a separate Android test module with a JNI library linking `HuxerUI::testing` (keeping test dependencies out of production targets), package your test resources in the test APK, run C++ tests on the instrumentation UI thread, and enforce a job-level wall-clock timeout. See [UI Testing Internals](../design/ui-testing.md).
