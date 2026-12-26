module huxerui.rules;

import std;
import mcpp;
import tomlplusplus;
import huxerui.build.support;

namespace huxerui::rules::detail {

std::string read_text(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

void write_if_changed(const std::filesystem::path& path, const std::string& content) {
    if (std::filesystem::exists(path) && read_text(path) == content) return;
    std::filesystem::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << content;
}

std::string json_escape(std::string_view text) {
    std::string out;
    for (const char c : text) {
        if (c == '"' || c == '\\') out.push_back('\\');
        out.push_back(c);
    }
    return out;
}

namespace {

struct json_value {
    enum class kind { null, boolean, number, string, array, object };
    kind                                             type = kind::null;
    bool                                             flag = false;
    std::string                                      text;
    std::vector<json_value>                          items;
    std::vector<std::pair<std::string, json_value>>  members;

    const json_value* find(std::string_view key) const {
        for (const auto& [name, value] : members)
            if (name == key) return &value;
        return nullptr;
    }

    std::string string_at(std::string_view key) const {
        const json_value* value = find(key);
        return (value != nullptr && value->type == kind::string) ? value->text : std::string{};
    }
};

class json_reader {
public:
    explicit json_reader(std::string_view text) : text_(text) {}

    bool parse(json_value& out) {
        if (!value(out)) return false;
        skip();
        return position_ == text_.size();
    }

private:
    void skip() {
        while (position_ < text_.size() &&
               (text_[position_] == ' ' || text_[position_] == '\t' ||
                text_[position_] == '\n' || text_[position_] == '\r'))
            ++position_;
    }
    bool literal(std::string_view word) {
        if (text_.substr(position_, word.size()) != word) return false;
        position_ += word.size();
        return true;
    }
    static void append_utf8(std::string& out, unsigned code) {
        if (code < 0x80) {
            out.push_back(static_cast<char>(code));
        } else if (code < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (code >> 6)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xE0 | (code >> 12)));
            out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
        }
    }
    bool string(std::string& out) {
        if (position_ >= text_.size() || text_[position_] != '"') return false;
        ++position_;
        while (position_ < text_.size()) {
            const char c = text_[position_++];
            if (c == '"') return true;
            if (c != '\\') { out.push_back(c); continue; }
            if (position_ >= text_.size()) return false;
            const char escaped = text_[position_++];
            switch (escaped) {
                case 'n': out.push_back('\n'); break;
                case 't': out.push_back('\t'); break;
                case 'r': out.push_back('\r'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'u': {
                    if (position_ + 4 > text_.size()) return false;
                    unsigned code = 0;
                    for (int digit = 0; digit < 4; ++digit) {
                        const char h = text_[position_++];
                        code <<= 4;
                        if (h >= '0' && h <= '9') code |= static_cast<unsigned>(h - '0');
                        else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned>(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned>(h - 'A' + 10);
                        else return false;
                    }
                    append_utf8(out, code);
                    break;
                }
                default: out.push_back(escaped); break;
            }
        }
        return false;
    }
    bool value(json_value& out) {
        skip();
        if (position_ >= text_.size()) return false;
        const char c = text_[position_];
        if (c == '{') {
            ++position_;
            out.type = json_value::kind::object;
            skip();
            if (position_ < text_.size() && text_[position_] == '}') { ++position_; return true; }
            while (true) {
                skip();
                std::string key;
                if (!string(key)) return false;
                skip();
                if (position_ >= text_.size() || text_[position_++] != ':') return false;
                json_value member;
                if (!value(member)) return false;
                out.members.emplace_back(std::move(key), std::move(member));
                skip();
                if (position_ >= text_.size()) return false;
                if (text_[position_] == ',') { ++position_; continue; }
                if (text_[position_] == '}') { ++position_; return true; }
                return false;
            }
        }
        if (c == '[') {
            ++position_;
            out.type = json_value::kind::array;
            skip();
            if (position_ < text_.size() && text_[position_] == ']') { ++position_; return true; }
            while (true) {
                json_value item;
                if (!value(item)) return false;
                out.items.push_back(std::move(item));
                skip();
                if (position_ >= text_.size()) return false;
                if (text_[position_] == ',') { ++position_; continue; }
                if (text_[position_] == ']') { ++position_; return true; }
                return false;
            }
        }
        if (c == '"') {
            out.type = json_value::kind::string;
            return string(out.text);
        }
        if (literal("true"))  { out.type = json_value::kind::boolean; out.flag = true;  return true; }
        if (literal("false")) { out.type = json_value::kind::boolean; out.flag = false; return true; }
        if (literal("null"))  { out.type = json_value::kind::null; return true; }
        const std::size_t start = position_;
        while (position_ < text_.size() &&
               (std::string_view("+-.eE0123456789").find(text_[position_]) != std::string_view::npos))
            ++position_;
        if (position_ == start) return false;
        out.type = json_value::kind::number;
        out.text = std::string(text_.substr(start, position_ - start));
        return true;
    }

    std::string_view text_;
    std::size_t      position_ = 0;
};

// graph.json contains the resolved dependencies, but their precedence follows
// the manifest. A dotted package key can be quoted as a single TOML key.
std::size_t declaration_line(const toml::table& manifest, const std::string& key) {
    const auto* dependencies = manifest["dependencies"].as_table();
    if (dependencies) {
        if (const auto* node = dependencies->get(key)) return node->source().begin.line;
        if (const auto node = dependencies->at_path(key)) return node.node()->source().begin.line;
    }
    return std::numeric_limits<std::size_t>::max();
}

bool load_graph(project& app, const toml::table& manifest) {
    const std::string file = mcpp::graph_file();
    if (file.empty()) return true;

    json_value document;
    const std::string text = read_text(file);
    const auto* packages = json_reader(text).parse(document) ? document.find("packages") : nullptr;
    if (!packages) {
        std::cerr << "huxerui.rules: cannot read the resolved graph " << file << "\n";
        return false;
    }

    std::map<std::string, std::size_t> by_canonical;
    std::size_t root_index = packages->items.size();
    for (std::size_t index = 0; index < packages->items.size(); ++index) {
        const json_value& entry = packages->items[index];
        if (const json_value* package = entry.find("package"))
            by_canonical[package->string_at("canonical")] = index;
        const json_value* root = entry.find("root");
        if (root != nullptr && root->flag) root_index = index;
    }
    if (root_index == packages->items.size()) {
        std::cerr << "huxerui.rules: missing root package in " << file << "\n";
        return false;
    }
    app.is_root = true;

    if (const json_value* targets = packages->items[root_index].find("targets")) {
        for (const json_value& target : targets->items) {
            const std::string kind = target.string_at("kind");
            if (kind == "bin" || kind == "app") app.programs.push_back(target.string_at("name"));
            else if (kind == "test") app.has_tests = true;
        }
    }

    if (!app.is_application()) return true;

    // Restore declaration order for each requester before traversing the graph.
    std::map<std::size_t, std::vector<std::pair<std::size_t, std::size_t>>> children;
    std::map<std::size_t, toml::table> manifests;
    for (std::size_t index = 0; index < packages->items.size(); ++index) {
        const json_value* requests = packages->items[index].find("requested_by");
        if (requests == nullptr) continue;
        for (const json_value& request : requests->items) {
            // Only what the produced program links: a build-dependency is a
            // tool or a rule module, not a library of the application.
            if (request.string_at("table") != "[dependencies]") continue;
            const auto requester = by_canonical.find(request.string_at("requester"));
            if (requester == by_canonical.end()) continue;
            const std::size_t parent = requester->second;
            if (parent != root_index && !manifests.contains(parent)) {
                const auto dir = std::filesystem::path(packages->items[parent].string_at("manifest_dir"));
                manifests.emplace(parent, toml::parse_file((dir / "mcpp.toml").string()));
            }
            const auto& owner = parent == root_index ? manifest : manifests.at(parent);
            children[parent].emplace_back(declaration_line(owner, request.string_at("key")), index);
        }
    }
    for (auto& [requester, list] : children) std::ranges::sort(list);

    std::vector<bool> visited(packages->items.size(), false);
    const auto visit = [&](auto&& self, std::size_t index) -> void {
        const auto found = children.find(index);
        if (found == children.end()) return;
        for (const auto& [position, child] : found->second) {
            if (visited[child]) continue;
            visited[child] = true;
            const json_value& entry = packages->items[child];
            const auto* package = entry.find("package");
            const bool local = package && package->string_at("source").starts_with("path+");
            // The SDK supplies builtin resources but has no library metadata.
            std::error_code ec;
            if (local && std::filesystem::equivalent(entry.string_at("manifest_dir"), app.sdk, ec))
                app.local_sdk = true;
            const json_value* metadata = entry.find("metadata");
            const json_value* huxerui = metadata ? metadata->find("huxerui") : nullptr;
            const std::string identity = huxerui ? huxerui->string_at("library") : std::string{};
            if (!identity.empty()) {
                library lib;
                lib.identity = identity;
                lib.root = entry.string_at("manifest_dir");
                lib.local = local;
                lib.id = huxerui->string_at("id");
                lib.states_dist_apk = metadata->find("dist-apk") != nullptr;
                const std::string resources = huxerui->string_at("resources");
                if (!resources.empty())
                    lib.resources = (std::filesystem::path(lib.root) / resources).string();
                lib.resource_namespace = resource_namespace(identity, huxerui->string_at("resource_namespace"));
                app.libraries.push_back(std::move(lib));
            }
            self(self, child);
        }
    };
    visited[root_index] = true;
    visit(visit, root_index);
    return true;
}

// mcpp owns the entry translation units. The resolved graph names targets
// without their main files, so reserve the entries declared by each shell.
void collect_entries(const toml::table* targets, std::vector<std::string>& entries) {
    if (!targets) return;
    for (const auto& [key, target] : *targets) {
        if (auto path = target.at_path("main").value<std::string>())
            entries.push_back(std::filesystem::path(*path).lexically_normal().generic_string());
    }
}

bool read_strings(const toml::node* value, std::string_view name, std::vector<std::string>& out) {
    if (!value) return true;
    const auto* items = value->as_array();
    if (!items || (!items->empty() && !items->is_homogeneous(toml::node_type::string))) {
        std::cerr << "huxerui.rules: " << name << " must be an array of strings\n";
        return false;
    }
    out.clear();
    for (const auto& item : *items) out.push_back(item.value_or(std::string{}));
    return true;
}

} // namespace

std::string staged_target(const std::filesystem::path& stage) {
    json_value package;
    const auto metadata = read_text(stage / "mcpp-package.json");
    return json_reader(metadata).parse(package) ? package.string_at("name") : std::string{};
}

bool load_project(project& app) {
    app.sdk = mcpp::dep_dir("huxerui");
    if (app.sdk.empty()) {
        std::cerr << "huxerui.rules: cannot locate the huxerui dependency\n";
        return false;
    }

    // Dependencies receive no graph and use their own manifest for module and resource settings.
    mcpp::rerun_if_changed("mcpp.toml");
    try {
        const auto manifest = toml::parse_file((std::filesystem::path(mcpp::manifest_dir()) / "mcpp.toml").string());
        const auto package = manifest["package"];
        const auto meta = package["metadata"]["huxerui"];
        app.name = meta["name"].value_or(std::string(mcpp::package_name()));
        app.id = meta["id"].value_or(std::string{});
        app.resources = meta["resources"].value_or(std::string{});
        app.resource_namespace = resource_namespace(meta["library"].value_or(std::string{}),
                                                    meta["resource_namespace"].value_or(std::string{}));
        app.cpp_namespace = meta["namespace"].value_or(std::string{});
        app.module_path = manifest["lib"]["path"].value_or(std::string{});
        app.module_name = huxerui::build::support::package_module_name(
            package["namespace"].value_or(std::string{}), package["name"].value_or(std::string{}));
        if (meta["cpp_modules_gen"] && !meta["cpp_modules_gen"].is_boolean()) {
            std::cerr << "huxerui.rules: cpp_modules_gen must be true or false\n";
            return false;
        }
        app.generate_module = meta["cpp_modules_gen"].value_or(true);
        if (!app.resources.empty() && !is_resource_namespace(app.resource_namespace)) {
            std::cerr << "huxerui.rules: invalid resource_namespace '" << app.resource_namespace
                      << "'; expected a C++ identifier\n";
            return false;
        }
        if (!load_graph(app, manifest)) return false;
        for (const auto& lib : app.libraries) {
            if (!lib.resources.empty() && !is_resource_namespace(lib.resource_namespace)) {
                std::cerr << "huxerui.rules: library " << lib.identity << " has invalid resource_namespace '"
                          << lib.resource_namespace << "'; expected a C++ identifier\n";
                return false;
            }
        }
        if (!app.is_application()) return true;

        collect_entries(manifest["targets"].as_table(), app.entries);
        if (const auto* platforms = manifest["target"].as_table()) {
            for (const auto& [key, platform] : *platforms)
                collect_entries(platform.at_path("targets").as_table(), app.entries);
        }
        // An omitted main uses the conventional entry. Explicit false leaves startup to the platform.
        for (const auto& program : app.programs) {
            if (!manifest["targets"][program]["main"]) {
                app.entries.emplace_back("src/main.cpp");
                break;
            }
        }

        if (std::string_view(mcpp::target_os()) == "ios") {
            const auto sdk = toml::parse_file((std::filesystem::path(app.sdk) / "mcpp.toml").string());
            const auto runtime = sdk["target"]["cfg(os = \"ios\")"]["runtime"];
            if (!read_strings(runtime["frameworks"].node(), "frameworks", app.ios_frameworks)) return false;
        }

        const auto dist = meta["package"];
        if (dist && !dist.is_table()) {
            std::cerr << "huxerui.rules: [package.metadata.huxerui.package] must be a table\n";
            return false;
        }
        app.package.manufacturer = dist["manufacturer"].value_or(std::string{});
        app.package.upgrade_code = dist["upgrade_code"].value_or(std::string{});
        app.package.maintainer = dist["maintainer"].value_or(package["authors"][0].value_or(std::string{}));
        return read_strings(dist["categories"].node(), "categories", app.package.categories) &&
               read_strings(dist["depends"].node(), "depends", app.package.depends);
    } catch (const toml::parse_error& error) {
        std::cerr << "huxerui.rules: " << error << '\n';
        return false;
    }
}

// Both records use the same resolved graph as resource merging and platform deployment.
void write_project_records(const project& app) {
    std::string content = "{\n  \"schema\": 1,\n  \"libraries\": [\n";
    for (std::size_t index = 0; index < app.libraries.size(); ++index) {
        const library& lib = app.libraries[index];
        const std::string root =
            std::filesystem::weakly_canonical(lib.root).generic_string();
        content += "    {\"target\": \"" + json_escape(lib.identity) +
                   "\", \"sourceRoot\": \"" + json_escape(root) + "\"}";
        content += index + 1 < app.libraries.size() ? ",\n" : "\n";
    }
    content += "  ]\n}\n";
    const std::filesystem::path record =
        std::filesystem::path(mcpp::manifest_dir()) / ".huxerui" / "generated" / "libraries.json";
    write_if_changed(record, content);
    // The record is generated metadata a developer may delete with `.huxerui/`;
    // naming it as an input makes the next build run this program and restore it.
    mcpp::rerun_if_changed(record.string().c_str());

    const std::string sdk = std::filesystem::weakly_canonical(app.sdk).generic_string();
    const auto framework = record.parent_path() / "framework.json";
    write_if_changed(framework, "{\n  \"schema\": 1,\n  \"sourceRoot\": \"" + json_escape(sdk) + "\"\n}\n");
    mcpp::rerun_if_changed(framework.string().c_str());
}

} // namespace huxerui::rules::detail
