module huxerui.rules;

import std;
import mcpp;
import huxerui.build.support;

namespace huxerui::rules::detail {

namespace {

namespace support = huxerui::build::support;

void collect(const std::filesystem::path& root, std::string_view directory,
             std::initializer_list<std::string_view> extensions, std::vector<std::string>& out) {
    std::error_code ec;
    const auto base = std::filesystem::weakly_canonical(root);
    for (const auto& file : std::filesystem::recursive_directory_iterator(root / directory, ec)) {
        if (!file.is_regular_file(ec)) continue;
        if (std::ranges::find(extensions, file.path().extension().string()) == extensions.end()) continue;
        // Keep the spelling used by includes, but never watch a link outside the package.
        if (support::package_watch_path(base, std::filesystem::weakly_canonical(file.path())).empty()) continue;
        out.push_back(file.path().lexically_relative(root).generic_string());
    }
    std::ranges::sort(out);
    out.erase(std::ranges::unique(out).begin(), out.end());
}

// cmake/HuxerUICodegen.cmake ends by suppressing the diagnostic that
// [[huxerui::composable]] provokes, because no compiler knows the attribute.
void suppress_attribute_warning() {
    const std::string os = mcpp::target_os();
    if (os == "windows" && std::string_view(mcpp::compiler()).find("msvc")
                           != std::string_view::npos) {
        mcpp::cxxflag("/wd5030");
    } else if (std::string_view(mcpp::compiler()).find("gcc")
               != std::string_view::npos) {
        mcpp::cxxflag("-Wno-attributes");
    } else {
        mcpp::cxxflag("-Wno-unknown-attributes");
    }
}

// Libraries own their checked-in interface. Dependency builds only check its exports.
bool configure_module(const project& app, bool& has_modules) {
    const std::filesystem::path root = mcpp::manifest_dir();
    const auto& lib_path = app.module_path;
    const auto& name_space = app.cpp_namespace;
    const auto& module = app.module_name;
    if (name_space.empty() || lib_path.empty()) return true;

    // Watch the set before checking for existence so the first new header is picked up.
    mcpp::rerun_if_changed_glob("include/**");
    mcpp::rerun_if_changed_glob("modules/**/*.cppm");
    if (!std::filesystem::is_directory(root / "include")) return true;
    const std::filesystem::path file = root / lib_path;
    // Check the resolved destination too: a link below modules/ may point outside the library.
    const auto relative = support::package_watch_path(root, lib_path);
    if (relative.empty() || !std::filesystem::is_regular_file(file) ||
        support::package_watch_path(std::filesystem::canonical(root), std::filesystem::canonical(file)).empty()) {
        std::cerr << "huxerui.rules: [lib] path must name a file inside the package: " << lib_path << "\n";
        return false;
    }
    has_modules = true;
    mcpp::source(file.string().c_str());
    mcpp::rerun_if_changed(relative.generic_string().c_str());

    // Companion modules can expose typed equivalents of public header macros.
    std::vector<std::string> units;
    collect(root, "modules", {".cppm"}, units);
    std::vector<std::string> reexports;
    std::string mapped;
    for (const std::string& unit : units) {
        std::error_code same;
        if (std::filesystem::equivalent(root / unit, file, same)) continue;
        mcpp::source((root / unit).string().c_str());
        mcpp::rerun_if_changed(unit.c_str());
        const std::string text = read_text(root / unit);
        const std::string name = support::scan_module_interface(text).name;
        if (name.starts_with(module + ".") && name.find(':') == std::string::npos) {
            reexports.push_back(name);
            if (app.is_root) mapped += text;
        }
    }
    std::ranges::sort(reexports);

    std::vector<std::string> headers;
    collect(root, "include", {".h", ".hpp"}, headers);
    std::vector<std::string> includes;
    std::vector<std::string> names;
    for (const std::string& header : headers) {
        mcpp::rerun_if_changed(header.c_str());
        const std::string text = read_text(root / header);
        includes.push_back(header.substr(std::string_view("include/").size()));
        const std::vector<std::string> found = support::public_names(text, name_space);
        names.insert(names.end(), found.begin(), found.end());
        if (!app.is_root) continue;
        for (const support::defined_macro& macro : support::defined_macros(text)) {
            if (support::names_identifier(mapped, macro.name)) continue;
            const std::string where = header + ":" + std::to_string(macro.line);
            const std::string message =
                "the macro " + macro.name + " (" + where + ") does not reach `import " + module + ";`";
            const std::string macros_unit = module + ".macros";
            const std::string hint = "declare it as a constant or function in " + name_space + ", map it in a " +
                                     macros_unit + " unit such as modules/macros.cppm, or #undef it if it is the "
                                     "header's own; a translation unit that uses the macro includes " +
                                     includes.back() + " as well";
            mcpp::report({.severity = "warning", .message = message.c_str(), .hint = hint.c_str()});
        }
    }
    std::ranges::sort(names);
    names.erase(std::ranges::unique(names).begin(), names.end());
    const bool generate = app.generate_module;
    if (app.is_root && generate) {
        const std::string content = support::render_library_module(module, name_space, includes, names, reexports);
        if (read_text(file) != content) {
            write_if_changed(file, content);
            const std::string message = "generated " + lib_path + " from the public headers (" +
                                        std::to_string(names.size()) + " names)";
            mcpp::report({.severity = "note", .message = message.c_str()});
        }
    } else {
        const std::string regenerate = "run `mcpp build` in the " + module + " library root and commit " + lib_path;
        const std::string interface_text = read_text(file);
        const std::vector<std::string> declared = support::reexported_modules(interface_text);
        for (const std::string& unit : reexports) {
            if (std::ranges::find(declared, unit) != declared.end()) continue;
            const std::string message = lib_path + " does not re-export " + unit;
            const std::string hint = generate ? regenerate : "add `export import " + unit + ";`";
            mcpp::report({.severity = "warning", .message = message.c_str(), .hint = hint.c_str()});
        }
        const std::vector<std::string> missing = support::unexported_names(interface_text, name_space, names);
        if (!missing.empty()) {
            std::string list;
            for (const std::string& name : missing) list += (list.empty() ? "" : ", ") + name;
            const std::string message = lib_path + " does not export " + list;
            const std::string impact = "`import " + module + ";` cannot name " + (missing.size() == 1 ? "it" : "them");
            const std::string hint = generate ? regenerate : "add `using " + name_space + "::<name>;` for each";
            mcpp::report({.severity = "warning", .message = message.c_str(), .impact = impact.c_str(),
                          .hint = hint.c_str()});
        }
    }
    return true;
}

void configure_prelude(const std::string& sdk, bool has_modules) {
    const std::string include = sdk + "/buildtools/mcpp/huxerui-build-rules/include";
    mcpp::include_dir(include.c_str());
    // A forced include would precede the module declaration. Module units supply
    // their own type information and scope macros in the global module fragment.
    if (has_modules) return;

    // GCC checks for <typeinfo> at the use site when instantiating typeid in a template.
    const auto prelude = include + "/huxerui_scope_prelude.h";
    if (std::string_view(mcpp::compiler()).find("msvc") != std::string_view::npos) {
        mcpp::cxxflag("/FItypeinfo");
        mcpp::cxxflag(("/FI" + prelude).c_str());
    } else {
        mcpp::cxxflag("-include");
        mcpp::cxxflag("typeinfo");
        mcpp::cxxflag("-include");
        mcpp::cxxflag(prelude.c_str());
    }
}

} // namespace

bool configure_sources(const project& app, const options& opt, bool& has_modules) {
    const std::filesystem::path root = mcpp::manifest_dir();
    auto selected = opt.sources;
    if (selected.empty()) {
        mcpp::rerun_if_changed_glob("src/**/*.cpp");
        mcpp::rerun_if_changed_glob("src/**/*.cppm");
        collect(root, "src", {".cpp", ".cppm"}, selected);
    }
    support::exclude_entries(selected, app.entries);
    has_modules = std::ranges::any_of(selected, [](const auto& file) { return file.ends_with(".cppm"); });
    if (!configure_module(app, has_modules)) return false;
    configure_prelude(app.sdk, has_modules);

    const std::string hcg = opt.codegen ? mcpp::dep_bin("huxerui-codegen", "hcg") : "";
    const std::string odir = std::string(mcpp::out_dir()) + "/hcg";
    bool transformed = false;
    for (const auto& rel : selected) {
        const auto abs = root / rel;
        // Explicit sources can live outside src/. A change can add or remove the first composable.
        if (opt.codegen && !opt.sources.empty()) {
            const auto watch = support::package_watch_path(std::filesystem::weakly_canonical(root),
                                                           std::filesystem::weakly_canonical(abs), app.is_root);
            if (!watch.empty()) mcpp::rerun_if_changed(watch.generic_string().c_str());
        }
        const auto text = opt.codegen ? read_text(abs) : std::string{};
        if (!support::needs_codegen(text)) {
            mcpp::source(abs.string().c_str());
            continue;
        }

        if (hcg.empty()) {
            std::cerr << "huxerui.rules: hcg was not provided by the huxerui dependency\n";
            return false;
        }
        // Register only the transformed copy to avoid duplicate definitions.
        const auto target = support::codegen_edge_target(odir, rel);

        edge e{
            .id          = target.action_id,
            .role        = "source",
            .description = "huxerui composable " + rel,
            .command     = { hcg, "--input", abs.string(), "--output", target.output_path },
            .inputs      = { abs.string(), hcg },
            .outputs     = { target.output_path },
        };
        const auto declared = support::scan_module_interface(text);
        e.provides = declared.name;
        e.imports = declared.imports;
        submit(e);
        transformed = true;
    }
    if (transformed) {
        suppress_attribute_warning();
        // hcg writes outside the tree. Keep quoted includes in their original search order.
        std::set<std::string> include_dirs;
        for (const auto& source : selected) {
            const auto dir = (root / source).parent_path().string();
            if (include_dirs.insert(dir).second) mcpp::include_dir(dir.c_str());
        }
    }
    return true;
}

} // namespace huxerui::rules::detail
