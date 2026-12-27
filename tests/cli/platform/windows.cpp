#include "support.h"

#if defined(_WIN32) && !defined(_DLL)
#include <memory>
#include <type_traits>
#include <windows.h>
#endif

using namespace huxerui::cli::test;

TEST_CASE("HuxerUICliCreatesWindowsPlatformShell") {
  TemporaryDirectory temporary;
  const auto invocation = Invoke(temporary.Path(),
      {"create", "app", "Sample-App", "--id", "dev.example.sampleapp", "--platform", "windows"});
  REQUIRE(invocation.result == 0);
  const auto project = temporary.Path() / "Sample-App";
  REQUIRE(std::filesystem::is_regular_file(project / "platform/windows/main.cpp"));
  REQUIRE(std::filesystem::is_regular_file(project / "platform/windows/app.manifest"));
  REQUIRE(std::filesystem::is_regular_file(project / "platform/windows/app.ico"));
  REQUIRE(std::filesystem::is_regular_file(project / "platform/windows/app.rc.in"));
  REQUIRE(std::filesystem::is_regular_file(project / "platform/windows/huxerui.cmake"));
  REQUIRE(std::filesystem::is_regular_file(project / "platform/windows/package/Bundle.wxs.in"));
  REQUIRE(std::filesystem::is_regular_file(project / "platform/windows/package/Package.wxs.in"));
  REQUIRE(std::filesystem::is_regular_file(project / "platform/windows/package/src/app.cpp"));
  REQUIRE(std::filesystem::is_regular_file(project / "platform/windows/package/src/main.cpp"));
  const auto installer_resources = project / "platform/windows/package/resources";
  for (const std::string locale : {"zh", "zh-Hant", "zh-HK", "ja", "ko", "de", "fr", "es", "pt-BR"}) {
    const auto catalog = installer_resources / ("strings-" + locale) / "common.properties";
    REQUIRE(std::filesystem::is_regular_file(catalog));
    const std::string strings = Read(catalog);
    REQUIRE(strings.find("force_close_warning = ") != std::string::npos);
    REQUIRE(strings.find("launch_app = ") != std::string::npos);
    REQUIRE(strings.find("free_space = ") != std::string::npos);
    REQUIRE(strings.find("approving = ") != std::string::npos);
    REQUIRE(strings.find("installer_busy = ") != std::string::npos);
    REQUIRE(strings.find("retry_busy = ") != std::string::npos);
    REQUIRE(strings.find("recovered = ") != std::string::npos);
    REQUIRE(strings.find("copy_details = ") != std::string::npos);
    REQUIRE(strings.find("installing_files = ") != std::string::npos);
    REQUIRE(strings.find("waiting_for_result = ") != std::string::npos);
    REQUIRE(strings.find("waiting_for_apps = ") != std::string::npos);
  }
  const std::string installer_app = Read(project / "platform/windows/package/src/app.cpp");
  REQUIRE(installer_app.find("HuxerTheme") != std::string::npos);
  REQUIRE(installer_app.find("MaterialTheme") == std::string::npos);
  REQUIRE(installer_app.find("status.default_destination") != std::string::npos);
  REQUIRE(installer_app.find("status.default_create_desktop_shortcut") != std::string::npos);
  REQUIRE(installer_app.find("UseTaskScope()") != std::string::npos);
  REQUIRE(installer_app.find("co_await installer.ChooseDestinationAsync") != std::string::npos);
  REQUIRE(installer_app.find("installer.Install({") != std::string::npos);
  REQUIRE(installer_app.find("#include <installer_resources.h>") != std::string::npos);
  REQUIRE(installer_app.find("installer_strings::create_desktop_shortcut") != std::string::npos);
  REQUIRE(installer_app.find("installer_strings::application_setup") != std::string::npos);
  REQUIRE(installer_app.find("installer_strings::ready_to_install") != std::string::npos);
  REQUIRE(installer_app.find("installer_strings::files_in_use") != std::string::npos);
  REQUIRE(installer_app.find("InstallerPromptChoice::TryAgain") != std::string::npos);
  REQUIRE(installer_app.find("\"Ready to install\"") == std::string::npos);
  REQUIRE(installer_app.find("TextFieldVariant::Outlined") != std::string::npos);
  REQUIRE(installer_app.find("Border(ring)") != std::string::npos);
  REQUIRE(installer_app.find(".Get()") == std::string::npos);
  const std::string windows_cmake = Read(project / "platform/windows/huxerui.cmake");
  const std::size_t installer_block = windows_cmake.find("huxerui_add_windows_installer(");
  REQUIRE(installer_block != std::string::npos);
  REQUIRE(windows_cmake.find("\"${HUXERUI_WINDOWS_MANIFEST}\"", installer_block) != std::string::npos);
  REQUIRE(windows_cmake.find("\"${HUXERUI_WINDOWS_RESOURCE}\"", installer_block) != std::string::npos);
  const std::string default_installer_strings = Read(installer_resources / "strings/common.properties");
  REQUIRE(default_installer_strings.find("ready_to_install = Ready to install") != std::string::npos);
  REQUIRE(default_installer_strings.find("application_setup = APPLICATION SETUP") != std::string::npos);
  REQUIRE(default_installer_strings.find("files_in_use = Close applications") != std::string::npos);
  REQUIRE(default_installer_strings.find("guided_setup") == std::string::npos);
  REQUIRE(default_installer_strings.find("platform_windows") == std::string::npos);
  const std::string installer_bundle = Read(project / "platform/windows/package/Bundle.wxs.in");
  REQUIRE(installer_bundle.find("IconSourceFile=\"!(bindpath.Project)\\app.ico\"") != std::string::npos);
  REQUIRE(installer_bundle.find("Name=\"InstallFolder\" Type=\"formatted\"") != std::string::npos);
  REQUIRE(installer_bundle.find("Name=\"CreateDesktopShortcut\" Type=\"numeric\"") != std::string::npos);
  REQUIRE(installer_bundle.find("Name=\"HuxerUIApplications\" Type=\"string\" Value=\"sample_app.exe\"") !=
          std::string::npos);
  REQUIRE(installer_bundle.find("Name=\"HuxerUIMsiUpgradeCode\"") != std::string::npos);
  REQUIRE(installer_bundle.find("Name=\"HuxerUIAppClosePolicy\" Type=\"string\" Value=\"close\"") != std::string::npos);
  REQUIRE(installer_bundle.find("MsiProperty Name=\"MSIRESTARTMANAGERCONTROL\" Value=\"Disable\"") !=
          std::string::npos);
  const std::string installer_package = Read(project / "platform/windows/package/Package.wxs.in");
  REQUIRE(installer_package.find("SetProperty Id=\"ARPINSTALLLOCATION\" Value=\"[INSTALLFOLDER]\"") !=
          std::string::npos);
  REQUIRE(installer_package.find("MSIRESTARTMANAGERCONTROL") == std::string::npos);
  REQUIRE(installer_package.find("Icon Id=\"ApplicationIcon\"") != std::string::npos);
  REQUIRE(installer_package.find("Property Id=\"ARPPRODUCTICON\" Value=\"ApplicationIcon\"") !=
          std::string::npos);
  REQUIRE(installer_package.find("Icon=\"ApplicationIcon\"") != std::string::npos);
  REQUIRE(installer_package.find("Feature Id=\"DesktopShortcut\"") != std::string::npos);
  REQUIRE(installer_package.find("StandardDirectory Id=\"DesktopFolder\"") != std::string::npos);
  REQUIRE(Read(project / "platform/windows/main.cpp").find("RunApplication()") != std::string::npos);
  REQUIRE(Read(project / "platform/windows/app.ico").starts_with(std::string("\0\0\1\0", 4)));
}

