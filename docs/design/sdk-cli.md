# SDK, CLI, Platform Shell, and Library Design

## Ownership

A project's build-system integration owns common C++ targets, dependency graphs, code generation, and resources across all enabled platforms. [CMake](cmake-architecture.md) and [mcpp](mcpp-build-system.md) both implement the [Build System Integration contract](../../buildtools/specs/build-system-integration.md) verified by the [conformance suite](../../buildtools/cts/README.md). Source-controlled platform shells own native lifecycle, configuration, signing, and distribution metadata for every integration.

The CLI creates projects and shells, resolves the SDK and host tools, and coordinates build, run, watch, and packaging commands, storing generated metadata and caches under `.huxerui`. An installed SDK bundles the CLI, host tools, CMake helpers, framework artifacts, and built-in resources under one release version, separate from external toolchains. For usage, see [Getting Started](../guide/getting-started.md), [Installation](../guide/installation.md), and [Packaging Applications](../guide/packaging.md).

## Project layout and creation

CMake roots separate `CMakeLists.txt` (targets, libraries, resources) from `HuxerUIProject.cmake` (SDK discovery, shell settings, CLI plan). mcpp roots pair `mcpp.toml` and `build.mcpp`, declaring desktop and Apple shell `main.cpp` entries under `cfg` sections up front so `platform add` never edits the manifest, and setting `main = false` on Web and Android where the platform layer starts the application.

`create` composes one source set (`headers` using `<huxerui/huxerui.h>`, or C++ modules rendered from root `templates/`) and one native declaration per selected build system. Any selection naming CMake uses headers; mcpp-only selects C++ modules (`--template app|navigation|library` applies only to mcpp-only):

| Selection | Result |
|---|---|
| Default application | Headers, CMake |
| Default library | Headers + module interface, CMake and mcpp |
| `--build-system mcpp` | C++ modules, mcpp |
| `--build-system cmake` | Headers, CMake |
| `--build-system cmake,mcpp` (app) | Headers, both declarations |
| `--build-system cmake,mcpp` (lib) | Headers + module interface, both declarations |

A dual-build-system library keeps headers for CMake and sets `[lib]` to `modules/<package name>.cppm` (generated from public headers by mcpp; see [mcpp Build System](mcpp-build-system.md)). A modules-only library places its module in `src/<package name>.cppm`, records `library`, `name`, `id`, and `namespace` in `[package.metadata.huxerui]`, and pairs with a module-importing `examples/preview`. Creation publishes atomically after all files succeed; `platform add` adds missing shells or library packages and rolls back newly created directories on failure. Templates live in `tools/huxerui_cli/templates` (CMakeRC-embedded), and `share/huxerui/skills` is copied into selected agent directories.

Interactive prompts run only when stdin and stdout are terminals (`--yes` skips prompts), using a width-clamped state machine with truecolor/256/16/`NO_COLOR` and UTF-8/ASCII rendering, termios or Windows VT raw input (line-numbered fallback when raw mode is unavailable), Escape cancellation, and explicit confirmation before writing files.

A static `Application` declaration registers the root and options; platform shells invoke `RunApplication()` or attach a host ([Architecture](architecture.md)).

## SDK discovery, distribution, and CMake SDK

`HUXERUI_HOME` points to an installed SDK prefix or source checkout:

```text
HUXERUI_HOME/
  bin/               huxerui[.exe], Windows runtime DLLs
  include/           public headers
  lib/               desktop static/import libs, cmake/HuxerUI/
  share/huxerui/
    skills/            huxerui-app-development/, huxerui-rewrite/
    platform/        android/ (AAR, ABI static libs), ios/HuxerUI.xcframework (macOS SDK), web/emscripten-<ver>/libhuxerui.a
    resources/       built-in framework resource package
    tools/<host>/<architecture>/
```

