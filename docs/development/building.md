# Building HuxerUI

This guide covers building and testing HuxerUI from a source checkout. Application developers using a released SDK should follow [Getting Started](../guide/getting-started.md).

## Requirements

- CMake 3.20 or later and Ninja, Visual Studio, Xcode, or another supported host generator
- A C++20 compiler and target platform SDK
- **Apple**: Xcode 26 or later (for `std::stop_token`/`std::stop_source` without experimental flags; CI uses Xcode 26.2 via `DEVELOPER_DIR`). Deployment targets stay iOS 15.0 and macOS 12.0 (the root CMakeLists sets macOS 12.0 before `project()` unless overridden by `MACOSX_DEPLOYMENT_TARGET` or a toolchain file).
- **Web**: Emscripten 4.0.19 or later (`huxerui setup web` installs 6.0.13 when building from a source checkout).
- **Linux**: GCC 14 (`CC=gcc-14 CXX=g++-14`; GCC 13 hits an ICE in the coroutine local-notification example), plus GTK 4.14+, libepoxy, Pango (`pangoft2`), Fontconfig, Cairo, GIO, and libsoup 3 via `pkg-config`:

```bash
# Debian / Ubuntu
sudo apt update && sudo apt install build-essential cmake ninja-build pkg-config libgtk-4-dev libepoxy-dev libsoup-3.0-dev libpango1.0-dev libfontconfig1-dev

# Fedora
sudo dnf install gcc-c++ cmake ninja-build pkgconf-pkg-config gtk4-devel libepoxy-devel libsoup3-devel pango-devel fontconfig-devel
```

## Configure and build

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel
```

On Windows, use Visual Studio or an MSVC developer shell (MinGW is unsupported). `huxerui_add_app` enables MSVC `/utf-8`; manually created targets must enable UTF-8 themselves when passing non-ASCII string literals.

| Option | Desktop default | Purpose |
|---|---:|---|
| `HUXERUI_BUILD_SHARED` | `ON` | Build `HuxerUI::huxerui` |
| `HUXERUI_BUILD_STATIC` | `ON` | Build `HuxerUI::huxerui_static` |
| `HUXERUI_BUILD_TESTS` | `ON` | Build repository tests |
| `HUXERUI_BUILD_EXAMPLES` | `ON` | Build examples |
| `HUXERUI_BUILD_CLI` | `ON` | Build the `huxerui` CLI |
| `HUXERUI_ENABLE_PROFILING` | `OFF` | Compile private Runtime diagnostics (source builds only) |
| `HUXERUI_OPTIMIZATION` | `default` | Release optimization level: `default`, `size`, or `minsize` |
| `HUXERUI_ENABLE_LTO` | `OFF` | Enable LTO in release configurations |
| `HUXERUI_WINDOWS_7_COMPAT` | `OFF` | Build the Windows 7 SP1 compatibility variant |

Android, iOS, and Web default to static framework targets. See [Size optimization](../guide/packaging.md#size-optimization) for CLI and optimization details.

## Test

```bash
ctest --test-dir build --output-on-failure
ctest --test-dir build -LE platform --output-on-failure   # common contracts, tools, build integration
ctest --test-dir build -L portable --output-on-failure    # host-runnable platform/CLI/Node JS contracts
ctest --test-dir build -L native --output-on-failure      # configured platform services, renderer, filesystem
```

Test ownership mirrors production modules: `tests/unit` (portable values/algorithms), `tests/runtime` (shared composition/lifecycle), `tests/platform/<platform>` (backend logic/integration), and `tests/platform/common` (shared filesystem contracts). Platform names also work as CTest labels, and public header compile checks split into common and platform targets. Run focused test executables directly when iterating on a narrow subsystem.

- **Web**: Emscripten C++ suites compile as Asyncify-enabled Node.js `.cjs` runners (`--stack-size=4096`) via `CMAKE_CROSSCOMPILING_EMULATOR` without browser IDBFS (`HuxerUIWebTestFailureExitTests` guards nonzero failure exit status; multithreaded tests report Catch2 skip). When Chrome/Chromium is found (or set via `HUXERUI_WEB_TEST_BROWSER`), `HuxerUIWebFileStorageTests` exercises persistent storage, MEMFS random access, and reload persistence in a headless browser.
- **Packaging & tools**: Desktop deployment tests require `patchelf` 0.19.0+ and binutils on Linux, and Release VC++ redistributables on Windows. `HuxerUIInstalledConsumerTests` installs, relocates, and builds a CLI consumer (20-minute timeout; pass `ctest -V -R HuxerUIInstalledConsumerTests` and `CMAKE_BUILD_PARALLEL_LEVEL` to monitor and bound concurrency). Codegen changes require codegen tests and refreshed prebuilt tools ([Host-tool updates](sdk-packaging.md#host-tool-updates)); test the host-tool scripts with `python -B tests/scripts/host_tools_test.py` (Python 3.12+ and Git).
- **Android**: From `platform/android`, run `./gradlew :HuxerUI:connectedDebugAndroidTest -PhuxeruiBuildNative=true` (`gradlew.bat` on Windows) for Instrumentation tests (`tests/platform/android/instrumentation/HuxerUIRuntimeTest.java`), and `./gradlew :ui_testing:connectedDebugAndroidTest` (add `-PhuxeruiTestingSdk=/abs/path/to/sdk` to test an installed SDK) for the windowless UI smoke suite (see [Android execution](../guide/testing.md#android-execution)).
- **iOS**: Run the UIApplication-hosted smoke bundle on Simulator so UIKit presentation/dismissal transitions execute (standalone `xctest` cannot drive animations):

```bash
cmake -S . -B build/ios-testing -G Xcode \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphonesimulator \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 \
  -DHUXERUI_BUILD_SHARED=OFF -DHUXERUI_BUILD_STATIC=ON \
  -DHUXERUI_BUILD_TESTING_LIBRARY=ON -DHUXERUI_BUILD_TESTING_SMOKE_TESTS=ON \
  -DHUXERUI_BUILD_CLI=OFF -DHUXERUI_BUILD_EXAMPLES=OFF -DHUXERUI_BUILD_TESTS=OFF
