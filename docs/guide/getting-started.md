# Getting Started

Start with an [installed HuxerUI SDK](installation.md) and review [Platform Support](platforms.md) for your target platforms. For framework development from source, see [Building HuxerUI](../development/building.md).

## Create a project

```bash
huxerui create app hello_huxer --id dev.example.hello --platform windows,macos,linux,web,android,ios,ohos
cd hello_huxer
```

This scaffolds `src/app.cpp`, resource directories, the selected shells under `platform/`, and an agent skill directory. CMake projects enable all platforms by default; pass `--platform` for a subset or add shells later with `huxerui platform add <platform-list>`. In an interactive terminal, `huxerui create` prompts for omitted options (kind, name, build system, template, platforms, and agent skills) and confirms before writing. Pass `--yes` (or run non-interactively) to accept defaults and print the reproducible command.

The `--build-system` flag controls both build files and source style:

| `--build-system` | Source style | Sources write |
| --- | --- | --- |
| `cmake` (app default) | Headers | `#include <huxerui/huxerui.h>` |
| `mcpp` | C++ modules | `import huxerui;` in module units |
| `cmake,mcpp` (app) | Headers with both declarations | `#include <huxerui/huxerui.h>` |
| `cmake,mcpp` (library default, recommended) | Headers + generated module interface | Headers; consumers `#include` or `import <module>;` |

```bash
huxerui create app hello_modules --build-system mcpp
huxerui create app hello_both --build-system cmake,mcpp
```

