#include "support.h"

#include <set>

#include "library_package.h"
#include "prompt.h"
#include "toolchain.h"

using namespace huxerui::cli::test;

namespace {

/// Every table header of a manifest, once each: TOML refuses a table declared twice.
void RequireUniqueTables(const std::string& manifest) {
  std::set<std::string> tables;
  std::istringstream lines(manifest);
  for (std::string line; std::getline(lines, line);) {
    if (line.starts_with('[') && !line.starts_with("[[")) {
      INFO(line);
      REQUIRE(tables.insert(line).second);
    }
  }
}

} // namespace

TEST_CASE("HuxerUICliRendersEmbeddedTemplatePathsAndContents") {
  const auto context = huxerui::cli::MakeProjectTemplateContext("Sample-App", "dev.example.sample");
  REQUIRE_THROWS_WITH(
      huxerui::cli::RenderTemplateTree("project/library", context),
      Catch::Matchers::ContainsSubstring("HuxerUI CLI template contains an unresolved replacement: @LIBRARY_")
  );
  REQUIRE_THROWS_WITH(
      huxerui::cli::RenderTemplateTree("missing/templates", context),
      "HuxerUI CLI template directory is missing: missing/templates"
  );

}

TEST_CASE("HuxerUICliResolvesCreateSelections") {
  using huxerui::cli::BuildSystem;
  using huxerui::cli::ProjectKind;
  using huxerui::cli::SourceStyle;
  using Systems = std::vector<BuildSystem>;
  const auto resolve = [](ProjectKind kind, Systems systems) {
    return huxerui::cli::ResolveCreateSelection(kind, systems);
  };

  auto selection = resolve(ProjectKind::App, {});
  REQUIRE(selection.style == SourceStyle::Headers);
  REQUIRE(selection.build_systems == Systems{BuildSystem::CMake});
  selection = resolve(ProjectKind::Library, {});
  REQUIRE(selection.style == SourceStyle::Headers);
  REQUIRE(selection.build_systems == Systems{BuildSystem::CMake, BuildSystem::Mcpp});
  // mcpp alone is C++ modules, for an application and a library alike.
  for (const ProjectKind kind : {ProjectKind::App, ProjectKind::Library}) {
    selection = resolve(kind, {BuildSystem::Mcpp});
    REQUIRE(selection.style == SourceStyle::Modules);
    REQUIRE(selection.build_systems == Systems{BuildSystem::Mcpp});
  }
  selection = resolve(ProjectKind::App, {BuildSystem::Mcpp, BuildSystem::CMake, BuildSystem::Mcpp});
  REQUIRE(selection.style == SourceStyle::Headers);
  REQUIRE(selection.build_systems == Systems{BuildSystem::CMake, BuildSystem::Mcpp});
  selection = resolve(ProjectKind::Library, {BuildSystem::CMake});
  REQUIRE(selection.style == SourceStyle::Headers);
  REQUIRE(selection.build_systems == Systems{BuildSystem::CMake});
}

TEST_CASE("HuxerUICliCreatesModulesApplications") {
  TemporaryDirectory temporary;
  const Invocation invocation =
      Invoke(temporary.Path(), {"create", "app", "Sample-App", "--build-system", "mcpp", "--agent", "none"});

  REQUIRE(invocation.result == 0);
  REQUIRE(invocation.output.find("Style: modules\nBuild systems: mcpp\n") != std::string::npos);
  REQUIRE(invocation.output.find("Command: huxerui create app Sample-App --build-system mcpp "
                                 "--platform ") != std::string::npos);
  const std::filesystem::path project = temporary.Path() / "Sample-App";
  REQUIRE(std::filesystem::is_regular_file(project / "mcpp.toml"));
  REQUIRE(std::filesystem::is_regular_file(project / "build.mcpp"));
  REQUIRE_FALSE(std::filesystem::exists(project / "CMakeLists.txt"));
  // The page is a module interface unit; the process entry belongs to each platform's shell.
  REQUIRE(Read(project / "src/app.cppm").find("export module app;") != std::string::npos);
  REQUIRE(Read(project / "src/app.cppm").find("\n#include") == std::string::npos);
  REQUIRE_FALSE(std::filesystem::exists(project / "src/main.cpp"));
  for (const std::string_view id : {"linux", "windows", "macos"}) {
    const std::string entry = Read(project / "platform" / id / "main.cpp");
    REQUIRE(entry.find("import huxerui;") != std::string::npos);
    REQUIRE(entry.find("#include") == std::string::npos);
  }
  // The rest of every shell is the same as under any other build system.
  REQUIRE(std::filesystem::is_regular_file(project / "platform/android/settings.gradle"));
  REQUIRE(std::filesystem::is_regular_file(project / "platform/ios/App/main.mm"));
  REQUIRE(std::filesystem::is_regular_file(project / "platform/web/index.html.in"));
  REQUIRE(Read(project / "platform/macos/Info.plist.in").find("com.example.sampleapp") != std::string::npos);
  REQUIRE_FALSE(std::filesystem::exists(project / "template.toml"));
  REQUIRE_FALSE(std::filesystem::exists(project / "mcpp.toml.in"));

  const std::string manifest = Read(project / "mcpp.toml");
  REQUIRE(manifest.find("name     = \"Sample-App\"") != std::string::npos);
  REQUIRE(manifest.find("resources = \"resources\"") != std::string::npos);
  REQUIRE(Read(project / "build.mcpp").find("huxerui::rules::configure()") != std::string::npos);
  REQUIRE(manifest.find("kind = \"app\"") != std::string::npos);
  REQUIRE(manifest.find("main = \"platform/linux/main.cpp\"") != std::string::npos);
  REQUIRE(manifest.find("main = \"platform/windows/main.cpp\"") != std::string::npos);
  REQUIRE(manifest.find("{{") == std::string::npos);
  // Created against a source checkout, so the dependency is a path; the published identity stays as a comment.
  REQUIRE(manifest.find("huxerui = { path = \"") != std::string::npos);
  REQUIRE(manifest.find(HUXERUI_TEST_SOURCE_DIRECTORY) != std::string::npos);
  REQUIRE(manifest.find("#   huxerui.huxerui = ") != std::string::npos);
  REQUIRE(manifest.find("\nhuxerui.huxerui = ") == std::string::npos);
  // The identity goes into the template's own table, whose identifier `mcpp new` leaves commented out.
  RequireUniqueTables(manifest);
  REQUIRE(manifest.find("id   = \"com.example.sampleapp\"") != std::string::npos);
  REQUIRE(manifest.find("# id = ") == std::string::npos);
  // The release profiles and the iOS deployment minimum the CLI's options and the Xcode shell rely on.
  REQUIRE(manifest.find("release-minsize-lto = {") != std::string::npos);
  REQUIRE(manifest.find("ios_deployment_target = \"15.0\"") != std::string::npos);
}

TEST_CASE("HuxerUICliKeepsOnlySelectedPlatformEntries") {
  TemporaryDirectory temporary;
  REQUIRE(Invoke(temporary.Path(), {"create", "app", "Solo", "--build-system", "mcpp", "--platform", "windows",
                                    "--agent", "none"})
              .result == 0);
  const std::filesystem::path project = temporary.Path() / "Solo";
  REQUIRE(std::filesystem::is_regular_file(project / "platform/windows/main.cpp"));
  REQUIRE_FALSE(std::filesystem::exists(project / "platform/linux"));
  REQUIRE_FALSE(std::filesystem::exists(project / "platform/macos"));
  REQUIRE_FALSE(std::filesystem::exists(project / "platform/ios"));
}

TEST_CASE("HuxerUICliStatesNoProgramStartOnTheWebAndAndroid") {
  // The platform layer starts the application on the Web and Android, so a project without the Linux shell still
  // builds there: those rows state that the image has no program start.
  TemporaryDirectory temporary;
  REQUIRE(Invoke(temporary.Path(), {"create", "app", "Web-Only", "--build-system", "mcpp", "--platform", "web,android",
                                    "--agent", "none"})
              .result == 0);
  REQUIRE(Invoke(temporary.Path(), {"create", "app", "Dual-Web", "--build-system", "cmake,mcpp", "--platform", "web",
                                    "--agent", "none"})
              .result == 0);
  for (const std::string_view name : {"Web-Only", "Dual-Web"}) {
    const std::filesystem::path project = temporary.Path() / name;
    REQUIRE_FALSE(std::filesystem::exists(project / "platform/linux"));
    const std::string manifest = Read(project / "mcpp.toml");
    REQUIRE(manifest.find("[target.'cfg(os = \"emscripten\")'.targets.") != std::string::npos);
    REQUIRE(manifest.find("[target.'cfg(env = \"android\")'.targets.") != std::string::npos);
    REQUIRE(manifest.find("main = false") != std::string::npos);
    REQUIRE(manifest.find("platform/linux/main.cpp") != std::string::npos);
  }
}

TEST_CASE("HuxerUICliInfersModulesFromAnMcppOnlyList") {
  TemporaryDirectory temporary;
  const Invocation invocation =
      Invoke(temporary.Path(), {"create", "app", "Nav-App", "--build-system", "mcpp", "--template", "navigation",
                                "--agent", "none"});
  REQUIRE(invocation.result == 0);
  REQUIRE(invocation.output.find("Style: modules") != std::string::npos);
  const std::string page = Read(temporary.Path() / "Nav-App/src/app.cppm");
  REQUIRE(page.find("NavigationStack(HomePage)") != std::string::npos);
  REQUIRE(page.find("{{") == std::string::npos);
}

TEST_CASE("HuxerUICliCreatesApplicationsWithBothDeclarations") {
  TemporaryDirectory temporary;
  REQUIRE(Invoke(temporary.Path(), {"create", "app", "Dual-App", "--build-system", "cmake,mcpp", "--agent",
                                    "none"})
              .result == 0);
  const std::filesystem::path project = temporary.Path() / "Dual-App";
  REQUIRE(std::filesystem::is_regular_file(project / "CMakeLists.txt"));
  REQUIRE(std::filesystem::is_regular_file(project / "HuxerUIProject.cmake"));
  REQUIRE(std::filesystem::is_regular_file(project / "build.mcpp"));
  REQUIRE(Read(project / "src/app.cpp").find("#include <huxerui/huxerui.h>") != std::string::npos);
  REQUIRE(Read(project / "platform/linux/main.cpp").find("#include <huxerui/app.h>") != std::string::npos);
  const std::string manifest = Read(project / "mcpp.toml");
  RequireUniqueTables(manifest);
  // Both declarations name the same application target, which is the artifact's basename.
  REQUIRE(manifest.find("name     = \"dual_app\"") != std::string::npos);
  REQUIRE(manifest.find("[targets.dual_app]") != std::string::npos);
  REQUIRE(manifest.find("standard = \"c++23\"") != std::string::npos);
  REQUIRE(manifest.find("huxerui = { path = \"") != std::string::npos);
  REQUIRE(manifest.find("@") == std::string::npos);
  REQUIRE(Read(project / ".gitignore").find("/target/") != std::string::npos);
}

TEST_CASE("HuxerUICliCreatesLibrariesForEveryBuildSystemByDefault") {
  TemporaryDirectory temporary;
  const Invocation invocation = Invoke(temporary.Path(), {"create", "library", "data-grid", "--agent", "none"});
  REQUIRE(invocation.result == 0);
  REQUIRE(invocation.output.find("Style: headers + modules\nBuild systems: cmake, mcpp\n") != std::string::npos);
  const std::filesystem::path project = temporary.Path() / "data-grid";
  REQUIRE(std::filesystem::is_regular_file(project / "CMakeLists.txt"));
  const std::string manifest = Read(project / "mcpp.toml");
  // The package is named after the project, whichever build systems the library declares.
  REQUIRE(manifest.find("name     = \"data-grid\"") != std::string::npos);
  REQUIRE(manifest.find("library            = \"DataGrid::DataGrid\"") != std::string::npos);
  REQUIRE(manifest.find("resource_namespace = \"datagrid\"") != std::string::npos);
  REQUIRE(manifest.find("kind = \"lib\"") != std::string::npos);
  REQUIRE(manifest.find("include_dirs = [\"include\"]") != std::string::npos);
  // The headers are also a module named after the package, `data_grid` with the dash a module name cannot hold,
  // whose interface mcpp's build regenerates from the names they declare in the C++ namespace `data_grid`.
  REQUIRE(manifest.find("[lib]\npath = \"modules/data_grid.cppm\"") != std::string::npos);
  const std::string interface = Read(project / "modules/data_grid.cppm");
  REQUIRE(interface.find("#include <datagrid/datagrid.h>\n") != std::string::npos);
  REQUIRE(interface.find("export module data_grid;\n") != std::string::npos);
  REQUIRE(interface.find("    using data_grid::Install;\n") != std::string::npos);
  REQUIRE(interface.find("@") == std::string::npos);
  REQUIRE(std::filesystem::is_regular_file(project / "examples/preview/CMakeLists.txt"));
  const std::string preview = Read(project / "examples/preview/mcpp.toml");
  REQUIRE(preview.find("data-grid = { path = \"../..\" }") != std::string::npos);
  REQUIRE(preview.find("[targets.example_data_grid]") != std::string::npos);
}

