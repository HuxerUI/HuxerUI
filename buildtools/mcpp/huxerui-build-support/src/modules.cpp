module huxerui.build.support;

import std;

namespace huxerui::build::support {

// mcpp resolves imports before the transformed module exists on disk.
module_interface scan_module_interface(std::string_view source) {
    module_interface out;
    const std::string code = strip_noncode(source);
    const auto add_import = [&out](std::string name) {
        if (!name.empty() && std::ranges::find(out.imports, name) == out.imports.end()) {
            out.imports.push_back(std::move(name));
        }
    };
    const auto skip_space = [](std::string_view& text) {
        text.remove_prefix(std::min(text.find_first_not_of(" \t\r"), text.size()));
    };
    const auto consume_keyword = [&skip_space](std::string_view& text, std::string_view keyword) {
        if (!text.starts_with(keyword)) return false;
        const auto next = text.substr(keyword.size());
        if (!next.empty() && (std::isalnum(static_cast<unsigned char>(next.front())) || next.front() == '_')) {
            return false;
        }
        text = next;
        skip_space(text);
        return true;
    };
    const auto take_name = [&skip_space](std::string_view& text) {
        std::size_t n = 0;
        while (n < text.size() &&
               (std::isalnum(static_cast<unsigned char>(text[n])) || text[n] == '_' || text[n] == '.')) ++n;
        const std::string name(text.substr(0, n));
        text.remove_prefix(n);
        skip_space(text);
        return name;
    };

    std::string primary_name;
    for (auto raw_line : std::string_view(code) | std::views::split('\n')) {
        std::string_view line(raw_line.begin(), raw_line.end());
        skip_space(line);
        const bool exported = consume_keyword(line, "export");
        if (consume_keyword(line, "module")) {
            auto name = take_name(line);
            if (name.empty()) continue;  // Global and private module fragments keep the current module.
            primary_name = name;
            if (line.starts_with(':')) {
                line.remove_prefix(1);
                skip_space(line);
                out.name = primary_name + ":" + take_name(line);
            } else if (exported) {
                out.name = std::move(name);
            } else {
                // Only a non-partition implementation implicitly imports its primary interface.
                add_import(std::move(name));
            }
        } else if (consume_keyword(line, "import")) {
            if (line.starts_with(':') && !primary_name.empty()) {
                line.remove_prefix(1);
                skip_space(line);
                add_import(primary_name + ":" + take_name(line));
            } else {
                add_import(take_name(line));
            }
        }
    }
    return out;
}

namespace detail {

// C++14 digit separators sit between digits of a numeric literal (e.g. 10'000,
// 0xFF'AA, 3.14'15, 0x.a'bp+0), unlike character-literal prefixes such as u8'a'.
bool is_digit_separator(std::string_view text, std::size_t index) {
    if (index == 0 || index + 1 >= text.size()) return false;
    const auto prev = static_cast<unsigned char>(text[index - 1]);
    const auto next = static_cast<unsigned char>(text[index + 1]);
    if (!std::isxdigit(prev) || !std::isxdigit(next)) return false;
    std::size_t start = index;
    while (start > 0) {
        const auto ch = static_cast<unsigned char>(text[start - 1]);
        if (std::isalnum(ch) || ch == '_' || ch == '\'') {
            --start;
        } else if (ch == '.' &&
                   ((start >= 2 && std::isxdigit(static_cast<unsigned char>(text[start - 2]))) ||
                    (start >= 3 && (text[start - 2] == 'x' || text[start - 2] == 'X') &&
                     text[start - 3] == '0'))) {
            --start;
        } else {
            break;
        }
    }
    return std::isdigit(static_cast<unsigned char>(text[start])) != 0;
}

} // namespace detail

// Comments, string and character literals, and whole preprocessor directives
// (continuations included) replaced by whitespace, so nothing inside them is
// mistaken for a brace or a declaration. Newlines are preserved so line
// structure survives.
std::string strip_noncode(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    enum class In { Code, Block, Line, String, Char, Directive };
    In state = In::Code;
    bool escaped = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        const char next = (i + 1 < text.size()) ? text[i + 1] : '\0';
        switch (state) {
        case In::Code:
            if (c == 'R' && next == '"') {
                const auto opening = text.substr(i + 2, 17);
                const auto paren = opening.find_first_of("() \\\t\r\n\v\f");
                if (paren != std::string_view::npos && opening[paren] == '(') {
                    const std::string end = ")" + std::string(opening.substr(0, paren)) + '"';
                    const auto closing = text.find(end, i + 3 + paren);
                    if (closing != std::string_view::npos) {
                        for (const char ch : text.substr(i, closing + end.size() - i)) out += (ch == '\n' ? '\n' : ' ');
                        i = closing + end.size() - 1;
                        continue;
                    }
                }
            }
            if (c == '/' && next == '*') { state = In::Block; out += "  "; ++i; continue; }
            if (c == '/' && next == '/') { state = In::Line;  out += "  "; ++i; continue; }
            if (c == '"')  { state = In::String; out += ' '; continue; }
            if (c == '\'' && !detail::is_digit_separator(text, i)) { state = In::Char; out += ' '; continue; }
            // A directive owns the rest of its logical line, and its
            // continuations: `#define X \` + a body with a stray brace is a
            // real shape in view.h.
            if (c == '#') {
                bool only_space = true;
                for (std::size_t j = out.size(); j-- > 0;) {
                    if (out[j] == '\n') break;
                    if (out[j] != ' ' && out[j] != '\t') { only_space = false; break; }
                }
                if (only_space) { state = In::Directive; out += ' '; continue; }
            }
            out += c;
            continue;
        case In::Block:
            if (c == '*' && next == '/') { state = In::Code; out += "  "; ++i; continue; }
            out += (c == '\n') ? '\n' : ' ';
            continue;
        case In::Line:
            if (c == '\n') { state = In::Code; out += '\n'; continue; }
            out += ' ';
            continue;
        case In::String:
        case In::Char: {
            const char closer = (state == In::String) ? '"' : '\'';
            if (escaped)            { escaped = false; }
            else if (c == '\\')     { escaped = true; }
            else if (c == closer)   { state = In::Code; }
            out += (c == '\n') ? '\n' : ' ';
            continue;
        }
        case In::Directive:
            if (c == '\n') {
                // A trailing backslash continues the directive onto the next
                // line; anything else ends it.
                bool continued = false;
                for (std::size_t j = i; j-- > 0;) {
                    if (text[j] == '\\') { continued = true; break; }
                    if (text[j] != ' ' && text[j] != '\t' && text[j] != '\r') break;
                }
                if (!continued) state = In::Code;
                out += '\n';
                continue;
            }
            out += ' ';
            continue;
        }
    }
    return out;
}

