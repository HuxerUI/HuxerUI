# UI Testing Internals

The optional `testing/` library links the ordinary core and runs `TestingWindow`, an in-memory `Runtime` and `UiWindow` backend without a system window. Consumers include [ui_test.h](../../include/huxerui/testing/ui_test.h) (`<huxerui/testing/ui_test.h>`) directly rather than through `<huxerui/huxerui.h>`. See [Windowless UI Testing](../guide/testing.md) for public API usage.

## Ownership, threading, and pump loop

`UiTestSession` owns the testing backend, cross-thread callback queue, virtual clock, and completed-frame observations. Queries hold a weak session reference and immutable selector chains, re-resolving on each operation without retaining mounted node pointers. `InternalAccess` exposes the full mounted root including layers; traversal records parent indexes, own text, typed keys, local geometry, transformed and conservatively clipped bounds, and interaction flags. Secure built-in editor clients are filtered before querying text. The session indexes its immutable `SemanticFrame` by ID for queries and serialization, borrowing nodes internally and copying only for public observations.

Any thread may post to the session queue, while only the creating thread runs callbacks and `Runtime`/`UiWindow` operations. Each `Pump` consumes the previous wakeup, moves the pending callback batch, advances the virtual clock, runs the batch (failing if it exceeds `maximum_callbacks_per_frame`), calls `BuildFrame()` once, and retains deadlines reasserted by tasks, callbacks, or `FrameCommit`. Frame requests record their earliest finite deadline but never wake autonomously — only `Pump` commits frames. Reentrant test operations fail, and `PumpUntil` predicates must be purely observational.

Normal destruction and initialization failure share one shutdown path: retire `UiWindow` before `Runtime` while the testing backend stays alive, drain queued cancellation/disposal callbacks on the owning thread without building frames or waiting for workers (bounded by `maximum_callbacks_per_frame`, including follow-ups), contain cleanup exceptions so destruction never throws and initialization failure keeps its original exception, release leftover callback captures outside the queue mutex, and close the queue so late posts and deliveries are ignored.

Input runs through real `UiWindow` capture, clipping, gesture arbitration, focus, modal routing, and the controlled text reducer. High-level pointer sequences use a fixed pointer identity and best-effort Cancel cleanup. The testing backend supplies resources, clipboard, virtual clock, and `TextInputState` tracking (Start/Update/Restart/Stop with session validation), plus a deterministic scalar reference text model (not a shaping engine); unsupported services report normal unavailability, and window/quit requests are no-ops.

`PumpAndSettle` advances under bounded virtual time and total frame count (including its initial frame): continuous requests step by the minimum increment, future deadlines jump directly, and queued callback batches advance zero time. It cannot distinguish repeating animations, carets, or delayed tasks from other pending work and does not wait for external workers. `ScrollUntil` tracks mounted identity only to detect container replacement and sends ordinary wheel events through `ScrollBy` without materializing virtual children.

## Structural capture and diff

Each committed frame is captured into an owning immutable canonical named-field tree while `RenderScene` pointers are valid, preventing raw input between frames from exposing partial updates or dangling render data. Semantic and render traversals are ordered and distinct, and every `PaintCommand` alternative must have an explicit serializer or compilation fails.

Schema 2 writes named fields, six-decimal classic-locale numbers, normalized `-0`, escaped control characters, and stable command names, excluding process IDs, pointers, revisions, source paths, and external texture pixels. Encoded images store hex bytes; bitmaps store dimensions and hex RGBA8 bytes; backdrops store filter geometry, sampling settings, parameters, and shader sources ordered by language. Structural equality is not native-rendering equality.

Equality and `Diff` traverse the canonical tree directly, while `ToString()` serializes on demand without retaining duplicate text during `Pump`. `Diff` reports field changes and inserted/removed subtrees using bounded sibling lookahead and unique semantic IDs without a quadratic edit matrix (anonymous content falls back to position). Display limits bound diagnostic output and mark omissions without affecting equality; image byte differences affect equality but summarize as a content change in diagnostics.

## Distribution and portable smoke carriers

`HUXERUI_BUILD_TESTING_LIBRARY` builds `HuxerUI::testing`; production core targets never link it, and neither test runners nor assertion libraries ship as production dependencies.

- Desktop SDKs bind `HuxerUI::testing` to the requested shared/static core on first lookup and reject conflicting later requests; Windows applies the `_debug` archive naming policy.
- Android ships per-ABI `libhuxerui_testing.a` and `libhuxerui_static.a` built alongside core in one CMake tree per ABI (smoke tests disabled); the production AAR stays Java-only, and the independent `:ui_testing` Gradle module owns only the windowless test APK (excluded from SDK packaging).
- iOS ships `HuxerUITesting.xcframework` (device and simulator slices); Web ships `libhuxerui_testing.a` with matching Emscripten options and version. Installed package lookup never substitutes desktop archives for mobile or Web artifacts.

`HUXERUI_BUILD_TESTING_SMOKE_TESTS=ON` (requiring `HUXERUI_BUILD_TESTING_LIBRARY=ON`) builds the platform's thin carrier in `tests/platform/testing`, deploying one generated resource package and running a shared smoke body (app, raw resource and built-in check icon, live layer, button tap, state-driven text, and render capture).

| Platform | Carrier | Invocation and resource staging |
| --- | --- | --- |
| macOS, Windows, Linux | C++ executable | `huxerui_ui_testing_smoke [package-directory]` (default compiled-in path; Linux still links GTK/GIO so display-free runs must be verified on Linux) |
| Android | JNI library + `:ui_testing` module | `:ui_testing:connectedDebugAndroidTest` (source build by default, or `-PhuxeruiTestingSdk=<sdk>`); extracts test assets to private cache, runs on UI thread, cleans up afterward; independent of `:HuxerUI:connectedDebugAndroidTest` |
| iOS | XCTest bundle | Xcode XCTest or Simulator `xctest` via `simctl spawn`; package copied into bundle |
| Web | Emscripten module + HTML page | Serve build `bin/` over localhost HTTP and load `index.html` (package preloaded at `/package`; yields before running and reports `data-status`; external runner must bound stuck WASM) |

Smoke carriers validate the testing adapter only, not native AppKit, UIKit, Java event conversion, GTK/Pango, Win32, or browser rendering/text integration. External runners must enforce wall-clock timeouts, and compile, execution, fixture, and native integration results are separate validation claims.