Discovery checks `--sdk <path>` (build, run, package, open, doctor, setup; permits a source checkout), then `HUXERUI_HOME`, then the prefix relative to the CLI executable. CLI caches live under `.huxerui/build/<home-key>` with graph discovery in `library-graph` and separate Simulator/device DerivedData on iOS. Generated CMake projects select `add_subdirectory` for source checkouts and `find_package(HuxerUI CONFIG REQUIRED)` for installed SDKs.

Desktop SDKs include the HarmonyOS HAR and static libraries for `arm64-v8a` and `x86_64` under `share/huxerui/platform/ohos`.

Platform release artifacts match native toolchains: Android ships a Java-only AAR plus ABI static libraries (and an arm64-v8a Termux host SDK); macOS ships host libraries, the `HuxerUIPlatform` Clang module, and a static iOS XCFramework; Windows and Linux ship CMake SDK archives; Web ships Emscripten-versioned static archives configured via `emcmake`. Embedded installers resolve release endpoints from `--mirror <url|default>` / `-Mirror <url|default>`, `HUXERUI_MIRROR`, or optional persisted `share/huxerui/sdk-mirror.txt` metadata before falling back to GitHub Releases (`<mirror>/latest` and `<mirror>/download/v<version>/<archive>[.sha256]` over HTTPS), preserve Windows variant metadata (`share/huxerui/sdk-variant.txt`), verify checksums, stage to a sibling directory under prefix lock, check the candidate CLI version before publishing, and preserve the previous installation on failure; `sdk` management commands require running from the selected installation.

`HuxerUIConfig.cmake` exports `HuxerUI::huxerui` and `HuxerUI::huxerui_static` (desktop supports `COMPONENTS shared` and `COMPONENTS static`; Linux static resolves GTK 4, libepoxy, GIO, libsoup 3, pangoft2, and Fontconfig via pkg-config). Source-tree `add_subdirectory` omits SDK install and CPack rules. `huxerui_add_app` creates the platform app target, links `HuxerUI::huxerui_static`, sets C++20 (`CXX_EXTENSIONS OFF`) and MSVC `/utf-8`, enables deferred codegen, attaches built-in resources (`RESOURCE_OUTPUT_DIRECTORY` or `HUXERUI_ANDROID_RESOURCE_OUTPUT_ROOT` when shell-owned), and emits artifact metadata. `huxerui_configure_library` configures any existing `add_library()` target as a HuxerUI library, and `huxerui_add_library` wraps it with `PUBLIC_INCLUDES` and `HUXERUI_LIBRARY_GRAPH_ONLY` handling. Apps, libraries, and custom targets register resource roots with `huxerui_add_resources`, and custom targets may call `huxerui_enable_codegen` directly.

## Library graph, dispatch, and doctor/setup

To discover platform library packages without compiling native targets, the CLI configures CMake with `HUXERUI_LIBRARY_GRAPH_ONLY=ON` in a separate build directory. CMake creates interface targets, walks direct `huxerui_use_library` edges depth-first once per resolved source-backed target, and writes `.huxerui/generated/libraries.json`. Android attaches those Gradle libraries during settings evaluation; iOS generates a local Swift package aggregator under `.huxerui/generated/ios/libraries` (refreshed on build and `open ios`); desktop and Web resolve platform library sources directly in CMake. Unchanged generated files keep their timestamps.

Project discovery walks upward to the nearest `CMakeLists.txt` (beside `platform/` or `include/`) or `mcpp.toml` (beside `build.mcpp`), so commands run inside `examples/<name>` target that example application directly while commands at a library root distinguish library builds and prebuilt library packaging (`huxerui build`, `huxerui package`) from example commands (`run`, `open ios`, or `-e|--example <name>` on `build`, `package`, `doctor`, `setup`, and `platform add`, auto-selecting a sole example under `examples/*` or requiring `--example <name>` when multiple exist). Dual roots default to CMake (printing a notice) with `--build-system mcpp` (or Gradle `-PhuxeruiBuildSystem` / Xcode `HUXERUI_BUILD_SYSTEM`). On terminals the CLI formats status lines with styled symbols (`◆`, `│`, `›`, `✔`), falling back to plain text (`> <command>`) in pipes and conformance runs while keeping identical text.

