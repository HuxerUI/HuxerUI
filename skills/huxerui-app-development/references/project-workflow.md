# Project Workflow

Covers headers projects and the CMake/SDK workflow; for C++ modules projects see [cpp-modules-and-mcpp.md](cpp-modules-and-mcpp.md). Verify exact CLI flags with `huxerui --version`, `huxerui --help`, and subcommand help.

## Locate the tools and SDK

1. Configured project: read `HuxerUI_DIR` in `CMakeCache.txt` and use its `HuxerUIConfig.cmake` (under `lib`, `lib64`, `share`, or an arch subdirectory of `lib`). Use exported targets for headers and libraries.
2. Unconfigured project: check `HUXERUI_HOME`, then `huxerui doctor`. If still unknown and exact SDK behavior matters, ask for the path.

Build-system defaults: apps default to headers + CMake; libraries default to `--build-system cmake,mcpp` (maintain headers, mcpp generates the module interface; see [cpp-modules-and-mcpp.md](cpp-modules-and-mcpp.md#add-c-modules-to-an-existing-headers-library)); `--build-system mcpp` creates a C++ modules project.

## Scaffold apps and libraries

Pass only user-requested platforms:

```bash
huxerui doctor windows
huxerui create app SampleApp --id org.example.sampleapp --platform windows
cd SampleApp
huxerui build windows --config debug
huxerui run windows --config debug
```

- `--sdk <path>` on `build`, `run`, `package`, or `open ios` selects a specific SDK or source checkout for one invocation without changing `HUXERUI_HOME`.
- `--java-home <path>` selects a JDK for Android without modifying `JAVA_HOME` or Gradle files.
- `--agent` selects the Skill root copied into the project (`.agents/skills` default; also `.claude/skills`, `.zcode/skills`).

Generated app layout: `CMakeLists.txt`, `src/app.cpp`, `resources/{images,raw,strings/common.properties}`, `platform/<platform>/`, `<skill-root>/{huxerui-app-development,huxerui-rewrite}/`. Root CMake globs `src/` and `platform/<platform>/`, calls `huxerui_add_app`, registers `resources` with `huxerui_add_resources(... ROOT resources NAMESPACE app)`, and enables composable codegen.

Generated library layout adds `include/<pkg>/<prod>.h`, `src/<id>.cpp`, and `examples/preview/` (a consumer app linking via `huxerui_use_library`; libraries may contain zero, one, or multiple apps under `examples/*`). From a library root, `huxerui build [platform-list]` compiles the library itself and `huxerui package <platform-list>` publishes a closed-source prebuilt CMake package (`dist/<name>/` and `dist/<name>.zip`), while `-e|--example <name>` targets a specific example on `build`, `run`, `package`, `open ios`, `doctor`, `setup`, or `platform add` (`run` and `open ios` auto-select a sole example under `examples/*`). `--namespace` sets the C++ namespace; `--target` sets the public CMake target and projects header path, implementation target, and resource namespace (e.g., `--namespace acme::camera --target Acme::Camera` → `<acme/camera.h>`, target/resource namespace `acme_camera`, alias `Acme::Camera`; unqualified `camera` → `<camera/camera.h>` without alias). Root uses `huxerui_add_library` (with `PUBLIC_INCLUDES`) and `huxerui_add_resources`; existing `add_library()` targets (including `STATIC IMPORTED GLOBAL` prebuilt libraries) call `huxerui_configure_library(target)` directly (and `huxerui_add_resources(target PACKAGE <dir>)` for precompiled `resources.bin`).

Before editing an existing app, inspect root/nested `CMakeLists.txt`, `HuxerUI_DIR`/generator/compiler in the build dir, app root, theme boundary, state ownership, codegen sources, and resource namespaces. Preserve generated structure; do not re-scaffold for small edits.

## Public CMake contract

```cmake
find_package(HuxerUI CONFIG REQUIRED)
```

- Exported targets: `HuxerUI::huxerui` (shared) and `HuxerUI::huxerui_static` (static). Android, HarmonyOS, iOS, and Web use static; desktop may expose both. The Windows 7 compatibility SDK (`windows-win7-x86_64`, `install.ps1 -Win7`) ships static `/MT` libraries with bundled YY-Thunks, aliases `HuxerUI::huxerui` to `HuxerUI::huxerui_static`, and `huxerui_add_app`/`huxerui_add_library` configure `/MT` automatically unless overridden. Use `huxerui_add_app` for apps, `huxerui_add_library` or `add_library()` + `huxerui_configure_library` for libraries, and `huxerui_add_resources` for resource roots.
- macOS SDK ships iOS slices in `share/huxerui/platform/ios/HuxerUI.xcframework`; consume via the CMake target, never by linking the archive directly.
- Manual targets: call `huxerui_enable_codegen(target)` after adding all marked sources. Never include SDK-private paths or hand-link binaries.

Consume app-side libraries via `huxerui_use_library` (do not add separate `FetchContent` calls, and keep declarations active during `HUXERUI_LIBRARY_GRAPH_ONLY` so Android Gradle modules and iOS Swift packages are discovered):

```cmake
huxerui_use_library(my_app TARGET Charts::Charts URL "https://github.com/example/Charts.git" COMMIT "0123456789abcdef0123456789abcdef01234567")
huxerui_use_library(my_app TARGET Icons::Icons URL "https://github.com/example/Icons.git" TAG "v1.2.0")
huxerui_use_library(my_app TARGET CameraKit::CameraKit PATH "${CMAKE_CURRENT_SOURCE_DIR}/libraries/CameraKit")

# When a library (or subproject) depends on another HuxerUI library, reuse an already-declared target first
# to avoid duplicate acquisition or HUXERUI_LIBRARY_ORIGIN conflicts when an outer app overrides the revision/source:
if (TARGET HuxerUI::SQLite)
    huxerui_use_library(my_lib TARGET HuxerUI::SQLite)
else ()
    huxerui_use_library(my_lib TARGET HuxerUI::SQLite URL "https://github.com/HuxerUI/Lib-SQLite.git" TAG "v0.1.0")
endif ()
```

`PATH` and `URL` are mutually exclusive (`PUBLIC` propagates headers when exposed in your public headers; `PRIVATE` is the default). `URL` requires HTTPS and exactly one of `COMMIT` (full 40-hex SHA, preferred for reproducibility) or `TAG` (plain tag name, not a branch or `refs/tags/`). Reserve `PATH` strictly for in-repository subdirectories (such as `examples/preview` referencing `../..` or vendored `${CMAKE_CURRENT_SOURCE_DIR}/libraries/...`); never hardcode machine-local absolute paths or sibling checkouts (`../Lib-*`) unless the user explicitly asks for a temporary local override. Omit both `PATH` and `URL` (`huxerui_use_library(<consumer> TARGET <Target>)`) only when `<Target>` is already declared; use a single-branch `if (TARGET <Target>)` without `else ()` only for genuinely optional integrations or targets guaranteed by an enclosing workspace.

## Build, run, and ABIs

- Reuse the project's compatible build dir, generator, and toolchain (keep MSVC on Windows; preserve Android ABI/NDK/Gradle, iOS Xcode, and Emscripten settings).
- Build only the current host and affected platforms by default. Use `huxerui devices` for device selection.
- HarmonyOS 6.0.2+ (API 22) uses `--platform ohos --build-system cmake` with Hvigor. Run `huxerui setup ohos`, then `huxerui devices ohos`. Use `huxerui run ohos --device <id> --watch` to reinstall the HAP and restart the app after successful builds. In-memory state is lost on restart.
- For an installed Web SDK, use the Emscripten version that built its archive or a newer version. Check with `huxerui doctor web`.
- Termux: Android (`arm64-v8a` only) and Web target the current device directly—do not pass `--device` or add ADB; Android run opens the APK in the system installer, and Web uses the CLI's Python loopback server + `termux-open`.
- `--abi` on `build`, `run`, or `package` selects one or comma-separated ABIs (aliases: `arm64` → `arm64-v8a`, `x64` → `x86_64`), e.g. `huxerui build android --abi arm64-v8a,x86_64`.

## UI testing

For deterministic windowless tests of shared composition, input, layout, and render intent:

- With CMake, request `find_package(HuxerUI CONFIG REQUIRED COMPONENTS testing)`, link `HuxerUI::testing`, and include `<huxerui/testing/ui_test.h>`. Enable codegen if test sources define composables. For mcpp, see [UI tests](cpp-modules-and-mcpp.md#ui-tests).
- `huxerui::testing::UiTest` borrows an `Application` that must outlive it (for factory helpers returning `Application` by prvalue, keep the unannotated root thin so `hcg` validates cleanly; see [fundamentals.md](fundamentals.md#components-and-composition)). When testing controls that load built-in framework assets (`WindowTitleBar`, `Select`, `ProgressBar`), supply a `PlatformResources` provider via `UiTestOptions::resource_provider` backed by the built resource package. Query mounted nodes via `UiSelector` (`UiNodeQuery`: `Find`, `Exists`, `Count`, `One`, `All`, `Tap`, `ScrollBy`, `ScrollUntil`, `EnterText`, `ReplaceText`, `SetSelection`, `Submit`) or semantics via `UiSemanticSelector` (`UiSemanticQuery::PerformSemanticAction`). Advance with `Pump()`, `PumpAndSettle()`, bounded `PumpUntil()`, and virtual time (never sleep); inspect trees/layout with `CaptureSnapshot()` (`UiSnapshot::ToString()`, `Diff()`), simulate viewport/theme switches with `SetWindowMetrics()` / `UpdateResourceConfiguration()`, and inject synthetic input with `TapAt()`, `Drag()`, `PressKey()`, `SendPointer()`, `SendScroll()`, `SendTransform()`, `SendKey()`, and `SendTextInput()`.
- Initial state is `WindowLifecycleState::Background`. Call `ui.UpdateWindowLifecycleState(WindowLifecycleState::Active)` then `ui.Pump()` when activity matters. Does not test native rendering, shaping, IME, or OS background suspension.

## Packaging

Run `huxerui package <platform-list>` (Release default) and inspect `dist/<platform>` on success:

- `huxerui package windows` defaults to `setup` on x64 (WiX Burn, automatically restored, requires `Microsoft.NETCore.App` 6.0+). Use `-f zip` for a portable folder with private DLLs, plugins, or files opened by path.
- `huxerui package windows -f exe` embeds HuxerUI resources in a single Release executable. Use static HuxerUI and matching `/MT` libraries throughout. Sign the final EXE after packaging.
- `huxerui package ohos --abi arm64,x64` produces one dual-ABI HAP under `dist/ohos`. Physical devices require a matching signature. Configure signing in DevEco Studio or keep the named signing configuration in the untracked `platform/ohos/.huxerui/signing.json`.
- Other outputs include macOS `.dmg` (default, ad-hoc signed after relocation with generated Retina drag-to-install background and volume icon, overridable via `platform/macos/{dmg-background.*,VolumeIcon.icns}`; or `-f app` for standalone `dist/macos/<Bundle>.app` and `-f zip` for a `ditto` `.zip` archive), Linux `.AppImage` (needs `appimagetool`, `patchelf`, binutils on `PATH`), Android `.apk`, iOS signed physical-device `.ipa` (`-f development|ad-hoc|app-store|enterprise`, `-f xcarchive`, or `-f simulator` for unsigned Simulator `.app`; inspect signing via `huxerui signing ios [--json]` and pass `--team <id>`, `--sign-identity`, `--provisioning-profile`, `--export-options`, or `APP_STORE_CONNECT_API_KEY_*` env vars), Web deployment files. None of the desktop installer tools are needed for ordinary `build`/`run`.
- Replace native icons in place: `platform/windows/app.ico`, `platform/macos/AppIcon.icns`, `platform/linux/package/<target>.svg`, `platform/android/app/src/main/res`, iOS `AppIcon.appiconset`, `platform/web`.
- Library packaging: running `huxerui package <platform-list>` at a CMake library root incrementally merges prebuilt static archives (`Debug`+`Release` on Windows, `iphoneos`+`iphonesimulator` on iOS), `lib/<platform>/target.cmake` link metadata, transitive `huxerui_use_library()` declarations (`URL` reusing an already-declared target via `if (TARGET ...)` or auto-acquiring the recorded revision, local `PATH` checked as pre-declared; `PUBLIC`/`PRIVATE` header visibility and flat `POST_ORDER` resources preserved), project-owned bundled `STATIC`/`SHARED` companion binaries (rejecting external host library paths and dynamic libraries on `ios`/`web`), `include/`, precompiled `resources/`, Android local Maven publications, and non-empty iOS Swift `.xcframework` packages into `dist/<name>/` and `dist/<name>.zip`, consumable unchanged via `huxerui_use_library`.
- For CMake desktop packages, stage files with `install()` rules matching the target's `HUXERUI_APPLICATION_INSTALL_COMPONENT` property. Register runtime-loaded libraries with `huxerui_add_runtime_dependencies(app_target TARGETS ... FILES ... SEARCH_DIRECTORIES ...)`. Use platform-conditional `install()` for app data; never copy output dirs wholesale.
- Windows 10+ setup and ZIP builds normally use `/MD` and bundle the Release VC++ runtime DLLs. The Windows 7 compatibility SDK uses `/MT` and rejects dynamic VC++ or UCRT dependencies.
- Linux keeps system GTK and base runtimes external. macOS keeps Apple system libraries external.
- Windows custom installer (`platform/windows/package`): localize `package/resources/strings/common.properties` with sibling `strings-<tag>/` directories, use Windows-only `<huxerui/windows/installer.h>` (`UseInstaller()`, `InstallerHandle`, `InstallerStatus`, `ChooseDestinationAsync()` from `TaskScope`, `InstallerInstallOptions`, `InstallInstallerSession()`, `RunInstallerApplication()`; see [platform-interop.md](platform-interop.md#windows-custom-installer-ui-huxeruiwindowsinstallerh)). Keep Start menu in MSI, optional shortcuts as MSI Features, no taskbar pinning, and let Burn own elevation/apply/rollback/repair/uninstall. Do not use the installer API in the main app executable.

## Diagnose by phase

Classify failures before changing code and report the failing phase and command:
1. SDK discovery (`HUXERUI_HOME`, `HuxerUI_DIR`, version, arch)
2. CLI / host setup (`huxerui doctor`, platform tools)
3. Project planning / shell generation
4. CMake configure / target selection
5. Composable codegen
6. Resource compilation / staging
7. C++ compile
8. Link / runtime dependency deployment
9. Launch / device / browser / host integration
