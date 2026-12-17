# CMake Build System Architecture

HuxerUI's CMake integration (`cmake/` and root `CMakeLists.txt`) implements the [Build System Integration contract](../../buildtools/specs/build-system-integration.md) across Windows, macOS, Linux, Android, iOS, and Web alongside [mcpp](mcpp-build-system.md). This document maps the module hierarchy, the five execution phases (`HUXERUI_LIBRARY_GRAPH_ONLY`, configure, `cmake_language(DEFER)`, `file(GENERATE)`, and build/install scripts), the intermediate files exchanged with the [CLI](sdk-cli.md), and the custom target and directory properties that connect them.

## Module layering and include graph

The 16 files under `cmake/` split into three roles: consumer modules shipped inside every installed SDK (`lib/cmake/HuxerUI/`), standalone `cmake -P` worker scripts invoked at build/install/release time, and framework-only modules used when compiling HuxerUI from source.

```mermaid
flowchart TD
  Config["HuxerUIConfig.cmake.in (SDK entry)"] --> App["HuxerUIApp.cmake"]
  Config --> WinInst["HuxerUIWindowsInstaller.cmake"]
  Config -. "Linux static SDK" .-> LinuxDeps["HuxerUILinuxStaticDependencies.cmake.in"]
  Root["Root CMakeLists.txt (source checkout)"] --> Build["HuxerUIBuild.cmake"]
  Root --> App
  Root --> WinInst
  Root --> Testing["HuxerUITesting.cmake"]
  Examples["HuxerUIExamples.cmake"] --> App
  Build --> Libs["HuxerUILibraries.cmake"]
  Build --> Sdk["HuxerUISdk.cmake"]
  App --> Libs
  App --> RuntimeDeps["HuxerUIRuntimeDependencies.cmake"]
  Libs --> Res["HuxerUIResources.cmake"]
  Libs --> Opt["HuxerUIOptimization.cmake"]
  Res --> Codegen["HuxerUICodegen.cmake"]
  Res -. "build-time cmake -P" .-> ResBuild["HuxerUIResourceBuild.cmake"]
  RuntimeDeps -. "install-time cmake -P" .-> RuntimeDeps
  WinInst -. "package-time cmake -P" .-> WixPayloads["HuxerUIGenerateWixPayloads.cmake"]
```