TEST_CASE("HuxerUICliAddsTheSameWindowsInstallerToNewAndExistingMcppApps") {
  for (const bool direct : {true, false}) {
    TemporaryDirectory temporary;
    const auto project = temporary.Path() / "Sample-App";
    REQUIRE(Invoke(temporary.Path(), {"create", "app", "Sample-App", "--build-system", "mcpp", "--platform",
                                      direct ? "windows" : "linux", "--agent", "none"}).result == 0);
    if (!direct) {
      REQUIRE(Invoke(project, {"platform", "add", "windows"}).result == 0);
    }
    const auto package = project / "platform/windows/package";
    REQUIRE(std::filesystem::is_regular_file(package / "build.mcpp"));
    const auto manifest = Read(package / "mcpp.toml.in");
    REQUIRE(manifest.find("@HUXERUI_HOME@") != std::string::npos);
    REQUIRE(manifest.find("[targets.sample_app-Installer]") != std::string::npos);
    REQUIRE(manifest.find("resources = \"../../platform/windows/package/resources\"") != std::string::npos);
    REQUIRE(manifest.find("resource_namespace = \"installer\"") != std::string::npos);
    REQUIRE(Read(package / "build.mcpp").find("../../platform/windows/package/src/app.cpp") != std::string::npos);
    const auto bundle = Read(package / "Bundle.wxs.in");
    REQUIRE(bundle.find("!(bindpath.Installer)\\sample_app-Installer.exe") != std::string::npos);
    REQUIRE(Read(package / "Package.wxs.in").find("[INSTALLFOLDER]sample_app.exe") != std::string::npos);
    REQUIRE(manifest.find("features = [\"windows-installer\"]") != std::string::npos);
    REQUIRE(manifest.find("icon = \"app.ico\"") != std::string::npos);
    REQUIRE(Read(project / "mcpp.toml").find("windows-installer") == std::string::npos);
  }
}