xcodebuild -project build/ios-testing/huxerui.xcodeproj \
  -scheme huxerui_ui_testing_host -configuration Debug \
  -destination 'platform=iOS Simulator,id=<simulator-udid>' -parallel-testing-enabled NO test
```

## Debug layout guides

Open the `DEBUG` ribbon (enabled by default in Debug builds or via `AppOptions::show_debug_overlay`) and toggle **Layout guides** (per-window, stays visible when collapsed). Cyan marks node bounds, amber marks padding/content bounds, pink marks `Row`/`Column` spacing and `Spacer` extents, green marks alignment, blue marks scroll viewports, and red marks explicit clips (application content tree only; overlay layers are excluded).

## Runtime profiling

Pass `--sdk <checkout> --profile` to `huxerui build`, `run`, or `package` (Android forwards `huxeruiProfiling`; iOS forwards `HUXERUI_ENABLE_PROFILING`; matching `hcg` from [Host-tool updates](sdk-packaging.md#host-tool-updates) is required for source metadata):

```bash
huxerui run windows --config release --sdk ../HuxerUI --profile
```

In direct source builds, configure a separate optimized directory with `-DHUXERUI_ENABLE_PROFILING=ON` (existing caches retain their setting, and when `OFF` all profiling code and macros compile out; SDK installs and packaging reject profiling-enabled builds):

```bash
cmake -S . -B build/profile -G Ninja -DCMAKE_BUILD_TYPE=Release -DHUXERUI_ENABLE_PROFILING=ON
cmake --build build/profile --target example_ui_gallery huxerui_runtime_tests --parallel
ctest --test-dir build/profile -R HuxerUIProfilingBuildTests --output-on-failure
```

Profiling builds start idle: open the `DEBUG` panel (shown in Release UI Gallery; enable `AppOptions::show_debug_overlay = true` in other Release apps), click **Start recording**, **Stop recording**, and **Export trace** (if the 8 MiB per-capture buffer fills, click **Prepare trace**). For scripted startup-to-exit capture, set `HUXERUI_PROFILE=overview` or `detailed` (`off` disables recording; optional `HUXERUI_PROFILE_DIRECTORY` overrides default `traces/`):

```powershell
$env:HUXERUI_PROFILE = "detailed"
& ./build/profile/bin/example_ui_gallery.exe
```

Open exported JSON traces in [Perfetto](https://perfetto.dev/docs/getting-started/other-formats#chrome-json-format). **Runtime frame** measures `UiWindow::BuildFrame()`, detailed spans carry composable names, project-relative file/line info, recomposition reasons, and measurement cache hits, and the `huxerui` JSON object reports frame counters and truncation. Measure baseline timings in a non-profiling Release build.

## Cross-platform rendering benchmarks

Use this manual protocol to compare two revisions of the [rendering pipeline](../design/rendering.md) on the same device. Run the same workloads across platforms and compare each backend with its own baseline.

### Workloads

| Scenario | Repeatable action | What to check |
| --- | --- | --- |
| Scrolling | Scroll a fixed list of text and images in both directions, then release into a fling. | Input latency, frame pacing, blank or stale rows |
| Navigation | Push and pop the same two pages, then reverse a transition midway. | First visit versus repeat visits, fractional translation, flicker |
| Local updates | Animate one small element while increasing the number of unchanged visible siblings. Stop the animation and leave the window idle. | Scene traversal, damage and replay costs, unnecessary idle frames |
| Text | Scroll mixed scripts, rich text and emoji, then edit a line that wraps. | First layout and subsequent edits, glyph sharpness, line breaks and caret placement |
| Backdrop | Move content behind a translucent panel with blur off, on and nested. | Sampling and composition cost, clipping, stale pixels and extra frames of latency |

### Measurement and comparison

- Use a visible window and a Release build with profiling disabled. Record both commits, build options, device, OS, graphics backend, driver, logical viewport, display scale and refresh rate. Identify emulators and virtual displays separately.
- Fix the data, assets, fonts, theme, input path and gesture timing. Keep power and thermal conditions comparable. Alternate baseline and candidate runs for at least three pairs. Separate the first interaction in a fresh process from repeated interactions after warm-up.
- Measure the intervals between distinct presented frames during continuous motion. Report median and p95 in milliseconds, the worst interval and missed presentation deadlines where available. Use the actual refresh cadence. For idle periods count unexpected frame submissions separately.
- Measure latency from the input event to presentation of the first frame reflecting it. Use timestamps on a common clock. If only submission time is available, label it as such and leave presentation latency unreported.
- Record process and graphics memory before the interaction, at peak and after repeated cycles with a fixed idle interval. Check whether retained memory stabilizes. Keep shared allocations separate to avoid double counting.
- Check matched frames in a separate capture run, including high DPI and fractional movement. Reject visual regressions even when timings improve.

Report the sample count, per-run results and paired differences. Investigate changes that repeat beyond normal run-to-run variation. Use a separate [Runtime profiling](#runtime-profiling) run and platform traces to distinguish frame construction, renderer replay, GPU work and presentation waits. A faster `UiWindow::BuildFrame()` alone cannot establish lower display latency.

## Examples

Examples live in `examples/<name>` as `example_<name>` targets (`cmake --build build --target example_ui_gallery`). On Android, `platform/android/example_runner` selects `-PhuxeruiExample=<name>`, loads example-specific Java/resources/manifests from `examples/<name>/android/src/main/`, and resolves `BuildConfig.HUXERUI_APP_LIBRARY`; on iOS, select `HUXERUI_APP_TARGET=example_<name>`.

Start with [Counter](../../examples/counter/main.cpp) for a minimal application or [UI Gallery](../../examples/ui_gallery/) for the component showcase. Use **Inspect** in the Gallery to find a control in context and see its declaration.

| Topic | Examples |
| --- | --- |
| Layout | [Docking workspace](../../examples/dock_layout/main.cpp), [two-axis virtual table](../../examples/virtual_table/main.cpp) |
| Navigation and animation | [Reading Room](../../examples/navigation/main.cpp) with typed routes, nested notes, shared visuals and browser history, [Motion studio](../../examples/ui_gallery/motion.cpp) with [ten transition effects](../../examples/ui_gallery/effects.cpp) |
| Interaction and appearance | [Poster gestures and drag-and-drop](../../examples/gestures/main.cpp), [theme comparison](../../examples/theme/main.cpp), [canvas and retained effects](../../examples/visual_effects/) |
| Text | [Custom editor](../../examples/custom_editor/main.cpp), [streaming transcript](../../examples/streaming_text/main.cpp), [localization and text direction](../../examples/i18n/main.cpp) |
| Tasks and I/O | [Component tasks and worker queues](../../examples/task/main.cpp), [HTTP requests and streaming transfers](../../examples/http/main.cpp), [file browser and directory copy](../../examples/files/main.cpp), [image resources and bitmap editing](../../examples/bitmap/main.cpp) |
| Windows and desktop integration | [Title bar, menus and tray](../../examples/window_chrome/main.cpp), [cross-window tab dragging](../../examples/multi_window/main.cpp), [floating lyrics](../../examples/desktop_lyrics/main.cpp) |
| Platform integration | [Platform modules](../../examples/platform_module/), [embedded platform views](../../examples/platform_view/), [external textures](../../examples/external_texture/) |

Some examples need platform configuration or specific host capabilities:

- [`example_system_tasks`](../../examples/system_tasks/main.cpp): `ContinuedTask` export, `BackgroundTask` verification, and `OngoingTask` streaming HTTP receive (uses Android foreground/job services and iOS `HUXERUI_APP_INFO_PLIST`).
- [`example_buffer_reference`](../../examples/buffer_reference/main.cpp): zero-copy row-strided frame analysis via `DirectByteBuffer` (Android), `NSMutableData` (Apple), and native C++ buffers (Windows/Linux; unsupported on Web).
- [`example_application`](../../examples/application/main.cpp): lifecycle, activation, activated files, and permissions; on Windows it registers `huxerui-example://` at launch—run `--unregister-url-scheme` before moving the binary ([Windows URL scheme registration](../guide/packaging.md#windows-url-scheme-registration)).
- [`example_local_notification`](../../examples/local_notification/main.cpp): notification authorization, templates, scheduling, and a real user-initiated download with rate-limited progress notifications. Build on Android with `./gradlew :example_runner:assembleDebug -PhuxeruiExample=local_notification`; on iOS select the dedicated `HuxerUINotifications` scheme (see [iOS runner instructions](../../platform/ios/example_runner/README.md#download-notification-example)); on Windows 10+ run the [development cleanup command](../guide/packaging.md#windows-notification-registration) before moving or deleting the binary.

## Source and installed consumption

See the [CMake SDK contract](../design/sdk-cli.md#sdk-discovery-distribution-and-cmake-sdk) for public targets and helpers shared by source checkouts and installed SDKs. On Windows, `huxerui_add_app` builds GUI-subsystem executables with no stdout/stderr console; use debugger output or application logging.
