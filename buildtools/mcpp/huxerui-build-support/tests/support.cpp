// mcpp's contract is the exit code: this program passes by returning 0.

import std;
import huxerui.build.support;

namespace {

int failures = 0;

void check(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << "\n";
        ++failures;
    }
}

using huxerui::build::support::matches;
using huxerui::build::support::package_watch_path;
using huxerui::build::support::package_watch_glob;
using huxerui::build::support::codegen_flat_name;
using huxerui::build::support::codegen_edge_target;
using huxerui::build::support::needs_codegen;
using huxerui::build::support::macro_definition;
using huxerui::build::support::public_names;
using huxerui::build::support::scan_module_interface;
using huxerui::build::support::strip_noncode;
using huxerui::build::support::umbrella_includes;
using huxerui::build::support::exclude_entries;
using huxerui::build::support::defined_macros;
using huxerui::build::support::names_identifier;
using huxerui::build::support::package_module_name;
using huxerui::build::support::reexported_modules;
using huxerui::build::support::render_library_module;
using huxerui::build::support::unexported_names;

void glob_single_star_stays_within_one_segment() {
    check(matches("src/*/*.cpp", "src/runtime/view.cpp"), "one directory matches src/*/*.cpp");
    // The defect this exists for: `*` must NOT cross a separator, or
    // `src/*/*.cpp` selects the same set as `src/**/*.cpp` and the manifest's
    // two spellings stop meaning different things.
    check(!matches("src/*/*.cpp", "src/runtime/detail/view.cpp"),
          "two directories do not match src/*/*.cpp");
    check(!matches("src/*.cpp", "src/runtime/view.cpp"), "src/*.cpp is one segment");
}

void glob_double_star_crosses_separators() {
    check(matches("src/**/*.cpp", "src/runtime/view.cpp"), "one directory matches src/**/*.cpp");
    check(matches("src/**/*.cpp", "src/a/b/c/view.cpp"), "three directories match src/**/*.cpp");
    // `**/` matches zero directories too, which is what makes a single glob
    // cover a flat project and a nested one.
    check(matches("src/**/*.cpp", "src/main.cpp"), "zero directories match src/**/*.cpp");
}

void glob_anchors_at_both_ends() {
    check(!matches("src/*.cpp", "other/src/main.cpp"), "pattern is anchored at the start");
    check(!matches("src/*.cpp", "src/main.cpp.bak"), "pattern is anchored at the end");
    check(matches("platform/windows/*.cpp", "platform/windows/win32_adapter.cpp"),
          "platform glob matches");
    check(!matches("platform/windows/*.cpp", "platform/linux/linux_adapter.cpp"),
          "platform glob rejects another platform");
}

void package_watches_respect_dependency_boundaries() {
    const auto root = std::filesystem::current_path().root_path() / "work" / "a2ui";
    const auto sdk = root.parent_path() / "huxerui" / "resources";
    check(package_watch_path(root, root / "modules/a2ui.cppm") == "modules/a2ui.cppm",
          "module watches are relative to the package");
    check(package_watch_path(root, "modules/../../other.cppm").empty(), "an escaping interface is rejected");
    check(package_watch_path(root, root.parent_path() / "a2ui-extra/file.h").empty(),
          "a sibling sharing the package prefix is outside it");
    check(package_watch_glob(root, "assets/../resources") == "resources/**", "an own resource watch is normalized");
    check(package_watch_glob(root, "..assets") == "..assets/**", "only a whole parent component escapes");
    check(package_watch_glob(root, sdk).empty(), "a dependency cannot watch SDK resources");
    check(package_watch_glob(root, sdk, true) == "../huxerui/resources/**", "a local SDK can change in place");
    for (const auto* dir : {".git", ".mcpp", "target"}) {
        check(package_watch_glob(root, root.parent_path() / dir / "resources", true).empty(),
              "excluded watch prefixes stay out of the root build");
    }
#if defined(_WIN32)
    check(package_watch_glob("C:/app", "D:/lib/resources").empty(), "a dependency cannot watch another drive");
    check(package_watch_glob("C:/app", "D:/lib/resources", true) == "D:/lib/resources/**",
          "a root watch on another drive keeps the directory");
    check(package_watch_glob("C:/app", "D:resources", true).empty(), "drive-relative paths are ambiguous");
#endif
}