TEST_CASE("HuxerUICliCreatesModulesLibraries") {
  TemporaryDirectory temporary;
  REQUIRE(Invoke(temporary.Path(), {"create", "library", "my-widgets", "--build-system", "mcpp", "--agent", "none"})
              .result == 0);
  const std::filesystem::path project = temporary.Path() / "my-widgets";
  REQUIRE_FALSE(std::filesystem::exists(project / "CMakeLists.txt"));
  // The template's placeholder module takes the library's name, in the unit, the manifest, and the test.
  REQUIRE_FALSE(std::filesystem::exists(project / "src/component.cppm"));
  REQUIRE(Read(project / "src/my_widgets.cppm").find("export module my_widgets;") != std::string::npos);
  REQUIRE(Read(project / "tests/component.cpp").find("import my_widgets;") != std::string::npos);
  const std::string manifest = Read(project / "mcpp.toml");
  REQUIRE(manifest.find("kind = \"lib\"") != std::string::npos);
  REQUIRE(manifest.find("path = \"src/my_widgets.cppm\"") != std::string::npos);
  REQUIRE(manifest.find("library   = \"MyWidgets::MyWidgets\"") != std::string::npos);
  REQUIRE(manifest.find("component") == std::string::npos);

  // The Preview is a C++ modules application that imports the library.
  const std::filesystem::path preview = project / "examples/preview";
  const std::string page = Read(preview / "src/app.cppm");
  REQUIRE(page.find("import my_widgets;") != std::string::npos);
  REQUIRE(page.find("#include") == std::string::npos);
  REQUIRE(page.find("@") == std::string::npos);
  const std::string preview_manifest = Read(preview / "mcpp.toml");
  RequireUniqueTables(manifest);
  RequireUniqueTables(preview_manifest);
  REQUIRE(preview_manifest.find("my-widgets = { path = \"../..\" }") != std::string::npos);
  REQUIRE(preview_manifest.find("[targets.example_my_widgets]") != std::string::npos);
  REQUIRE(Read(preview / "platform/linux/main.cpp").find("import huxerui;") != std::string::npos);
  REQUIRE(std::filesystem::is_regular_file(preview / "build.mcpp"));
  REQUIRE_FALSE(std::filesystem::exists(preview / "CMakeLists.txt"));
  // The iOS standard library the Preview names is the one the application template names.
  const auto libcxx = [](const std::string& text) {
    const std::size_t start = text.find("llvm.libcxx = ");
    REQUIRE(start != std::string::npos);
    return text.substr(start, text.find('\n', start) - start);
  };
  REQUIRE(libcxx(preview_manifest) == libcxx(Read(std::filesystem::path(HUXERUI_TEST_SOURCE_DIRECTORY) /
                                                  "templates/app/mcpp.toml.in")));
}

TEST_CASE("HuxerUICliGivesModulesLibrariesPlatformPackages") {
  TemporaryDirectory temporary;
  REQUIRE(Invoke(temporary.Path(), {"create", "library", "my-widgets", "--build-system", "mcpp", "--platform",
                                    "android", "--agent", "none"})
              .result == 0);
  const std::filesystem::path project = temporary.Path() / "my-widgets";
  REQUIRE(std::filesystem::is_regular_file(project / "platform/android/build.gradle"));
  REQUIRE(std::filesystem::is_directory(project / "examples/preview/platform/android"));
  REQUIRE_FALSE(std::filesystem::exists(project / "examples/preview/platform/linux"));

  // `platform add` reads the identity from the manifest and writes the package and a C++ modules Preview shell.
  const Invocation added = Invoke(project / "src", {"platform", "add", "linux"});
  INFO(added.error);
  REQUIRE(added.result == 0);
  REQUIRE(std::filesystem::is_directory(project / "platform/linux"));
  REQUIRE(Read(project / "examples/preview/platform/linux/main.cpp").find("import huxerui;") != std::string::npos);
}

TEST_CASE("HuxerUICliRejectsUnsupportedCreateSelections") {
  TemporaryDirectory temporary;
  const auto usage = [&](std::initializer_list<std::string_view> arguments) {
    const Invocation invocation = Invoke(temporary.Path(), arguments);
    INFO(invocation.error);
    REQUIRE(invocation.result == 2);
    return invocation.error;
  };
  REQUIRE(usage({"create", "app", "Sample-App", "--build-system", "meson"}).find("unknown build system: meson") !=
          std::string::npos);
  // The build systems select the source style, so there is no separate style option; `--build` was renamed to
  // `--build-system` without an alias.
  REQUIRE(usage({"create", "app", "Sample-App", "--style", "modules"}).find("unexpected create argument: --style") !=
          std::string::npos);
  usage({"create", "app", "Sample-App", "--build", "mcpp"});
  usage({"create", "app", "Sample-App", "--build-system", "mcpp", "--template", "nonesuch"});
  // `--template` selects C++ modules content.
  REQUIRE(usage({"create", "app", "Sample-App", "--template", "navigation"}).find("--build-system mcpp") !=
          std::string::npos);
  REQUIRE(usage({"create", "app", "Sample-App", "--build-system", "cmake,mcpp", "--template", "app"})
              .find("--build-system mcpp") != std::string::npos);
  // Without a terminal nothing can ask for the missing name.
  usage({"create", "app"});
  usage({"create"});
  REQUIRE_FALSE(std::filesystem::exists(temporary.Path() / "Sample-App"));
}

TEST_CASE("HuxerUICliPromptsForMissingCreateSelections") {
  TemporaryDirectory temporary;
  // Kind: app; name: Asked; build system: mcpp; template: navigation; platforms: 1 and 2 of the list; then the
  // confirmation's default, yes.
  std::istringstream answers("1\nAsked\n2\n2\n1,2\n\n");
  std::ostringstream prompts;
  huxerui::cli::prompt::LinePrompter prompter(answers, prompts);
  std::ostringstream output;
  std::ostringstream error;
  std::istringstream input;
  const std::vector<std::string_view> arguments{"create", "--agent", "none"};
  const huxerui::cli::SdkLocation sdk{HUXERUI_TEST_SOURCE_DIRECTORY, huxerui::cli::SdkLocationSource::Executable};
  REQUIRE(huxerui::cli::Run(arguments, temporary.Path(), sdk, input, output, error, &prompter) == 0);
  for (const std::string_view question : {"? Project kind", "? Project name", "? Build system", "? Template",
                                          "? Platforms", "? Create Asked? [Y/n]"}) {
    REQUIRE(prompts.str().find(question) != std::string::npos);
  }
  // The build-system answer selects the source style, so no separate question asks for it.
  REQUIRE(prompts.str().find("? Source style") == std::string::npos);
  const auto platforms = huxerui::cli::PlatformIds();
  // After questions the outcome closes them, with the same choices as options.
  const std::string expected = "same as  huxerui create app Asked --build-system mcpp --template "
                               "navigation --platform " + std::string(platforms[0]) + "," +
                               std::string(platforms[1]) + " --agent none\n";
  REQUIRE(prompts.str().find(expected) != std::string::npos);
  REQUIRE(prompts.str().find("   or ") == std::string::npos);
  REQUIRE(prompts.str().find("+  HuxerUI - create a project\n") != std::string::npos);
  REQUIRE(output.str().empty());
  REQUIRE(Read(temporary.Path() / "Asked/src/app.cppm").find("NavigationStack") != std::string::npos);
}

TEST_CASE("HuxerUICliAsksForAgentSkillsAndCreatesNothingWhenDeclined") {
  TemporaryDirectory temporary;
  // Kind: library; name: default; build systems: default; agents: none; then declining the confirmation.
  std::istringstream answers("2\n\n\n\nn\n");
  std::ostringstream prompts;
  huxerui::cli::prompt::LinePrompter prompter(answers, prompts);
  std::ostringstream output;
  std::ostringstream error;
  std::istringstream input;
  const std::vector<std::string_view> arguments{"create"};
  const huxerui::cli::SdkLocation sdk{HUXERUI_TEST_SOURCE_DIRECTORY, huxerui::cli::SdkLocationSource::Executable};
  REQUIRE(huxerui::cli::Run(arguments, temporary.Path(), sdk, input, output, error, &prompter) == 0);
  REQUIRE(prompts.str().find("? Project name [hello-hui-lib]") != std::string::npos);
  REQUIRE(prompts.str().find("? Agent skills") != std::string::npos);
  REQUIRE(prompts.str().find("Nothing was created.") != std::string::npos);
  REQUIRE_FALSE(std::filesystem::exists(temporary.Path() / "hello-hui-lib"));
}

TEST_CASE("HuxerUICliYesAppliesCreateDefaultsWithoutPrompting") {
  TemporaryDirectory temporary;
  std::istringstream answers;
  std::ostringstream prompts;
  huxerui::cli::prompt::LinePrompter prompter(answers, prompts);
  std::ostringstream output;
  std::ostringstream error;
  std::istringstream input;
  const std::vector<std::string_view> arguments{"create", "library", "lib-a", "--agent", "none", "--yes"};
  const huxerui::cli::SdkLocation sdk{HUXERUI_TEST_SOURCE_DIRECTORY, huxerui::cli::SdkLocationSource::Executable};
  REQUIRE(huxerui::cli::Run(arguments, temporary.Path(), sdk, input, output, error, &prompter) == 0);
  REQUIRE(prompts.str().empty());
  REQUIRE(output.str().find("Build systems: cmake, mcpp") != std::string::npos);
}

TEST_CASE("HuxerUICliOffersMcppForAProjectDeclaringBoth") {
  TemporaryDirectory temporary;
  // Kind: app; name: Dual; build systems: both; platforms: every one; then the confirmation's default, yes.
  std::istringstream answers("1\nDual\n3\n\n\n");
  std::ostringstream prompts;
  huxerui::cli::prompt::LinePrompter prompter(answers, prompts);
  std::ostringstream output;
  std::ostringstream error;
  std::istringstream input;
  const huxerui::cli::SdkLocation sdk{HUXERUI_TEST_SOURCE_DIRECTORY, huxerui::cli::SdkLocationSource::Executable};
  const std::vector<std::string_view> create{"create", "--agent", "none"};
  {
    // Without mcpp the outcome says how to find out how to install it, and offers no command that would fail.
    const ScopedPath empty(temporary.Path() / "no-tools");
    REQUIRE(huxerui::cli::Run(create, temporary.Path(), sdk, input, output, error, &prompter) == 0);
  }
  REQUIRE(prompts.str().find("   or       huxerui run ") == std::string::npos);
  REQUIRE(prompts.str().find("mcpp is unavailable; 'huxerui doctor' shows how to install it") != std::string::npos);
  if (huxerui::cli::CurrentHostId() != "windows") {
    // With mcpp, the default, CMake, needs an SDK and system packages, so the outcome also names the mcpp command.
    const std::filesystem::path tools = temporary.Path() / "tools";
    std::filesystem::create_directories(tools);
    std::ofstream(tools / "mcpp") << "#!/bin/sh\necho mcpp 2026.11.17.1\n";
    std::filesystem::permissions(tools / "mcpp", std::filesystem::perms::owner_all);
    const ScopedPath with_mcpp(tools);
    std::istringstream again("1\nDual-Again\n3\n\n\n");
    std::ostringstream again_prompts;
    huxerui::cli::prompt::LinePrompter again_prompter(again, again_prompts);
    REQUIRE(huxerui::cli::Run(create, temporary.Path(), sdk, input, output, error, &again_prompter) == 0);
    REQUIRE(again_prompts.str().find("   or       huxerui run ") != std::string::npos);
    REQUIRE(again_prompts.str().find(" --build-system mcpp  (fetches its own toolchain)\n") != std::string::npos);
  }

  const std::vector<std::string_view> cmake_only{"create", "app", "Single", "--build-system", "cmake", "--agent",
                                                 "none", "--yes"};
  REQUIRE(huxerui::cli::Run(cmake_only, temporary.Path(), sdk, input, output, error, nullptr) == 0);

  const huxerui::cli::SdkLocation no_sdk{};
  const auto build = [&](const std::filesystem::path& directory, std::vector<std::string_view> arguments) {
    std::ostringstream build_output;
    std::ostringstream build_error;
    const int status = huxerui::cli::Run(arguments, directory, no_sdk, input, build_output, build_error, nullptr);
    return std::pair{status, build_output.str()};
  };
  constexpr std::string_view note = "Using cmake, the default (or --build-system mcpp)\n";

  // Left to the default, a project declaring both states it before the CMake path stops on the missing SDK.
  const auto [failed, failed_output] = build(temporary.Path() / "Dual", {"build", "linux"});
  REQUIRE(failed == 1);
  REQUIRE(failed_output.starts_with(note));
  const auto [run, run_output] = build(temporary.Path() / "Dual", {"run", "linux", "--sdk", "missing"});
  REQUIRE(run == 1);
  REQUIRE(run_output.starts_with(note));

  // An explicit choice and a project declaring one build system have nothing to choose between.
  const auto [chosen, chosen_output] = build(temporary.Path() / "Dual", {"build", "linux", "--build-system", "cmake"});
  REQUIRE(chosen == 1);
  REQUIRE(chosen_output.find("Using cmake") == std::string::npos);
  const auto [single, single_output] = build(temporary.Path() / "Single", {"build", "linux"});
  REQUIRE(single == 1);
  REQUIRE(single_output.find("Using cmake") == std::string::npos);
}

