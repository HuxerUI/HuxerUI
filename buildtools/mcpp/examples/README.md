# mcpp Examples

Four applications built with `mcpp build` from their own directories. These focus on `import` and C++ module units; widget and feature examples live in [`../../../examples`](../../../examples) and are built by CMake.

| Example | What it shows |
| --- | --- |
| [`01-import`](01-import/) | Minimal `import huxerui;` app with one composable and no headers. |
| [`02-module-units`](02-module-units/) | Multi-unit app across four module units, a handwritten scope without `HUXERUI_SCOPE`, and a Windows MSI. |
| [`03-library`](03-library/) | `import` across a package boundary: a module library package and its consuming app. |
| [`04-headers-library`](04-headers-library/) | A header-based library exported as a module with generated interface plus hand-mapped constants in `gauge.macros`. |

```bash
cd 01-import && mcpp build && mcpp run
```

Each example depends on the repository checkout via `huxerui = { path = "../../../.." }`.

## Common structure

`huxerui` re-exports the build rules, composable transform (`hcg`), and resource compiler (`hrc`), so each example's `build.mcpp` reduces to one call:

```cpp
import mcpp;
import huxerui.rules;

int main() { return huxerui::rules::configure({}) ? 0 : 1; }
```

Each manifest sets `[build] sources = []` because `huxerui.rules` owns source selection; globbing `src/**/*.cpp` in the manifest as well would compile and link both original and transformed copies of composable files.

## Modules, `import std;`, and macros

Importing `std` keeps these apps header-free. `UseState()`, `View`, and `Layout` instantiate `typeid` in the caller, which requires `std::type_info` to be visible in every calling translation unit; unlike `#include <huxerui/huxerui.h>`, global module fragment includes do not leak through `import huxerui;`, so `import std;` provides it without any `#include`.

Each example sets `standard = "c++23"` as a workaround because mcpp's clang-on-Windows path enforces a C++23 floor for `import std;` instead of probing the STL ([mcpp#603](https://github.com/mcpp-community/mcpp/issues/603)). The one intentional header include is `<gauge/version.h>` in `04-headers-library/src/main.cpp`, where `#if` version checks require a preprocessor macro while module units read the same version from `gauge::macros`.

Because preprocessor macros do not cross module boundaries, `hcg` injects the expansion of `HUXERUI_SCOPE` for `[[huxerui::composable]]` functions. For handwritten scopes in module units, `02-module-units/src/banner.cppm` writes `return Scope([=]() -> View { ... });` directly using the exported `Scope` and `View` APIs.