void codegen_prefilter_matches_the_cmake_rule() {
    check(needs_codegen("[[huxerui::composable]]\nView Counter() {}"), "marker is detected");
    check(needs_codegen("auto value = UseState(0);"), "Use call is detected");
    // Anything else must produce NO transform edge; the cost of a false
    // positive is a needless build-graph node per source.
    check(!needs_codegen("#include <huxerui/huxerui.h>\nint main() { return 0; }"),
          "plain source needs no transform");
}

void entry_is_excluded_from_the_transform_set() {
    std::vector<std::string> sources{"./src/main.cpp", "src/counter.cpp", "src/platform/main.cpp"};
    const std::vector<std::string> entries{"src/main.cpp", "src/platform/main.cpp", "src/absent.cpp"};
    exclude_entries(sources, entries);
    check(sources == std::vector<std::string>{"src/counter.cpp"}, "only target entries are excluded");
}

void codegen_flat_names_disambiguate_same_stem_sources() {
    const std::string a = codegen_flat_name("src/a/view.cppm");
    const std::string b = codegen_flat_name("src/b/view.cppm");
    const std::string cpp = codegen_flat_name("src/a/view.cpp");
    check(a == "src_-a_-view.cppm", "forward slashes are flattened");
    check(codegen_flat_name("src\\a\\view.cppm") == a, "backslashes match forward slashes");
    check(a != b, "same stem in different directories yields distinct names");
    check(a != cpp, "same stem with different extensions yields distinct names");

    const auto slash_then_under = codegen_edge_target("out/hcg", "src/a/b_view.cppm");
    const auto under_then_slash = codegen_edge_target("out/hcg", "src/a_b/view.cppm");
    check(slash_then_under.action_id != under_then_slash.action_id,
          "underscore and separator boundaries yield distinct action ids");
    check(slash_then_under.output_path != under_then_slash.output_path,
          "underscore and separator boundaries yield distinct output paths");

    const auto nested = codegen_edge_target("out/hcg", "src/a/b/view.cppm");
    const auto literal_escape = codegen_edge_target("out/hcg", "src/a_-b/view.cppm");
    check(nested.action_id != literal_escape.action_id,
          "literal escape sequence in a path segment yields a distinct action id");
    check(nested.output_path != literal_escape.output_path,
          "literal escape sequence in a path segment yields a distinct output path");
}

void module_interface_is_read_from_the_source() {
    const auto m = scan_module_interface(
        "module;\n"
        "#include <typeinfo>\n"
        "export module app;\n"
        "import huxerui;\n"
        "import std;\n");
    // Without these two the importer compiles before the generated interface
    // exists and fails with `failed to read compiled module: app`.
    check(m.name == "app", "the declared module name is read");
    check(m.imports.size() == 2 && m.imports[0] == "huxerui" && m.imports[1] == "std",
          "every import is read");

    const auto none = scan_module_interface("#include <x>\nint main() { return 0; }\n");
    check(none.name.empty(), "an ordinary translation unit declares no module");

    // A commented-out declaration is not one.
    const auto commented = scan_module_interface(
        "// export module ghost;\n/* import phantom; */\nexport module real;\n");
    check(commented.name == "real" && commented.imports.empty(), "a comment is not a declaration");

    const auto literal = scan_module_interface(
        "const char* text = R\"ui(6\" display\nimport phantom;\n)ui\";\nimport real;\n");
    check(literal.imports == std::vector<std::string>{"real"}, "only imports outside a raw string are recorded");

    const auto primary = scan_module_interface(
        "export\tmodule app;\nexport import :detail;\nexport import app.common;\nmodule :private;\n");
    check(primary.name == "app" && primary.imports == std::vector<std::string>{"app:detail", "app.common"},
          "the primary interface re-exports its partition and a named module");

    const auto partition = scan_module_interface("export module app:detail;\nimport :internal;\n");
    check(partition.name == "app:detail" && partition.imports == std::vector<std::string>{"app:internal"},
          "an interface partition provides its full name and resolves sibling imports against the primary name");

    const auto internal = scan_module_interface("module app : internal;\nimport std;\n");
    check(internal.name == "app:internal" && internal.imports == std::vector<std::string>{"std"},
          "an implementation partition provides its full name without implicitly importing the primary");

    const auto impl = scan_module_interface("module\tapp;\nimport\t:internal;\n");
    check(impl.name.empty() && impl.imports == std::vector<std::string>{"app", "app:internal"},
          "an implementation unit imports its primary interface and its explicitly named partition");
}

