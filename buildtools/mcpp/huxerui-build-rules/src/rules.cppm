export module huxerui.rules;

import std;
import mcpp;

#include "metadata.h"

export namespace huxerui::rules {

/// Per-build source selection. Static settings belong in mcpp.toml.
struct options {
    /// Paths relative to the package. An empty list discovers .cpp and .cppm files under src/.
    std::vector<std::string> sources;

    /// Transform composable definitions with hcg before compilation.
    bool codegen = true;
};

/// Configure the current application or library. Returns false on a configuration error.
bool configure(options opt = {});

/// Compile HuxerUI's private resource header for the framework build.
bool builtin_resources();

} // namespace huxerui::rules

namespace huxerui::rules::detail {

struct library {
    std::string identity;
    std::string root;
    std::string resources;
    std::string resource_namespace;
    std::string id;
    bool local = false;
    // Explicit dist-apk metadata replaces Android shell inference.
    bool states_dist_apk = false;
};

struct package_options {
    std::vector<std::string> categories = {"Utility"};
    std::string maintainer;
    std::vector<std::string> depends;
    std::string manufacturer;
    std::string upgrade_code;
};

struct project {
    std::string sdk;
    std::string name;
    std::string id;
    std::string resources;
    std::string resource_namespace;
    std::string module_path;
    std::string module_name;
    std::string cpp_namespace;
    bool generate_module = true;
    package_options package;

    // Only the root receives the resolved dependency graph from mcpp.
    bool is_root = false;
    bool local_sdk = false;
    bool has_tests = false;
    std::vector<std::string> programs;
    std::vector<std::string> entries;
    std::vector<std::string> ios_frameworks;
    std::vector<library> libraries;  // Depth-first in declaration order, each library once.

    bool is_application() const {
        return is_root && !programs.empty();
    }
};

struct resource_package {
    std::string directory;
    std::vector<std::string> files;
};

struct edge {
    std::string id;
    std::string role;
    std::string description;
    std::vector<std::string> command;
    std::vector<std::string> inputs;
    std::vector<std::string> outputs;
    // mcpp resolves module dependencies before hcg writes the generated unit.
    std::string provides;
    std::vector<std::string> imports;
};

std::string read_text(const std::filesystem::path& path);

void write_if_changed(const std::filesystem::path& path, const std::string& content);

std::string json_escape(std::string_view text);

std::string staged_target(const std::filesystem::path& stage);

bool load_project(project& app);

void write_project_records(const project& app);

bool configure_sources(const project& app, const options& opt, bool& has_modules);

bool configure_resources(const project& app, bool has_modules, resource_package& package);

void configure_application(const project& app, const resource_package& package);

bool configure_packages(const project& app);

void submit(const edge& e) {
    mcpp::action a;
    a.id          = e.id.c_str();
    a.role        = e.role.c_str();
    a.description = e.description.c_str();
    for (const std::string& c : e.command) a.arg(c.c_str());
    for (const std::string& i : e.inputs)  a.input(i.c_str());
    for (const std::string& o : e.outputs) a.output(o.c_str());
    if (!e.provides.empty()) a.provides(e.provides.c_str());
    for (const std::string& i : e.imports) a.imports(i.c_str());
    a.submit();
}

} // namespace huxerui::rules::detail

namespace huxerui::rules {

bool configure(options opt) {
    detail::project app;
    if (!detail::load_project(app)) return false;

    bool has_modules = false;
    if (!detail::configure_sources(app, opt, has_modules)) return false;

    detail::resource_package package;
    if (!detail::configure_resources(app, has_modules, package)) return false;
    if (!app.is_application()) return true;

    detail::write_project_records(app);
    detail::configure_application(app, package);
    return detail::configure_packages(app);
}

} // namespace huxerui::rules
