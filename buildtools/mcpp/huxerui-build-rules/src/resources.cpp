module huxerui.rules;

import std;
import mcpp;
import huxerui.build.support;

namespace huxerui::rules::detail {

namespace {

namespace support = huxerui::build::support;

// Globs track additions and removals, including the first file in a missing
// directory. Registry and Git revisions already participate in the graph key.
void watch_resources(const std::filesystem::path& root, bool allow_external) {
    const auto glob = support::package_watch_glob(std::filesystem::weakly_canonical(mcpp::manifest_dir()),
                                                  std::filesystem::weakly_canonical(root), allow_external);
    if (!glob.empty()) mcpp::rerun_if_changed_glob(glob.c_str());
}

std::vector<std::string> files_below(const std::string& root) {
    std::vector<std::string> out;
    std::error_code ec;
    for (auto it = std::filesystem::recursive_directory_iterator(root, ec);
         it != std::filesystem::recursive_directory_iterator(); ++it) {
        if (it->is_regular_file(ec)) out.push_back(it->path().string());
    }
    std::ranges::sort(out);
    return out;
}

// The payload files hrc writes for one root, relative to a package directory.
// A deployed file has to be a declared output, and a declared output has to be
// named before hrc runs, so the set is predicted from the root by hrc's own
// rule: images keep their path, an SVG becomes `.huxv`, raw files keep theirs.
std::vector<std::string> payloads(const std::string& root, const std::string& ns,
                                  const std::vector<std::string>& files) {
    std::vector<std::string> out;
    for (const std::string& file : files) {
        auto relative = std::filesystem::path(file).lexically_relative(root);
        const std::string directory = relative.begin()->string();
        const std::string kind = directory.substr(0, directory.find('-'));
        if (kind == "images") {
            std::string extension = relative.extension().string();
            std::ranges::transform(extension, extension.begin(), [](char c) {
                return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            });
            if (extension == ".svg") relative.replace_extension(".huxv");
            else if (extension != ".png" && extension != ".jpg" && extension != ".jpeg") continue;
        } else if (kind != "raw") {
            continue;
        }
        out.push_back("huxerui/" + ns + "/" + relative.generic_string());
    }
    return out;
}

// Removing a file leaves no newer input behind. Track the ordered input list as well.
void track_resource_inputs(edge& task, const std::string& directory) {
    std::string list;
    for (const auto& path : task.inputs) list += path + '\n';
    const std::string manifest = directory + "/inputs.txt";
    write_if_changed(manifest, list);
    task.inputs.push_back(manifest);
}

edge builtin_resource_edge(const std::string& hrc, const std::string& source,
                           const std::string& directory) {
    const auto files = files_below(source);
    edge compile{
        .id          = "hrc:builtin",
        .role        = "source",
        .description = "huxerui builtin resources",
        .command     = { hrc, "--root", source, "--output", directory, "--namespace", "huxerui",
                         "--header-name", "huxerui_builtin_resources.h" },
        .inputs      = { hrc },
        .outputs     = { directory + "/include/huxerui_builtin_resources.h",
                         directory + "/package/huxerui/resources.bin" },
    };
    compile.inputs.insert(compile.inputs.end(), files.begin(), files.end());
    for (const auto& payload : payloads(source, "huxerui", files))
        compile.outputs.push_back(directory + "/package/" + payload);
    track_resource_inputs(compile, directory);
    return compile;
}

} // namespace

bool configure_resources(const project& app, bool has_modules, resource_package& result) {
    const bool application = app.is_application();
    if (!application && app.resources.empty()) return true;

    const std::string hrc = mcpp::dep_bin("huxerui-resource-compiler", "hrc");
    if (hrc.empty()) {
        std::cerr << "huxerui.rules: hrc was not provided by the huxerui dependency\n";
        return false;
    }

    const std::string odir = std::string(mcpp::out_dir()) + "/hrc";
    const std::string builtin_src = app.sdk + "/resources";
    const std::string directory = odir + (application ? "/final" : "/own");
    result.directory = directory + "/package";
    auto& package_files = result.files;
    edge merge{
        .id          = application ? "hrc:merge" : "hrc:own",
        .role        = "source",
        .description = "merge huxerui resources",
        .command     = { hrc, "merge", "--output", directory },
        .inputs      = { hrc },
        .outputs     = {},
    };

    if (application && app.local_sdk) watch_resources(builtin_src, true);
    if (application && std::filesystem::is_directory(builtin_src)) {
        const std::string package = odir + "/builtin/package";
        auto compile = builtin_resource_edge(hrc, builtin_src, odir + "/builtin");
        merge.command.insert(merge.command.end(), { "--input", package });
        for (const auto& output : compile.outputs) {
            if (!output.starts_with(package + "/")) continue;
            merge.inputs.push_back(output);
            package_files.push_back(output.substr(package.size() + 1));
        }
        submit(compile);
    }

    const auto add_root = [&](const std::string& source, const std::string& ns) {
        const auto files = files_below(source);
        merge.command.insert(merge.command.end(), { "--root", source, "--namespace", ns });
        merge.inputs.insert(merge.inputs.end(), files.begin(), files.end());
        for (const auto& payload : payloads(source, ns, files)) {
            if (std::ranges::find(package_files, payload) == package_files.end())
                package_files.push_back(payload);
        }
    };
    if (application) {
        for (const library& lib : app.libraries) {
            if (lib.resources.empty()) continue;
            if (lib.local) watch_resources(lib.resources, true);
            if (!std::filesystem::is_directory(lib.resources)) continue;
            add_root(lib.resources, lib.resource_namespace);
        }
    }

    if (!app.resources.empty()) {
        const std::string& ns = app.resource_namespace;
        // Commands run in the build directory and need absolute input paths.
        const std::string source =
            (std::filesystem::path(mcpp::manifest_dir()) / app.resources).string();
        watch_resources(source, app.is_root);
        add_root(source, ns);
        merge.outputs.push_back(directory + "/include/" + ns + "_resources.h");
        mcpp::include_dir((directory + "/include").c_str());
        if (has_modules) {
            // A package written as module units reaches its resources with
            // `import <namespace>.resources;` and needs no header. The unit
            // re-exports the generated accessors: the framework header is
            // included in the global module fragment, so the second inclusion
            // inside `export { }` declares only the package's own names.
            const std::string unit = odir + "/own/module/" + ns + "_resources.cppm";
            write_if_changed(unit,
                "module;\n\n#include <huxerui/resource.h>\n\nexport module " + ns +
                ".resources;\n\nexport {\n#include <" + ns + "_resources.h>\n}\n");
            mcpp::source(unit.c_str());
        }
    }

    track_resource_inputs(merge, directory);
    if (!application || !std::filesystem::is_directory(builtin_src))
        package_files.push_back("huxerui/resources.bin");
    for (const std::string& file : package_files)
        merge.outputs.push_back(result.directory + "/" + file);
    submit(merge);
    return true;
}

} // namespace huxerui::rules::detail

namespace huxerui::rules {

bool builtin_resources() {
    const std::string hrc = mcpp::dep_bin("huxerui-resource-compiler", "hrc");
    if (hrc.empty()) {
        std::cerr << "huxerui.rules: hrc was not provided -- the `huxerui` "
                     "dependency must carry tools = [\"hrc\"]\n";
        return false;
    }
    const std::string odir = std::string(mcpp::out_dir()) + "/hrc";
    const std::string src  = std::string(mcpp::manifest_dir()) + "/resources";

    detail::watch_resources(src, false);
    const detail::edge e = detail::builtin_resource_edge(hrc, src, odir + "/builtin");
    mcpp::include_dir((odir + "/builtin/include").c_str());
    detail::submit(e);
    return true;
}

} // namespace huxerui::rules