| File | Layer | Public / primary entry points | Responsibility |
|---|---|---|---|
| `HuxerUIConfig.cmake.in` | Consumer SDK | `find_package(HuxerUI CONFIG)` | Imports `HuxerUI::huxerui`, `HuxerUI::huxerui_static`, and optional `HuxerUI::testing` for desktop, Android ABI archives, iOS XCFramework slices, or Emscripten archives. |
| `HuxerUIApp.cmake` | Consumer SDK | `huxerui_add_app()` | Creates the platform application target (`EXECUTABLE` on desktop/Web, `SHARED` on Android, `STATIC` + `libtool` archive + `link.rsp` on iOS), wires built-in resources, stages local Windows runtime DLLs, exports `libraries.json` in graph-only mode, and emits `app.json`. |
| `HuxerUILibraries.cmake` | Consumer SDK | `huxerui_add_library()`, `huxerui_configure_library()`, `huxerui_use_library()` | Acquires local `PATH` or remote `FetchContent` `URL` libraries with origin verification, walks transitive `HUXERUI_LIBRARY` graphs, and emits per-configuration `library.txt` metadata for closed-source library packaging. |
| `HuxerUIResources.cmake` | Consumer SDK | `huxerui_add_resources()` | Records source `ROOT` + `NAMESPACE` pairs and precompiled `PACKAGE` directories; defers per-library `hrc` compilation or application `POST_ORDER` `hrc merge` and platform staging (`.resources`, macOS bundle `Resources/HuxerUI`, Web `--preload-file`). |
| `HuxerUICodegen.cmake` | Consumer SDK | `huxerui_enable_codegen()`, `huxerui_resolve_host_tool()` | Locates host `hcg`/`hrc` binaries under `tools/prebuilt` or the installed SDK, pre-filters C++ sources for `[[huxerui::composable]]` or `Use*`, and rewrites matching sources to `hcg`-generated custom-command outputs. |
| `HuxerUIOptimization.cmake` | Consumer SDK | `_huxerui_configure_optimization()` | Applies `HUXERUI_OPTIMIZATION` (`default`, `size`, `minsize`) and `HUXERUI_ENABLE_LTO` across MSVC, Clang/AppleClang, GCC, Android NDK (`-flto=thin`), and Emscripten. |
| `HuxerUIRuntimeDependencies.cmake` | Consumer SDK & `cmake -P` | `huxerui_add_runtime_dependencies()`, `_huxerui_install_runtime_dependencies()` | Collects transitive `SHARED`/`MODULE` search paths during configure and runs `_huxerui_deploy_runtime()` during `cmake --install` to inspect PE/Mach-O/ELF headers, copy non-system libraries and MSVC release CRTs, rewrite `RPATH`/`install_name`, sign macOS bundles, and verify ABI closure. |
| `HuxerUIResourceBuild.cmake` | `cmake -P` worker | Invoked by `HuxerUIResources.cmake` | Compiles each source resource root into a scratch directory with `hrc` and executes one flat `hrc merge` over all ordered packages and roots. |
| `HuxerUIWindowsInstaller.cmake` | Consumer SDK | `huxerui_add_windows_installer()` | Restores SHA-256-verified WiX 5 NuGet packages, builds the HuxerUI Burn bootstrapper executable (`wWinMainCRTStartup` + `mbanative.dll`), and emits `installer.json`. |
| `HuxerUIGenerateWixPayloads.cmake` | `cmake -P` worker | Invoked by CLI `WindowsDriver` | Scans staged bootstrapper files and writes `installer-payloads.wxs` (`<PayloadGroup>`) for WiX Burn. |
| `HuxerUILinuxStaticDependencies.cmake.in` | Consumer SDK | Included by `HuxerUIConfig.cmake` on Linux | Resolves `PkgConfig::HUXERUI_*` targets (`gtk4`, `epoxy`, `gio-2.0`, `pangoft2`, `fontconfig`, `libsoup-3.0`) before importing `HuxerUI::huxerui_static`. |
| `HuxerUIBuild.cmake` | Framework source | `huxerui_configure_targets()`, `huxerui_install_libraries()` | Loads `cmake/platform/<OS>.cmake`, compiles built-in framework resources, and defines `huxerui_core_objects`, `HuxerUI::huxerui`, and `HuxerUI::huxerui_static`. |
| `HuxerUISdk.cmake` | Framework source | Included by `HuxerUIBuild.cmake` | Defines `cmake --install` rules, generates `HuxerUIConfig.cmake`, embeds cross-platform Android/iOS/Web artifacts, and configures CPack SDK archives. |
| `HuxerUIExamples.cmake` | Framework source | `huxerui_add_example()` | Wraps `huxerui_add_app()` for repository `examples/*` targets (shared desktop `examples/main.cpp` and Web `example.html.in`). |
| `HuxerUITesting.cmake` | Framework source | Included by root `CMakeLists.txt` | Defines `huxerui_testing` (`HuxerUI::testing`) for windowless `UiTestSession` tests. |
| `ValidateSdkRelease.cmake` | `cmake -P` release | Invoked by `sdk-release.yml` | Verifies release tag `v<major>.<minor>.<patch>` against root `project(VERSION)` and checks expected SDK archives, installers, and `.sha256` files. |

## The five execution phases

In user `CMakeLists.txt` files, target creation (`huxerui_add_app` or `huxerui_add_library`) comes **before** subsequent mutations (`huxerui_use_library`, `huxerui_add_resources`, `target_sources`, `target_link_libraries`, `target_compile_definitions`). Because CMake evaluates commands top-to-bottom, HuxerUI cannot finalize codegen, resource merging, or transitive link metadata inside `huxerui_add_app()` itself. Instead, configuration and builds progress through five ordered phases:

```mermaid
flowchart LR
  P0["1. Graph Pass (-DHUXERUI_LIBRARY_GRAPH_ONLY=ON)"] --> P1["2. Immediate Configure (record properties)"]
  P1 --> P2["3. Directory-End DEFER (resolve graphs & custom commands)"]
  P2 --> P3["4. Generate Pass (file(GENERATE) $<TARGET_FILE:...>)"]
  P3 --> P4["5. Build & Install (hcg, hrc merge, libtool, deploy_runtime)"]
```

### Phase 1: Graph discovery pass (`HUXERUI_LIBRARY_GRAPH_ONLY=ON`)

Before invoking Gradle on Android or `xcodebuild` on iOS, the CLI needs to know every direct and transitive HuxerUI library's `sourceRoot` so Gradle `settings.gradle` can attach `:huxeruiLibrary<N>` / local Maven repositories and iOS can generate `.huxerui/generated/ios/libraries/Package.swift` — **without** invoking a C++ compiler.

- Generated projects declare `project(<name> LANGUAGES NONE)` and skip `enable_language(CXX)` when `HUXERUI_LIBRARY_GRAPH_ONLY` is `ON`.
- `huxerui_add_app()` and `huxerui_add_library()` create lightweight `INTERFACE` targets marked `HUXERUI_LIBRARY_GRAPH_ONLY=TRUE`.
- `huxerui_use_library()` still acquires local `PATH` subdirectories and remote `FetchContent` `URL` repositories and records `HUXERUI_LIBRARIES` edges, while skipping `target_link_libraries()` and resource compilation.
- At directory end, `_huxerui_write_scheduled_library_graphs` walks `HUXERUI_LIBRARIES` depth-first (`PRE_ORDER`) and writes `.huxerui/generated/libraries.json` (rewriting only when content changes to preserve build timestamps).
- A companion fast-exit variable, `HUXERUI_PROJECT_PLAN_OUTPUT` + `HUXERUI_PROJECT_PLAN_ONLY=ON` in `HuxerUIProject.cmake`, writes static project identity metadata (`kind`, `name`, `id`, `target`, `namespace`, `publicTarget`) and returns immediately before loading the SDK.

### Phase 2: Immediate configure pass

During a normal configure (`HUXERUI_LIBRARY_GRAPH_ONLY` unset/`OFF`):

- `huxerui_add_app()` creates the platform target (`add_executable` on desktop/Web, `add_library(... SHARED)` on Android, `add_library(... STATIC)` on iOS), links `HuxerUI::huxerui_static`, registers the framework's built-in resource package, and schedules deferred callbacks.
- `huxerui_add_library()` / `huxerui_configure_library()` marks the target `HUXERUI_LIBRARY=TRUE`, records `HUXERUI_LIBRARY_SOURCE_ROOT`, configures C++20 and codegen (or `INTERFACE` link requirements for `STATIC IMPORTED GLOBAL` prebuilt libraries), and schedules `library.txt` export for compiled targets.
- `huxerui_use_library()` validates origin consistency (`HUXERUI_LIBRARY_ORIGIN`), links the library (`PUBLIC`/`PRIVATE` on compiled consumers, or `INTERFACE` / `INTERFACE "$<LINK_ONLY:...>"` on `IMPORTED` prebuilt library consumers), and records edges on `HUXERUI_LIBRARIES`.
- `huxerui_add_resources()` validates non-overlapping `ROOT` directories or precompiled `PACKAGE` directories and appends them to target properties.

### Phase 3: Directory-end `cmake_language(DEFER)` settlement

Once the target's defining `CMakeLists.txt` finishes executing, CMake runs the directory's deferred callbacks in registration order. Every deferred subsystem uses a directory guard property (`*_SCHEDULED`) plus a target list property so each target is processed once even if multiple `huxerui_add_resources()` or `huxerui_use_library()` calls occur:

| Deferred callback | Owning file | Triggered by | What it settles at directory end |
|---|---|---|---|
| `_huxerui_write_scheduled_library_graphs` | `HuxerUIApp.cmake` | `huxerui_add_app()` (`GRAPH_ONLY`) | Walks `PRE_ORDER` `HUXERUI_LIBRARY` dependencies and writes `HUXERUI_LIBRARY_GRAPH_OUTPUT` (`libraries.json`). |
| `_huxerui_apply_scheduled_codegen` | `HuxerUICodegen.cmake` | `huxerui_enable_codegen()` | Reads final `SOURCES`, scans `.cpp`/`.cc`/`.cxx` files for `[[huxerui::composable]]` or `Use*`, replaces matching sources with `hcg` custom commands, and suppresses unknown-attribute warnings. |
| `_huxerui_apply_scheduled_resources` | `HuxerUIResources.cmake` | `huxerui_add_resources()`, `huxerui_add_app()`, `huxerui_use_library()` | For libraries: compiles own roots into `<binary_dir>/huxerui-resources/<target>/package`. For apps: collects transitive `HUXERUI_LIBRARY` packages/roots in `POST_ORDER`, wires `HuxerUIResourceBuild.cmake` (`hrc merge`), and attaches desktop `.resources` copy, macOS bundle staging, or Web `--preload-file`. |
| `_huxerui_write_scheduled_library_integration_plans` | `HuxerUILibraries.cmake` | `huxerui_configure_library()` | Inspects direct `HUXERUI_LIBRARY` dependencies (`PUBLIC` vs `PRIVATE`) and walks non-HuxerUI link dependencies (`FULL` across static/interface edges, downgrading to `SHARED_ONLY` across private `SHARED_LIBRARY` boundaries) to schedule `library.txt` generation. |
| `_huxerui_configure_scheduled_ios_app_cores` | `HuxerUIApp.cmake` | `huxerui_add_app()` (`IOS`) | Collects all transitive `HUXERUI_LIBRARY` and companion `STATIC_LIBRARY` archives into one `libtool -static` custom command (`lib<target>_huxerui.a`) and writes raw clang linker flags (`-force_load`, `-framework ...`, `-l...`) to `link.rsp`. |
| `_huxerui_configure_scheduled_windows_app_runtime_dlls` | `HuxerUIApp.cmake` | `huxerui_add_app()` (`WIN32 AND NOT HUXERUI_PACKAGE`) | Walks `_huxerui_runtime_shared_targets()` and attaches `POST_BUILD copy_if_different` rules so local `huxerui build`/`run` places transitive `.dll`s beside `<app>.exe`. |
| `_huxerui_generate_runtime_installs` & `_huxerui_install_runtime_scripts` | `HuxerUIRuntimeDependencies.cmake` | `_huxerui_install_runtime_dependencies()` (`HUXERUI_PACKAGE=ON` desktop) | Collects `$<TARGET_FILE_DIR:...>` search directories from all transitive `SHARED`/`MODULE` dependencies, emits `install.cmake`, and registers `install(SCRIPT ...)` at `CMAKE_SOURCE_DIR` end. |

### Phase 4: Generate pass (`file(GENERATE)`)

Generator expressions such as `$<CONFIG>`, `$<TARGET_FILE:...>`, `$<TARGET_BUNDLE_DIR:...>`, `$<TARGET_LINKER_FILE:...>`, and `$<TARGET_SONAME_FILE_NAME:...>` cannot be evaluated during configure or `DEFER` (especially on multi-config generators like `Ninja Multi-Config`, Visual Studio, and Xcode). `file(GENERATE)` evaluates them after build-system generation to materialize `app.json`, `library.txt`, `dependencies-<N>.cmake`, `install.cmake`, and Windows `package.json` / `installer.json`.

### Phase 5: Build and install workers

- **Build time**: `hcg` transforms composable translation units; `cmake -P HuxerUIResourceBuild.cmake` compiles source roots with `hrc` and merges binary packages with `hrc merge`; on iOS, `libtool -static` merges static archives into `lib<target>_huxerui.a` consumed by Xcode via `@link.rsp`.
- **Install / package time**: On desktop (`HUXERUI_PACKAGE=ON`), `cmake --install` runs the generated `huxerui-runtime/<target>/<config>/install.cmake`, which re-includes `HuxerUIRuntimeDependencies.cmake` in script mode and invokes `_huxerui_deploy_runtime()` to bundle and relocate runtime shared libraries.