For C++ modules apps, `--template` selects `app` (default) or `navigation`. Dual-mode libraries let CMake and mcpp consumers share one codebase by generating `modules/<package>.cppm` from public headers (set `cpp_modules_gen = false` under `[package.metadata.huxerui]` to write it manually). See [C++ Modules and mcpp](cpp-modules.md) and [Add C++ modules to an existing headers library](cpp-modules.md#add-c-modules-to-an-existing-headers-library) for details.

Pass `--agent` to control where the SDK installs its agent skill: `codex` (default), `antigravity`, `opencode`, `command-code`, `omp`, and `dsh` share `.agents/skills`; `claude` uses `.claude/skills`; `zcode` uses `.zcode/skills`; `all` writes all three; `none` skips skill files.

## Diagnose the environment

```bash
huxerui doctor
huxerui doctor web,android
huxerui setup web,android
```

`huxerui doctor` checks SDK, project, and toolchain readiness without modifying the machine. Without arguments it checks the common environment and, inside a project, enabled host targets; inside a library it also reports whether consumers can `import` it as a C++ module. Use `--operation` (`build` by default, or `run`, `devices`, `package`), `--json` for a read-only installation plan, and selectors such as `--sdk <path>`, `--generator`, `--abi`, `--java-home`, `--device`, or `--format` (for example, `huxerui doctor linux --operation package --format deb`).

`huxerui setup` installs supported downloadable prerequisites, reuses compatible tools, and rechecks readiness afterward. `--yes` confirms the HuxerUI plan, while vendor installers still show their own license or privilege prompts. Exit codes: `0` ready, `1` incomplete check or error, `2` invalid arguments, `3` setup canceled, `4` restart required.

## Build and run

Target any platform supported by your host (for example, Windows native or Web on a Windows machine):

```bash
huxerui build windows
huxerui run windows
huxerui run web
```

Pass `--watch` to `huxerui run <platform>` to rebuild on edits and relaunch the app (or refresh the Web page); build failures keep the current instance running, and Ctrl+C stops watch mode. Builds default to `debug`; use `--config release` for release builds or [package the application](packaging.md) for distribution. Use `--generator <name>` to pick a CMake generator on macOS, Linux, or Web, and `CMAKE_BUILD_PARALLEL_LEVEL` to control desktop parallelism.

### Select the build system

`build`, `run`, and `package` automatically dispatch from `CMakeLists.txt` or `mcpp.toml`/`build.mcpp`. When both exist, CMake runs by default and `--build-system mcpp` switches a single invocation to mcpp. For mcpp projects, desktop and Web targets run through `mcpp build`/`run`/`pack`, while Android and iOS use the standard Gradle and Xcode shells unless `--no-shell` is passed for `mcpp pack`; all packages publish under `dist/<platform>`.

In mcpp projects, HuxerUI comes from `mcpp.toml`, so `--sdk` is an error and `--generator` emits a warning and is ignored. `--optimization` and `--lto` select release profiles, `--profile` enables framework profiling, and `--abi`, `--device`, and `--java-home` forward to mobile shells. Install mcpp with `xlings install mcpp -y` ([installation guide](https://github.com/mcpp-community/mcpp#install)); it provisions its own compilers and libraries.

### Select an SDK for one invocation

Pass `--sdk <path>` to target another installed SDK or a HuxerUI source checkout for one command (each framework location keeps a separate CMake cache):

```bash
huxerui run windows --sdk ../HuxerUI
```

Without `--sdk`, the CLI uses `HUXERUI_HOME` or the SDK containing the CLI binary. Direct CMake invocations accept `-DHUXERUI_HOME=<path>` (use a separate build directory per SDK). To collect [Runtime profiling](../development/building.md#runtime-profiling), pass `--profile` with a source checkout.

Run `huxerui setup ohos` to prepare the [HarmonyOS CMake and Hvigor toolchain](../../platform/ohos/README.md#requirements). The HarmonyOS driver does not support `--watch`.

### Select a mobile device

```bash
huxerui devices android
huxerui devices ios
huxerui devices ohos
huxerui signing ios
huxerui run android --device <id>
huxerui run ios --device <id> --team <team-id>
huxerui run ohos --device <id>
```

Supply `--device` when multiple Android devices or emulators are ready, and `--java-home <path>` to choose the JDK for Gradle. On Termux, `run android` opens the APK in the system installer. On macOS, `build ios` targets the generic Simulator while `run ios` targets a booted Simulator or paired device (use `huxerui signing ios` to list available 10-character Apple Developer Team IDs, certificates, and provisioning profiles, and pass `--team <team-id>` or configure `platform/ios/Config/Local.xcconfig` for physical devices).

HarmonyOS uses devices and emulators reported by `hdc`. Configure signing for a physical device in DevEco Studio. [HarmonyOS setup and signing](../../platform/ohos/README.md#using-an-installed-sdk)

### Open a platform project in an IDE

Open the generated iOS Xcode workspace with `huxerui open ios`. For direct IDE builds, set `HUXERUI_HOME` in Android Studio's environment or in Xcode's environment / `Config/Local.xcconfig`. After changing library dependencies, run `huxerui build android`, `huxerui build ios`, or `huxerui open ios` so generated platform integration stays current.

## Application source

The application root is an ordinary function returning `View` and already owns a composition scope. Mark reusable functions `[[huxerui::composable]]` when they directly call composition-bound `UseXxx()` hooks; generated CMake and mcpp projects both enable composable code generation automatically.

```cpp
#include <huxerui/huxerui.h>

using namespace huxerui;

[[huxerui::composable]]
View Counter() {
  auto count = UseState(0);

  return Column {
    Text::Format("Count: {}", count),
    Button("Increment").OnClick([count] {
      count += 1;
    }),
  }.With(
      Padding(24.0F),
      Spacing(12.0F)
  );
}

View App() {
  return MaterialTheme {
    Counter(),
  };
}

const Application application{
    App,
    {
        .window = {
            .title = "Counter",
            .initial_size = {480.0F, 320.0F},
            .minimum_size = Size{320.0F, 240.0F},
        },
    }
};
```

In a C++ modules project, the same application lives in `src/app.cppm` with `export module app;`, `import std;`, and `import huxerui;`, while each desktop shell's `main.cpp` provides the process entry point. See [C++ Modules and mcpp](cpp-modules.md).

## Resources

Generated projects load typed resource keys from `resources/`. See [Resources and Images](resources.md) for catalogs, localization, raw assets, and image editing.

## Libraries

Scaffold a reusable C++ library with `huxerui create library <name>`. From the library root, `huxerui build [platform-list]` compiles the library itself and `huxerui package <platform-list>` publishes a closed-source prebuilt CMake package to `dist/<name>/` and `dist/<name>.zip`, while `huxerui run <platform>` (and `-e|--example <name>` on `build`, `run`, `package`, `open ios`, `doctor`, `setup`, and `platform add`) targets an example app under `examples/`—auto-selecting a sole example (scaffolded at `examples/preview`, which enables all platforms unless `--platform` narrows it) or requiring `--example <name>` when multiple examples exist. Override derived names with `--namespace` and `--target`—for example, `--namespace scave::camera --target Scave::Camera` generates `<scave/camera.h>`, `scave::camera::Install`, and `Scave::Camera`.

Attach a library to an application or another library with `huxerui_use_library`:

```cmake
huxerui_use_library(my_app
        TARGET CameraKit::CameraKit
        PATH "${CMAKE_CURRENT_SOURCE_DIR}/libraries/CameraKit"
)
```

Use `URL` (HTTPS) with `COMMIT` (full SHA) or `TAG` for Git dependencies, or `TARGET` alone for an already declared target; both source libraries and prebuilt closed-source library packages generated by `huxerui package` use the exact same `huxerui_use_library` syntax. Linkage defaults to `PRIVATE`; pass `PUBLIC` if your public headers expose the dependency. Libraries declared with `huxerui_add_library` (using `PUBLIC_INCLUDES` for public header paths) or existing CMake libraries (including `STATIC IMPORTED GLOBAL` prebuilt libraries) configured with `huxerui_configure_library` propagate their resources (`ROOT ... NAMESPACE ...` or precompiled `PACKAGE ...`) automatically through both `huxerui_use_library` and standard `target_link_libraries`. Keep `huxerui_add_library()` / `huxerui_configure_library()`, aliases, and `huxerui_use_library()` active during `HUXERUI_LIBRARY_GRAPH_ONLY` so the CLI can wire Android modules and iOS Swift packages (`platform/ios/<Swift product>/`, such as `platform/ios/Camera/` for `HuxerUI::Camera`). See [Libraries and platform integration](../design/sdk-cli.md#libraries-and-platform-integration), [Packaging Applications](packaging.md#packaging-closed-source-libraries), and [Extending HuxerUI](extending.md).

## Project commands

Run `huxerui --help` (or `huxerui <command> --help` for `build`, `run`, `package`, and `open`) for all options. Shorthand aliases: `b` (`build`), `r` (`run`), `pkg` (`package`).

| Task | Command |
| --- | --- |
| Create a project or add shells | `huxerui create app <name>`, `huxerui create library <name>`, `huxerui platform add <platform-list> [-e|--example <name>]` |
| Check or install toolchains | `huxerui doctor [platform-list]`, `huxerui setup <platform-list>` |
| List mobile destinations or iOS signing | `huxerui devices [platform]`, `huxerui signing [ios] [--json]` |
| Build, run, or package | `huxerui build [platform-list] [-e|--example <name>]`, `huxerui run <platform> [-e|--example <name>]`, `huxerui package <platform-list> [-e|--example <name>]` |
| Open the iOS workspace | `huxerui open ios [-e|--example <name>]` |

Platform lists accept comma-separated names or `all` (for `build`, omitting the list builds the host platform if enabled). Build intermediates live under `.huxerui`. See [Packaging Applications](packaging.md) for ABIs, signing, and distributables, and continue with [Core Concepts](core-concepts.md) and [Components and Input](components.md).
