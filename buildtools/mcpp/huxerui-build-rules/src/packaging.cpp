module huxerui.rules;

import std;
import mcpp;
import mcpp.dist.appimage;
import mcpp.dist.deb;
import mcpp.dist.rpm;
import mcpp.dist.wix;
import mcpp.dist.apple;
import mcpp.dist.web;
import mcpp.dist.apk;

namespace huxerui::rules::detail {

namespace {

std::string shell_file(std::string_view platform, std::string_view file) {
    const std::filesystem::path path = std::filesystem::path(mcpp::manifest_dir()) / "platform" / platform / file;
    return std::filesystem::exists(path) ? path.string() : std::string{};
}

bool configure_linux(const project& app, const std::string& program) {
    const std::string icon = shell_file("linux", "package/" + program + ".svg");
    mcpp::dist::appimage::options image;
    image.target     = program;
    image.app_name   = app.name;
    image.categories = app.package.categories;
    image.terminal   = false;
    image.icon       = icon;
    if (!mcpp::dist::appimage::generate(image)) return false;

    mcpp::dist::linux_package::options package;
    package.target     = program;
    package.app_name   = app.name;
    package.categories = app.package.categories;
    package.terminal   = false;
    package.icon       = icon;
    package.maintainer = app.package.maintainer;
    package.depends    = app.package.depends;
    return mcpp::dist::deb::generate(package) && mcpp::dist::rpm::generate(package);
}

// The DNS namespace CMake's string(UUID ...) uses for the same name.
constexpr std::string_view uuid_namespace = "6ba7b810-9dad-11d1-80b4-00c04fd430c8";

// WiX harvests the whole directory. Keep mcpp's package metadata out of the MSI and use
// the shell's basename for both the shortcut target and its adjacent resource directory.
void stage_windows_application(const std::filesystem::path& source, const std::filesystem::path& destination,
                               const std::string& program, const std::string& target) {
    namespace fs = std::filesystem;
    auto files = mcpp::dist::wix::staged_files_for(source.string(), program);
    files.emplace_back((source / (program + ".exe")).string(), target + ".exe");
    const std::string resources = program + ".resources/";
    fs::remove_all(destination);
    for (const auto& [path, name] : files) {
        if (name == "mcpp-package.json") continue;
        if (name.starts_with("../"))
            throw std::runtime_error("HuxerUI Windows package file escapes its stage: " + path);
        const auto file = destination / (name.starts_with(resources) ? target + name.substr(program.size()) : name);
        fs::create_directories(file.parent_path());
        std::error_code error;
        fs::create_hard_link(path, file, error);
        if (error) fs::copy_file(path, file);
    }
}

bool submit_windows_setup(mcpp::dist::wix::options& installer, const std::string& id,
                          const std::filesystem::path& shell, const std::filesystem::path& stage) {
    namespace wix = mcpp::dist::wix;
    namespace fs = std::filesystem;
    const auto version = wix::msi_version_from(mcpp::package_version());
    if (id.empty() || !version.ok) {
        std::cerr << "HuxerUI Windows setup requires an application id and a numeric version\n";
        return false;
    }
    const fs::path app = mcpp::pack_stage_dir();
    const fs::path out = installer.out_dir;
    const fs::path icon = shell.parent_path() / "app.ico";
    // The installer manifest and both WiX templates receive the same target name at shell creation.
    const auto target = staged_target(stage);
    if (target.empty() || fs::path(target).has_parent_path() || app.empty() || out.empty()) {
        std::cerr << "HuxerUI Windows setup requires a staged installer. Run huxerui package windows.\n";
        return false;
    }
    const auto bootstrapper = target + "-Installer";
    const auto exe = stage / (bootstrapper + ".exe");
    // WiX can harvest an empty directory without failing. Require the staged program before binding it.
    for (const auto& path : {app / (installer.target + ".exe"), icon, exe, stage / "mbanative.dll",
                             stage / (bootstrapper + ".resources/huxerui/resources.bin")}) {
        if (!fs::is_regular_file(path)) {
            std::cerr << "HuxerUI Windows setup is missing " << path << "\n";
            return false;
        }
    }
    const std::vector<std::pair<std::string, std::string>> tokens{
        {"HUXERUI_WINDOWS_PROJECT_VERSION", version.text},
        {"HUXERUI_WINDOWS_MSI_UPGRADE_CODE", installer.upgrade_code},
        {"HUXERUI_WINDOWS_BUNDLE_UPGRADE_CODE", name_uuid(uuid_namespace, id + ".bundle")},
    };
    const auto render = [&](const std::string& name, std::string& output) {
        const fs::path source = shell / (name + ".in");
        mcpp::rerun_if_changed(source.string().c_str());
        output = (out / name).string();
        std::string error;
        const auto xml = render_at_tokens(read_text(source), tokens, error);
        if (xml.empty() || !wix::write_if_different(output, xml)) {
            std::cerr << "HuxerUI cannot render " << source << ": " << error << "\n";
            return false;
        }
        return true;
    };
    if (!render("Package.wxs", installer.wxs) || !render("Bundle.wxs", installer.bundle_wxs)) return false;

    // Burn references the same payload group as the CMake shell. Its inputs live outside the MSI.
    const auto payloads = out / "installer-payloads.wxs";
    std::string xml = "<Wix xmlns=\"http://wixtoolset.org/schemas/v4/wxs\"><Fragment>\n"
                      "<PayloadGroup Id=\"HuxerUIInstallerPayloads\">\n";
    installer.inputs = {icon.string(), (app / (installer.target + ".exe")).string()};
    installer.bundle_inputs = {exe.string(), icon.string(), payloads.string()};
    for (auto [source, name] : wix::staged_files_for(stage.string(), bootstrapper)) {
        if (name == "mcpp-package.json") continue;
        std::ranges::replace(name, '/', '\\');
        xml += "<Payload SourceFile=\"" + wix::xml_escape(source) + "\" Name=\"" + wix::xml_escape(name) + "\" />\n";
        installer.bundle_inputs.push_back(source);
    }
    if (!wix::write_if_different(payloads.string(), xml + "</PayloadGroup></Fragment></Wix>\n")) {
        std::cerr << "HuxerUI cannot write " << payloads << "\n";
        return false;
    }

    installer.output = (out / (target + ".msi")).string();
    auto plan = wix::plan_for(installer);
    if (!plan) return true;
    const auto application = out / "wix-application";
    stage_windows_application(app, application, installer.target, target);
    const auto project = "Project=" + shell.parent_path().string();
    plan.argv.insert(plan.argv.end(), {"-bindpath", project, "-bindpath", "Application=" + application.string()});
    plan.bundle_argv.insert(plan.bundle_argv.end(), {payloads.string(), "-bindpath", project,
        "-bindpath", "Installer=" + stage.string(), "-bindpath", "Package=" + out.string()});
    return wix::submit(plan);
}

bool plan_windows_installer(mcpp::dist::wix::options& installer, const project& app) {
    namespace fs = std::filesystem;
    const std::string_view format = mcpp::pack_format();

    const fs::path root = mcpp::manifest_dir();
    const fs::path shell = root / "platform/windows/package";
    const fs::path manifest = shell / "mcpp.toml.in";
    mcpp::rerun_if_changed_glob("platform/windows/package/mcpp.toml.in");
    if (!fs::is_regular_file(manifest) || (!format.empty() && format != "setup"))
        return mcpp::dist::wix::generate(installer);

    const fs::path project = root / ".huxerui/installer";
    if (format == "setup") {
        mcpp::provides_pack_format("setup");
        return submit_windows_setup(installer, app.id, shell, project / "target/dist/installer-stage");
    }

    // Resolve the installer's SDK from the application graph, including registry and local path dependencies.
    const fs::path build = shell / "build.mcpp";
    const fs::path icon = shell.parent_path() / "app.ico";
    mcpp::rerun_if_changed(manifest.string().c_str());
    mcpp::rerun_if_changed(build.string().c_str());
    mcpp::rerun_if_changed(icon.string().c_str());
    std::string error;
    const auto dependency = json_escape(fs::weakly_canonical(app.sdk).generic_string());
    const auto package = render_at_tokens(read_text(manifest),
        {{"HUXERUI_HOME", dependency}, {"HUXERUI_WINDOWS_PROJECT_VERSION", mcpp::package_version()}}, error);
    if (!error.empty() || package.empty() || !fs::is_regular_file(build)) {
        std::cerr << "HuxerUI cannot configure the Windows installer in " << shell << ": " << error << "\n";
        return false;
    }
    write_if_changed(project / "mcpp.toml", package);
    write_if_changed(project / "build.mcpp", read_text(build));
    if (fs::is_regular_file(icon)) {
        write_if_changed(project / "app.ico", read_text(icon));
        mcpp::rerun_if_changed((project / "app.ico").string().c_str());
    } else if (package.find("icon = \"app.ico\"") != std::string::npos) {
        std::cerr << "HuxerUI Windows setup is missing " << icon << "\n";
        return false;
    }
    mcpp::rerun_if_changed((project / "mcpp.toml").string().c_str());
    mcpp::rerun_if_changed((project / "build.mcpp").string().c_str());
    return mcpp::dist::wix::generate(installer);
}

bool configure_windows(const project& app, const std::string& program) {
    std::string upgrade_code = app.package.upgrade_code;
    if (upgrade_code.empty() && !app.id.empty())
        upgrade_code = name_uuid(uuid_namespace, app.id + ".msi");
    if (!upgrade_code.empty() && !is_upgrade_code(upgrade_code)) {
        std::cerr << "huxerui.rules: package.upgrade_code must be a GUID (8-4-4-4-12 hex digits); got '"
                  << upgrade_code << "'\n";
        return false;
    }
    std::string maker = app.package.manufacturer;
    if (maker.empty()) maker = std::string(mcpp::package_namespace());
    if (maker.empty()) maker = std::string(mcpp::package_name());
    mcpp::dist::wix::options installer;
    installer.target       = program;
    installer.product_name = app.name;
    installer.manufacturer = maker;
    installer.upgrade_code = upgrade_code;
    return plan_windows_installer(installer, app);
}

bool configure_apple(const project& app, const std::string& program) {
    const std::string_view os = mcpp::target_os();
    mcpp::dist::apple::options bundle;
    bundle.target    = program;
    bundle.app_name  = app.name;
    bundle.bundle_id = app.id;
    if (os == "macos") bundle.icon = shell_file("macos", "AppIcon.icns");
    if (os == "ios") {
        // A library's Swift package reaches the application through the Xcode shell, which adds it as a local
        // package. Without the shell nothing compiles it: rules-swift compiles only the Swift sources a package
        // names in its own manifest, and a build program cannot add one.
        for (const library& lib : app.libraries) {
            std::error_code error;
            const std::filesystem::path platform = std::filesystem::path(lib.root) / "platform" / "ios";
            for (std::filesystem::recursive_directory_iterator entry(platform, error), end;
                 !error && entry != end; entry.increment(error)) {
                if (entry->path().filename() != "Package.swift") continue;
                mcpp::warning(("huxerui.rules: the library " + lib.identity + " has the Swift package " +
                               entry->path().parent_path().generic_string() + ", which only the Xcode shell "
                               "builds; this package of the application does not include it").c_str());
                break;
            }
        }
    }
    return mcpp::dist::apple::generate(bundle);
}

bool configure_web(const project& app, const std::string& program) {
    // The shell's page, rendered with the values the CMake integration gives
    // it; dist-web copies it beside the module as the package's entry.
    const std::string page = shell_file("web", "index.html.in");
    mcpp::dist::web::options web;
    web.target = program;
    web.title  = app.name;
    if (!page.empty()) {
        const std::string directory = std::string(mcpp::out_dir()) + "/huxerui-web";
        std::vector<std::pair<std::string, std::string>> values{
            {"HUXERUI_WEB_MODULE_FILE", program + ".js"},
            {"HUXERUI_WEB_STORAGE_KEY", app.id.empty() ? program : app.id},
        };
        for (const auto& [token, file] : {std::pair{"HUXERUI_WEB_FAVICON_FILE", "favicon.svg"},
                                          std::pair{"HUXERUI_WEB_APPLE_TOUCH_ICON_FILE", "apple-touch-icon.png"}}) {
            const std::string source = shell_file("web", file);
            const std::string staged = program + "." + file;
            values.emplace_back(token, staged);
            if (source.empty()) continue;
            const std::string copy = directory + "/" + staged;
            write_if_changed(copy, read_text(source));
            mcpp::rerun_if_changed(source.c_str());
            mcpp::deploy(copy.c_str(), ".");
        }
        std::string error;
        const std::string rendered = render_at_tokens(read_text(page), values, error);
        if (!error.empty()) {
            std::cerr << "huxerui.rules: " << page << ": " << error << "\n";
            return false;
        }
        web.template_file = directory + "/" + program + ".index.html.in";
        write_if_changed(web.template_file, rendered);
        mcpp::rerun_if_changed(page.c_str());
        // The CMake build lays the page beside the module under the program's name, where `huxerui run web
        // --watch` serves it from; so does this one. mcpp pack stages it with the module, so a web package
        // carries it beside dist-web's `index.html`.
        const std::string beside = directory + "/" + program + ".html";
        write_if_changed(beside, rendered);
        mcpp::deploy(beside.c_str(), ".");
    }
    return mcpp::dist::web::generate(web);
}

// The Android application shell the CMake integration's Gradle template holds:
// an Application that loads the program's library and an Activity on the
// framework's. The framework's own Java host and manifest entries arrive through
// `[package.metadata.dist-apk]` in its manifest, which dist-apk reads from the
// resolved graph.
void write_android_shell(const std::string& program, const project& app, mcpp::dist::apk::options& apk) {
    std::string path = app.id;
    std::ranges::replace(path, '.', '/');
    const std::string root = std::string(mcpp::out_dir()) + "/android";
    write_if_changed(root + "/java/" + path + "/MainApplication.java",
        "package " + app.id + ";\n\nimport android.app.Application;\nimport android.content.Context;\n\n"
        "public final class MainApplication extends Application {\n"
        "    @Override\n"
        "    protected void attachBaseContext(Context base) {\n"
        "        super.attachBaseContext(base);\n"
        "        System.loadLibrary(\"" + program + "\");\n"
        "    }\n"
        "}\n");
    write_if_changed(root + "/java/" + path + "/MainActivity.java",
        "package " + app.id + ";\n\nimport org.huxerui.HuxerUIActivity;\n\n"
        "public final class MainActivity extends HuxerUIActivity {\n}\n");
    write_if_changed(root + "/AndroidManifest.xml.in",
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
        "<manifest xmlns:android=\"http://schemas.android.com/apk/res/android\"\n"
        "    package=\"{{application_id}}\"\n"
        "    android:versionCode=\"{{version_code}}\"\n"
        "    android:versionName=\"{{version_name}}\">\n"
        "    <uses-sdk android:minSdkVersion=\"{{min_sdk}}\" android:targetSdkVersion=\"{{target_sdk}}\" />\n"
        "    <application\n"
        "        android:name=\".MainApplication\"\n"
        "        android:label=\"{{label}}\"\n"
        "        android:supportsRtl=\"true\"\n"
        "        android:theme=\"@android:style/Theme.Material.Light.NoActionBar\">\n"
        "        <activity\n"
        "            android:name=\"{{activity}}\"\n"
        "            android:configChanges=\"orientation|screenSize|smallestScreenSize|screenLayout|uiMode\"\n"
        "            android:exported=\"true\"\n"
        "            android:windowSoftInputMode=\"adjustResize\">\n"
        "            <intent-filter>\n"
        "                <action android:name=\"android.intent.action.MAIN\" />\n"
        "                <category android:name=\"android.intent.category.LAUNCHER\" />\n"
        "            </intent-filter>\n"
        "        </activity>\n"
        "    </application>\n"
        "</manifest>\n");
    apk.java_sources      = {root + "/java"};
    apk.activity          = app.id + ".MainActivity";
    apk.manifest_template = root + "/AndroidManifest.xml.in";
}

// What a library's Android platform package contributes to a package without the Gradle shell, inferred from the
// standard layout of a Gradle library module at `platform/android`: Java sources, the manifest, resources and
// assets under `src/main`, under the package its identity names, which is the namespace the CLI gives that module.
// A library that states `[package.metadata.dist-apk]` is not inferred: dist-apk reads that table from the graph,
// and it replaces the inference as a whole.
std::vector<mcpp::dist::apk::library> android_library_contributions(const project& app) {
    std::vector<mcpp::dist::apk::library> out;
    for (const library& lib : app.libraries) {
        if (lib.states_dist_apk) continue;
        const std::filesystem::path main = std::filesystem::path(lib.root) / "platform" / "android" / "src" / "main";
        if (!std::filesystem::is_directory(main)) continue;
        mcpp::dist::apk::library contribution;
        const auto existing = [&](const char* name) {
            const std::filesystem::path path = main / name;
            return std::filesystem::exists(path) ? path.generic_string() : std::string{};
        };
        contribution.resources = existing("res");
        contribution.manifest  = existing("AndroidManifest.xml");
        contribution.assets    = existing("assets");
        if (const std::string java = existing("java"); !java.empty()) contribution.java_sources = {java};
        if (const std::string kotlin = existing("kotlin"); !kotlin.empty()) contribution.kotlin_sources = {kotlin};
        if (contribution.resources.empty() && contribution.manifest.empty() && contribution.assets.empty() &&
            contribution.java_sources.empty() && contribution.kotlin_sources.empty())
            continue;
        if (!contribution.resources.empty()) {
            if (lib.id.empty()) {
                mcpp::warning(("huxerui.rules: the library " + lib.identity + " has Android resources but no `id` "
                               "under [package.metadata.huxerui], which names the package they link under; "
                               "its resources are not packaged").c_str());
                contribution.resources.clear();
            }
        }
        contribution.package = lib.id;
        out.push_back(std::move(contribution));
    }
    return out;
}

bool configure_android(const project& app, const std::string& program) {
    if (app.id.empty()) {
        mcpp::warning("huxerui.rules: an Android package needs the application identifier; "
                      "state `id` under [package.metadata.huxerui] to pack one");
        return true;
    }
    mcpp::dist::apk::options apk;
    apk.target         = program;
    apk.application_id = app.id;
    apk.label          = app.name;
    // The graph lists requesters before the libraries they depend on, the order of precedence dist-apk takes.
    apk.libraries      = android_library_contributions(app);
    write_android_shell(program, app, apk);
    return mcpp::dist::apk::generate(apk);
}

} // namespace

bool configure_packages(const project& app) {
    const std::string_view os = mcpp::target_os();
    const auto programs = [&](auto configure) {
        for (const auto& program : app.programs) {
            if (!configure(app, program)) return false;
        }
        return true;
    };
    // Android also targets Linux. Check the environment first.
    if (std::string_view(mcpp::target_env()) == "android") return programs(configure_android);
    if (os == "linux") return programs(configure_linux);
    if (os == "windows") return programs(configure_windows);
    if (os == "macos" || os == "ios") return programs(configure_apple);
    if (os == "emscripten") return programs(configure_web);
    return true;
}

} // namespace huxerui::rules::detail