## CLI and shell handshake files

CMake and the `huxerui` CLI (plus Gradle and Xcode shells) communicate strictly through versioned files on disk rather than parsing CMake stdout:

| Handshake file | Producer | Consumer | Contents and role |
|---|---|---|---|
| `<plan-output>.json` (`HUXERUI_PROJECT_PLAN_OUTPUT`) | `HuxerUIProject.cmake` (`HUXERUI_PROJECT_PLAN_ONLY=ON`) | CLI (`project.cpp`) | Schema v1 JSON with `kind` (`application` or `library`), `name`, `id`, `target`, and library `namespace` / `publicTarget`. |
| `.huxerui/generated/libraries.json` (`HUXERUI_LIBRARY_GRAPH_OUTPUT`) | `_huxerui_write_library_graph` (`HuxerUIApp.cmake`) | Android `settings.gradle`, CLI `UpdateIosLibraryIntegration` | Schema v1 JSON listing ordered `{target, sourceRoot}` entries for every transitive `HUXERUI_LIBRARY` dependency. |
| `<binary_dir>/huxerui-integration/<target>/<config>/app.json` (or `<ANDROID_ROOT>/<abi>/app.json`) | `huxerui_add_app()` (`HuxerUIApp.cmake`) | CLI desktop/Web `run` & `package`, Android `app/build.gradle` | Schema v1 JSON reporting `target`, `name`, `version`, built `artifact` path, Apple `bundle` directory, `bundleIdentifier`, and `installComponent`. |
| `<binary_dir>/huxerui-integration/<target>/<config>/library.txt` | `_huxerui_write_library_integration_plan` (`HuxerUILibraries.cmake`) | CLI `ReadBuiltLibraryMetadata` (`library_package.cpp`) | Line-oriented `key=value` record (`schema=1`, `target`, `artifact`, `resource_package`, `link_libraries`, `compile_definitions`, `link_options`, repeated `huxerui_library=PUBLIC\|PRIVATE\|<target>\|<origin>`, and repeated tab-separated `bundled_target=STATIC\|SHARED\|UNKNOWN...`). |
| `<binary_dir>/huxerui-ios/<target>/lib<target>_huxerui.a`, `link.rsp`, `resources/` | `_huxerui_configure_ios_app_core` (`HuxerUIApp.cmake`) & `HuxerUIResources.cmake` | Xcode shell (`Base.xcconfig`, `build_huxerui_core.sh`) | Combined static core archive, clang `@link.rsp` response file, and merged `huxerui/resources.bin` directory embedded into the iOS `.app`. |
| `<binary_dir>/huxerui-package/windows/<config>/package.json` & `installer.json` | `platform/windows/huxerui.cmake` & `HuxerUIWindowsInstaller.cmake` | CLI `WindowsDriver::PackageCommands` | Paths to rendered `Package.wxs`, `Bundle.wxs`, WiX CLI binary, and bootstrapper executable for MSI + Burn `.exe` creation. |

## Custom target and directory properties

### Target properties