TEST_CASE("HuxerUICliPackageTemplatesCarryTheShellEntries") {
  // `mcpp new --template` renders templates/ without the CLI, so those trees carry the entries and macOS bundle
  // metadata the mcpp build reads. They must be the CLI's shell files rendered in mcpp's vocabulary.
  const huxerui::cli::ProjectTemplateContext context{
      "{{project.name}}", "{{project.name}}", "com.example.{{project.name}}", huxerui::cli::SourceStyle::Modules};
  const auto find = [](const std::vector<huxerui::cli::GeneratedFile>& files, std::string_view path) {
    const auto file = std::ranges::find_if(files, [path](const auto& candidate) {
      return candidate.path.generic_string() == path;
    });
    REQUIRE(file != files.end());
    return file->content;
  };
  const std::string entry = NormalizeLineEndings(
      find(huxerui::cli::RenderTemplateTree("platform/desktop/app_modules", context), "main.cpp"));
  const std::string ios = NormalizeLineEndings(
      find(huxerui::cli::RenderTemplateTree("platform/ios/app", context), "App/main.mm"));
  const auto macos = huxerui::cli::RenderTemplateTree("platform/macos/app", context);
  for (const std::string_view name : {"app", "navigation"}) {
    const std::filesystem::path root = std::filesystem::path(HUXERUI_TEST_SOURCE_DIRECTORY) / "templates" / name;
    INFO(root.string());
    for (const std::string_view id : {"linux", "windows", "macos"}) {
      REQUIRE(Read(root / "platform" / id / "main.cpp") == entry);
    }
    REQUIRE(Read(root / "platform/ios/App/main.mm") == ios);
    REQUIRE(Read(root / "platform/macos/Info.plist.in.in") == NormalizeLineEndings(find(macos, "Info.plist.in")));
    REQUIRE(ReadBinary(root / "platform/macos/AppIcon.icns") == find(macos, "AppIcon.icns"));
  }
}

TEST_CASE("HuxerUICliCreatesSelectedPlatformShells") {
  TemporaryDirectory temporary;
  const Invocation invocation = Invoke(
      temporary.Path(),
      {"create", "app", "Sample-App", "--id", "dev.example.sampleapp", "--platform", "windows,android,web"}
  );

  REQUIRE(invocation.result == 0);
  const std::filesystem::path project = temporary.Path() / "Sample-App";
  REQUIRE(std::filesystem::is_regular_file(project / "CMakeLists.txt"));
  REQUIRE(std::filesystem::is_regular_file(project / "HuxerUIProject.cmake"));
  REQUIRE(std::filesystem::is_regular_file(project / "src/app.cpp"));
  REQUIRE(std::filesystem::is_directory(project / "resources/images"));
  REQUIRE(std::filesystem::is_directory(project / "resources/raw"));
  REQUIRE(std::filesystem::is_regular_file(project / "resources/strings/common.properties"));
  REQUIRE(std::filesystem::is_regular_file(
      project / ".agents/skills/huxerui-app-development/SKILL.md"
  ));
  REQUIRE(std::filesystem::is_regular_file(
      project / ".agents/skills/huxerui-app-development/references/project-workflow.md"
  ));
  REQUIRE(std::filesystem::is_regular_file(
      project / ".agents/skills/huxerui-app-development/references/resources-files-network.md"
  ));
  REQUIRE(std::filesystem::is_regular_file(
      project / ".agents/skills/huxerui-rewrite/SKILL.md"
  ));
  REQUIRE(std::filesystem::is_regular_file(
      project / ".agents/skills/huxerui-rewrite/references/cpp-qt-imgui.md"
  ));
  REQUIRE(std::filesystem::is_regular_file(
      project / ".agents/skills/huxerui-rewrite/references/rust-gpui-iced-egui.md"
  ));
  REQUIRE_FALSE(std::filesystem::exists(project / "platform/macos"));
  REQUIRE_FALSE(std::filesystem::exists(project / ".huxerui"));
  REQUIRE(Read(project / ".gitignore").find("/.huxerui/") != std::string::npos);
  const std::string cmake = Read(project / "CMakeLists.txt");
  REQUIRE(cmake.find("huxerui_add_app(sample_app") != std::string::npos);
  REQUIRE(cmake.find("src/*.cpp") != std::string::npos);
  REQUIRE(cmake.find("SOURCES\n            ${APP_SOURCE_FILES}") != std::string::npos);
  REQUIRE(cmake.find("huxerui_add_resources(sample_app") != std::string::npos);
  REQUIRE(cmake.find("ROOT resources") != std::string::npos);
  REQUIRE(cmake.find("NAMESPACE app") != std::string::npos);
  REQUIRE(cmake.find("project(sample_app VERSION 0.1.0 LANGUAGES NONE)") != std::string::npos);
  REQUIRE(cmake.find("huxerui_configure_project_app(sample_app)") != std::string::npos);
  REQUIRE(cmake.find("HUXERUI_LIBRARY_GRAPH_ONLY") == std::string::npos);
  REQUIRE(cmake.find("HUXERUI_PROJECT_PLAN_ONLY") == std::string::npos);
  REQUIRE(cmake.find("set(CMAKE_CXX_STANDARD") == std::string::npos);
  const std::string project_cmake = Read(project / "HuxerUIProject.cmake");
  REQUIRE(project_cmake.find("NO_CMAKE_FIND_ROOT_PATH") != std::string::npos);
  REQUIRE(project_cmake.find("\"id\": \"dev.example.sampleapp\"") != std::string::npos);
  REQUIRE(project_cmake.find("HUXERUI_LIBRARY_GRAPH_OUTPUT") == std::string::npos);
  REQUIRE(cmake.find("CMAKE_OSX_DEPLOYMENT_TARGET \"12.0\"") != std::string::npos);
  REQUIRE(project_cmake.find("if (NOT HUXERUI_LIBRARY_GRAPH_ONLY)\n    enable_language(CXX)") !=
          std::string::npos);
  REQUIRE(project_cmake.find("enable_language(RC)") != std::string::npos);
  REQUIRE(project_cmake.find("huxerui_configure_platform_app(") != std::string::npos);
  REQUIRE(Read(project / "platform/windows/huxerui.cmake").find("function(huxerui_configure_platform_app") !=
          std::string::npos);
  REQUIRE(project_cmake.find("set(HUXERUI_BUILD_SHARED OFF") != std::string::npos);
  REQUIRE(project_cmake.find("set(HUXERUI_BUILD_STATIC ON") != std::string::npos);
  REQUIRE(project_cmake.find("function(huxerui_configure_project_app target_name)") != std::string::npos);
  const std::string application = Read(project / "src/app.cpp");
  REQUIRE(application.find("const Application application") != std::string::npos);
  REQUIRE(application.find("MaterialTheme") == std::string::npos);

}

TEST_CASE("HuxerUICliCreatesHarmonyOsShellForCMake") {
  TemporaryDirectory temporary;
  REQUIRE(Invoke(temporary.Path(), {"create", "app", "Ohos-App", "--id", "dev.example.ohosapp", "--platform",
                                    "ohos", "--build-system", "cmake", "--agent", "none"}).result == 0);
  const auto shell = temporary.Path() / "Ohos-App/platform/ohos";
  REQUIRE(Read(shell / "AppScope/app.json5").find("dev.example.ohosapp") != std::string::npos);
  REQUIRE(Read(shell / "entry/oh-package.json5").find("file:../.huxerui/huxerui.har") != std::string::npos);
  REQUIRE(Read(shell / "hvigorfile.ts").find("signing.json") != std::string::npos);
  REQUIRE_FALSE(std::filesystem::exists(shell / ".huxerui/signing.json"));
  REQUIRE(Read(shell / "entry/hvigorfile.ts").find("setDependenciesOpt") != std::string::npos);
  REQUIRE(Read(shell / "entry/src/main/ets/entryability/EntryAbility.ets").find("libohos_app.so") != std::string::npos);
  REQUIRE(std::filesystem::is_regular_file(shell / "entry/src/main/cpp/types/libohos_app/index.d.ts"));
  REQUIRE_FALSE(std::filesystem::exists(shell / "huxerui"));
  REQUIRE(Invoke(temporary.Path(), {"create", "app", "Ohos-Mcpp", "--platform", "ohos", "--build-system", "mcpp",
                                    "--agent", "none"}).result == 2);
}

TEST_CASE("HuxerUICliPlansOneHarmonyOsToolchainWithoutReplacingAnExplicitNdk") {
  using namespace huxerui::cli;

  TemporaryDirectory temporary;
  const auto* driver = FindPlatformDriver("ohos");
  REQUIRE(driver);
  const auto home = temporary.Path();
  const ScopedEnvironmentVariable profile(CurrentHostId() == "windows" ? "USERPROFILE" : "HOME", home.string());
  const ScopedEnvironmentVariable no_ndk("OHOS_NATIVE_SDK");
  const ScopedPath path(home / "bin");
  const EnvironmentRequest request{.operation = EnvironmentOperation::Run};
  const auto plan = [&] { return driver->PlanSetup(driver->DiagnoseEnvironment(request), request); };
  const auto automatic = [](const SetupAction& action) { return static_cast<bool>(action.install); };
  const auto actions = plan();
  REQUIRE_FALSE(std::filesystem::exists(home / ".huxerui"));
  if ((detail::HostArchitecture() != "x86_64" && CurrentHostId() != "macos") ||
      home.string().find(' ') != std::string::npos) {
    REQUIRE(std::ranges::none_of(actions, automatic));
    return;
  }
  REQUIRE(actions.size() == 1);
  REQUIRE(actions.front().install);
  REQUIRE(actions.front().provides == std::vector<std::string>{"ohos_ndk", "ohpm", "hvigorw", "hdc"});

  const auto tools = home / ".huxerui/ohos/26.0.0.865-79830f";
  const auto ndk = tools / "sdk/default/openharmony/native";
  WriteStubTool(tools / "bin", "ohpm", "ohpm");
  WriteStubTool(tools / "bin", "hvigorw", "hvigorw");
  WriteStubTool(ndk.parent_path() / "toolchains", "hdc", "hdc");
  for (const auto* file : {"build/cmake/ohos.toolchain.cmake", "llvm/include/c++/v1/source_location",
                           "llvm/include/c++/v1/stop_token", "llvm/include/libcxx-ohos/include/c++/v1/__config_site",
                           "llvm/lib/aarch64-linux-ohos/libc++.a", "llvm/lib/aarch64-linux-ohos/libc++experimental.a",
                           "llvm/lib/x86_64-linux-ohos/libc++.a"}) {
    std::filesystem::create_directories((ndk / file).parent_path());
    std::ofstream(ndk / file) << "fixture";
  }
  const auto repair = plan();
  REQUIRE(repair.size() == 1);
  REQUIRE(repair.front().provides == std::vector<std::string>{"ohos_ndk"});
  WriteStubTool(home / "bin", "curl", "{}");
  REQUIRE_THROWS_AS(repair.front().install(), std::runtime_error);
  REQUIRE(Read(ndk / "llvm/lib/aarch64-linux-ohos/libc++.a") == "fixture");
  std::ofstream(ndk / "llvm/lib/x86_64-linux-ohos/libc++experimental.a") << "fixture";
  REQUIRE(plan().empty());
  const auto environment = driver->ResolveEnvironment(request);
  REQUIRE(std::filesystem::path(detail::EnvironmentValue(environment, "OHOS_NATIVE_SDK")) == ndk);
  REQUIRE(std::filesystem::path(detail::EnvironmentValue(environment, "DEVECO_SDK_HOME")) == tools / "sdk");
  REQUIRE_FALSE(FindExecutable("hdc"));
  REQUIRE(FindExecutable("hdc", environment));

  const ScopedEnvironmentVariable custom("OHOS_NATIVE_SDK", (home / "explicit").string());
  REQUIRE(driver->ResolveEnvironment(request).empty());
  REQUIRE(std::ranges::none_of(plan(), automatic));
}