bool has(const std::vector<std::string>& names, std::string_view what) {
    return std::ranges::find(names, what) != names.end();
}

void header_scan_finds_namespace_scope_declarations() {
    const auto names = public_names(
        "namespace huxerui {\n"
        "class Column final : public Layout<Column> {\n"
        "  void Member();\n"
        "};\n"
        "enum class TextRole { Title };\n"
        "using Views = std::vector<View>;\n"
        "View Divider();\n"
        "}\n");
    check(has(names, "Column"), "a class is found");
    check(has(names, "TextRole"), "an enum is found");
    check(has(names, "Views"), "a using alias is found");
    check(has(names, "Divider"), "a function is found");
    check(!has(names, "Member"), "a member function is not a namespace-scope name");
}

void header_scan_sees_past_an_attribute() {
    // `class [[nodiscard]] Result final {` -- the attribute sits between the
    // keyword and the name, and skipping it is what makes Result reachable
    // through `import huxerui;`.
    const auto names = public_names(
        "namespace huxerui {\n"
        "template <class T, class E> class [[nodiscard]] Result final {\n"
        "};\n"
        "}\n");
    check(has(names, "Result"), "an attributed class is found");
}

void header_scan_ignores_the_detail_namespace() {
    const auto names = public_names(
        "namespace huxerui {\n"
        "class Widget {};\n"
        "namespace detail {\n"
        "class Internal {};\n"
        "}\n"
        "}\n");
    check(has(names, "Widget"), "the public class is found");
    check(!has(names, "Internal"), "detail is excluded");
}

void header_scan_survives_braces_in_literals_and_macros() {
    // A '}' in a char literal closed the namespace early: view.h yielded 15
    // names instead of hundreds.
    const auto literal = public_names(
        "namespace huxerui {\n"
        "inline char Closing() { return '}'; }\n"
        "class Later {};\n"
        "}\n");
    check(has(literal, "Later"), "a brace in a char literal is not scope");

    // The same from the other direction: a #define is skipped by its leading
    // '#', but its CONTINUATION lines are not.
    const auto macro = public_names(
        "namespace huxerui {\n"
        "#define SCOPE_BEGIN \\\n"
        "  return Scope([=]() -> View {\n"
        "class Later {};\n"
        "}\n");
    check(has(macro, "Later"), "an unbalanced brace in a macro body is not scope");
}

void header_scan_handles_templates_and_qualified_names() {
    const auto single_line = public_names(
        "namespace huxerui {\n"
        "template <class T> class State final : public Cell {};\n"
        "}\n");
    check(has(single_line, "State"), "a single-line template declaration is found");

    // `StringVariant StringVariant::Format(...)` is at namespace scope but
    // `Format` does not exist in namespace huxerui; exporting it stopped the
    // module compiling.
    const auto qualified = public_names(
        "namespace huxerui {\n"
        "class StringVariant {};\n"
        "template <class... A> StringVariant StringVariant::Format(A&&... a) { return {}; }\n"
        "}\n");
    check(!has(qualified, "Format"), "an out-of-class definition is not a namespace name");
}

void strip_noncode_removes_what_it_should() {
    const std::string out = strip_noncode("int a; // }\n/* } */ int b;\n\"}\" '}'\n");
    check(out.find('}') == std::string::npos, "no brace survives a comment or literal");
    check(out.find("int a;") != std::string::npos, "code survives");
    check(std::ranges::count(out, '\n') == 3, "line structure survives");
}

void strip_noncode_preserves_digit_separators() {
    const std::string out = strip_noncode(
        "int a = 10'000;\n"
        "unsigned b = 0xFF'AA;\n"
        "double c = 3.14'15;\n"
        "double d = 0x1.a'bp+2;\n"
        "double g = 0x.a'bp+0;\n"
        "char8_t e = u8'}';\n"
        "char8_t f = u8'a';\n");
    check(out.find("10'000") != std::string::npos, "decimal digit separator survives");
    check(out.find("0xFF'AA") != std::string::npos, "hex digit separator survives");
    check(out.find("3.14'15") != std::string::npos, "floating digit separator survives");
    check(out.find("0x1.a'bp+2") != std::string::npos, "hex float digit separator survives");
    check(out.find("0x.a'bp+0") != std::string::npos, "leading-dot hex float digit separator survives");
    check(out.find('}') == std::string::npos, "u8 char literal containing brace is still stripped");
    check(out.find("u8'a'") == std::string::npos, "u8 char literal with hex digit char is still stripped");

    const auto names = public_names(
        "namespace huxerui::terminal {\n"
        "struct TerminalOptions {\n"
        "  int scrollback_lines = 10'000;\n"
        "  double scale = 0x.a'bp+0;\n"
        "};\n"
        "class NextDeclaration {};\n"
        "class TerminalSession {};\n"
        "}\n",
        "huxerui::terminal");
    check(has(names, "TerminalOptions"), "declaration containing digit separator is found");
    check(has(names, "NextDeclaration"), "declaration after leading-dot hex float separator is found");
    check(has(names, "TerminalSession"), "declarations after a digit separator are not swallowed");
}