| Property | Set in | Read in | Meaning |
|---|---|---|---|
| `HUXERUI_LIBRARY` | `HuxerUILibraries.cmake` (`huxerui_configure_library`) | `HuxerUILibraries.cmake`, `HuxerUIResources.cmake` | Marks a target (compiled or `IMPORTED`) as a HuxerUI library participating in graph discovery, resource propagation, and origin checks. |
| `HUXERUI_LIBRARY_SOURCE_ROOT` | `HuxerUILibraries.cmake` | `HuxerUILibraries.cmake` (`_huxerui_write_library_graph`) | `REAL_PATH` of the library's root directory, exported as `sourceRoot` in `libraries.json` so Android/iOS shells locate `platform/android` and `platform/ios`. |
| `HUXERUI_LIBRARY_ORIGIN` | `HuxerUILibraries.cmake` (`huxerui_use_library`) | `HuxerUILibraries.cmake` | Canonical acquisition key (`PATH:<real_path>`, `URL:<url>@TAG:<tag>`, or `URL:<url>@COMMIT:<sha>`); rejects conflicting diamond origins and drives `dist/<lib>/CMakeLists.txt` generation. |
| `HUXERUI_LIBRARIES` & `HUXERUI_REQUESTED_LIBRARY_TARGETS` | `HuxerUILibraries.cmake` (`huxerui_use_library`) | `HuxerUILibraries.cmake` (`_huxerui_collect_direct_link_targets`) | Parallel lists of resolved target names and caller-written alias spellings (`Namespace::Name`) attached via `huxerui_use_library()`. |
| `HUXERUI_LIBRARY_GRAPH_ONLY` | `HuxerUIApp.cmake`, `HuxerUILibraries.cmake` | `HuxerUILibraries.cmake`, `HuxerUIResources.cmake`, `HuxerUIRuntimeDependencies.cmake` | Flags stub `INTERFACE` targets created during the compiler-free `-DHUXERUI_LIBRARY_GRAPH_ONLY=ON` discovery pass. |
| `HUXERUI_LIBRARY_GRAPH_OUTPUT` | `HuxerUIApp.cmake` | `HuxerUILibraries.cmake` (`_huxerui_write_library_graph`) | Destination path for `.huxerui/generated/libraries.json`. |
| `HUXERUI_RESOURCE_ROOTS` & `HUXERUI_RESOURCE_NAMESPACES` | `HuxerUIResources.cmake` (`huxerui_add_resources`) | `HuxerUIResources.cmake` | Parallel lists of validated, non-overlapping source resource directories and C++ identifier namespaces declared on a target. |
| `HUXERUI_RESOURCE_PACKAGE_INPUTS` | `HuxerUIResources.cmake` (`_huxerui_append_resource_package_input`) | `HuxerUIResources.cmake` | Precompiled resource package directories (built-in framework `resources/` and prebuilt closed-source library `resources/`) queued for `hrc merge`. |
| `HUXERUI_RESOURCE_OUTPUT_DIRECTORY` | `HuxerUIApp.cmake` | `HuxerUIResources.cmake` (`_huxerui_get_resource_output`) | Overrides the default `<binary_dir>/huxerui-resources/<target>` output root (used by Android per-ABI Gradle directories and iOS `huxerui-ios/<target>/resources`). |
| `HUXERUI_RESOURCE_PACKAGE` | `HuxerUIBuild.cmake`, `HuxerUIConfig.cmake.in`, `HuxerUIResources.cmake` | `HuxerUIApp.cmake`, `HuxerUILibraries.cmake`, `HuxerUIResources.cmake`, shell `huxerui.cmake` | Directory containing the target's compiled or merged `huxerui/resources.bin`. |
| `HUXERUI_RESOURCE_TARGET` | `HuxerUIResources.cmake` | `HuxerUIResources.cmake` | Name of the `<target>_huxerui_resources` custom target driving `hrc`, allowing cross-directory consumers to depend on it safely under Unix Makefiles and Ninja alike. |
| `HUXERUI_CODEGEN_ENABLED` & `HUXERUI_CODEGEN_GENERATED_SOURCES` | `HuxerUICodegen.cmake` | `HuxerUICodegen.cmake`, tests | Records that deferred `hcg` rewriting ran on the target and lists generated `.cpp` paths. |
| `HUXERUI_APPLICATION_INSTALL_COMPONENT` | `HuxerUIApp.cmake` | `app.json`, platform `huxerui.cmake` | CMake install component name (`HuxerUIApplication`) staged during desktop packaging. |
| `HUXERUI_APP_FRAMEWORK_TARGET` | `HuxerUIApp.cmake` | `HuxerUIApp.cmake` (`_huxerui_configure_ios_app_core`) | Selected framework target (`HuxerUI::huxerui_static`) merged into the iOS application core archive. |
| `HUXERUI_RUNTIME_*` (`INPUT_SCRIPTS`, `INSTALL_COMPONENT`, `CONTENT_DIRECTORY`, `EXECUTABLE`, `INSTALL_SCRIPT`) | `HuxerUIRuntimeDependencies.cmake` | `HuxerUIRuntimeDependencies.cmake` | Per-executable configuration consumed by `_huxerui_generate_runtime_installs` to emit `install.cmake`. |