TEST_CASE("HuxerUICliChecksHarmonyOsSdkAndPackagedAbis") {
  using namespace huxerui::cli;

  TemporaryDirectory temporary;
  const auto* driver = FindPlatformDriver("ohos");
  REQUIRE(driver);
  const auto sdk = temporary.Path() / "sdk";
  const auto root = sdk / "share/huxerui/platform/ohos";
  std::filesystem::create_directories(root);
  const std::string version = detail::JsonString(
      Read(std::filesystem::path(HUXERUI_TEST_SOURCE_DIRECTORY) / "platform/ohos/huxerui/oh-package.json5"), "version");
  REQUIRE_FALSE(version.empty());
  REQUIRE(Invoke(temporary.Path(), {"--version"}).output.find("huxerui " + version) != std::string::npos);
  const auto ready = [&] {
    const auto diagnostics = driver->DiagnoseEnvironment({.sdk_home = sdk});
    return std::ranges::any_of(diagnostics, [](const auto& check) {
      return check.id == "ohos_sdk" && check.status == EnvironmentDiagnosticStatus::Ready;
    });
  };
  std::ofstream(root / "huxerui.har") << "host";
  for (const auto abi : driver->TargetAbis()) {
    std::filesystem::create_directories(root / abi);
    std::ofstream(root / abi / "libhuxerui_static.a") << "core";
    REQUIRE_FALSE(ready());
    std::ofstream(root / abi / "libhuxerui_testing.a") << "testing";
  }
  REQUIRE(ready());

  PlatformCommandContext context{.project_root = temporary.Path(), .abis = {"arm64-v8a", "x86_64"}};
  const auto output = temporary.Path() / "platform/ohos/entry/build/default/outputs/default";
  std::filesystem::create_directories(output / "libs/arm64-v8a");
  std::ofstream(output / "libs/arm64-v8a/libsample.so") << "arm";
  const auto archive = RunProcessCapture(
      {"cmake", {"-E", "tar", "cf", "entry-default-unsigned.hap", "--format=zip", "libs"}, output});
  REQUIRE(archive.exit_code == 0);
  REQUIRE_THROWS_AS(driver->VerifyBuildAbis(context), std::runtime_error);
  context.abis = {"arm64-v8a"};
  REQUIRE_NOTHROW(driver->VerifyBuildAbis(context));
}

TEST_CASE("HuxerUICliWatchesHarmonyOsWithTheSelectedDeviceAndSignedHap") {
  using namespace huxerui::cli;

  TemporaryDirectory temporary;
  const auto* driver = FindPlatformDriver("ohos");
  REQUIRE(driver);
  PlatformCommandContext context{.project_root = temporary.Path(), .watch = true};
  context.device = PlatformDevice{.id = "phone", .kind = DeviceKind::Physical};
  REQUIRE_NOTHROW(driver->ValidateBuildAbis(context));
  context.cmake_generator = "Ninja";
  REQUIRE_THROWS_AS(driver->ValidateBuildAbis(context), std::invalid_argument);
  context.cmake_generator.clear();

  const auto output = temporary.Path() / "platform/ohos/entry/build/default/outputs/default";
  std::filesystem::create_directories(output);
  std::ofstream(output / "pack.info") << R"({"bundleName":"org.example.sample"})";
  std::ofstream(output / "entry-default-unsigned.hap") << "unsigned";
  REQUIRE_THROWS_AS(driver->RunCommands(context), std::runtime_error);
  const auto hap = output / "entry-default-signed.hap";
  std::ofstream(hap) << "signed";
  const auto commands = driver->RunCommands(context);
  REQUIRE(commands.size() == 2);
  const auto& install_args = commands.front().arguments;
  REQUIRE(install_args.size() == 5);
  REQUIRE(std::vector<std::string>(install_args.begin(), install_args.end() - 1) ==
          std::vector<std::string>{"-t", "phone", "install", "-r"});
  REQUIRE(std::filesystem::path(install_args.back()) == hap);
  REQUIRE(commands[1].arguments == std::vector<std::string>{
      "-t", "phone", "shell", "aa", "start", "-b", "org.example.sample", "-m", "entry", "-a", "EntryAbility"});

  // hdc can exit successfully even when the device rejected the install.
  std::ostringstream log;
  auto install = commands.front();
  install.executable = "cmake";
  install.arguments = {"-E", "echo", "install failed"};
  REQUIRE_THROWS_AS(ExecuteCommand(install, log), std::runtime_error);
  install.arguments.back() = "msg:install bundle successfully";
  REQUIRE_NOTHROW(ExecuteCommand(install, log));
}

TEST_CASE("HuxerUICliCreatesLibraryAndPreviewProjects") {
  TemporaryDirectory temporary;
  const Invocation invocation = Invoke(
      temporary.Path(),
      {
          "create",
          "library",
          "HuxerUI-CameraKit",
          "--id",
          "dev.example.camera.kit",
          "--platform",
          "android,ios,linux,macos,windows",
      }
  );

  REQUIRE(invocation.result == 0);
  const std::filesystem::path library = temporary.Path() / "HuxerUI-CameraKit";
  const std::filesystem::path preview = library / "examples" / "preview";
  REQUIRE(std::filesystem::is_regular_file(library / "include/huxeruicamerakit/huxeruicamerakit.h"));
  REQUIRE(std::filesystem::is_regular_file(library / "src/huxer_ui_camera_kit.cpp"));
  REQUIRE(std::filesystem::is_directory(library / "resources/images"));
  REQUIRE(std::filesystem::is_regular_file(library / "platform/android/build.gradle"));
  REQUIRE(std::filesystem::is_regular_file(library / "platform/android/gradlew"));
  REQUIRE(std::filesystem::is_regular_file(library / "platform/android/gradle/wrapper/gradle-wrapper.jar"));
  REQUIRE(std::filesystem::is_regular_file(library / "platform/android/src/main/AndroidManifest.xml"));
  const std::string android_library = Read(library / "platform/android/build.gradle");
  REQUIRE(android_library.find("id \"com.android.library\"") != std::string::npos);
  REQUIRE(android_library.find("id \"maven-publish\"") != std::string::npos);
  REQUIRE(android_library.find("huxeruiMavenRepo") != std::string::npos);
  REQUIRE(android_library.find("namespace = \"dev.example.camera.kit\"") != std::string::npos);
  REQUIRE(Read(library / "platform/android/settings.gradle").find("version \"8.13.2\"") != std::string::npos);
  const std::filesystem::path ios_package = library / "platform/ios/HuxerUICameraKit";
  REQUIRE(std::filesystem::is_regular_file(ios_package / "Sources/HuxerUICameraKit/HuxerUICameraKit.swift"));
  REQUIRE(std::filesystem::is_regular_file(library / "platform/linux/src/.gitkeep"));
  REQUIRE(std::filesystem::is_regular_file(library / "platform/macos/src/.gitkeep"));
  REQUIRE(std::filesystem::is_regular_file(library / "platform/windows/src/.gitkeep"));
  const std::string swift_package = Read(ios_package / "Package.swift");
  REQUIRE(swift_package.find("name: \"HuxerUI-CameraKit\"") != std::string::npos);
  REQUIRE(swift_package.find(".iOS(.v15)") != std::string::npos);
  REQUIRE(swift_package.find("targets: [\"HuxerUICameraKit\"]") != std::string::npos);
  const std::string library_cmake = Read(library / "CMakeLists.txt");
  const std::string library_project_cmake = Read(library / "HuxerUIProject.cmake");
  REQUIRE(library_cmake.find("huxerui_add_library(huxeruicamerakit") != std::string::npos);
  REQUIRE(library_cmake.find("PUBLIC_INCLUDES") != std::string::npos);
  REQUIRE(library_cmake.find("huxerui_add_resources(huxeruicamerakit") != std::string::npos);
  REQUIRE(library_cmake.find("NAMESPACE huxeruicamerakit") != std::string::npos);
  REQUIRE(library_cmake.find("HUXERUI_LIBRARY_GRAPH_ONLY") == std::string::npos);
  REQUIRE(library_cmake.find("HUXERUI_PROJECT_PLAN_ONLY") == std::string::npos);
  REQUIRE(
      library_cmake.find("add_library(HuxerUICameraKit::HuxerUICameraKit ALIAS huxeruicamerakit)") !=
      std::string::npos
  );
  REQUIRE(library_cmake.find("platform/android/src/main/cpp/*.cpp") != std::string::npos);
  REQUIRE(library_cmake.find("platform/linux/src/*.cpp") != std::string::npos);
  REQUIRE(library_cmake.find("platform/macos/src/*.mm") != std::string::npos);
  REQUIRE(library_cmake.find("platform/ios/src/*.mm") != std::string::npos);
  REQUIRE(library_cmake.find("platform/web/src/*.cpp") != std::string::npos);
  REQUIRE(library_cmake.find("platform/windows/src/*.cpp") != std::string::npos);
  REQUIRE(library_cmake.find("CMAKE_OSX_DEPLOYMENT_TARGET \"12.0\"") != std::string::npos);
  REQUIRE(library_project_cmake.find("enable_language(OBJCXX)") != std::string::npos);
  REQUIRE(library_project_cmake.find("\"publicTarget\": \"HuxerUICameraKit::HuxerUICameraKit\"") !=
          std::string::npos);
  REQUIRE(library_cmake.find("set(CMAKE_CXX_STANDARD") == std::string::npos);
  const std::string preview_cmake = Read(preview / "CMakeLists.txt");
  const std::string preview_project_cmake = Read(preview / "HuxerUIProject.cmake");
  REQUIRE(preview_cmake.find("huxerui_add_app(example_huxer_ui_camera_kit") != std::string::npos);
  REQUIRE(preview_cmake.find("TARGET HuxerUICameraKit::HuxerUICameraKit") != std::string::npos);
  REQUIRE(preview_cmake.find("PATH \"${CMAKE_CURRENT_SOURCE_DIR}/../..\"") != std::string::npos);
  REQUIRE(preview_cmake.find("CMAKE_OSX_DEPLOYMENT_TARGET \"12.0\"") != std::string::npos);
  REQUIRE(preview_project_cmake.find("\"kind\": \"app\"") != std::string::npos);
  const std::string preview_application = Read(preview / "src/app.cpp");
  REQUIRE(preview_application.find("#include <huxeruicamerakit/huxeruicamerakit.h>") != std::string::npos);
  REQUIRE(preview_application.find("huxer_ui_camera_kit::Install") != std::string::npos);
  REQUIRE(preview_application.find("MaterialTheme") == std::string::npos);
  REQUIRE(std::filesystem::is_regular_file(preview / "platform/android/settings.gradle"));
  REQUIRE(std::filesystem::is_regular_file(preview / "platform/android/gradlew"));
  REQUIRE(std::filesystem::is_regular_file(preview / "platform/android/gradle/wrapper/gradle-wrapper.jar"));
  REQUIRE(
      std::filesystem::is_regular_file(preview / "platform/ios/example_huxer_ui_camera_kit.xcodeproj/project.pbxproj")
  );
  REQUIRE(std::filesystem::is_regular_file(preview / "platform/linux/main.cpp"));
  REQUIRE(std::filesystem::is_regular_file(preview / "platform/macos/main.cpp"));
  REQUIRE(std::filesystem::is_regular_file(preview / "platform/windows/main.cpp"));

  std::filesystem::remove_all(library / ".huxerui");
  std::filesystem::remove_all(preview / ".huxerui");
  const huxerui::cli::Project application =
      huxerui::cli::ResolveApplicationProject(huxerui::cli::DiscoverProject(library));
  REQUIRE(std::filesystem::equivalent(application.root, preview));
  REQUIRE(application.platforms == std::vector<std::string>{"android", "ios", "linux", "macos", "windows"});
  REQUIRE_FALSE(std::filesystem::exists(library / ".huxerui"));
  REQUIRE_FALSE(std::filesystem::exists(preview / ".huxerui"));

  const Invocation doctor = Invoke(library, {"doctor", "all"});
  REQUIRE(doctor.output.find("Project: " + preview.string()) != std::string::npos);
  REQUIRE(doctor.output.find("missing app/build.gradle") == std::string::npos);
  REQUIRE_FALSE(std::filesystem::exists(library / ".huxerui"));
  REQUIRE_FALSE(std::filesystem::exists(preview / ".huxerui"));
}

