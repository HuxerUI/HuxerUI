# C++ Modules and mcpp

Covers C++ modules projects (`import huxerui;`, `mcpp.toml` depending on `huxerui`, `build.mcpp` importing `huxerui.rules`), dual-build headers libraries (`--build-system cmake,mcpp`), and manual prebuilt-SDK mcpp consumers. `import huxerui;` exposes the same public API as `<huxerui/huxerui.h>`.

Drive `huxerui.rules` projects through the CLI (builds Linux, Windows, macOS, Web, Android, iOS):

```bash
huxerui build linux
huxerui run linux
huxerui package linux
```

`huxerui package <platform>` delegates to `mcpp:plugins` (Android, iOS, and macOS packages require `id` in `[package.metadata.huxerui]`). Use the [Windows packaging commands](project-workflow.md#packaging) for the custom installer or single-file EXE. Direct `mcpp pack` skips those final steps.

## Project structure

```text
mcpp.toml               package, dependency, targets, C++23 standard
build.mcpp              imports mcpp and huxerui.rules
src/app.cppm            app module: page, composables, Application object
platform/<id>/main.cpp  desktop process entry; Android/iOS/Web shells
resources/              optional resource input
```

- Scaffold: `huxerui create app|library <name> --build-system mcpp` (plus `--template app|navigation`, `--platform`). mcpp alone selects C++ modules; any list containing `cmake` selects headers.
- Build program:

```cpp
import mcpp;
import huxerui.rules;

int main() {
  return huxerui::rules::configure({.resources = "resources"}) ? 0 : 1;
}
```

- Keep `[build] sources = []` when `huxerui.rules` owns discovery; globbing originals alongside transformed composables causes duplicate definitions.
- Resources compile via `hrc`. App resource namespace defaults to `app` (override via `resource_namespace`); libraries declare `resources` and `resource_namespace` (matching CMake's `huxerui_add_resources(... NAMESPACE ...)`, defaulting to the `library` projection when omitted) under `[package.metadata.huxerui]` in `mcpp.toml` rather than only in `build.mcpp` so consuming apps merge the same domain. Module units reach resources with `import <namespace>.resources;`.
- Library module naming: `<package namespace>.<package name>` (or name alone), replacing `-` with `_`. Set the package namespace from the start (adding it later renames the module for all importers). Root interface is `src/<package name>.cppm` (`[lib] path`); sub-units mirror module segments (`src/widgets/meter.cppm` → `export module acme.widgets.meter;`). Libraries scaffold `examples/preview` and may carry multiple apps under `examples/*` (`huxerui build` from library root builds the library itself; `huxerui run <platform> [-e|--example <name>]` runs an example). Android packages under `platform/android` attach automatically; add `[package.metadata.dist-apk]` only to override (e.g., Maven coordinates).

## Module code

```cpp
export module app;

import std;
import huxerui;

using namespace huxerui;

[[huxerui::composable]]
View Counter() {
  auto count = UseState(0);
  return Row {
    Button("Count").OnClick([count] { count += 1; }),
    Text(count),
  };
}
```

- Use `import std;` in any unit that uses standard-library entities or instantiates HuxerUI templates (`import huxerui;` does not expose all of `std`).
- mcpp projects use C++23 (`huxerui.rules` / `mcpp:plugins` requirement); CMake stays on C++20.
- Place `[[huxerui::composable]]` definitions in units processed by `huxerui.rules`; leave the app root unannotated. Keep `platform/<id>/main.cpp` limited to entry setup, startup platform registration, and `RunApplication()`.
- Macros do not cross module boundaries. Prefer `[[huxerui::composable]]`; for manual scopes use the exported `Scope` and `View` APIs, not `HUXERUI_SCOPE`.

## UI tests

With an mcpp source dependency, use `import std;` and `import huxerui.testing;` in [windowless UI tests](project-workflow.md#ui-testing). Run `mcpp test --features huxerui/testing`, using the dependency key from `mcpp.toml` before `/testing`.

## Add C++ modules to an existing headers library

A headers library with public headers under `include/` and public names in one C++ namespace can expose a C++ module without changing its sources or CMake files: mcpp generates `modules/<name>.cppm` from the headers.

```text
modules/widgets.cppm   export module acme.widgets;         generated (do not edit)
modules/macros.cppm    export module acme.widgets.macros;  optional, hand-written
```

1. Copy `build.mcpp` and `mcpp.toml` from `huxerui create library <name> --build-system cmake,mcpp --target <cmake-target> --namespace <cpp-namespace>` (same SDK) and add library dependencies under `[dependencies]`.
2. Configure `mcpp.toml`:

```toml
[package]
namespace = "acme"
name      = "widgets"

[package.metadata.huxerui]
library            = "Acme::Widgets"
resources          = "resources"
resource_namespace = "acme_widgets"
namespace          = "acme::widgets"

[lib]
path = "modules/widgets.cppm"
```

3. Create an empty `modules/widgets.cppm` (mcpp requires `[lib] path` to exist before generating into it).
4. Run `mcpp build` in the library root. Commit the generated file and do not hand-edit it (rebuilds regenerate it). To maintain the interface manually, set `cpp_modules_gen = false` under `[package.metadata.huxerui]`; the build reports unexported public names.
5. Resolve macro warnings as below. `huxerui doctor` prints the module name importers use.

Only names declared directly in the configured namespace are exported; nested namespaces (like `detail`) and `static` declarations are excluded.

### Macros in the public headers

- Replace public macros with language entities (`inline constexpr`, `using`, `constexpr` functions, `[[huxerui::composable]]`, lambdas) when possible. `#undef` helper macros at the end of the header.
- Keep `#if`-testable macros (e.g., version/feature flags) and map needed ones by hand in `modules/macros.cppm` (`export module <module>.macros;`) as constants in `<namespace>::macros`. Capture values before `#undef` because global-module-fragment macros persist through the unit:

```cpp
module;
#include <acme/widgets/version.h>
namespace acme_widgets_macros_capture {
inline constexpr auto value_ACME_WIDGETS_VERSION = ACME_WIDGETS_VERSION;
}
#undef ACME_WIDGETS_VERSION

export module acme.widgets.macros;
export namespace acme::widgets::macros {
inline constexpr auto ACME_WIDGETS_VERSION = acme_widgets_macros_capture::value_ACME_WIDGETS_VERSION;
}
```

The generated interface re-exports `modules/*.cppm` units automatically; with `cpp_modules_gen = false`, add `export import <module>.macros;` yourself. In a TU that both `#include`s the header and imports the module, use the macro directly (not `<namespace>::macros::<name>`).

## Manual prebuilt SDK consumption

For existing mcpp projects that link a prebuilt SDK directly without `huxerui.rules` (do not replace `huxerui.rules` with this):

- Run `mcpp build`/`mcpp run` directly; `huxerui build`/`run` only dispatch to `huxerui.rules` projects and do not inject SDK link interfaces, codegen, or `hrc`.
- Resolve the SDK via project config or [project-workflow.md](project-workflow.md#locate-the-tools-and-sdk). Read `HuxerUIConfig.cmake` and exact release metadata for include paths, transitive libs, link order, compiler, arch, stdlib, CRT linkage, and deployment baseline (`huxerui doctor` does not prove ABI compatibility; changing `-std` does not fix an ABI mismatch).
- Target at least C++20, use public SDK headers/libraries only, reproduce static link order or shared runtime deployment, and run codegen/resource steps yourself.
- Classify failures: missing headers/libs (SDK path/interface), undefined symbols (transitive libs/order/ABI mismatch), loader/symbol-version errors (runtime baseline), missing composables/resources (manual generation step).

## References

Reuse the project's existing toolchain. Check installed mcpp help and version-matched docs:
[mcpp docs](https://github.com/mcpp-community/mcpp/tree/main/docs), [mcpp.toml](https://github.com/mcpp-community/mcpp/blob/main/docs/04-mcpp-toml.md), [dependencies](https://github.com/mcpp-community/mcpp/blob/main/docs/05-dependencies.md), [testing](https://github.com/mcpp-community/mcpp/blob/main/docs/08-testing.md), [build.mcpp](https://github.com/mcpp-community/mcpp/blob/main/docs/30-build-mcpp.md).