void macro_definitions_come_out_verbatim() {
    const std::string header =
        "#define HUXERUI_SCOPE(...) return ::huxerui::Scope(__VA_ARGS__)\n"
        "\n"
        "#define HUXERUI_SCOPE_BEGIN \\\n"
        "  return ::huxerui::Scope([=]() -> ::huxerui::View {\n"
        "int after;\n";
    // A prefix must not match a longer name, or HUXERUI_SCOPE picks up
    // HUXERUI_SCOPE_BEGIN and the prelude defines the wrong thing.
    const std::string scope = macro_definition(header, "HUXERUI_SCOPE");
    check(scope.find("__VA_ARGS__") != std::string::npos, "HUXERUI_SCOPE is the short one");
    check(scope.find("SCOPE_BEGIN") == std::string::npos, "it did not swallow the longer name");

    // Continuations have to come along, or the prelude defines an empty macro
    // and hand-written composables silently produce nothing.
    const std::string begin = macro_definition(header, "HUXERUI_SCOPE_BEGIN");
    check(begin.find("::huxerui::Scope([=]()") != std::string::npos, "the continuation is included");
    check(begin.find("int after") == std::string::npos, "it stops at the end of the definition");

    check(macro_definition(header, "HUXERUI_ABSENT").empty(), "a missing macro is empty");
}

void umbrella_includes_are_read_in_order() {
    const auto list = umbrella_includes(
        "#pragma once\n#include <huxerui/view.h>\n#include <string>\n#include <huxerui/app.h>\n");
    check(list.size() == 2 && list[0] == "view.h" && list[1] == "app.h",
          "only huxerui headers, in order");
}

void header_scan_reads_a_library_namespace() {
    const std::string header =
        "namespace acme {\n"
        "namespace widgets {\n"
        "void Install(huxerui::ApplicationContext& context);\n"
        "static int Helper();\n"
        "class Gauge {};\n"
        "}\n"
        "void Outside();\n"
        "}\n"
        "namespace acme::widgets {\n"
        "enum class Size { Small };\n"
        "}\n";
    const auto names = public_names(header, "acme::widgets");
    check(has(names, "Install") && has(names, "Gauge") && has(names, "Size"),
          "nested blocks and a qualified namespace are both read");
    check(!has(names, "Outside"), "an enclosing namespace's name is not the library's");
    check(!has(names, "Helper"), "a static name has internal linkage and is left out");
    check(public_names(header).empty(), "the default namespace is still huxerui");
}