namespace detail {

std::string_view trim(std::string_view v) {
    while (!v.empty() && (v.front() == ' ' || v.front() == '\t' || v.front() == '\r')) v.remove_prefix(1);
    while (!v.empty() && (v.back()  == ' ' || v.back()  == '\t' || v.back()  == '\r')) v.remove_suffix(1);
    return v;
}

bool is_ident_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_';
}

// What follows `template <...>`, or "" when the line is only the header.
std::string_view after_template_header(std::string_view line) {
    if (!line.starts_with("template")) return line;
    const std::size_t open = line.find('<');
    if (open == std::string_view::npos) return {};
    int depth = 0;
    for (std::size_t i = open; i < line.size(); ++i) {
        if (line[i] == '<') ++depth;
        else if (line[i] == '>') {
            if (--depth == 0) return trim(line.substr(i + 1));
        }
    }
    return {};
}

} // namespace detail

// Namespace-scope names declared directly in `name_space`, which may be nested
// (`acme::widgets`, written as nested blocks or as one `namespace acme::widgets`).
// A name declared `static` has internal linkage and no module can export it, so
// it is left out.
std::vector<std::string> public_names(std::string_view header, std::string_view name_space) {
    const std::string text = strip_noncode(header);
    std::vector<std::string> names;

    int depth = 0;
    // Parenthesis depth, tracked across lines for one reason: a parameter list
    // that spans lines leaves continuation fragments at namespace scope, and
    // taking the identifier before `=` out of one of them exported `location`
    // from `const std::source_location& location = ...`. A declaration starts
    // at paren depth zero; a continuation does not.
    int paren = 0;
    std::vector<std::pair<std::string, int>> namespaces;   // (name, depth inside)
    bool pending_template = false;

    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = text.find('\n', start);
        std::string_view raw = std::string_view(text).substr(
            start, (end == std::string::npos ? text.size() : end) - start);
        start = (end == std::string::npos) ? text.size() + 1 : end + 1;

        std::string_view line = detail::trim(raw);
        if (line.empty()) continue;

        const auto braces = [&](std::string_view v) {
            int d = 0;
            for (char c : v) { if (c == '{') ++d; else if (c == '}') --d; }
            return d;
        };

        if (line.starts_with("namespace ")) {
            std::string_view rest = detail::trim(line.substr(std::string_view("namespace ").size()));
            std::size_t n = 0;
            while (n < rest.size() && (detail::is_ident_char(rest[n]) || rest[n] == ':')) ++n;
            namespaces.emplace_back(std::string(rest.substr(0, n)), depth + 1);
            depth += braces(line);
            continue;
        }

        // ns_stack records the depth INSIDE the namespace, so a declaration at
        // namespace scope sits at exactly that depth -- not one deeper.
        std::string open;
        for (const auto& entry : namespaces) open += (open.empty() ? "" : "::") + entry.first;
        const bool inside = !namespaces.empty() && open == name_space;
        const bool at_scope = inside && depth == namespaces.back().second && paren == 0;

        if (at_scope) {
            std::string_view decl = line;
            if (decl.starts_with("template")) {
                const std::string_view rest = detail::after_template_header(decl);
                if (rest.empty()) { pending_template = true; depth += braces(line); continue; }
                decl = rest;
            }
            const bool eligible = (at_scope || pending_template) && !decl.starts_with("static ");
            pending_template = false;
            if (eligible) {
                std::string name;
                std::size_t name_at = std::string_view::npos;
                auto after_keyword = [&](std::string_view kw) -> std::string_view {
                    if (!decl.starts_with(kw)) return {};
                    std::string_view rest = detail::trim(decl.substr(kw.size()));
                    // An attribute may sit between the keyword and the name:
                    // `class [[nodiscard]] Result final {`. Skipping it is what
                    // makes Result reachable through `import huxerui;`.
                    while (rest.starts_with("[[")) {
                        const std::size_t close = rest.find("]]");
                        if (close == std::string_view::npos) return {};
                        rest = detail::trim(rest.substr(close + 2));
                    }
                    return rest;
                };
                for (std::string_view kw : { "class ", "struct ", "enum class ", "enum struct ", "enum ", "using " }) {
                    const std::string_view rest = after_keyword(kw);
                    if (rest.empty()) continue;
                    std::size_t n = 0;
                    while (n < rest.size() && detail::is_ident_char(rest[n])) ++n;
                    if (n == 0) continue;
                    const std::string_view candidate = rest.substr(0, n);
                    const std::string_view tail = detail::trim(rest.substr(n));
                    const bool declares =
                        kw == "using " ? tail.starts_with("=")
                                       : (tail.starts_with("final") || tail.starts_with(":") ||
                                          tail.starts_with("{") || tail.starts_with(";"));
                    if (declares) {
                        name = std::string(candidate);
                        name_at = static_cast<std::size_t>(candidate.data() - decl.data());
                    }
                    break;
                }
                if (name.empty()) {
                    // A function or a constant: the identifier before `(` or
                    // `=`/`{`. Continuation fragments never reach here -- the
                    // paren-depth guard above kept them out -- so a signature
                    // may span as many lines as it likes.
                    const std::size_t stop = decl.find_first_of("(={");
                    if (stop != std::string_view::npos && stop > 0) {
                        std::size_t e = stop;
                        while (e > 0 && (decl[e - 1] == ' ' || decl[e - 1] == '\t')) --e;
                        std::size_t b = e;
                        while (b > 0 && detail::is_ident_char(decl[b - 1])) --b;
                        if (b < e && !std::isdigit(static_cast<unsigned char>(decl[b]))) {
                            name = std::string(decl.substr(b, e - b));
                            name_at = b;
                        }
                    }
                }
                // An out-of-class member definition sits at namespace scope but
                // is not a namespace-scope name.
                const bool qualified =
                    name_at != std::string_view::npos && name_at >= 2 &&
                    decl[name_at - 1] == ':' && decl[name_at - 2] == ':';
                static constexpr std::string_view kKeywords[] = {
                    "if", "for", "while", "switch", "return", "sizeof", "else", "catch",
                    "operator", "explicit", "friend", "typedef", "namespace", "template",
                    "public", "private", "protected", "virtual", "static", "inline",
                    "constexpr", "consteval", "constinit", "decltype", "requires",
                    "concept", "alignas", "alignof", "throw", "try", "new", "delete",
                    "this", "true", "false", "nullptr", "auto", "void", "struct",
                    "class", "enum", "union", "using", "extern", "export", "import",
                    "module", "do", "case", "default", "break", "continue", "noexcept",
                    // `class Foo\n    final : public Bar {` puts `final` at the
                    // start of a line at namespace scope.
                    "final", "override",
                };
                const bool keyword =
                    std::ranges::find(kKeywords, std::string_view(name)) != std::end(kKeywords);
                if (!name.empty() && !qualified && !keyword && name.front() != '_') {
                    names.push_back(name);
                }
            }
        }

        for (char c : line) { if (c == '(') ++paren; else if (c == ')') --paren; }
        if (paren < 0) paren = 0;

        const int before = depth;
        depth += braces(line);
        if (depth < before) {
            while (!namespaces.empty() && depth < namespaces.back().second) namespaces.pop_back();
        }
    }

    std::ranges::sort(names);
    names.erase(std::ranges::unique(names).begin(), names.end());
    return names;
}