TEST_CASE("HuxerUICliCreatesStableWindowsBuildCommands") {
  TemporaryDirectory temporary;
  const huxerui::cli::PlatformDriver* windows = huxerui::cli::FindPlatformDriver("windows");
  REQUIRE(windows != nullptr);
  const huxerui::cli::PlatformCommandContext context{
      temporary.Path() / "sample",
      temporary.Path() / "sdk",
      temporary.Path() / "sample/.huxerui/build/windows/release",
      "Ninja",
      "release",
      {},
  };

  const std::vector<huxerui::cli::ProcessCommand> commands = windows->BuildCommands(context);

  REQUIRE(commands.size() == 2);
  REQUIRE(commands[0].executable == "cmake");
  REQUIRE(
      commands[0].arguments ==
      std::vector<std::string>{
          "-G",
          "Ninja",
          "-S",
          context.project_root.string(),
          "-B",
          context.build_directory.string(),
          "-DCMAKE_BUILD_TYPE=Release",
          "-DHUXERUI_HOME=" + context.huxerui_home.string(),
          "-DHUXERUI_PACKAGE=OFF",
          "-DCMAKE_CXX_COMPILER=cl",
      }
  );
  REQUIRE(
      commands[1].arguments ==
      std::vector<std::string>{
          "--build",
          context.build_directory.string(),
          "--config",
          "Release",
      }
  );

  std::filesystem::create_directories(context.huxerui_home / "cmake");
  std::ofstream(context.huxerui_home / "cmake/HuxerUIGenerateWixPayloads.cmake") << "# payloads\n";
  huxerui::cli::PlatformCommandContext package_context = context;
  package_context.package = true;
  const std::vector<huxerui::cli::ProcessCommand> package_build_commands = windows->BuildCommands(package_context);
  const std::filesystem::path wix_root = context.project_root / ".huxerui/package/windows/dependencies/wix";
  REQUIRE(package_build_commands.size() == 2);
  REQUIRE(
      package_build_commands[0].arguments ==
      std::vector<std::string>{
          "-G", "Ninja", "-S", context.project_root.string(), "-B", context.build_directory.string(),
          "-DCMAKE_BUILD_TYPE=Release", "-DHUXERUI_HOME=" + context.huxerui_home.string(),
          "-DHUXERUI_PACKAGE=ON", "-DCMAKE_CXX_COMPILER=cl", "-DHUXERUI_PACKAGE_FORMAT=setup",
          "-DHUXERUI_WIX_ROOT=" + wix_root.string(),
      }
  );

  const std::filesystem::path package_plan = context.build_directory / "huxerui-package/windows/Release/package.json";
  const std::filesystem::path installer_plan = temporary.Path() / "installer.json";
  const std::filesystem::path installer = "sample-installer.exe";
  const std::filesystem::path package_source = temporary.Path() / "Package.wxs";
  const std::filesystem::path bundle_source = temporary.Path() / "Bundle.wxs";
  const std::filesystem::path wix = temporary.Path() / "wix.exe";
  std::filesystem::create_directories(package_plan.parent_path());
  std::ofstream(package_plan) << "{\n"
                                 "  \"target\": \"sample\",\n"
                                 "  \"version\": \"1.2.3\",\n"
                                 "  \"installComponent\": \"HuxerUIApplication\",\n"
                                 "  \"packageSource\": \""
                              << package_source.generic_string() << "\",\n"
                              << "  \"bundleSource\": \"" << bundle_source.generic_string() << "\",\n"
                              << "  \"installerPlan\": \"" << installer_plan.generic_string() << "\"\n"
                              << "}\n";
  std::ofstream(installer_plan) << "{\n"
                                   "  \"wix\": \""
                                << wix.generic_string() << "\",\n"
                                << "  \"installer\": \"" << installer.generic_string() << "\",\n"
                                << "  \"installComponent\": \"HuxerUIInstaller_sample\"\n"
                                << "}\n";

  const std::vector<huxerui::cli::ProcessCommand> package_commands = windows->PackageCommands(package_context);
  REQUIRE(package_commands.size() == 9);
  REQUIRE(package_commands[5].arguments[5] == "HuxerUIInstaller_sample");
  REQUIRE(std::filesystem::path(package_commands[6].executable).generic_string() == wix.generic_string());
  REQUIRE(package_commands[7].executable == "cmake");
  REQUIRE(std::filesystem::path(package_commands[8].executable).generic_string() == wix.generic_string());
  const std::filesystem::path installer_payloads =
      context.project_root / ".huxerui/package/windows/release/installer-payloads.wxs";
  const std::string project_bind_path = "Project=" + (context.project_root / "platform/windows").string();
  REQUIRE(std::find(package_commands[6].arguments.begin(), package_commands[6].arguments.end(), project_bind_path) !=
          package_commands[6].arguments.end());
  REQUIRE(std::find(package_commands[8].arguments.begin(), package_commands[8].arguments.end(), project_bind_path) !=
          package_commands[8].arguments.end());
  REQUIRE(std::any_of(package_commands[8].arguments.begin(), package_commands[8].arguments.end(),
                      [&installer_payloads](const std::string& argument) {
                        return std::filesystem::path(argument).generic_string() == installer_payloads.generic_string();
                      }));
  const std::vector<huxerui::cli::PackageArtifact> package_artifacts = windows->PackageArtifacts(package_context);
  REQUIRE(package_artifacts == std::vector<huxerui::cli::PackageArtifact>{{
                                   context.project_root / ".huxerui/package/windows/release/sample-Setup-1.2.3.exe",
                                   "sample-Setup-1.2.3.exe",
                               }});
}