For mcpp projects on Android and iOS, the CLI runs `mcpp build` to emit the library graph and `.huxerui/generated/framework.json`, then invokes Gradle (`-PhuxeruiBuildSystem=mcpp`, where a variant task invokes `mcpp build` per ABI since AGP `externalNativeBuild` supports only CMake/ndk-build) or `xcodebuild` (`HUXERUI_BUILD_SYSTEM=mcpp`, writing `.huxerui/generated/ios/integration.xcconfig` included before `Config/Local.xcconfig`; the core archive links its own C++ runtime isolated behind `huxerui::RunApplication()`). `--no-shell` builds, runs (`adb-run`/`simctl-run`), and packages Android or iOS directly through mcpp without Gradle or Xcode (invalid for CMake or non-shell platforms). Release flags map to manifest `[profile]` entries (`release-size`, `release-minsize`, `-lto`), and `--profile` enables `huxerui/profiling`. `--sdk` is invalid for mcpp; `--java-home` applies only to Gradle; `--generator` applies only to CMake.

### Doctor and setup

`doctor` builds a read-only plan (JSON schema v1: `targets`, `checks`, `actions`, `projectErrors`, and `library.modules`) for the active build system. Build systems that provision their own toolchains (such as mcpp) omit host-toolchain checks they supply (reporting `[provided] by mcpp`) while keeping JDK, Android SDK, and Xcode checks for shells. For libraries, `doctor` inspects declarations to report `C++ modules: import <module>` and re-exports without building. `setup` executes automatic actions after confirmation and re-runs discovery to verify promised checks. Tool resolution is shared across `doctor`, `setup`, `devices`, and builds, caching managed CMake, JDK, and Emscripten installs in the host user data directory and respecting Android's explicit `cmake.dir`.

## Platform drivers and watch mode

The CLI delegates host checks, shell generation, build, launch, artifact discovery, and device listing to internal `PlatformDriver` implementations:

- **Windows**: Selects Visual Studio MSVC with Ninja (NMake fallback). `huxerui_add_app` sets GUI subsystem and `mainCRTStartup` (the installer UI uses `wWinMainCRTStartup`).
- **macOS**: Builds the bundle from `Info.plist` template and executable metadata; generated roots set the deployment default before `project()`.
- **Linux**: Launches the executable discovered from artifact metadata with its containing directory as working directory.
- **Web**: Synchronizes HTML/icons even when C++ is up to date; desktop serves via `emrun` (`explorer.exe` on Windows), Termux serves via Python's HTTP server and `termux-open`.
- **HarmonyOS**: Hvigor controls ABI selection, signing, and HAP assembly. The CLI stages the HAR from the SDK or the source build. CMake links the framework and Node-API registration into the application library and writes resources per ABI. HDC handles device discovery, installation, and launch. The driver requires CMake and does not support `--watch`.
- **Android**: Gradle owns namespace, SDK/NDK versions, ABI filters, manifest merging, signing, and APK output. Each ABI writes `app.json` validated against AGP `MERGED_NATIVE_LIBS` (app library name must differ from `huxerui`, published in `BuildConfig.HUXERUI_APP_LIBRARY` and loaded by `MainApplication`). Defaults to `c++_static` (`huxeruiStl` overrides); static framework exports JNI entry points; Termux builds locally for `arm64-v8a` with packaged `aapt2`.
- **iOS**: Xcode shell invokes CMake or mcpp for the core archive, linker response file, and merged resources in `huxerui-ios/<target>`. Device listing merges `devicectl` (physical) and `simctl` (simulator), preferring ready records. `huxerui signing [ios] [--json]` enumerates Apple Developer teams (`IDEProvisioningTeams` + X.509 `OU` attributes), Keychain code-signing certificates, and decoded provisioning profiles (`UserData` and `MobileDevice`). `build`, `run`, `package`, and `open ios` accept `--team`, `--sign-identity`, and `--provisioning-profile` (writing `.huxerui/generated/ios/integration.xcconfig` without modifying user-owned `Config/Local.xcconfig`, and forwarding `APP_STORE_CONNECT_API_KEY_*` credentials when present).