TEST_CASE("HuxerUICliCreatesLibrariesWithIndependentPublicIdentities") {
  TemporaryDirectory temporary;
  const Invocation invocation = Invoke(
      temporary.Path(),
      {
          "create",
          "library",
          "CameraKit",
          "--namespace",
          "scave::camera",
          "--target",
          "Scave::Camera",
          "--id",
          "dev.example.camera",
          "--agent",
          "none",
      }
  );

  REQUIRE(invocation.result == 0);
  const std::filesystem::path library = temporary.Path() / "CameraKit";
  const std::filesystem::path preview = library / "examples" / "preview";
  REQUIRE(std::filesystem::is_regular_file(library / "include/scave/camera.h"));
  REQUIRE(std::filesystem::is_regular_file(library / "src/camera_kit.cpp"));
  const std::string header = Read(library / "include/scave/camera.h");
  REQUIRE(header.find("namespace scave::camera") != std::string::npos);
  const std::string source = Read(library / "src/camera_kit.cpp");
  REQUIRE(source.find("#include <scave/camera.h>") != std::string::npos);
  REQUIRE(source.find("namespace scave::camera") != std::string::npos);

  const std::string library_cmake = Read(library / "CMakeLists.txt");
  const std::string library_project_cmake = Read(library / "HuxerUIProject.cmake");
  REQUIRE(library_project_cmake.find("\"schema\": 1") != std::string::npos);
  REQUIRE(library_project_cmake.find("\"namespace\": \"scave::camera\"") != std::string::npos);
  REQUIRE(library_project_cmake.find("\"publicTarget\": \"Scave::Camera\"") != std::string::npos);
  REQUIRE(library_cmake.find("huxerui_add_library(scave_camera") != std::string::npos);
  REQUIRE(library_cmake.find("NAMESPACE scave_camera") != std::string::npos);
  REQUIRE(library_cmake.find("add_library(Scave::Camera ALIAS scave_camera)") != std::string::npos);

  const std::string preview_cmake = Read(preview / "CMakeLists.txt");
  REQUIRE(preview_cmake.find("huxerui_add_app(example_camera_kit") != std::string::npos);
  REQUIRE(preview_cmake.find("TARGET Scave::Camera") != std::string::npos);
  const std::string preview_source = Read(preview / "src/app.cpp");
  REQUIRE(preview_source.find("#include <scave/camera.h>") != std::string::npos);
  REQUIRE(preview_source.find("scave::camera::Install") != std::string::npos);

  const huxerui::cli::ProjectTemplate project_template =
      huxerui::cli::LoadProjectTemplate(huxerui::cli::DiscoverProject(library));
  const auto* identity = std::get_if<huxerui::cli::LibraryTemplateContext>(&project_template);
  REQUIRE(identity != nullptr);
  REQUIRE(identity->project.target_name == "camera_kit");
  REQUIRE(identity->cpp_namespace == "scave::camera");
  REQUIRE(identity->public_target == "Scave::Camera");

  const std::filesystem::path ios_source = library / "platform/ios/src/camera.mm";
  std::filesystem::create_directories(ios_source.parent_path());
  std::ofstream(ios_source) << "// Camera adapter\n";
  const Invocation platform_add = Invoke(library, {"platform", "add", "android,ios"});
  REQUIRE(platform_add.result == 0);
  REQUIRE(Read(library / "platform/android/build.gradle").find("namespace = \"dev.example.camera\"") !=
          std::string::npos);
  const std::filesystem::path ios_package = library / "platform/ios/Camera";
  const std::string swift_package = Read(ios_package / "Package.swift");
  REQUIRE(swift_package.find("name: \"CameraKit\"") != std::string::npos);
  REQUIRE(swift_package.find("targets: [\"Camera\"]") != std::string::npos);
  REQUIRE(std::filesystem::is_regular_file(ios_package / "Sources/Camera/Camera.swift"));
  REQUIRE(Read(ios_source) == "// Camera adapter\n");
  REQUIRE(std::filesystem::is_regular_file(preview / "platform/android/settings.gradle"));
  REQUIRE(std::filesystem::is_regular_file(preview / "platform/ios/example_camera_kit.xcodeproj/project.pbxproj"));
}

TEST_CASE("HuxerUICliUsesUnqualifiedLibraryTargetsDirectly") {
  TemporaryDirectory temporary;
  const Invocation lowercase = Invoke(
      temporary.Path(),
      {"create", "library", "Scave", "--namespace", "scave", "--target", "scave", "--agent", "none"}
  );

  REQUIRE(lowercase.result == 0);
  const std::filesystem::path library = temporary.Path() / "Scave";
  REQUIRE(std::filesystem::is_regular_file(library / "include/scave/scave.h"));
  const std::string cmake = Read(library / "CMakeLists.txt");
  REQUIRE(cmake.find("huxerui_add_library(scave") != std::string::npos);
  REQUIRE(cmake.find("NAMESPACE scave") != std::string::npos);
  REQUIRE(cmake.find("\nadd_library(") == std::string::npos);
  REQUIRE(Read(library / "examples/preview/CMakeLists.txt").find("TARGET scave") != std::string::npos);

  const Invocation mixed_case = Invoke(
      temporary.Path(),
      {"create", "library", "Camera", "--namespace", "camera", "--target", "CameraKit", "--agent", "none"}
  );
  REQUIRE(mixed_case.result == 0);
  const std::filesystem::path mixed_case_library = temporary.Path() / "Camera";
  REQUIRE(std::filesystem::is_regular_file(mixed_case_library / "include/camerakit/camerakit.h"));
  const std::string mixed_case_cmake = Read(mixed_case_library / "CMakeLists.txt");
  REQUIRE(mixed_case_cmake.find("huxerui_add_library(CameraKit") != std::string::npos);
  REQUIRE(mixed_case_cmake.find("NAMESPACE camerakit") != std::string::npos);
  REQUIRE(mixed_case_cmake.find("\nadd_library(") == std::string::npos);
  REQUIRE(Read(mixed_case_library / "examples/preview/CMakeLists.txt").find("TARGET CameraKit") !=
          std::string::npos);
}

TEST_CASE("HuxerUICliAllowsHuxerUILibraryTargetPrefixes") {
  for (const std::string_view target : {"HuxerUI::Camera", "huxerui::Camera", "HUXERUI::Camera"}) {
    CAPTURE(target);
    TemporaryDirectory temporary;
    const Invocation invocation = Invoke(temporary.Path(),
        {"create", "library", "CameraKit", "--target", target, "--agent", "none"});
    REQUIRE(invocation.result == 0);
    const std::filesystem::path library = temporary.Path() / "CameraKit";
    REQUIRE(std::filesystem::is_regular_file(library / "include/huxerui/camera.h"));
    REQUIRE(Read(library / "CMakeLists.txt").find(
                "add_library(" + std::string(target) + " ALIAS huxerui_camera)") != std::string::npos);
    REQUIRE(Read(library / "mcpp.toml").find("resource_namespace = \"huxerui_camera\"") != std::string::npos);
    const auto project_template = huxerui::cli::LoadProjectTemplate(huxerui::cli::DiscoverProject(library));
    const auto* identity = std::get_if<huxerui::cli::LibraryTemplateContext>(&project_template);
    REQUIRE(identity != nullptr);
    REQUIRE(identity->public_target == target);
  }
}

TEST_CASE("HuxerUICliRejectsInvalidLibraryPublicIdentitiesBeforePublication") {
  TemporaryDirectory temporary;
  REQUIRE(Invoke(temporary.Path(), {"create", "library", "InvalidNamespace", "--namespace", "class"}).result ==
          2);
  REQUIRE_FALSE(std::filesystem::exists(temporary.Path() / "InvalidNamespace"));
  REQUIRE(Invoke(temporary.Path(), {"create", "library", "ReservedNamespace", "--namespace", "scave::__camera"})
              .result == 2);
  REQUIRE_FALSE(std::filesystem::exists(temporary.Path() / "ReservedNamespace"));
  REQUIRE(Invoke(temporary.Path(), {"create", "library", "InvalidTarget", "--target", "Scave::Camera::View"})
              .result == 2);
  REQUIRE_FALSE(std::filesystem::exists(temporary.Path() / "InvalidTarget"));
  REQUIRE(Invoke(temporary.Path(), {"create", "library", "EmptyTarget", "--target", ""}).result == 2);
  REQUIRE_FALSE(std::filesystem::exists(temporary.Path() / "EmptyTarget"));
  REQUIRE(Invoke(temporary.Path(), {"create", "app", "AppNamespace", "--namespace", "app", "--platform", "macos"})
              .result == 2);
  REQUIRE_FALSE(std::filesystem::exists(temporary.Path() / "AppNamespace"));
}

TEST_CASE("HuxerUICliCreatesSkillsForSelectedAgents") {
  TemporaryDirectory temporary;
  const Invocation selected = Invoke(
      temporary.Path(),
      {"create", "app", "selected", "--platform", "windows", "--agent", "claude,zcode"}
  );

  REQUIRE(selected.result == 0);
  const std::filesystem::path selected_project = temporary.Path() / "selected";
  REQUIRE(std::filesystem::is_regular_file(
      selected_project / ".claude/skills/huxerui-app-development/SKILL.md"
  ));
  REQUIRE(std::filesystem::is_regular_file(
      selected_project / ".claude/skills/huxerui-rewrite/SKILL.md"
  ));
  REQUIRE(std::filesystem::is_regular_file(
      selected_project / ".zcode/skills/huxerui-app-development/SKILL.md"
  ));
  REQUIRE(std::filesystem::is_regular_file(
      selected_project / ".zcode/skills/huxerui-rewrite/SKILL.md"
  ));
  REQUIRE_FALSE(std::filesystem::exists(selected_project / ".agents"));

  const Invocation portable = Invoke(
      temporary.Path(),
      {
          "create",
          "app",
          "portable",
          "--platform",
          "windows",
          "--agent",
          "codex,antigravity,opencode,command-code,omp,dsh",
      }
  );

  REQUIRE(portable.result == 0);
  const std::filesystem::path portable_project = temporary.Path() / "portable";
  REQUIRE(std::filesystem::is_regular_file(
      portable_project / ".agents/skills/huxerui-app-development/SKILL.md"
  ));
  REQUIRE(std::filesystem::is_regular_file(
      portable_project / ".agents/skills/huxerui-rewrite/SKILL.md"
  ));
  REQUIRE_FALSE(std::filesystem::exists(portable_project / ".claude"));
  REQUIRE_FALSE(std::filesystem::exists(portable_project / ".zcode"));

  const Invocation all =
      Invoke(temporary.Path(), {"create", "app", "all", "--platform", "windows", "--agent", "all"});
  REQUIRE(all.result == 0);
  const std::filesystem::path all_project = temporary.Path() / "all";
  REQUIRE(std::filesystem::is_regular_file(all_project / ".agents/skills/huxerui-app-development/SKILL.md"));
  REQUIRE(std::filesystem::is_regular_file(all_project / ".agents/skills/huxerui-rewrite/SKILL.md"));
  REQUIRE(std::filesystem::is_regular_file(all_project / ".claude/skills/huxerui-app-development/SKILL.md"));
  REQUIRE(std::filesystem::is_regular_file(all_project / ".claude/skills/huxerui-rewrite/SKILL.md"));
  REQUIRE(std::filesystem::is_regular_file(all_project / ".zcode/skills/huxerui-app-development/SKILL.md"));
  REQUIRE(std::filesystem::is_regular_file(all_project / ".zcode/skills/huxerui-rewrite/SKILL.md"));

  const Invocation disabled =
      Invoke(temporary.Path(), {"create", "app", "disabled", "--platform", "windows", "--agent", "none"});
  REQUIRE(disabled.result == 0);
  REQUIRE_FALSE(std::filesystem::exists(temporary.Path() / "disabled/.agents"));
  REQUIRE_FALSE(std::filesystem::exists(temporary.Path() / "disabled/.claude"));
  REQUIRE_FALSE(std::filesystem::exists(temporary.Path() / "disabled/.zcode"));
}

