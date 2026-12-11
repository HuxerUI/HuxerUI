# Composable Code Generation

`hcg` is an opt-in build-time source transformer that rewrites functions annotated with `[[huxerui::composable]]` into deferred `Scope` views and validates direct composition-bound `UseXxx()` calls. It is purely syntactic sugar over the existing `Scope`, `Composer`, and `RecomposeScope` runtime model in [view.h](../../include/huxerui/view.h).

## Authoring and generated form

Enable transformation per target in CMake after defining the target:

```cmake
add_executable(my_app main.cpp counter.cpp)
target_link_libraries(my_app PRIVATE HuxerUI::huxerui)
huxerui_enable_codegen(my_app)
```

A marked function definition in a `.cpp`, `.cc`, or `.cxx` file:

```cpp
[[huxerui::composable]]
View Counter(int initial) {
  auto count = UseState(initial);

  return Column {
    Text(count),
    Button("+1").OnClick([count] {
      ++count;
    }),
  };
}
```

is transformed by stripping the attribute and wrapping the body in a deferred `Scope` lambda (defined as `kScopeOpenText` and `kScopeCloseText` in `tools/codegen/transform.h`):

```cpp
View Counter(int initial) {
  return ::huxerui::Scope([=]() -> ::huxerui::View {
    auto count = UseState(initial);

    return Column {
      Text(count),
      Button("+1").OnClick([count] {
        ++count;
      }),
    };
  });
}
```

`hcg` emits the expanded `::huxerui::Scope(...)` text rather than `HUXERUI_SCOPE_BEGIN` / `HUXERUI_SCOPE_END` because preprocessor macros do not cross C++20 module boundaries (`import huxerui;`; see [C++ modules](../guide/cpp-modules.md)). Explicit `HUXERUI_SCOPE_BEGIN` / `HUXERUI_SCOPE_END` and inline `Scope(...)` lambdas are valid for handwritten code and custom captures, and `hcg` recognizes them in input; placing a top-level explicit HuxerUI scope inside a `[[huxerui::composable]]` function is rejected to prevent double scope boundaries. The application root already runs in an implicit root scope and must not be annotated.

## CMake integration

`huxerui_enable_codegen(target)` rejects names that do not refer to an existing target and defers source inspection until the end of the current CMake source directory so later `target_sources()` calls participate. Linking `HuxerUI::huxerui` alone does not enable codegen; HuxerUI application and library helpers opt their source targets in.

Every `.cpp`, `.cc`, or `.cxx` file containing `[[huxerui::composable]]` or a possible `UseXxx()` call compiles from a `GENERATED` file under `<binary-dir>/hcg/<target>/<source-path-hash>/<source-file-name>`, which avoids collisions across equal basenames in different directories, preserves the original directory for quoted `#include` lookup, and survives repeated CMake reconfiguration without duplicating sources. Files without markers or composition calls compile directly.

Generated files depend on both the original source and the `hcg` executable version. Output is deterministic, and unchanged outputs are not rewritten so incremental builds skip redundant recompilation. Codegen-enabled targets suppress unknown-attribute warnings so editors using `compile_commands.json` accept `[[huxerui::composable]]` in original sources. Profiling builds pass `--profile-source-root` to `hcg`, attaching the function name, project-relative path (or external basename), and definition line to the generated `Scope` while keeping original input paths in `#line` directives.

## Scanner, `#line` directives, and call checks

`hcg` runs a lexical C++ scanner tracking six states — normal source, line comment, block comment, string literal, character literal, and raw string literal (handling escapes, raw delimiters, and line continuations) — and matches function-body braces strictly in normal source. For each `[[huxerui::composable]]` marker, it verifies a following function definition, locates the opening and matching closing braces, removes the marker, and inserts the scope wrapper. Edits apply back-to-front so earlier offsets stay valid when a file has multiple marked functions.

Generated files emit `#line` directives around inserted wrapper text and original regions so compiler diagnostics point to the authored file and line. `hcg` never injects `<huxerui/huxerui.h>`; missing declarations produce ordinary compiler errors.

The same scanner checks for direct unqualified or namespace-qualified `UseXxx()` calls outside composable bodies, ignoring member calls (`object.UseValue()`), comments, literals, and preprocessor directives. This naming convention covers third-party hooks without a framework-owned registry. Two contexts are exempt:

- The `Application` root function when registered by an `Application` object in the same translation unit (a root registered from another translation unit must delegate composition calls to a composable).
- A custom hook named `UseXxx()` inside its own body, because hooks may return non-`View` values and share their caller's active scope; calling that hook still requires a composable, another hook, or the application root.

Aliases, function pointers, macro-generated calls, and indirect wrappers without the `UseXxx` prefix are outside lexical analysis and rely on runtime `Composer` checks (`std::logic_error`).

## Diagnostics, restrictions, and capture semantics

A marker without a transformable function definition is a hard build error reporting the original path, line, column, and reason; `hcg` never silently strips an unsupported marker. When C++ compilation fails on a transformed file, the generated file is kept on disk for inspection.

Headers are not scanned and must not contain `[[huxerui::composable]]` definitions. `hcg` supports ordinary free functions and non-template member functions in `.cpp`/`.cc`/`.cxx` files and rejects function templates, coroutines, `constexpr`/`consteval` functions, macro-generated functions or markers, and unclassifiable syntax between the marker and function body.

Generated scopes inherit `[=]` capture on a non-`mutable` lambda stored in copyable `std::function<View()>`:

- Referenced value parameters are copied once and stay immutable across recompositions, so move constructors do not consume captured values on re-execution.
- Referenced `this` is captured as a raw pointer under C++20 rules.
- Move-only values cannot be captured; use an inline `Scope` lambda when custom capture behavior is needed.