// The macros a header defines, by name and line, apart from an include
// guard's and those the header undefines again, which are its own helpers. A
// module exports no macro, so these are what `import` cannot carry.
std::vector<defined_macro> defined_macros(std::string_view header) {
    std::vector<defined_macro> found;
    std::vector<std::string> undefined;
    std::string guard;
    std::size_t number = 0;
    std::size_t start = 0;
    while (start <= header.size()) {
        const std::size_t end = header.find('\n', start);
        const std::string_view line = detail::trim(header.substr(
            start, (end == std::string_view::npos ? header.size() : end) - start));
        start = end == std::string_view::npos ? header.size() + 1 : end + 1;
        ++number;
        const auto directive = [&](std::string_view name) -> std::string_view {
            if (!line.starts_with("#")) return {};
            const std::string_view rest = detail::trim(line.substr(1));
            if (!rest.starts_with(name)) return {};
            return detail::trim(rest.substr(name.size()));
        };
        if (const std::string_view rest = directive("ifndef"); !rest.empty() && guard.empty()) {
            guard = std::string(rest.substr(0, rest.find_first_of(" \t")));
            continue;
        }
        if (const std::string_view rest = directive("undef"); !rest.empty()) {
            std::size_t n = 0;
            while (n < rest.size() && detail::is_ident_char(rest[n])) ++n;
            undefined.emplace_back(rest.substr(0, n));
            continue;
        }
        const std::string_view rest = directive("define");
        if (rest.empty()) continue;
        std::size_t n = 0;
        while (n < rest.size() && detail::is_ident_char(rest[n])) ++n;
        if (n == 0 || rest.substr(0, n) == guard) continue;
        found.push_back({std::string(rest.substr(0, n)), number});
    }
    std::erase_if(found, [&](const defined_macro& macro) {
        return std::ranges::find(undefined, macro.name) != undefined.end();
    });
    return found;
}