TEST_CASE("HuxerUICliStagesPortableWindowsPackagesWithoutWix") {
  TemporaryDirectory temporary;
  const auto* windows = huxerui::cli::FindPlatformDriver("windows");
  REQUIRE(windows != nullptr);
  huxerui::cli::PlatformCommandContext context{
      temporary.Path(), temporary.Path() / "sdk", temporary.Path() / "build", "Ninja", "release", {}, true};
  const auto root = context.build_directory / "huxerui-package/windows/Release";
  std::filesystem::create_directories(root);
  std::ofstream(root / "package.json")
      << R"({"target":"sample","version":"1.2.3","installComponent":"App"})";
  // Setup and ZIP share a build directory. The installer may have left a second application plan there.
  for (const auto* target : {"sample", "sample_installer"}) {
    const auto directory = context.build_directory / "huxerui-integration" / target / "Release";
    std::filesystem::create_directories(directory);
    std::ofstream(directory / "app.json") << "{}";
  }

  context.package_format = "zip";
  const auto zip_build = windows->BuildCommands(context);
  REQUIRE(zip_build.front().arguments.back() == "-DHUXERUI_PACKAGE_FORMAT=zip");
  const auto zip = windows->PackageCommands(context);
  REQUIRE(zip.size() == 4);
  REQUIRE(zip[2].arguments[5] == "App");
  REQUIRE(zip.back().arguments[4] == "--format=zip");
  REQUIRE(zip.back().working_directory == context.project_root / ".huxerui/package/windows/release/staging");
  REQUIRE(windows->PackageArtifacts(context).front().destination == "sample-1.2.3.zip");

  context.package_format = "exe";
  const auto exe_build = windows->BuildCommands(context);
  REQUIRE(exe_build.front().arguments.back() == "-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded");
  const auto exe = windows->PackageCommands(context);
  REQUIRE(exe.size() == 3);
  REQUIRE(exe.back().arguments == zip[2].arguments);
}