### Directory and global scheduling properties

Each deferred subsystem pairs one directory list property (`HUXERUI_CODEGEN_TARGETS`, `HUXERUI_RESOURCE_TARGETS`, `HUXERUI_LIBRARY_INTEGRATION_TARGETS`, `HUXERUI_LIBRARY_GRAPH_TARGETS`, `HUXERUI_IOS_APP_TARGETS`, `HUXERUI_WINDOWS_APP_DLL_TARGETS`, `HUXERUI_RUNTIME_INSTALL_TARGETS`) with a boolean guard (`*_SCHEDULED`) on the target's `SOURCE_DIR` so `cmake_language(DEFER DIRECTORY ...)` is registered at most once per directory.

## Quick lookup: where to look when changing or debugging a flow

| Task or symptom | Primary CMake location | Companion CLI / shell location |
|---|---|---|
| Composable `[[huxerui::composable]]` source not transformed or wrong `hcg` binary | `cmake/HuxerUICodegen.cmake` (`_huxerui_apply_codegen`, `huxerui_resolve_host_tool`) | `tools/codegen/` |
| Resource override order, duplicate root error, or missing `resources.bin` | `cmake/HuxerUIResources.cmake` (`_huxerui_apply_resources`) & `cmake/HuxerUIResourceBuild.cmake` | `tools/resource_compiler/` (`hrc merge`) |
| `huxerui_use_library` `PATH` / `URL` acquisition, diamond conflict, or `PRIVATE` header hiding | `cmake/HuxerUILibraries.cmake` (`huxerui_use_library`, `_huxerui_collect_library_dependencies`) | `docs/guide/getting-started.md` |
| Closed-source library packaging (`dist/<name>/CMakeLists.txt`, `target.cmake`, companion `.a`/`.so`/`.dylib`/`.dll`) | `cmake/HuxerUILibraries.cmake` (`_huxerui_write_library_integration_plan`) | `tools/huxerui_cli/library_package.cpp` (`StageLibrarySliceBinaries`, `RenderPrebuilt*`, `PublishPrebuiltLibraryPackage`) |
| Android Gradle library attachment, JNI `.so` packaging, or `BuildConfig.HUXERUI_APP_LIBRARY` | `cmake/HuxerUIApp.cmake` (`HUXERUI_ANDROID_*`) | `tools/huxerui_cli/templates/platform/android/app/settings.gradle` & `app/build.gradle` |
| iOS static archive merging (`lib<app>_huxerui.a`), `@link.rsp` frameworks/flags, or Swift packages | `cmake/HuxerUIApp.cmake` (`_huxerui_configure_ios_app_core`) | `tools/huxerui_cli/platform/ios.cpp` (`UpdateIosLibraryIntegration`) & `Scripts/build_huxerui_core.sh` |
| Windows local `build`/`run` missing `.dll` next to `.exe` | `cmake/HuxerUIApp.cmake` (`_huxerui_configure_windows_app_runtime_dlls`) | `tools/huxerui_cli/platform/windows.cpp` |
| Packaged desktop `.dmg` / `.msi` / `Setup.exe` / `.AppImage` / `.deb` / `.rpm` missing or rejecting a shared library | `cmake/HuxerUIRuntimeDependencies.cmake` (`_huxerui_deploy_runtime`) | `tools/huxerui_cli/platform/{windows,macos,linux}.cpp` |
| Installed SDK `find_package(HuxerUI)` or release archive layout | `cmake/HuxerUIConfig.cmake.in` & `cmake/HuxerUISdk.cmake` | `cmake/ValidateSdkRelease.cmake` |