`run <platform> --watch` watches project and local library roots (ignoring generated output), coalesces edits, runs incremental builds, and keeps the running app alive on build failure. Desktop stages an independent copy before restarting and rolls back if launch fails; Web publishes versioned assets to the same loopback server and refreshes; Android Debug watch sessions fingerprint the APK outside the app library and resource package, pushing only the ABI library and resource package via `adb` + `run-as` on compatible devices (falling back to full install on shell changes and rolling back on load failure); iOS reinstalls and relaunches. Watching without shells (`--no-shell`) is unsupported.

## Packaging and Windows installer

`package` publishes artifacts under `dist/<platform>` atomically (preserving symlinks and Apple extended-attribute code signatures on directory bundles), preserving the prior artifact on failure. On macOS, `-f|--format` selects `dmg` (default, headlessly assembling an HFS+/UDZO image with `/Applications`, Retina HiDPI background artwork, `.VolumeIcon.icns`, and `.DS_Store` layout metadata, or optional `platform/macos/{dmg-background.*,VolumeIcon.icns}` overrides), `app` (`dist/macos/<Bundle>.app`), or `zip` (`ditto -c -k --sequesterRsrc --keepParent` archive of `<Bundle>.app`). On iOS, `package ios` targets `generic/platform=iOS`, archives an `.xcarchive`, generates `ExportOptions.plist` (or consumes `--export-options <plist>`), and runs `xcodebuild -exportArchive` to publish `dist/ios/<App>.ipa` (`-f development|ad-hoc|app-store|enterprise`, `-f xcarchive` for archive-only, or `-f simulator` for unsigned Simulator `.app` bundles). For CMake desktop targets, staging uses `HUXERUI_APPLICATION_INSTALL_COMPONENT` and `HuxerUIRuntimeDependencies.cmake`: dependencies are discovered from original binaries, copied and load-path rewritten in a fresh stage, deduplicated by hash, and validated against the system-library policy (rejecting external non-system paths). mcpp projects run `mcpp pack --pkg-format <format>` ([mcpp Packaging](mcpp-build-system.md#packaging)).

Linux CMake packaging checks that desktop libraries and their dependencies come from system directories. AppImage collection starts at the executable and registered runtime binaries and stops at system and desktop libraries. Staging verification applies the same boundary to every ELF binary in the AppDir, so a dependency shared with GTK must still resolve inside the package when a bundled library needs it. DEB and RPM install under `usr/lib/<project-id>` and leave the full desktop dependency tree to the distribution. RPM also filters private ELF capabilities from its exports.

The Windows shell template applies `HuxerTheme` at the installer root. Secondary actions override only the button surface so they inherit the theme's sizing, typography, and interaction feedback.

The Windows installer uses WiX Burn and MSI for installation transactions and restarts, paired with an out-of-process HuxerUI bootstrapper UI (`platform/windows/package`, linked to `HuxerUI::huxerui_static` and staged separately with `mbanative.dll`). One root-owned session backs `InstallerHandle`: detection compares `WixBundleVersion` (`NewerVersion` blocks downgrades even when absent), Burn supplies `InstallFolder` and `CreateDesktopShortcut` (modeled as a separate MSI Feature to persist across major upgrades), commands enter Burn on the UI thread while callbacks marshal through the Windows UI dispatcher (hidden top-level HWND for quiet/embedded runs), stale synchronous prompts are ignored, and closing during apply requests cancellation and lets rollback finish.

The MSI records `ARPINSTALLLOCATION` after directory resolution. The bootstrapper enumerates related products by MSI upgrade code and uses their registered installation directories to match full process image paths. If they identify a single directory, it becomes the default destination for both interactive and automatic runs. Choosing a new destination does not change the process search. Products without a registered directory are skipped.

The session checks `HuxerUIApplications` after planning and before Apply. It keeps process handles while waiting for consent, checks exit before acting and rescans for helpers started during shutdown. An embedded upgrade delegates the check to the parent. Interactive setup waits for user input or manual exit. It posts `WM_CLOSE` on confirmation and requires separate consent to force termination after five seconds. A blocked close request requires manual exit. Automatic runs follow `HuxerUIAppClosePolicy`.

Only the bundled MSI invocation disables Restart Manager. Windows Installer still checks for files in use by other processes. The five-minute prompt timeout applies only to files-in-use notifications during execution. Cancellation or closing the UI wakes any waiting callback.

## Libraries and platform integration

A library is a compile-time target that may bundle common resources and platform packages, scaffolded with an ordinary example app at `examples/preview` and supporting zero, one, or multiple example apps under `examples/*`.

Library scaffolding preserves the supplied name for directory and display use and derives a lowercase snake_case project-local ID (rejecting leading, trailing, or repeated separators). `--namespace` sets the exact C++ namespace (default: snake_case ID). `--target` sets the consumer CMake target (one alphanumeric segment or two `::`-separated segments; default capitalizes segments, e.g., `CameraKit::CameraKit`). Target names deterministically project build identities: an unqualified target (`CameraKit`) uses `camerakit` as implementation target and resource namespace with `<camerakit/camerakit.h>` and no alias; a qualified target (`Scave::Camera`) produces implementation/resource name `scave_camera`, `<scave/camera.h>`, and alias `Scave::Camera` (equal segments like `CameraKit::CameraKit` fold to `camerakit`). `--id` sets the complete reverse-domain identifier (default `com.example.<normalized>`) for Android library namespace and stable platform-package identity without inferring C++ namespaces, targets, or Maven coordinates.

Project kind determines platform artifact shape: Android libraries create an independent Gradle library under `platform/android`; iOS libraries create a Swift package under `platform/ios/<Swift product>/` (matching the qualified target suffix, plus optional C++/Objective-C++ in `platform/ios/src`); Windows, Linux, and macOS libraries create `platform/<platform>/src`; Web creates only example shells. `platform add` reads CMake planning metadata and fills missing library packages and example shells across `examples/*` (or a single example's shells when `-e|--example <name>` is given) without touching existing ones.

Remote library acquisition uses FetchContent's build-directory cache (`refs/tags/` for tags; conflicting origins fail configuration). Library targets compile only their own resource roots (without staging desktop `.resources` directories) or attach precompiled binary packages (`huxerui_add_resources(<target> PACKAGE ...)`); `huxerui_configure_library` supports both compiled source libraries (emitting per-configuration `library.txt` integration metadata) and `IMPORTED GLOBAL` prebuilt libraries. Consumer applications traverse transitive `HUXERUI_LIBRARY` dependencies across both `huxerui_use_library` and standard `target_link_libraries` in post-order to run one flat `hrc merge` (ordered roots and precompiled packages merged into one final binary index, with later entries overriding matching variants). Platform-package discovery (`HUXERUI_LIBRARY_GRAPH_ONLY`) walks `huxerui_use_library` edges depth-first across source and prebuilt libraries alike. At a CMake library root, `huxerui package <platform-list>` incrementally populates `dist/<name>/` (and `dist/<name>.zip`) with headers, precompiled `resources/`, self-contained `lib/<platform>/target.cmake` static slices (`Debug` + `Release` on Windows, `iphoneos` + `iphonesimulator` on iOS), Android local Maven publications (`platform/android/maven/` + `package.json`, or `.aar` fallback), and iOS binary Swift `.xcframework` packages (pruning empty scaffold placeholders).

Platform dependencies stay in their native ecosystems (`platform/android` Gradle build/manifest; `platform/ios/<Swift product>/Package.swift`). Application shells retain final policy over manifest overrides, Apple usage descriptions, entitlements, capabilities, and signing. Libraries needing runtime factories register them through `AppOptions::application_hooks` ([Platform Content Integration](platform-content.md)); generated build integration never registers runtime objects.