void library_module_exports_the_scanned_names() {
    const std::vector<std::string> includes{"acme/widgets.h"};
    const std::vector<std::string> names{"Gauge", "Install"};
    const std::string module = render_library_module("acme.widgets", "acme::widgets", includes, names);
    check(module.find("module;\n\n#include <typeinfo>\n#include <acme/widgets.h>\n") != std::string::npos,
          "the headers are included in the global module fragment");
    check(module.find("export module acme.widgets;\n\nexport import huxerui;\n") != std::string::npos,
          "the module is named and re-exports huxerui");
    check(module.find("    using acme::widgets::Gauge;\n    using acme::widgets::Install;\n") != std::string::npos,
          "every name is exported");
    check(unexported_names(module, "acme::widgets", names).empty(), "a generated interface misses nothing");
    const std::vector<std::string> more{"Gauge", "Install", "Meter"};
    check(unexported_names(module, "acme::widgets", more) == std::vector<std::string>{"Meter"},
          "a name a hand-written interface lacks is reported");
    check(module.find("export import acme.widgets.macros;") == std::string::npos,
          "without a macros unit the interface re-exports none");
    const std::vector<std::string> units{"acme.widgets.macros"};
    const std::string with_macros = render_library_module("acme.widgets", "acme::widgets", includes, names, units);
    check(with_macros.find("export import huxerui;\nexport import acme.widgets.macros;\n") != std::string::npos,
          "the author's macros unit is re-exported after huxerui");
    check(reexported_modules(with_macros) == std::vector<std::string>{"huxerui", "acme.widgets.macros"},
          "the re-exported modules are read back");
    check(reexported_modules("// export import gone;\nexport import kept;\n") == std::vector<std::string>{"kept"},
          "a commented re-export is not one");
    const std::string published =
        "/* export import stale; */\nexport\timport acme.widgets.macros ;\n"
        "export namespace acme::widgets { using  acme::widgets::Gauge ;\n"
        "using acme::widgets::\nInstall; /* using acme::widgets::Meter; */ }";
    check(reexported_modules(published) == units, "formatting and comments do not change re-exports");
    check(unexported_names(published, "acme::widgets", more) == std::vector<std::string>{"Meter"},
          "only a genuinely missing using declaration needs an interface update");
}

void a_module_is_named_after_its_package() {
    check(package_module_name("acme", "gauge") == "acme.gauge", "the package namespace prefixes the name");
    check(package_module_name("", "gauge") == "gauge", "a package without a namespace is its name");
    check(package_module_name("mcpplibs.mwrap", "zlib") == "mcpplibs.mwrap.zlib", "a dotted namespace is kept");
    check(package_module_name("", "example-widgets") == "example_widgets", "a dash is no module-name character");
}

void macros_a_header_undefines_are_its_own() {
    const auto macros = defined_macros(
        "#pragma once\n"
        "#define ACME_VERSION 3\n"
        "#define ACME_JOIN(a, b) a##b\n"
        "#undef ACME_JOIN\n");
    check(macros.size() == 1 && macros[0].name == "ACME_VERSION", "an undefined helper is not reported");
}

void a_macros_unit_names_whole_identifiers() {
    const std::string unit = "inline constexpr auto ACME_VERSION = capture::value_ACME_VERSION;\n";
    check(names_identifier(unit, "ACME_VERSION"), "a mapped macro is found");
    check(!names_identifier(unit, "ACME_VERS"), "a prefix is not a name");
    check(!names_identifier(unit, "VERSION"), "a suffix is not a name");
    check(!names_identifier("", "ACME_VERSION"), "an absent unit maps nothing");
}

void macros_are_found_apart_from_the_include_guard() {
    const auto macros = defined_macros(
        "#ifndef ACME_WIDGETS_H\n"
        "#define ACME_WIDGETS_H\n"
        "#define ACME_VERSION 3\n"
        "  #  define ACME_CALL(x) (x)\n"
        "#endif\n");
    check(macros.size() == 2, "the guard is not a macro a consumer uses");
    check(!macros.empty() && macros[0].name == "ACME_VERSION" && macros[0].line == 3, "a macro is named with its line");
    check(macros.size() == 2 && macros[1].name == "ACME_CALL", "a function-like macro is found");
}

} // namespace

int main() {
    header_scan_reads_a_library_namespace();
    library_module_exports_the_scanned_names();
    macros_are_found_apart_from_the_include_guard();
    macros_a_header_undefines_are_its_own();
    a_macros_unit_names_whole_identifiers();
    a_module_is_named_after_its_package();
    header_scan_finds_namespace_scope_declarations();
    header_scan_sees_past_an_attribute();
    header_scan_ignores_the_detail_namespace();
    header_scan_survives_braces_in_literals_and_macros();
    header_scan_handles_templates_and_qualified_names();
    strip_noncode_removes_what_it_should();
    strip_noncode_preserves_digit_separators();
    macro_definitions_come_out_verbatim();
    umbrella_includes_are_read_in_order();
    module_interface_is_read_from_the_source();
    glob_single_star_stays_within_one_segment();
    glob_double_star_crosses_separators();
    glob_anchors_at_both_ends();
    package_watches_respect_dependency_boundaries();
    codegen_prefilter_matches_the_cmake_rule();
    entry_is_excluded_from_the_transform_set();
    codegen_flat_names_disambiguate_same_stem_sources();
    if (failures != 0) {
        std::cerr << failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all build support checks passed\n";
    return 0;
}