TEST_CASE("HuxerUICliCreatesCommonOnlyLibrariesWithRunnablePreviews") {
  TemporaryDirectory temporary;
  const Invocation invocation = Invoke(temporary.Path(), {"create", "library", "AudioTools"});

  REQUIRE(invocation.result == 0);
  REQUIRE(invocation.output.find("Library platforms: none") != std::string::npos);
  REQUIRE(invocation.output.find("Preview platforms: android windows linux macos ios ohos web") != std::string::npos);
  const std::filesystem::path library = temporary.Path() / "AudioTools";
  REQUIRE(std::filesystem::is_regular_file(library / "CMakeLists.txt"));
  REQUIRE(std::filesystem::is_regular_file(library / "HuxerUIProject.cmake"));
  REQUIRE(std::filesystem::is_regular_file(library / "examples/preview/CMakeLists.txt"));
  REQUIRE(std::filesystem::is_regular_file(library / "examples/preview/HuxerUIProject.cmake"));
  REQUIRE_FALSE(std::filesystem::exists(library / "platform"));
  const huxerui::cli::Project preview =
      huxerui::cli::ResolveApplicationProject(huxerui::cli::DiscoverProject(library));
  REQUIRE(preview.platforms == std::vector<std::string>{"android", "ios", "linux", "macos", "ohos", "web", "windows"});
  REQUIRE(std::filesystem::is_regular_file(library / "examples/preview/platform/android/settings.gradle"));
  REQUIRE(std::filesystem::is_regular_file(library / "examples/preview/platform/ios/Config/Base.xcconfig"));
  REQUIRE(std::filesystem::is_regular_file(library / "examples/preview/platform/linux/main.cpp"));
  REQUIRE(std::filesystem::is_regular_file(library / "examples/preview/platform/macos/Info.plist.in"));
  REQUIRE(std::filesystem::is_regular_file(library / "examples/preview/platform/web/index.html.in"));
  REQUIRE(std::filesystem::is_regular_file(library / "examples/preview/platform/windows/main.cpp"));

  const Invocation platform_add = Invoke(library, {"platform", "add", "android,macos"});
  REQUIRE(platform_add.result == 0);
  REQUIRE(std::filesystem::is_regular_file(library / "platform/android/build.gradle"));
  REQUIRE(std::filesystem::is_regular_file(library / "platform/macos/src/.gitkeep"));

  const Invocation duplicate = Invoke(library, {"platform", "add", "android,macos"});
  REQUIRE(duplicate.result == 1);
  const Invocation partial = Invoke(library, {"platform", "add", "windows,macos"});
  REQUIRE(partial.result == 0);
  REQUIRE(std::filesystem::is_regular_file(library / "platform/windows/src/.gitkeep"));
}

TEST_CASE("HuxerUICliRefusesInvalidAndExistingDestinations") {
  TemporaryDirectory temporary;
  REQUIRE(Invoke(temporary.Path(), {"create", "app", "../invalid"}).result == 2);
  REQUIRE(Invoke(temporary.Path(), {"create", "library", "camera--kit"}).result == 2);
  REQUIRE(Invoke(temporary.Path(), {"create", "app", "sample", "--id", "Invalid.ID"}).result == 2);
  REQUIRE(Invoke(temporary.Path(), {"create", "sample"}).result == 2);

  const Invocation first = Invoke(temporary.Path(), {"create", "app", "sample", "--platform", "windows"});
  REQUIRE(first.result == 0);
  const std::string cmake = Read(temporary.Path() / "sample/CMakeLists.txt");

  const Invocation second = Invoke(temporary.Path(), {"create", "app", "sample", "--platform", "android"});
  REQUIRE(second.result == 1);
  REQUIRE(Read(temporary.Path() / "sample/CMakeLists.txt") == cmake);
  REQUIRE_FALSE(std::filesystem::exists(temporary.Path() / "sample/platform/android"));
}

TEST_CASE("HuxerUICliAddsMissingPlatformsFromNestedProjectDirectories") {
  TemporaryDirectory temporary;
  REQUIRE(
      Invoke(temporary.Path(), {"create", "app", "sample", "--id", "dev.example.custom", "--platform", "windows"})
          .result == 0
  );
  const std::filesystem::path nested = temporary.Path() / "sample/src/nested";
  std::filesystem::create_directories(nested);
  std::filesystem::remove_all(temporary.Path() / "sample/.huxerui");

  const Invocation invocation = Invoke(nested, {"platform", "add", "all"});

  REQUIRE(invocation.result == 0);
  REQUIRE(std::filesystem::is_regular_file(temporary.Path() / "sample/platform/macos/Info.plist.in"));
  REQUIRE(std::filesystem::is_regular_file(temporary.Path() / "sample/platform/macos/AppIcon.icns"));
  REQUIRE(Read(temporary.Path() / "sample/platform/macos/AppIcon.icns").starts_with("icns"));
  REQUIRE(Read(temporary.Path() / "sample/platform/macos/Info.plist.in").find("CFBundleIconFile") !=
          std::string::npos);
  REQUIRE(Read(temporary.Path() / "sample/platform/macos/huxerui.cmake").find("MACOSX_PACKAGE_LOCATION Resources") !=
          std::string::npos);
  const auto ios_plist = Read(temporary.Path() / "sample/platform/ios/App/Info.plist");
  REQUIRE(ios_plist.find("UIApplicationSceneManifest") != std::string::npos);
  REQUIRE(ios_plist.find("<key>UIApplicationSupportsMultipleScenes</key>\n    <false/>") != std::string::npos);
  const std::filesystem::path ios_app_icons =
      temporary.Path() / "sample/platform/ios/App/Assets.xcassets/AppIcon.appiconset";
  REQUIRE(std::filesystem::is_regular_file(ios_app_icons / "Contents.json"));
  REQUIRE(std::filesystem::is_regular_file(ios_app_icons / "AppIcon-1024.png"));
  REQUIRE(Read(ios_app_icons / "Contents.json").find("AppIcon-1024.png") != std::string::npos);
  REQUIRE(ReadBinary(ios_app_icons / "AppIcon-1024.png").starts_with(std::string("\x89PNG\r\n\x1a\n", 8)));
  REQUIRE(std::filesystem::is_regular_file(temporary.Path() / "sample/platform/ios/sample.xcodeproj/project.pbxproj"));
  REQUIRE(std::filesystem::is_regular_file(temporary.Path() / "sample/platform/android/settings.gradle"));
  REQUIRE(std::filesystem::is_regular_file(temporary.Path() / "sample/platform/web/index.html.in"));
  REQUIRE(std::filesystem::is_regular_file(temporary.Path() / "sample/platform/web/favicon.svg"));
  REQUIRE(std::filesystem::is_regular_file(temporary.Path() / "sample/platform/web/apple-touch-icon.png"));
  REQUIRE(std::filesystem::is_regular_file(temporary.Path() / "sample/platform/linux/main.cpp"));
  REQUIRE(std::filesystem::is_regular_file(temporary.Path() / "sample/platform/linux/huxerui.cmake"));
  REQUIRE(std::filesystem::is_regular_file(temporary.Path() / "sample/platform/linux/package/AppRun"));
  REQUIRE(
      Read(temporary.Path() / "sample/platform/android/app/build.gradle").find("dev.example.custom") !=
      std::string::npos
  );
  REQUIRE(
      Read(temporary.Path() / "sample/platform/ios/Config/Base.xcconfig").find("dev.example.custom") !=
      std::string::npos
  );
  REQUIRE(Invoke(nested, {"platform", "add", "all"}).result == 1);
}

TEST_CASE("HuxerUICliHelpReadsTheSameWithAndWithoutATerminal") {
  // A terminal without colors still gets the help's exact text: styling only ever adds color.
  for (const std::vector<std::string_view>& arguments :
       {std::vector<std::string_view>{"--help"}, std::vector<std::string_view>{"build", "--help"}}) {
    std::istringstream answers;
    std::ostringstream prompts;
    huxerui::cli::prompt::LinePrompter prompter(answers, prompts);
    std::ostringstream styled;
    std::ostringstream plain;
    std::ostringstream error;
    std::istringstream input;
    REQUIRE(huxerui::cli::Run(arguments, ".", {}, input, styled, error, &prompter) == 0);
    REQUIRE(huxerui::cli::Run(arguments, ".", {}, input, plain, error, nullptr) == 0);
    REQUIRE(styled.str() == plain.str());
    REQUIRE(plain.str().find("Usage:\n") != std::string::npos);
  }
}

TEST_CASE("HuxerUICliDiscoversAndSelectsMultipleLibraryExamples") {
  TemporaryDirectory temporary;
  REQUIRE(Invoke(temporary.Path(), {"create", "library", "WidgetKit", "--platform", "macos", "--agent", "none", "--yes"})
              .result == 0);
  const std::filesystem::path library = temporary.Path() / "WidgetKit";
  const huxerui::cli::Project discovered = huxerui::cli::DiscoverProject(library);
  REQUIRE(huxerui::cli::IsLibraryProject(discovered));
  REQUIRE_FALSE(huxerui::cli::IsLibraryProject(huxerui::cli::DiscoverProject(library / "examples/preview")));
  REQUIRE(huxerui::cli::DiscoverExampleProjects(huxerui::cli::DiscoverProject(library / "examples/preview")).empty());

  // A sole example under examples/ resolves automatically even when renamed away from preview.
  const std::filesystem::path demo = library / "examples/demo";
  std::filesystem::rename(library / "examples/preview", demo);
  std::filesystem::create_directories(library / "examples/assets");
  std::filesystem::create_directories(library / "examples/.cache");
  std::ofstream(library / "examples/.cache/CMakeLists.txt") << "project(hidden)\n";
  const auto sole_examples = huxerui::cli::DiscoverExampleProjects(discovered);
  REQUIRE(sole_examples.size() == 1);
  REQUIRE(std::filesystem::equivalent(sole_examples.front().root, demo));
  REQUIRE(std::filesystem::equivalent(huxerui::cli::ResolveApplicationProject(discovered).root, demo));
  REQUIRE(std::filesystem::equivalent(huxerui::cli::ResolveApplicationProject(discovered, "demo").root, demo));
  REQUIRE_THROWS_WITH(huxerui::cli::ResolveApplicationProject(discovered, "preview"),
                      "unknown example: preview; available examples: demo");
  REQUIRE_THROWS_WITH(huxerui::cli::ResolveApplicationProject(huxerui::cli::DiscoverProject(demo), "demo"),
                      "--example applies only to library projects");

  // Multiple examples require an explicit --example selection and sort lexicographically.
  REQUIRE(Invoke(library / "examples", {"create", "app", "gallery", "--platform", "linux", "--agent", "none", "--yes"})
              .result == 0);
  const std::filesystem::path gallery = library / "examples/gallery";
  const auto multiple_examples = huxerui::cli::DiscoverExampleProjects(discovered);
  REQUIRE(multiple_examples.size() == 2);
  REQUIRE(multiple_examples[0].root.filename() == "demo");
  REQUIRE(multiple_examples[1].root.filename() == "gallery");
  REQUIRE_THROWS_WITH(huxerui::cli::ResolveApplicationProject(discovered),
                      "multiple example applications found (demo, gallery); specify --example <name>");
  REQUIRE(std::filesystem::equivalent(huxerui::cli::ResolveApplicationProject(discovered, "gallery").root, gallery));
  REQUIRE_THROWS_WITH(huxerui::cli::ResolveApplicationProject(discovered, "missing"),
                      "unknown example: missing; available examples: demo, gallery");
  for (const std::string_view invalid : {".", "..", "../demo", "demo/src", "demo\\src"}) {
    REQUIRE_THROWS_WITH(huxerui::cli::ResolveApplicationProject(discovered, invalid),
                        "--example must name a directory under examples/");
  }

  // `platform add -e <name>` updates only that example's shells, while `platform add` without `-e` updates all examples.
  const Invocation targeted_add = Invoke(library, {"platform", "add", "windows", "-e", "gallery"});
  INFO(targeted_add.error);
  REQUIRE(targeted_add.result == 0);
  REQUIRE(std::filesystem::is_regular_file(gallery / "platform/windows/main.cpp"));
  REQUIRE_FALSE(std::filesystem::exists(demo / "platform/windows"));
  REQUIRE_FALSE(std::filesystem::exists(library / "platform/windows"));

  const Invocation shared_add = Invoke(library, {"platform", "add", "web"});
  INFO(shared_add.error);
  REQUIRE(shared_add.result == 0);
  REQUIRE(std::filesystem::is_regular_file(demo / "platform/web/index.html.in"));
  REQUIRE(std::filesystem::is_regular_file(gallery / "platform/web/index.html.in"));

  // A library with zero examples still accepts library platform packages without creating a phantom preview shell.
  std::filesystem::remove_all(library / "examples");
  REQUIRE(huxerui::cli::DiscoverExampleProjects(discovered).empty());
  REQUIRE_THROWS_WITH(huxerui::cli::ResolveApplicationProject(discovered),
                      "library has no example applications under examples/");
  REQUIRE_THROWS_WITH(huxerui::cli::ResolveApplicationProject(discovered, "demo"),
                      "library has no example applications under examples/");
  const Invocation headless_add = Invoke(library, {"platform", "add", "linux"});
  INFO(headless_add.error);
  REQUIRE(headless_add.result == 0);
  REQUIRE(std::filesystem::is_regular_file(library / "platform/linux/src/.gitkeep"));
  REQUIRE_FALSE(std::filesystem::exists(library / "examples"));
}