// Whether `text` names `identifier` as a whole token, as a hand-written
// `<module>.macros` unit names each macro it maps.
bool names_identifier(std::string_view text, std::string_view identifier) {
    if (identifier.empty()) return false;
    for (std::size_t at = text.find(identifier); at != std::string_view::npos; at = text.find(identifier, at + 1)) {
        const bool starts = at == 0 || !detail::is_ident_char(text[at - 1]);
        const std::size_t after = at + identifier.size();
        if (starts && (after == text.size() || !detail::is_ident_char(text[after]))) return true;
    }
    return false;
}

// The module a package's generated interface declares: its package identity,
// `<namespace>.<name>`, or the name alone without a namespace. A module name is
// global to a program, and a package identity is unique where packages are
// published, while one C++ namespace may be shared by several libraries. A
// package name may contain `-`, which a module name may not, so it becomes `_`.
std::string package_module_name(std::string_view package_namespace, std::string_view name) {
    std::string module = package_namespace.empty() ? std::string(name)
                                                   : std::string(package_namespace) + "." + std::string(name);
    std::ranges::replace(module, '-', '_');
    return module;
}

namespace detail {

// Published interfaces can come from a different generator version. Ignore
// banners, comments and formatting while keeping adjacent identifiers distinct.
std::string module_declarations(std::string_view source) {
    std::string code;
    bool space = false;
    for (char c : strip_noncode(source)) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            space = true;
            continue;
        }
        if (space && !code.empty() && is_ident_char(code.back()) && is_ident_char(c)) code += ' ';
        code += c;
        space = false;
    }
    return code;
}

} // namespace detail

