module huxerui.rules;

import std;
import mcpp;

namespace huxerui::rules::detail {

namespace {

void deploy(const resource_package& package, const std::string& prefix) {
    for (const auto& file : package.files) {
        std::string directory = std::filesystem::path(file).parent_path().generic_string();
        if (!prefix.empty()) directory = prefix + "/" + directory;
        mcpp::deploy((package.directory + "/" + file).c_str(), directory.c_str());
    }
}

void configure_macos(const project& app, const resource_package& package) {
    const auto odir = std::string(mcpp::out_dir()) + "/hrc";
    const std::filesystem::path shell =
        std::filesystem::path(mcpp::manifest_dir()) / "platform" / "macos";
    for (const std::string& program : app.programs) {
        const std::string bundle = "${mcpp.bin_dir}/" + program + ".app/Contents";
        const auto copy = [&](const std::string& id, const std::string& from, const std::string& to) {
            submit(edge{
                .id          = "bundle:" + program + ":" + id,
                .role        = "artifact",
                .description = "macOS application bundle " + program + ".app: " + id,
                .command     = { "${mcpp.self}", "stage", "--verify", "content", "--output", to, from },
                .inputs      = { from },
                .outputs     = { to },
            });
        };
        copy("program", "${mcpp.target_file:" + program + "}", bundle + "/MacOS/" + program);
        for (std::size_t index = 0; index < package.files.size(); ++index)
            copy("package-" + std::to_string(index), package.directory + "/" + package.files[index],
                 bundle + "/Resources/HuxerUI/" + package.files[index]);

        const std::filesystem::path plist_template = shell / "Info.plist.in";
        if (std::filesystem::exists(plist_template)) {
            std::string plist = read_text(plist_template);
            const auto replace = [&](std::string_view token, std::string_view value) {
                for (std::size_t at = plist.find(token); at != std::string::npos;
                     at = plist.find(token, at + value.size()))
                    plist.replace(at, token.size(), value);
            };
            replace("${MACOSX_BUNDLE_EXECUTABLE_NAME}", program);
            replace("${MACOSX_BUNDLE_SHORT_VERSION_STRING}", mcpp::package_version());
            replace("${MACOSX_BUNDLE_BUNDLE_VERSION}", mcpp::package_version());
            const std::string rendered = odir + "/bundle/" + program + "/Info.plist";
            write_if_changed(rendered, plist);
            mcpp::rerun_if_changed(plist_template.string().c_str());
            copy("info-plist", rendered, bundle + "/Info.plist");
        } else {
            // A bundle without Info.plist has no identifier, and AppKit services refuse to start in it.
            mcpp::warning(("huxerui.rules: " + plist_template.string() +
                           " is missing; the macOS bundle will have no Info.plist").c_str());
        }
        const std::filesystem::path icon = shell / "AppIcon.icns";
        if (std::filesystem::exists(icon))
            copy("icon", icon.generic_string(), bundle + "/Resources/AppIcon.icns");
    }
}

void configure_ios(const project& app, const resource_package& package) {
    // The Xcode shell supplies the entry. Package the rest of the linked objects into one archive.
    const auto odir = std::string(mcpp::out_dir()) + "/hrc";
    for (const std::string& program : app.programs) {
        const std::string core = "huxerui-ios/" + program;
        deploy(package, core + "/resources/package");
        const std::string directory = "${mcpp.bin_dir}/" + core;
        const std::string archive = directory + "/lib" + program + "_huxerui.a";
        const std::string linked = "${mcpp.target_file:" + program + "}";
        // The frameworks are known now; the archive's absolute path is known only where the action runs.
        std::string tail;
        for (const std::string& framework : app.ios_frameworks) tail += "-framework " + framework + "\n";
        tail += "-weak_framework UniformTypeIdentifiers\n";
        const std::string link_tail = odir + "/ios/" + program + "/link-tail.rsp";
        write_if_changed(link_tail, tail);
        // The shell compiles its own entry, so the program's `platform/ios/App/main.mm` stays out of the core.
        // mcpp files the root package's objects flat, as `obj/main.o`, unless two of its sources share a name,
        // and below their directories otherwise; both places are left out.
        const std::string script =
            "set -e; mkdir -p '" + directory + "'; rm -f '" + archive + "'; "
            "find obj -name '*.o' ! -path '*platform/ios/App/*' ! -path 'obj/main.o' -print0 | "
            "xargs -0 libtool -static -o '" + archive +
            "'; core=$(cd '" + directory + "' && pwd); "
            "{ printf '%s\\n\"%s\"\\n' -force_load \"$core/lib" + program + "_huxerui.a\"; cat '" + link_tail +
            "'; } > '" + directory + "/link.rsp'";
        submit(edge{
            .id          = "ios-core:" + program,
            .role        = "artifact",
            .description = "iOS application core " + program,
            .command     = { "/bin/sh", "-c", script },
            .inputs      = { linked, link_tail },
            .outputs     = { archive, directory + "/link.rsp" },
        });
    }
}

} // namespace

void configure_application(const project& app, const resource_package& package) {
    const std::string_view os = mcpp::target_os();
    if (os == "macos" || os == "ios") {
        deploy(package, "HuxerUI");
        // Test graphs omit program link units, so target_file is unavailable.
        if (app.has_tests) return;
        if (os == "macos") configure_macos(app, package);
        else configure_ios(app, package);
    } else if (os == "emscripten") {
        mcpp::link_flag("--preload-file");
        mcpp::link_flag((package.directory + "@/").c_str());
    } else if (std::string_view(mcpp::target_env()) == "android") {
        deploy(package, {});
    } else {
        for (const auto& program : app.programs) deploy(package, program + ".resources");
    }
}

} // namespace huxerui::rules::detail