TEST_CASE("HuxerUICliRendersAndPublishesPrebuiltLibraryPackages") {
  using namespace huxerui::cli;
  REQUIRE(LibraryImplementationTargetName(MakeLibraryTemplateContext("CameraKit", "scave::camera", "Scave::Camera")) ==
          "scave_camera");
  REQUIRE(LibraryImplementationTargetName(MakeLibraryTemplateContext("CameraKit")) == "camerakit");
  REQUIRE(LibraryImplementationTargetName(MakeLibraryTemplateContext("CameraKit", "camera", "CameraKit")) ==
          "CameraKit");
  REQUIRE(LibrarySwiftProductName("Scave::Camera") == "Camera");
  REQUIRE(LibrarySwiftProductName("CameraKit") == "CameraKit");

  const BuiltLibraryMetadata parsed = ParseBuiltLibraryMetadata(
      "schema=1\n"
      "target=scave_camera\n"
      "artifact=/build/libscave_camera.a\n"
      "resource_package=/build/resources/package\n"
      "link_libraries=-framework CoreMedia;camera2ndk\n"
      "compile_definitions=SCAVE_CAMERA=1;SCAVE_FEATURE=2\n"
      "link_options=-Wl,-dead_strip\n");
  REQUIRE(parsed.target == "scave_camera");
  REQUIRE(parsed.artifact == std::filesystem::path("/build/libscave_camera.a"));
  REQUIRE(parsed.resource_package == std::filesystem::path("/build/resources/package"));
  REQUIRE(parsed.link_libraries == std::vector<std::string>{"-framework CoreMedia", "camera2ndk"});
  REQUIRE(parsed.compile_definitions == std::vector<std::string>{"SCAVE_CAMERA=1", "SCAVE_FEATURE=2"});
  REQUIRE(parsed.link_options == std::vector<std::string>{"-Wl,-dead_strip"});
  REQUIRE_THROWS(ParseBuiltLibraryMetadata("schema=2\ntarget=a\nartifact=b\n"));

  const std::string qualified_root = RenderPrebuiltLibraryRootCMake("scave_camera", "Scave::Camera");
  REQUIRE(qualified_root.find("add_library(scave_camera STATIC IMPORTED GLOBAL)") != std::string::npos);
  REQUIRE(qualified_root.find("add_library(Scave::Camera ALIAS scave_camera)") != std::string::npos);
  REQUIRE(qualified_root.find("huxerui_configure_library(scave_camera)") != std::string::npos);
  REQUIRE(qualified_root.find("PACKAGE \"${CMAKE_CURRENT_SOURCE_DIR}/resources\"") != std::string::npos);

  const std::string unqualified_root = RenderPrebuiltLibraryRootCMake("CameraKit", "CameraKit");
  REQUIRE(unqualified_root.find("ALIAS") == std::string::npos);

  for (const std::string_view platform_id : {"windows", "macos", "linux", "android", "ios", "ohos", "web"}) {
    const std::string target_cmake =
        RenderPrebuiltPlatformTargetCMake(platform_id, "scave_camera", "Scave::Camera", "libscave_camera.a", parsed);
    REQUIRE(target_cmake.find("IMPORTED_LOCATION") != std::string::npos);
    REQUIRE(target_cmake.find("\"-framework CoreMedia\"") != std::string::npos);
    REQUIRE(target_cmake.find("\"SCAVE_CAMERA=1\"") != std::string::npos);
    REQUIRE(target_cmake.find("\"-Wl,-dead_strip\"") != std::string::npos);
  }
  REQUIRE(RenderPrebuiltPlatformTargetCMake("windows", "scave_camera", "Scave::Camera", "scave_camera.lib", parsed)
              .find("IMPORTED_LOCATION_DEBUG") != std::string::npos);

  TemporaryDirectory temporary;
  const std::filesystem::path ios_pkg = temporary.Path() / "ios_pkg";
  std::filesystem::create_directories(ios_pkg / "Sources/Camera");
  std::ofstream(ios_pkg / "Package.swift") << "let package = Package(name: \"Camera-Pkg\", products: [], targets: [])\n";
  std::ofstream(ios_pkg / "Sources/Camera/Camera.swift") << "   \n";
  REQUIRE_FALSE(HasPackagableIosSwiftSources(ios_pkg));
  REQUIRE(ParseIosSwiftPackageName(Read(ios_pkg / "Package.swift"), "Fallback") == "Camera-Pkg");
  std::ofstream(ios_pkg / "Sources/Camera/Camera.swift") << "public struct Bridge {}\n";
  REQUIRE(HasPackagableIosSwiftSources(ios_pkg));
  const std::string binary_swift = RenderBinaryIosPackageSwift("Camera-Pkg", "Camera");
  REQUIRE(binary_swift.find(".binaryTarget(") != std::string::npos);
  REQUIRE(binary_swift.find("path: \"Camera.xcframework\"") != std::string::npos);

  // Incremental multi-platform publication preserves earlier platform slices and produces dist/<name>.zip.
  const std::filesystem::path project_root = temporary.Path() / "CameraKit";
  std::filesystem::create_directories(project_root / "include/scave");
  std::ofstream(project_root / "include/scave/camera.h") << "#pragma once\n";
  const std::filesystem::path res_pkg = temporary.Path() / "built-res/package";
  std::filesystem::create_directories(res_pkg / "huxerui");
  std::ofstream(res_pkg / "huxerui/resources.bin") << "BIN";
  const std::filesystem::path mac_archive = temporary.Path() / "mac/libscave_camera.a";
  const std::filesystem::path web_archive = temporary.Path() / "web/libscave_camera.a";
  std::filesystem::create_directories(mac_archive.parent_path());
  std::filesystem::create_directories(web_archive.parent_path());
  std::ofstream(mac_archive) << "mac-archive";
  std::ofstream(web_archive) << "web-archive";

  const LibraryTemplateContext identity =
      MakeLibraryTemplateContext("CameraKit", "scave::camera", "Scave::Camera", "dev.example.camera");
  BuiltLibraryMetadata mac_meta = parsed;
  mac_meta.artifact = mac_archive;
  mac_meta.resource_package = res_pkg;
  const std::array first_batch{
      PackagedPlatformLibrary{"macos", mac_meta, {{mac_archive, "arm64/libscave_camera.a"}}, std::nullopt},
  };
  const auto [dist_dir, dist_zip] = PublishPrebuiltLibraryPackage(project_root, identity, first_batch, {});
  REQUIRE(std::filesystem::is_regular_file(dist_dir / "CMakeLists.txt"));
  REQUIRE(std::filesystem::is_regular_file(dist_dir / "include/scave/camera.h"));
  REQUIRE(std::filesystem::is_regular_file(dist_dir / "resources/huxerui/resources.bin"));
  REQUIRE(std::filesystem::is_regular_file(dist_dir / "lib/macos/arm64/libscave_camera.a"));
  REQUIRE(std::filesystem::is_regular_file(dist_dir / "lib/macos/target.cmake"));
  REQUIRE(std::filesystem::is_regular_file(dist_zip));

  BuiltLibraryMetadata web_meta = parsed;
  web_meta.artifact = web_archive;
  web_meta.resource_package = res_pkg;
  const std::array second_batch{
      PackagedPlatformLibrary{"web", web_meta, {{web_archive, "wasm32/libscave_camera.a"}}, std::nullopt},
  };
  PublishPrebuiltLibraryPackage(project_root, identity, second_batch, {});
  REQUIRE(std::filesystem::is_regular_file(dist_dir / "lib/macos/arm64/libscave_camera.a"));
  REQUIRE(std::filesystem::is_regular_file(dist_dir / "lib/web/wasm32/libscave_camera.a"));
  REQUIRE(std::filesystem::is_regular_file(dist_dir / "lib/web/target.cmake"));

  const auto companion = temporary.Path() / "ohos";
  std::filesystem::create_directories(companion);
  std::ofstream(companion / "library.har") << "arkts";
  const std::array ohos_batch{
      PackagedPlatformLibrary{"ohos", mac_meta,
                              {{mac_archive, "arm64-v8a/libscave_camera.a"}, {mac_archive, "x86_64/libscave_camera.a"}},
                              companion},
  };
  PublishPrebuiltLibraryPackage(project_root, identity, ohos_batch, {});
  REQUIRE(Read(dist_dir / "CMakeLists.txt").find("CMAKE_SYSTEM_NAME STREQUAL \"OHOS\"") != std::string::npos);
  REQUIRE(Read(dist_dir / "lib/ohos/target.cmake").find("OHOS_ARCH") != std::string::npos);
  REQUIRE(std::filesystem::is_regular_file(dist_dir / "lib/ohos/arm64-v8a/libscave_camera.a"));
  REQUIRE(std::filesystem::is_regular_file(dist_dir / "lib/ohos/x86_64/libscave_camera.a"));
  REQUIRE(Read(dist_dir / "platform/ohos/library.har") == "arkts");
  REQUIRE(std::filesystem::is_regular_file(dist_dir / "lib/web/target.cmake"));
}

