# `import huxerui;`

`huxerui.cppm` is HuxerUI's C++20 module interface. It includes the public headers in its global module fragment and re-exports every public name, so `import huxerui;` and `#include <huxerui/huxerui.h>` refer to the same entities with identical linkage and can be mixed in one build.

## Usage

Projects built with mcpp that declare `huxerui` as a dependency can import the module directly without extra configuration (see [`buildtools/mcpp/examples/01-import`](../buildtools/mcpp/examples/01-import) and [C++ Modules and mcpp](../docs/guide/cpp-modules.md)):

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

Include `import std;` in module units that call `UseState()`, `View`, or `Layout`. Those templates instantiate `typeid` in the caller, and global module fragment includes do not leak across `import huxerui;`, so `import std;` makes `std::type_info` visible without adding `#include` directives. Examples set `standard = "c++23"` only because mcpp's clang-on-Windows path enforces a C++23 floor for `import std;` ([mcpp#603](https://github.com/mcpp-community/mcpp/issues/603)).

CMake does not compile `huxerui.cppm`; it is the mcpp build's module interface (see [`docs/design/mcpp-build-system.md`](../docs/design/mcpp-build-system.md)).

The [Windows installer package](../docs/guide/packaging.md#custom-windows-installer-interface) enables `windows-installer` for its bootstrapper. The generated `windows_installer.cppm` exposes `import huxerui.windows.installer;` and re-exports `huxerui`. Regenerate it alongside the core interface with the command below.

## Macros

Preprocessor macros such as `HUXERUI_SCOPE` do not cross module boundaries:

- `hcg` injects the expanded scope code for `[[huxerui::composable]]` functions, so composables compile identically under headers and modules.
- Handwritten scopes in module units spell the expansion directly with the exported `Scope` and `View` APIs: `return Scope([=]() -> View { ... });`.

## Generation

Do not edit `huxerui.cppm` by hand. Regenerate or verify it from the public headers with `huxerui-module-gen`:

```bash
cd buildtools/mcpp/huxerui-tools
mcpp run huxerui-module-gen              # regenerate
mcpp run huxerui-module-gen -- --check   # verify up to date
```

CI runs `--check` so public names added to headers cannot be omitted from `import huxerui;`.