#if defined(_WIN32) && !defined(_DLL)
TEST_CASE("HuxerUICliEmbedsStagedWindowsResourcesWithoutModifyingTheInput") {
  using huxerui::cli::detail::PackageWindowsExecutable;
  TemporaryDirectory temporary;
  const auto stage = temporary.Path() / "stage";
  const auto resources = stage / "sample.resources/huxerui";
  const auto output = temporary.Path() / "output";
  std::filesystem::create_directories(resources / "app/raw");
  std::ofstream(resources / "resources.bin") << "index";
  std::ofstream(resources / "app/raw/file.txt") << "content";
  std::ofstream(resources / "app/raw/empty.txt");

  // This test executable already uses the same static CRT as a single-file application.
  std::wstring self(32768, L'\0');
  const auto length = GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size()));
  REQUIRE(length > 0);
  self.resize(length);
  std::filesystem::copy_file(self, stage / "sample.exe");
  std::ofstream(stage / "private.dll") << "extra dependency";
  REQUIRE_THROWS_WITH(PackageWindowsExecutable(stage, "sample.exe", output),
                      Catch::Matchers::ContainsSubstring("--format zip"));
  REQUIRE_FALSE(std::filesystem::exists(output / "sample.exe"));
  std::filesystem::remove(stage / "private.dll");

  const auto packaged = PackageWindowsExecutable(stage, "sample.exe", output);
  REQUIRE(std::filesystem::file_size(stage / "sample.exe") == std::filesystem::file_size(self));
  REQUIRE(packaged.source == output / "sample.exe");
  const std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)> module(
      LoadLibraryExW(packaged.source.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE), FreeLibrary);
  REQUIRE(module != nullptr);
  REQUIRE(FindResourceW(module.get(), L"huxerui/resources.bin", L"HUXERUI"));
  REQUIRE(FindResourceW(module.get(), L"huxerui/app/raw/empty.txt", L"HUXERUI_EMPTY"));
  const auto file = FindResourceW(module.get(), L"huxerui/app/raw/file.txt", L"HUXERUI");
  REQUIRE(file);
  const auto* bytes = static_cast<const char*>(LockResource(LoadResource(module.get(), file)));
  REQUIRE(bytes);
  REQUIRE(std::string_view(bytes, SizeofResource(module.get(), file)) == "content");
}
#endif

TEST_CASE("HuxerUICliRejectsDeviceSelectionForDesktopRunsBeforeBuilding") {
  TemporaryDirectory temporary;
  REQUIRE(Invoke(temporary.Path(), {"create", "app", "sample", "--platform", "windows"}).result == 0);
  const std::filesystem::path project = temporary.Path() / "sample";
  const std::vector<std::string_view> arguments{
      "r", "windows", "-d", "phone", "--sdk", HUXERUI_TEST_SOURCE_DIRECTORY
  };
  std::ostringstream output;
  std::ostringstream error;
  std::istringstream input;

  const int result = huxerui::cli::Run(
      arguments,
      project,
      {temporary.Path(), huxerui::cli::SdkLocationSource::Executable},
      input,
      output,
      error
  );

  REQUIRE(result == 2);
  REQUIRE(error.str().find("--device is not supported for platform windows") != std::string::npos);
  REQUIRE(output.str().empty());
}

#if defined(_WIN32)
TEST_CASE("HuxerUICliRunsWindowsBatchTools") {
  TemporaryDirectory temporary;
  const std::filesystem::path batch = temporary.Path() / "return seven.cmd";
  std::ofstream(batch) << "@exit /b 7\n";

  REQUIRE(huxerui::cli::RunProcess({batch.string(), {}, temporary.Path()}) == 7);
}
#endif