TEST_CASE("HuxerUICliStagesTransitiveHuxerUILibrariesAndBundledBinaries") {
  using namespace huxerui::cli;

  const BuiltLibraryMetadata complex_meta = ParseBuiltLibraryMetadata(
      "schema=1\n"
      "target=media_suite\n"
      "artifact=/build/libmedia_suite.a\n"
      "resource_package=/build/resources/package\n"
      "link_libraries=-framework CoreMedia;z\n"
      "compile_definitions=MEDIA_SUITE=1\n"
      "link_options=-Wl,-dead_strip\n"
      "huxerui_library=PUBLIC|OpenUi::OpenUi|URL:https://github.com/acme/open-ui.git@TAG:v1.4.0\n"
      "huxerui_library=PRIVATE|CoreMath::CoreMath|"
      "URL:https://github.com/acme/core-math.git@COMMIT:0123456789abcdef0123456789abcdef01234567\n"
      "huxerui_library=PRIVATE|LocalBase::LocalBase|PATH:/workspace/local-base\n"
      "bundled_target=STATIC\tinternal_helper\t0\t/build/libinternal_helper.a\t\t/build/libinternal_helper.a\n"
      "bundled_target=SHARED\tdsp_engine\t0\t/build/libdsp_engine.1.2.0.dylib\tlibdsp_engine.1.dylib\t"
      "/build/libdsp_engine.dylib\n");
  REQUIRE(complex_meta.huxerui_libraries.size() == 3);
  REQUIRE(complex_meta.huxerui_libraries[0] ==
          ExportedHuxerUILibraryDependency{true, "OpenUi::OpenUi",
                                           "URL:https://github.com/acme/open-ui.git@TAG:v1.4.0"});
  REQUIRE(complex_meta.huxerui_libraries[1] ==
          ExportedHuxerUILibraryDependency{
              false, "CoreMath::CoreMath",
              "URL:https://github.com/acme/core-math.git@COMMIT:0123456789abcdef0123456789abcdef01234567"});
  REQUIRE(complex_meta.huxerui_libraries[2] ==
          ExportedHuxerUILibraryDependency{false, "LocalBase::LocalBase", "PATH:/workspace/local-base"});
  REQUIRE(complex_meta.bundled_targets.size() == 2);
  REQUIRE(complex_meta.bundled_targets[0].kind == BundledLibraryTargetKind::Static);
  REQUIRE_FALSE(complex_meta.bundled_targets[0].imported);
  REQUIRE(complex_meta.bundled_targets[1].kind == BundledLibraryTargetKind::Shared);
  REQUIRE(complex_meta.bundled_targets[1].soname == "libdsp_engine.1.dylib");

  // Reject malformed huxerui_library and bundled_target lines.
  REQUIRE_THROWS(ParseBuiltLibraryMetadata("schema=1\ntarget=a\nartifact=b\nhuxerui_library=INVALID\n"));
  REQUIRE_THROWS(ParseBuiltLibraryMetadata("schema=1\ntarget=a\nartifact=b\nhuxerui_library=INTERFACE|X::Y|\n"));
  REQUIRE_THROWS(ParseBuiltLibraryMetadata("schema=1\ntarget=a\nartifact=b\nbundled_target=STATIC\tonly_two\n"));
  REQUIRE_THROWS(ParseBuiltLibraryMetadata("schema=1\ntarget=a\nartifact=b\nbundled_target=MODULE\tx\t0\tf\t\tf\n"));
  REQUIRE_THROWS(ParseBuiltLibraryMetadata("schema=1\ntarget=a\nartifact=b\nbundled_target=SHARED\tx\t2\tf\t\tf\n"));

  // Root CMakeLists.txt renders guarded URL reuse-or-fetch blocks and pre-declared local target checks.
  const std::string root_cmake =
      RenderPrebuiltLibraryRootCMake("media_suite", "Acme::MediaSuite", complex_meta.huxerui_libraries);
  const std::size_t configure_pos = root_cmake.find("huxerui_configure_library(media_suite)");
  const std::size_t open_ui_pos = root_cmake.find(
      "if (TARGET OpenUi::OpenUi)\n"
      "    huxerui_use_library(media_suite PUBLIC TARGET OpenUi::OpenUi)\n"
      "else ()\n"
      "    huxerui_use_library(media_suite PUBLIC\n"
      "            TARGET OpenUi::OpenUi\n"
      "            URL \"https://github.com/acme/open-ui.git\"\n"
      "            TAG \"v1.4.0\"\n"
      "    )\n"
      "endif ()");
  const std::size_t core_math_pos = root_cmake.find(
      "if (TARGET CoreMath::CoreMath)\n"
      "    huxerui_use_library(media_suite TARGET CoreMath::CoreMath)\n"
      "else ()\n"
      "    huxerui_use_library(media_suite\n"
      "            TARGET CoreMath::CoreMath\n"
      "            URL \"https://github.com/acme/core-math.git\"\n"
      "            COMMIT \"0123456789abcdef0123456789abcdef01234567\"\n"
      "    )\n"
      "endif ()");
  const std::size_t local_guard_pos = root_cmake.find("if (NOT TARGET LocalBase::LocalBase)");
  const std::size_t local_use_pos =
      root_cmake.find("huxerui_use_library(media_suite\n        TARGET LocalBase::LocalBase\n)");
  REQUIRE(configure_pos != std::string::npos);
  REQUIRE(open_ui_pos != std::string::npos);
  REQUIRE(core_math_pos != std::string::npos);
  REQUIRE(local_guard_pos != std::string::npos);
  REQUIRE(local_use_pos != std::string::npos);
  REQUIRE(configure_pos < open_ui_pos);
  REQUIRE(open_ui_pos < core_math_pos);
  REQUIRE(core_math_pos < local_guard_pos);

  // Stage slice binaries with project-root ownership checks, SONAME naming, and Windows Debug/Release DLL+import-lib.
  TemporaryDirectory temporary;
  const std::filesystem::path project_root = temporary.Path() / "MediaSuite";
  const std::filesystem::path vendor_dir = project_root / "3rdparty/macos";
  const std::filesystem::path external_dir = temporary.Path() / "outside-homebrew";
  std::filesystem::create_directories(vendor_dir);
  std::filesystem::create_directories(external_dir);
  const std::filesystem::path vendored_dylib = vendor_dir / "libvendor_codec.dylib";
  const std::filesystem::path external_dylib = external_dir / "libssl.3.dylib";
  std::ofstream(vendored_dylib) << "vendored";
  std::ofstream(external_dylib) << "external";

  BuiltLibraryMetadata mac_slice_meta = complex_meta;
  mac_slice_meta.bundled_targets.push_back({BundledLibraryTargetKind::Shared, "vendor_codec", true, vendored_dylib,
                                            "libvendor_codec.dylib", vendored_dylib});
  PackagedPlatformLibrary mac_packaged{"macos", mac_slice_meta, {}, std::nullopt};
  StageLibrarySliceBinaries(mac_packaged, project_root, "universal", mac_slice_meta);
  REQUIRE(mac_packaged.archives.size() == 4);
  REQUIRE(mac_packaged.archives[0].relative_destination == std::filesystem::path("universal/libmedia_suite.a"));
  REQUIRE(mac_packaged.archives[1].relative_destination == std::filesystem::path("universal/libinternal_helper.a"));
  REQUIRE(mac_packaged.archives[2].relative_destination == std::filesystem::path("universal/libdsp_engine.1.dylib"));
  REQUIRE(mac_packaged.archives[3].relative_destination == std::filesystem::path("universal/libvendor_codec.dylib"));
  REQUIRE(mac_packaged.bundled_dependencies.size() == 3);

  const std::string mac_target_cmake = RenderPrebuiltPlatformTargetCMake(
      "macos", "media_suite", "Acme::MediaSuite", mac_packaged.archive_filename, mac_slice_meta,
      mac_packaged.bundled_dependencies);
  REQUIRE(mac_target_cmake.find("add_library(_huxerui_prebuilt_media_suite_dep_0_internal_helper STATIC IMPORTED "
                                "GLOBAL)") != std::string::npos);
  REQUIRE(mac_target_cmake.find("add_library(_huxerui_prebuilt_media_suite_dep_1_dsp_engine SHARED IMPORTED GLOBAL)") !=
          std::string::npos);
  REQUIRE(mac_target_cmake.find("\"$<LINK_ONLY:_huxerui_prebuilt_media_suite_dep_1_dsp_engine>\"") !=
          std::string::npos);

  const std::string linux_target_cmake = RenderPrebuiltPlatformTargetCMake(
      "linux", "media_suite", "Acme::MediaSuite", "libmedia_suite.a", mac_slice_meta,
      mac_packaged.bundled_dependencies);
  REQUIRE(linux_target_cmake.find("IMPORTED_SONAME \"libdsp_engine.1.dylib\"") != std::string::npos);

  // Windows Debug + Release staging preserves distinct Debug/Release DLL and import .lib names.
  const std::filesystem::path win_build = temporary.Path() / "win-build";
  std::filesystem::create_directories(win_build / "Debug");
  std::filesystem::create_directories(win_build / "Release");
  const std::filesystem::path dbg_main = win_build / "Debug/media_suite_d.lib";
  const std::filesystem::path rel_main = win_build / "Release/media_suite.lib";
  const std::filesystem::path dbg_dll = win_build / "Debug/dsp_engine_d.dll";
  const std::filesystem::path dbg_imp = win_build / "Debug/dsp_engine_d.lib";
  const std::filesystem::path rel_dll = win_build / "Release/dsp_engine.dll";
  const std::filesystem::path rel_imp = win_build / "Release/dsp_engine.lib";
  for (const auto& file : {dbg_main, rel_main, dbg_dll, dbg_imp, rel_dll, rel_imp}) {
    std::ofstream(file) << "bin";
  }
  BuiltLibraryMetadata win_dbg_meta;
  win_dbg_meta.target = "media_suite";
  win_dbg_meta.artifact = dbg_main;
  win_dbg_meta.bundled_targets = {{BundledLibraryTargetKind::Shared, "dsp_engine", false, dbg_dll, {}, dbg_imp}};
  BuiltLibraryMetadata win_rel_meta;
  win_rel_meta.target = "media_suite";
  win_rel_meta.artifact = rel_main;
  win_rel_meta.bundled_targets = {{BundledLibraryTargetKind::Shared, "dsp_engine", false, rel_dll, {}, rel_imp}};

  PackagedPlatformLibrary win_packaged{"windows", win_rel_meta, {}, std::nullopt};
  StageLibrarySliceBinaries(win_packaged, project_root, "x86_64/Debug", win_dbg_meta, true);
  StageLibrarySliceBinaries(win_packaged, project_root, "x86_64/Release", win_rel_meta, false);
  REQUIRE(win_packaged.archives.size() == 6);
  REQUIRE(win_packaged.bundled_dependencies.size() == 1);
  const std::string win_target_cmake = RenderPrebuiltPlatformTargetCMake(
      "windows", "media_suite", "Acme::MediaSuite", win_packaged.archive_filename, win_rel_meta,
      win_packaged.bundled_dependencies, win_packaged.debug_archive_filename);
  REQUIRE(win_target_cmake.find("IMPORTED_CONFIGURATIONS \"RELEASE;DEBUG\"") != std::string::npos);
  REQUIRE(win_target_cmake.find("x86_64/Debug/media_suite_d.lib") != std::string::npos);
  REQUIRE(win_target_cmake.find("x86_64/Release/media_suite.lib") != std::string::npos);
  REQUIRE(win_target_cmake.find("IMPORTED_LOCATION_DEBUG \"${_huxerui_dep_dbg}\"") != std::string::npos);
  REQUIRE(win_target_cmake.find("IMPORTED_IMPLIB_DEBUG \"${_huxerui_dep_dbg_lib}\"") != std::string::npos);
  REQUIRE(win_target_cmake.find("x86_64/Debug/dsp_engine_d.dll") != std::string::npos);
  REQUIRE(win_target_cmake.find("x86_64/Debug/dsp_engine_d.lib") != std::string::npos);

  // Reject external IMPORTED targets outside project_root.
  BuiltLibraryMetadata external_imported_meta = win_rel_meta;
  external_imported_meta.bundled_targets = {
      {BundledLibraryTargetKind::Shared, "OpenSSL::SSL", true, external_dylib, {}, external_dylib}};
  PackagedPlatformLibrary bad_ext{"macos", external_imported_meta, {}, std::nullopt};
  REQUIRE_THROWS_WITH(StageLibrarySliceBinaries(bad_ext, project_root, "arm64", external_imported_meta),
                      Catch::Matchers::ContainsSubstring("cannot package external target 'OpenSSL::SSL'"));

  // Reject raw file paths in link_libraries (including Windows backslash paths).
  const BuiltLibraryMetadata win_backslash_meta = ParseBuiltLibraryMetadata(
      "schema=1\n"
      "target=media_suite\n"
      "artifact=C:\\build\\media_suite.lib\n"
      "link_libraries=3rdparty\\foo.lib;escaped\\;item\n");
  REQUIRE(win_backslash_meta.link_libraries == std::vector<std::string>{"3rdparty\\foo.lib", "escaped;item"});
  PackagedPlatformLibrary bad_win_raw{"windows", win_backslash_meta, {}, std::nullopt};
  REQUIRE_THROWS_WITH(StageLibrarySliceBinaries(bad_win_raw, project_root, "x86_64/Release", win_backslash_meta),
                      Catch::Matchers::ContainsSubstring("cannot package raw library path '3rdparty\\foo.lib'"));

  BuiltLibraryMetadata raw_path_meta;
  raw_path_meta.target = "media_suite";
  raw_path_meta.artifact = rel_main;
  raw_path_meta.link_libraries = {"/opt/homebrew/lib/libfoo.dylib"};
  PackagedPlatformLibrary bad_raw{"macos", raw_path_meta, {}, std::nullopt};
  REQUIRE_THROWS_WITH(StageLibrarySliceBinaries(bad_raw, project_root, "arm64", raw_path_meta),
                      Catch::Matchers::ContainsSubstring("cannot package raw library path"));

  // Reject UNKNOWN IMPORTED targets (such as find_package Find* modules) instead of silently dropping them.
  const BuiltLibraryMetadata unknown_imported_meta = ParseBuiltLibraryMetadata(
      "schema=1\n"
      "target=media_suite\n"
      "artifact=/build/libmedia_suite.a\n"
      "bundled_target=UNKNOWN\tZLIB::ZLIB\t1\t/usr/lib/libz.so\t\t/usr/lib/libz.so\n");
  REQUIRE(unknown_imported_meta.bundled_targets.size() == 1);
  REQUIRE(unknown_imported_meta.bundled_targets[0].kind == BundledLibraryTargetKind::Unknown);
  PackagedPlatformLibrary bad_unknown{"linux", unknown_imported_meta, {}, std::nullopt};
  REQUIRE_THROWS_WITH(StageLibrarySliceBinaries(bad_unknown, project_root, "x86_64", unknown_imported_meta),
                      Catch::Matchers::ContainsSubstring("cannot package UNKNOWN IMPORTED target 'ZLIB::ZLIB'"));

  // Reject dynamic libraries on iOS and Web, while allowing bundled STATIC helpers on both.
  for (const std::string_view static_only_platform : {"ios", "web"}) {
    BuiltLibraryMetadata shared_on_static_only;
    shared_on_static_only.target = "media_suite";
    shared_on_static_only.artifact = rel_main;
    shared_on_static_only.bundled_targets = {
        {BundledLibraryTargetKind::Shared, "dsp_engine", false, vendored_dylib, {}, vendored_dylib}};
    PackagedPlatformLibrary bad_platform{std::string(static_only_platform), shared_on_static_only, {}, std::nullopt};
    REQUIRE_THROWS_WITH(StageLibrarySliceBinaries(bad_platform, project_root, "slice", shared_on_static_only),
                        Catch::Matchers::ContainsSubstring("do not support"));

    BuiltLibraryMetadata static_helper_meta;
    static_helper_meta.target = "media_suite";
    static_helper_meta.artifact = rel_main;
    static_helper_meta.bundled_targets = {
        {BundledLibraryTargetKind::Static, "helper_math", false, dbg_main, {}, dbg_main}};
    PackagedPlatformLibrary ok_platform{std::string(static_only_platform), static_helper_meta, {}, std::nullopt};
    REQUIRE_NOTHROW(StageLibrarySliceBinaries(ok_platform, project_root, "slice", static_helper_meta));
    REQUIRE(ok_platform.archives.size() == 2);
  }

  // Reject Windows shared libraries missing a .lib import library.
  BuiltLibraryMetadata missing_implib;
  missing_implib.target = "media_suite";
  missing_implib.artifact = rel_main;
  missing_implib.bundled_targets = {{BundledLibraryTargetKind::Shared, "no_exports", false, rel_dll, {}, rel_dll}};
  PackagedPlatformLibrary bad_win{"windows", missing_implib, {}, std::nullopt};
  REQUIRE_THROWS_WITH(StageLibrarySliceBinaries(bad_win, project_root, "x86_64/Release", missing_implib),
                      Catch::Matchers::ContainsSubstring("missing its import library (.lib)"));
}