// The module names a unit re-exports with `export import <name>;`.
std::vector<std::string> reexported_modules(std::string_view module_text) {
    const std::string source = detail::module_declarations(module_text);
    std::vector<std::string> names;
    for (std::size_t at = source.find("export import "); at != std::string_view::npos;
         at = source.find("export import ", at + 1)) {
        if (at && detail::is_ident_char(source[at - 1])) continue;
        std::size_t start = at + std::string_view("export import ").size();
        std::size_t end = start;
        while (end < source.size() && (detail::is_ident_char(source[end]) || source[end] == '.')) ++end;
        if (end > start && end < source.size() && source[end] == ';')
            names.emplace_back(source.substr(start, end - start));
    }
    return names;
}

// The module interface over a library's public headers: the headers in the
// global module fragment, so everything they declare stays attached to the
// global module and keeps its linkage, and a `using` declaration per name. The
// same shape as HuxerUI's own modules/huxerui.cppm, so `import <module>;` and
// `#include` reach the same entities and the library needs no second binary.
// `reexports` names the package's other units under the module's name, such
// as the `<module>.macros` unit the author maps chosen macros to constants in,
// which the interface re-exports.
std::string render_library_module(std::string_view module_name, std::string_view name_space,
                                  std::span<const std::string> includes, std::span<const std::string> names,
                                  std::span<const std::string> reexports, std::string_view banner) {
    std::string out = banner.empty() ?
        "// GENERATED by huxerui.rules from the public headers -- do not edit by hand.\n"
        "//\n"
        "// `import " + std::string(module_name) + ";` and including the headers below "
        "reach the same entities. The mcpp\n"
        "// build rewrites this file when the headers change; to write it yourself, set\n"
        "// `cpp_modules_gen = false` under [package.metadata.huxerui].\n" : std::string(banner);
    out +=
        "\n"
        "module;\n"
        "\n"
        "#include <typeinfo>\n";
    for (const std::string& include : includes) out += "#include <" + include + ">\n";
    out += "\nexport module " + std::string(module_name) + ";\n\nexport import huxerui;\n";
    for (const std::string& unit : reexports) out += "export import " + unit + ";\n";
    out += "\nexport namespace " + std::string(name_space) + " {\n";
    for (const std::string& name : names) out += "    using " + std::string(name_space) + "::" + name + ";\n";
    out += "}\n";
    return out;
}

// The names a checked-in module interface does not export: those of `names`
// with no `using <name_space>::<name>;` in `module_text`.
std::vector<std::string> unexported_names(std::string_view module_text,
                                          std::string_view name_space,
                                          std::span<const std::string> names) {
    const std::string source = detail::module_declarations(module_text);
    std::vector<std::string> missing;
    for (const std::string& name : names) {
        const std::string declaration = "using " + std::string(name_space) + "::" + name + ";";
        if (source.find(declaration) == std::string::npos) missing.push_back(name);
    }
    return missing;
}

// A macro definition, verbatim, continuations included.
//
// The scope macros are lifted out of view.h rather than written twice: a
// translation unit that both imports the module and includes view.h would hit
// an illegal redefinition if the two copies differed by a token.
std::string macro_definition(std::string_view header, std::string_view name) {
    const std::string needle = "#define " + std::string(name);
    std::size_t at = 0;
    while ((at = header.find(needle, at)) != std::string_view::npos) {
        // The name must end here, or `HUXERUI_SCOPE` matches `HUXERUI_SCOPE_END`.
        const std::size_t after = at + needle.size();
        if (after < header.size() && (std::isalnum(static_cast<unsigned char>(header[after])) ||
                                      header[after] == '_')) {
            at = after;
            continue;
        }
        std::size_t end = at;
        while (true) {
            const std::size_t nl = header.find('\n', end);
            if (nl == std::string_view::npos) { end = header.size(); break; }
            std::size_t back = nl;
            while (back > at && (header[back - 1] == ' ' || header[back - 1] == '\t' ||
                                 header[back - 1] == '\r')) --back;
            if (back > at && header[back - 1] == '\\') { end = nl + 1; continue; }
            end = nl;
            break;
        }
        return std::string(header.substr(at, end - at));
    }
    return {};
}

// The `#include <huxerui/...>` list of the umbrella header, in order.
std::vector<std::string> umbrella_includes(std::string_view umbrella) {
    std::vector<std::string> out;
    std::size_t at = 0;
    while ((at = umbrella.find("<huxerui/", at)) != std::string_view::npos) {
        const std::size_t close = umbrella.find('>', at);
        if (close == std::string_view::npos) break;
        out.emplace_back(umbrella.substr(at + 9, close - at - 9));
        at = close;
    }
    return out;
}

} // namespace huxerui::build::support
