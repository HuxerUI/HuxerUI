# mcpp Build System Design

HuxerUI supports [mcpp](https://github.com/mcpp-community/mcpp) alongside CMake across Linux, Windows, macOS, Web, Android, and iOS. On Android and iOS, the standard Gradle and Xcode shells consume the core built by either system ([SDK and CLI](sdk-cli.md)). CMake never reads any mcpp file: removing `mcpp.toml`, `build.mcpp`, and `buildtools/mcpp/` leaves a CMake-only repository.

## Ownership and layout

| Dimension | CMake | mcpp |
|---|---|---|
| Platforms | Linux, Windows, macOS, Android, iOS, Web | Linux, Windows, macOS, Android, iOS, Web |
| Consumption | `#include <huxerui/huxerui.h>` | `import huxerui;` and headers |
| Linux dependencies | Distribution packages | xlings payloads by default; host `pkg-config` with `--sysroot path:/` (`glibc@system`) |
| Toolchain | Host toolchain | mcpp-managed per target |
| Packaging | CMake install + CPack / SDK release | `mcpp pack` |

```text
mcpp.toml                        framework package manifest
build.mcpp                       framework build program
modules/                         generated core and optional module interfaces
buildtools/mcpp/
  huxerui-build-rules/           host rules exported as `huxerui.rules`
  huxerui-build-support/         shared source and module scanning
  huxerui-tools/                 `huxerui-build-check` and `huxerui-module-gen`
  huxerui-tests/                 unit test suite built against mcpp framework
  testing-consumer/              downstream windowless UI test
  examples/                      mcpp example applications
templates/                       `mcpp new --template` packages (app, navigation, library)
tools/codegen/mcpp.toml          `hcg` host tool package
tools/resource_compiler/mcpp.toml `hrc` host tool package
```

## Application surface, resources, and libraries

An mcpp application declares one `huxerui` dependency, sets `[build] sources = []`, and calls `huxerui::rules::configure()` from `build.mcpp`. The framework manifest declares `huxerui-codegen` (`hcg`), `huxerui-resource-compiler` (`hrc`), and `huxerui-build-rules` as `[build-dependencies]` with `reexport = true`, propagating them one edge to consumers without linking them into target artifacts.

`sources = []` is required because build programs can add sources but cannot remove manifest-globbed ones: letting the manifest glob `src/**/*.cpp` would link both original and `hcg`-transformed composables (`multiple definition`). The rules exclude the entry paths declared in `[targets]` and platform overrides because mcpp already compiles them. On Web and Android, the platform layer starts the application, so those target rows set `main = false` (mcpp links Web with `--no-entry`; `build.mcpp` retains JNI and Web module exports inside the framework).

`huxerui.rules` exports `configure(options = {})` for consumers and `builtin_resources()` for the framework. Only source selection and the `codegen` switch belong in `options`. The build program reads static settings from `mcpp.toml`.

- `project.cpp` reads the manifest and resolves library metadata from `mcpp::graph_file()`. A depth-first traversal visits each dependency once in manifest declaration order. Only root applications write the library and framework records under `.huxerui/generated/`.
- `compile.cpp` selects source units, checks or regenerates library interfaces, and registers each ordinary or `hcg`-transformed unit once.
- `resources.cpp` merges builtins, library resources, and application resources in that order. The resource namespace defaults to `app` or the library's projected identity. Packages with module units also receive a generated `<namespace>.resources` module.
- `application.cpp` deploys the merged package and prepares Apple bundles or archives. `packaging.cpp` configures the platform distribution plugins.

Each library compiles only its own resources. The framework generates its private builtin header, and the application includes the builtins in the final merge. Each package watches its own resource tree. Applications also watch local path dependencies for added or removed files. Registry and Git revisions invalidate the resolved graph, and all resource files remain explicit inputs to `hrc`.

A headers library under `include/` that declares `namespace` in `[package.metadata.huxerui]` and sets a `[lib]` path is exposed as a C++ module named after its package identity (`<package_ns>.<package_name>` or `<package_name>`, with `-` replaced by `_`) because module names are program-global while multiple libraries may share a C++ namespace. Its interface includes headers in the global module fragment, writes `export import huxerui;`, and re-exports direct non-`static` declarations from `namespace` via `using` declarations so `import` and `#include` name identical entities:

- With `cpp_modules_gen` absent or `true`, a build at the library root regenerates the `[lib]` interface when its contents change. Consumers compile the checked-in interface and report missing exports without rewriting it.
- `cpp_modules_gen = false`: the author maintains the interface, and `configure()` reports unexported namespace declarations or un-reexported macro units.

Rules watch the manifest, headers, and `modules/` directory. Only the library's own build warns about unmapped header macros. Authors expose selected macros as typed constants in `<namespace>::macros` inside a unit named `<module>.macros` under `modules/` (for example `modules/macros.cppm`). The generated interface automatically re-exports units named under `<module>`.

## Module surface and macros

`modules/huxerui.cppm` includes the public headers in its global module fragment and re-exports their names so `import huxerui;` and `#include <huxerui/huxerui.h>` refer to the same entities with identical linkage. `huxerui-module-gen` generates it and `huxerui-module-gen --check` enforces freshness in CI; `huxerui-build-check` verifies source, define, and platform-library parity between CMake and mcpp.

The `testing` and `windows-installer` features add their implementation sources and generated interfaces only to builds that request them. Both interfaces re-export `huxerui`. The parity check compares the testing sources against `HuxerUI::testing` in CMake.

Module units calling `UseState()`, `View`, or `Layout` must write `import std;` because those templates instantiate `typeid` in the caller, global module fragment includes do not propagate to importers, and `-include` cannot precede `module;`. Every HuxerUI mcpp package sets `standard = "c++23"` because `huxerui.rules` imports `mcpp:plugins` (C++23) and mcpp's clang-on-Windows path requires C++23 for `import std;` ([mcpp#603](https://github.com/mcpp-community/mcpp/issues/603); `[toolchain] windows = "msvc@system"` is blocked by [mcpp#604](https://github.com/mcpp-community/mcpp/issues/604)). CMake keeps its C++20 floor.

Because macros do not cross module boundaries:

- **Generated composables**: `hcg` emits the expansion of `HUXERUI_SCOPE` rather than the macro name, producing identical preprocessed tokens for module and header builds ([Composable Code Generation](composable-codegen.md)).
- **Handwritten module code**: spells scopes directly with exported `Scope([=]() -> View { ... })`.
- **Non-module units in mcpp projects**: receive force-included `<huxerui_scope_prelude.h>` generated from `view.h` by `huxerui-module-gen`.

## Linux dependencies and platform interfaces

`build.mcpp` ties Linux GTK provenance directly to `mcpp::toolchain_sysroot()` because mixing payload glibc with host GTK headers or libraries breaks `<time.h>` and ELF linkage:

- **Default payload sysroot (`!= "/"`)**: `build.mcpp` requests the transitive `.pc` closure of `gtk4 + epoxy + libsoup + pangoft2 + fontconfig` from `[target.'cfg(all(os = "linux", not(env = "android")))'.xlings.workspace]` (`provision = "on-request"`) via `mcpp::xpkg_request()`, isolates `PKG_CONFIG_LIBDIR` (with `--define-prefix`) to those payloads, and publishes the resolved xlings shared-library directories through `mcpp::runtime_search_dir()` so artifacts satisfy ELF runtime closure checks without relying on `subos/default/lib` symlinks. It requests `xim:graphics` separately for runtime driver discovery, leaving driver selection to xlings and the graphics stack.
- **Host sysroot (`"/"`, via `--sysroot path:/` or `glibc@system`)**: native Linux builds use host `pkg-config` directly without emitting `mcpp::runtime_search_dir()` entries; cross-targets cannot use host GTK packages.

`-pthread` is declared in `[build] dialect_cxxflags` (applied across the entire module graph) and `-msse`/`-msse2`/`-mfpmath=sse` from `pkg-config` are dropped because clang records thread model and target features in BMIs and rejects mismatched consumer compilations.

On **Windows**, mcpp builds with clang targeting `x86_64-windows-msvc` (GNU driver, omitting MSVC-spelling `/W4`, `/permissive-`, `/utf-8`), lists `kernel32`, `gdi32`, `winspool`, `uuid`, and `comdlg32` in `[target.windows.runtime] libraries`, and selects GUI subsystem + `mainCRTStartup` via linker directives in application `main.cpp` entries (keeping package-level flags clear for tests and libraries).

On **macOS**, `platform/macos/*.mm` is listed in the manifest (not in default globs), and `frameworks` must live in top-level `[runtime]` (per-target `[target.macos.runtime] frameworks` is ignored; mcpp applies top-level `frameworks` only to Mach-O targets).

## Packaging

`mcpp pack --pkg-format <format>` (invoked by `huxerui package` for mcpp projects) uses official `mcpp:plugins` members (`dist-appimage`, `dist-deb`, `dist-rpm`, `dist-wix`, `dist-apple`, `dist-web`, `dist-apk`), configured by `configure()` from `[package.metadata.huxerui]` (`name`, `id`) and `[package.metadata.huxerui.package]`:

| Platform | Formats | Rule inputs |
|---|---|---|
| Linux | `appimage` (default), `deb`, `rpm` | Name, categories, `platform/linux/package/<target>.svg`, maintainer (default first author) |
| Windows | `setup` (default), `msi`, `zip`, `dir` | Product name, manufacturer, SHA1 upgrade code matching CMake |
| macOS | `dmg`, `app` | Name, identifier, `platform/macos/AppIcon.icns` |
| iOS | `app` | Name, identifier |
| Web | `web` | Rendered `platform/web/index.html.in` and icons |
| Android | `apk`, `aab` | Identifier (required), label, generated `Application` and `org.huxerui.HuxerUIActivity` shell |

For Windows `setup` with `platform/windows/package/mcpp.toml.in`, the CLI configures the app first to resolve the SDK, then stages the separate `windows-installer` package under `.huxerui/installer` with `mcpp pack --pkg-format dir --output installer-stage`. The mcpp rules supply the bind paths and installer payload group expected by the shared WiX templates. They stage the application executable and its resources under the shell's target name so the installed shortcuts resolve. Burn carries the installer separately from the application MSI. Shells without the manifest template use the standard WiX interface.

The CLI publishes mcpp's Windows ZIP directly. For `--format exe`, it requests `--target x86_64-windows-msvc --mode static --pkg-format dir`, reads the launch program from `mcpp-package.json`, and uses the same import checks and resource embedding as CMake. The executable also carries mcpp's staged license notices. On macOS, `--format app` forwards `--pkg-format app`, while `dmg` (default) and `--format zip` request `--pkg-format app` and wrap the resulting `.app` bundle using the same styled DMG builder or `ditto` ZIP archiver as CMake.

For distribution-linked Linux packages, run `mcpp pack --sysroot path:/ --mode system --pkg-format deb` (or `rpm`) with runtime packages in `[package.metadata.huxerui.package] depends` so host GTK is linked and omitted from `/opt/<name>/lib/`.

Merged resources deploy to `<program>.resources/` on desktop, `Contents/Resources/HuxerUI` on macOS, `HuxerUI/` on iOS, and the APK asset root on Android. The framework declares its Java host and manifest entries in `[package.metadata.dist-apk]`; libraries with a Gradle module at `platform/android` and no `[package.metadata.dist-apk]` automatically contribute `src/main/{java,kotlin,AndroidManifest.xml,res,assets}` under their `[package.metadata.huxerui] id` (an explicit table replaces inference). Android apps set `cxx_runtime = "self-contained"` (matching CMake's `c++_static`). iOS library Swift packages require the Xcode shell (`--no-shell` warns they are omitted). Web builds emit `<program>.html` beside `index.html` so CLI watch/serve behaves identically across build systems.

## Known gaps

- **Published xpkg consumer dependencies**: `mcpp emit xpkg` reads `xpm.<platform>.deps` only from top-level `[xlings.workspace]`, not the target axis where Linux GTK payloads belong. Path and git dependencies provision the target axis properly, whereas a published `huxerui.huxerui` cannot carry Linux target GTK deps until mcpp derives them from the target axis.
- **Test scope**: `tests/runtime`, `tests/platform`, and `tests/cli` depend on CMake-generated fixtures or the CMake CLI target and stay outside mcpp. `mcpp test` runs from `buildtools/mcpp/huxerui-tests` rather than the repository root because root `tests/` follows CMake layout.
