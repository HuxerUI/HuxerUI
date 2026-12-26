export module huxerui.build.support;

import std;

namespace huxerui::build::support {

// A single star matches within one path segment. Only ** may consume directories.
std::vector<std::string_view> split(std::string_view value) {
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    while (true) {
        const std::size_t slash = value.find('/', start);
        if (slash == std::string_view::npos) {
            parts.push_back(value.substr(start));
            return parts;
        }
        parts.push_back(value.substr(start, slash - start));
        start = slash + 1;
    }
}

// One segment: `*` and `?` never see a separator here, so ordinary
// backtracking is enough.
bool match_segment(std::string_view pattern, std::string_view text) {
    std::size_t p = 0, t = 0, star = std::string_view::npos, mark = 0;
    while (t < text.size()) {
        if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
            ++p;
            ++t;
        } else if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            mark = t;
        } else if (star != std::string_view::npos) {
            p = star + 1;
            t = ++mark;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

bool match_parts(std::span<const std::string_view> pattern,
                 std::span<const std::string_view> text) {
    if (pattern.empty()) return text.empty();
    if (pattern.front() == "**") {
        // Zero or more whole segments, so one glob covers a flat project and a
        // nested one.
        for (std::size_t taken = 0; taken <= text.size(); ++taken) {
            if (match_parts(pattern.subspan(1), text.subspan(taken))) return true;
        }
        return false;
    }
    if (text.empty()) return false;
    if (!match_segment(pattern.front(), text.front())) return false;
    return match_parts(pattern.subspan(1), text.subspan(1));
}

} // namespace huxerui::build::support

export namespace huxerui::build::support {

bool matches(std::string_view pattern, std::string_view text) {
    const std::vector<std::string_view> pattern_parts = split(pattern);
    const std::vector<std::string_view> text_parts = split(text);
    return match_parts(pattern_parts, text_parts);
}

// mcpp resolves relative watches against the package manifest. A sealed dependency
// cannot register an absolute glob, even when it points back into the package.
std::filesystem::path package_watch_path(const std::filesystem::path& manifest_dir,
                                         const std::filesystem::path& target, bool allow_external = false) {
    if (target.empty() || (target.has_root_path() && !target.is_absolute())) return {};
    const auto path = (manifest_dir / target).lexically_normal();
    const auto relative = path.lexically_relative(manifest_dir.lexically_normal());
    // Different Windows volumes have no relative path. Only a local dependency
    // of the root build can use an absolute watch in that case.
    if (relative.empty()) return allow_external && path.is_absolute() ? path : std::filesystem::path{};
    if (!allow_external && *relative.begin() == "..") return {};
    return relative;
}

std::string package_watch_glob(const std::filesystem::path& manifest_dir,
                               const std::filesystem::path& directory, bool allow_external = false) {
    const auto path = package_watch_path(manifest_dir, directory, allow_external);
    if (path.empty() || path == path.root_path()) return {};
    const auto glob = (path / "**").generic_string();
    for (const auto part : split(glob)) {
        if (part == ".git" || part == ".mcpp" || part == "target") return {};
    }
    return glob;
}

// The same pre-filter cmake/HuxerUICodegen.cmake applies with file(READ) plus
// string(FIND): a source with neither marker gets no transform edge at all.
// Without it every source in a project would grow a needless graph node.
bool needs_codegen(std::string_view source) {
    return source.find("[[huxerui::composable]]") != std::string_view::npos
        || source.find("Use") != std::string_view::npos;
}

// Flatten a package-relative path into a single filename component used for
// both the generated codegen file and its build-graph action id. Escaping `_`
// as `__` and path separators as `_-` keeps the mapping injective (so
// `src/a/b_view.cppm` and `src/a_b/view.cppm` never collide) while preserving
// the file extension for the compiler.
std::string codegen_flat_name(std::string_view relative_path) {
    std::string flat;
    flat.reserve(relative_path.size() + 8);
    for (const char c : relative_path) {
        if (c == '_') {
            flat.append("__");
        } else if (c == '/' || c == '\\') {
            flat.append("_-");
        } else {
            flat.push_back(c);
        }
    }
    return flat;
}

struct codegen_target {
    std::string action_id;
    std::string output_path;
};

codegen_target codegen_edge_target(std::string_view out_dir, std::string_view relative_path) {
    const std::string flat = codegen_flat_name(relative_path);
    return {
        .action_id   = "hcg:" + flat,
        .output_path = std::string(out_dir) + "/" + flat,
    };
}

// mcpp already compiles target entries. Adding one here would link a second copy.
void exclude_entries(std::vector<std::string>& sources, std::span<const std::string> entries) {
    std::erase_if(sources, [&](const std::string& source) {
        const auto path = std::filesystem::path(source).lexically_normal().generic_string();
        return std::ranges::find(entries, path) != entries.end();
    });
}

struct module_interface {
    std::string name;
    std::vector<std::string> imports;
};

struct defined_macro {
    std::string name;
    std::size_t line = 0;
};

module_interface scan_module_interface(std::string_view source);

std::string strip_noncode(std::string_view text);

std::vector<std::string> public_names(std::string_view header, std::string_view name_space = "huxerui");

std::vector<defined_macro> defined_macros(std::string_view header);

bool names_identifier(std::string_view text, std::string_view identifier);

std::string package_module_name(std::string_view package_namespace, std::string_view name);

std::vector<std::string> reexported_modules(std::string_view source);

std::string render_library_module(std::string_view module_name, std::string_view name_space,
                                  std::span<const std::string> includes, std::span<const std::string> names,
                                  std::span<const std::string> reexports = {}, std::string_view banner = {});

std::vector<std::string> unexported_names(std::string_view source, std::string_view name_space,
                                          std::span<const std::string> names);

std::string macro_definition(std::string_view header, std::string_view name);

std::vector<std::string> umbrella_includes(std::string_view umbrella);

} // namespace huxerui::build::support
