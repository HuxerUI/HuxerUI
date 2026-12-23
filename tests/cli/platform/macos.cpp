#include "support.h"

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

using namespace huxerui::cli::test;

TEST_CASE("HuxerUICliCreatesMacOSPackageCommands") {
  TemporaryDirectory temporary;
  const huxerui::cli::PlatformDriver* macos = huxerui::cli::FindPlatformDriver("macos");
  REQUIRE(macos != nullptr);
  huxerui::cli::PlatformCommandContext context{
      temporary.Path() / "sample",
      temporary.Path() / "sdk",
      temporary.Path() / "sample/.huxerui/build/macos/release",
      "Ninja",
      "release",
      {},
      true,
  };
  const std::filesystem::path plan = context.build_directory / "huxerui-integration/sample/Release/app.json";
  std::filesystem::create_directories(plan.parent_path());
  std::ofstream(plan) << "{\n"
                         "  \"target\": \"sample\",\n"
                         "  \"name\": \"Sample\",\n"
                         "  \"version\": \"1.2.3\",\n"
                         "  \"installComponent\": \"HuxerUIApplication\"\n"
                         "}\n";

  const std::vector<huxerui::cli::ProcessCommand> build_commands = macos->BuildCommands(context);
  REQUIRE(build_commands.size() == 2);
  REQUIRE(build_commands[1].arguments ==
          std::vector<std::string>{"--build", context.build_directory.string(), "--config", "Release"});
  REQUIRE(std::find(build_commands[0].arguments.begin(), build_commands[0].arguments.end(),
                    "-DHUXERUI_PACKAGE=ON") != build_commands[0].arguments.end());

  auto universal_context = context;
  universal_context.abis = {"arm64", "x86_64"};
  REQUIRE_THROWS_AS(macos->ValidateBuildAbis(universal_context), std::invalid_argument);
  std::filesystem::create_directories(universal_context.huxerui_home);
  std::ofstream(universal_context.huxerui_home / "CMakeLists.txt") << "project(huxerui)\n";
  REQUIRE_NOTHROW(macos->ValidateBuildAbis(universal_context));
  const auto universal_commands = macos->BuildCommands(universal_context);
  const auto& configure = universal_commands.front().arguments;
  REQUIRE(std::ranges::find(configure, "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64") != configure.end());

  const std::vector<huxerui::cli::ProcessCommand> package_commands = macos->PackageCommands(context);
  const std::filesystem::path root = context.project_root / ".huxerui/package/macos/release";
  REQUIRE(package_commands.size() == 3);
  REQUIRE(package_commands[2].arguments.size() == 8);
  REQUIRE(package_commands[2].arguments[0] == "--install");
  REQUIRE(std::filesystem::path(package_commands[2].arguments[1]).generic_string() ==
          context.build_directory.generic_string());
  REQUIRE(package_commands[2].arguments[2] == "--config");
  REQUIRE(package_commands[2].arguments[3] == "Release");
  REQUIRE(package_commands[2].arguments[4] == "--component");
  REQUIRE(package_commands[2].arguments[5] == "HuxerUIApplication");
  REQUIRE(package_commands[2].arguments[6] == "--prefix");
  REQUIRE(std::filesystem::path(package_commands[2].arguments[7]).generic_string() ==
          (root / "staging").generic_string());
#if !(defined(__APPLE__) && TARGET_OS_OSX)
  REQUIRE_THROWS_WITH(macos->PackageArtifacts(context),
                      Catch::Matchers::ContainsSubstring("requires a macOS host"));
#endif

  auto app_context = context;
  app_context.package_format = "app";
  const std::vector<huxerui::cli::ProcessCommand> app_commands = macos->PackageCommands(app_context);
  REQUIRE(app_commands.size() == 3);
  REQUIRE(app_commands.back().arguments[0] == "--install");
  const std::vector<huxerui::cli::PackageArtifact> default_app_artifacts = macos->PackageArtifacts(app_context);
  REQUIRE(default_app_artifacts.size() == 1);
  REQUIRE(default_app_artifacts.front().source.generic_string() == (root / "staging/sample.app").generic_string());
  REQUIRE(default_app_artifacts.front().destination == "sample.app");

  std::ofstream(plan) << "{\n"
                         "  \"target\": \"sample\",\n"
                         "  \"name\": \"Sample\",\n"
                         "  \"version\": \"1.2.3\",\n"
                         "  \"bundle\": \"/build/Sample App.app\",\n"
                         "  \"installComponent\": \"HuxerUIApplication\"\n"
                         "}\n";

  const std::vector<huxerui::cli::PackageArtifact> custom_app_artifacts = macos->PackageArtifacts(app_context);
  REQUIRE(custom_app_artifacts.size() == 1);
  REQUIRE(custom_app_artifacts.front().source.generic_string() == (root / "staging/Sample App.app").generic_string());
  REQUIRE(custom_app_artifacts.front().destination == "Sample App.app");

  auto zip_context = context;
  zip_context.package_format = "zip";
  const std::vector<huxerui::cli::ProcessCommand> zip_commands = macos->PackageCommands(zip_context);
  REQUIRE(zip_commands.size() == 5);
  REQUIRE(zip_commands[3].executable == "cmake");
  REQUIRE(zip_commands[3].arguments.size() == 4);
  REQUIRE(zip_commands[3].arguments[0] == "-E");
  REQUIRE(zip_commands[3].arguments[1] == "rm");
  REQUIRE(zip_commands[3].arguments[2] == "-f");
  REQUIRE(std::filesystem::path(zip_commands[3].arguments[3]).generic_string() ==
          (root / "sample-1.2.3.zip").generic_string());
  REQUIRE(zip_commands[4].executable == "ditto");
  REQUIRE(zip_commands[4].arguments.size() == 6);
  REQUIRE(zip_commands[4].arguments[0] == "-c");
  REQUIRE(zip_commands[4].arguments[1] == "-k");
  REQUIRE(zip_commands[4].arguments[2] == "--sequesterRsrc");
  REQUIRE(zip_commands[4].arguments[3] == "--keepParent");
  REQUIRE(std::filesystem::path(zip_commands[4].arguments[4]).generic_string() ==
          (root / "staging/Sample App.app").generic_string());
  REQUIRE(std::filesystem::path(zip_commands[4].arguments[5]).generic_string() ==
          (root / "sample-1.2.3.zip").generic_string());
  const std::vector<huxerui::cli::PackageArtifact> zip_artifacts = macos->PackageArtifacts(zip_context);
  REQUIRE(zip_artifacts.size() == 1);
  REQUIRE(zip_artifacts.front().source.generic_string() == (root / "sample-1.2.3.zip").generic_string());
  REQUIRE(zip_artifacts.front().destination == "sample-1.2.3.zip");
}

#if defined(__APPLE__) && TARGET_OS_OSX
TEST_CASE("HuxerUICliChecksMacOSPackagingToolsByFormat") {
  TemporaryDirectory temporary;
  const huxerui::cli::PlatformDriver* macos = huxerui::cli::FindPlatformDriver("macos");
  REQUIRE(macos != nullptr);

  const auto has_check = [](const std::vector<huxerui::cli::EnvironmentDiagnostic>& checks, std::string_view id) {
    return std::ranges::find(checks, id, &huxerui::cli::EnvironmentDiagnostic::id) != checks.end();
  };

  huxerui::cli::EnvironmentRequest dmg_request;
  dmg_request.operation = huxerui::cli::EnvironmentOperation::Package;
  const auto dmg_checks = macos->DiagnoseEnvironment(dmg_request);
  REQUIRE(has_check(dmg_checks, "hdiutil"));
  REQUIRE_FALSE(has_check(dmg_checks, "ditto"));

  huxerui::cli::EnvironmentRequest zip_request;
  zip_request.operation = huxerui::cli::EnvironmentOperation::Package;
  zip_request.package_format = "zip";
  const auto zip_checks = macos->DiagnoseEnvironment(zip_request);
  REQUIRE_FALSE(has_check(zip_checks, "hdiutil"));
  REQUIRE(has_check(zip_checks, "ditto"));

  huxerui::cli::EnvironmentRequest app_request;
  app_request.operation = huxerui::cli::EnvironmentOperation::Package;
  app_request.package_format = "app";
  const auto app_checks = macos->DiagnoseEnvironment(app_request);
  REQUIRE_FALSE(has_check(app_checks, "hdiutil"));
  REQUIRE_FALSE(has_check(app_checks, "ditto"));

  huxerui::cli::PlatformCommandContext context;
  context.project_root = temporary.Path() / "sample";
  context.huxerui_home = temporary.Path() / "sdk";
  context.build_directory = temporary.Path() / "sample/.huxerui/build/macos/release";
  context.cmake_generator = "Ninja";
  context.profile = "release";
  context.package = true;
  const ScopedPath no_tools(temporary.Path() / "empty-bin");
  REQUIRE_THROWS_WITH(macos->BuildCommands(context), Catch::Matchers::ContainsSubstring("requires hdiutil"));
  context.package_format = "zip";
  REQUIRE_THROWS_WITH(macos->BuildCommands(context), Catch::Matchers::ContainsSubstring("requires ditto"));
  context.package_format = "app";
  REQUIRE_NOTHROW(macos->BuildCommands(context));
}

TEST_CASE("HuxerUICliPublishesSignedMacOSAppAndZipPreservingFrameworkSymlinks") {
  TemporaryDirectory temporary;
  const std::filesystem::path source_bundle = temporary.Path() / "built/Sample.app";
  const std::filesystem::path contents = source_bundle / "Contents";
  const std::filesystem::path framework = contents / "Frameworks/Foo.framework";
  std::filesystem::create_directories(contents / "MacOS");
  std::filesystem::create_directories(contents / "Resources");
  std::filesystem::create_directories(framework / "Versions/A/Resources");

  const std::filesystem::path main_c = temporary.Path() / "main.c";
  const std::filesystem::path foo_c = temporary.Path() / "foo.c";
  std::ofstream(main_c) << "int main(void) { return 0; }\n";
  std::ofstream(foo_c) << "int foo(void) { return 7; }\n";
  std::ofstream(contents / "Info.plist")
      << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      << "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
         "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
      << "<plist version=\"1.0\"><dict>\n"
      << "  <key>CFBundleExecutable</key><string>Sample</string>\n"
      << "  <key>CFBundleIdentifier</key><string>com.example.sample</string>\n"
      << "  <key>CFBundleName</key><string>Sample</string>\n"
      << "  <key>CFBundlePackageType</key><string>APPL</string>\n"
      << "  <key>CFBundleVersion</key><string>0.1.0</string>\n"
      << "</dict></plist>\n";
  std::ofstream(framework / "Versions/A/Resources/Info.plist")
      << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      << "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
         "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
      << "<plist version=\"1.0\"><dict>\n"
      << "  <key>CFBundleExecutable</key><string>Foo</string>\n"
      << "  <key>CFBundleIdentifier</key><string>com.example.foo</string>\n"
      << "  <key>CFBundlePackageType</key><string>FMWK</string>\n"
      << "  <key>CFBundleVersion</key><string>A</string>\n"
      << "</dict></plist>\n";

  const std::filesystem::path helper = contents / "MacOS/helper.sh";
  std::ofstream(helper) << "#!/bin/sh\nexit 0\n";
  std::filesystem::permissions(helper, std::filesystem::perms::owner_all);

  REQUIRE(huxerui::cli::RunProcessCapture(
              {"/usr/bin/clang",
               {"-dynamiclib", foo_c.string(), "-install_name", "@rpath/Foo.framework/Versions/A/Foo", "-o",
                (framework / "Versions/A/Foo").string()},
               temporary.Path()})
              .exit_code == 0);
  std::filesystem::create_directory_symlink("A", framework / "Versions/Current");
  std::filesystem::create_symlink("Versions/Current/Foo", framework / "Foo");
  std::filesystem::create_directory_symlink("Versions/Current/Resources", framework / "Resources");
  REQUIRE(huxerui::cli::RunProcessCapture(
              {"/usr/bin/clang", {main_c.string(), "-o", (contents / "MacOS/Sample").string()}, temporary.Path()})
              .exit_code == 0);
  REQUIRE(huxerui::cli::RunProcessCapture({"/usr/bin/codesign", {"--force", "--sign", "-", helper.string()}, {}})
              .exit_code == 0);
  REQUIRE(huxerui::cli::RunProcessCapture({"/usr/bin/codesign", {"--force", "--sign", "-", framework.string()}, {}})
              .exit_code == 0);
  REQUIRE(huxerui::cli::RunProcessCapture(
              {"/usr/bin/codesign", {"--force", "--sign", "-", source_bundle.string()}, {}})
              .exit_code == 0);

  REQUIRE(Invoke(temporary.Path(), {"create", "app", "sample", "--build-system", "cmake,mcpp", "--agent", "none"})
              .result == 0);
  const std::filesystem::path project = temporary.Path() / "sample";

  const std::filesystem::path tools = temporary.Path() / "stub-tools";
  std::filesystem::create_directories(tools);
  {
    std::ofstream cmake_script(tools / "cmake");
    cmake_script << "#!/bin/sh\n"
                 << "if [ \"$1\" = \"--version\" ]; then echo 'cmake version 3.30.0'; exit 0; fi\n"
                 << "if [ \"$1\" = \"-E\" ]; then\n"
                 << "  case \"$2\" in\n"
                 << "    make_directory) shift 2; mkdir -p \"$@\"; exit 0 ;;\n"
                 << "    rm) shift 2; rm \"$@\"; exit 0 ;;\n"
                 << "  esac\n"
                 << "fi\n"
                 << "build_dir=''\n"
                 << "prefix=''\n"
                 << "prev=''\n"
                 << "for arg in \"$@\"; do\n"
                 << "  if [ \"$prev\" = \"-B\" ]; then build_dir=\"$arg\"; fi\n"
                 << "  if [ \"$prev\" = \"--prefix\" ]; then prefix=\"$arg\"; fi\n"
                 << "  prev=\"$arg\"\n"
                 << "done\n"
                 << "if [ -n \"$build_dir\" ]; then\n"
                 << "  mkdir -p \"$build_dir/huxerui-integration/sample/Release\"\n"
                 << "  cat > \"$build_dir/huxerui-integration/sample/Release/app.json\" <<'JSON'\n"
                 << "{\n"
                 << "  \"target\": \"sample\",\n"
                 << "  \"name\": \"Sample\",\n"
                 << "  \"version\": \"0.1.0\",\n"
                 << "  \"bundle\": \"" << source_bundle.generic_string() << "\",\n"
                 << "  \"installComponent\": \"HuxerUIApplication\"\n"
                 << "}\n"
                 << "JSON\n"
                 << "  exit 0\n"
                 << "fi\n"
                 << "if [ -n \"$prefix\" ]; then\n"
                 << "  mkdir -p \"$prefix\"\n"
                 << "  /usr/bin/ditto \"" << source_bundle.string() << "\" \"$prefix/Sample.app\"\n"
                 << "  exit 0\n"
                 << "fi\n";
    std::ofstream mcpp_script(tools / "mcpp");
    mcpp_script << "#!/bin/sh\n"
                << "if [ \"$1\" = \"--version\" ]; then echo 'mcpp 2026.11.17.1'; exit 0; fi\n"
                << "printf '{\"kind\":\"mcpp.pack\",\"data\":{\"artifacts\":[{\"format\":\"app\",\"path\":\"%s\","
                   "\"type\":\"directory\"}]}}\\n' \""
                << source_bundle.generic_string() << "\"\n";
  }
  std::filesystem::permissions(tools / "cmake", std::filesystem::perms::owner_all);
  std::filesystem::permissions(tools / "mcpp", std::filesystem::perms::owner_all);
  const std::string existing_path = huxerui::cli::ReadEnvironmentVariable("PATH").value_or("");
  const ScopedPath stub_tools(tools.string() + (existing_path.empty() ? "" : ":" + existing_path));

  const auto verify_bundle = [](const std::filesystem::path& bundle) {
    REQUIRE(std::filesystem::is_directory(bundle));
    const std::filesystem::path copied_framework = bundle / "Contents/Frameworks/Foo.framework";
    REQUIRE(std::filesystem::is_symlink(copied_framework / "Versions/Current"));
    REQUIRE(std::filesystem::is_symlink(copied_framework / "Foo"));
    REQUIRE(std::filesystem::is_symlink(copied_framework / "Resources"));
    const auto verify =
        huxerui::cli::RunProcessCapture({"/usr/bin/codesign", {"--verify", "--deep", "--strict", bundle.string()}, {}});
    INFO(verify.output);
    REQUIRE(verify.exit_code == 0);
  };

  const Invocation cmake_app =
      Invoke(project, {"package", "macos", "-f", "app", "--sdk", HUXERUI_TEST_SOURCE_DIRECTORY});
  INFO(cmake_app.error);
  REQUIRE(cmake_app.result == 0);
  verify_bundle(project / "dist/macos/Sample.app");

  const Invocation cmake_zip =
      Invoke(project, {"package", "macos", "-f", "zip", "--sdk", HUXERUI_TEST_SOURCE_DIRECTORY});
  INFO(cmake_zip.error);
  REQUIRE(cmake_zip.result == 0);
  const std::filesystem::path zip_file = project / "dist/macos/sample-0.1.0.zip";
  REQUIRE(std::filesystem::is_regular_file(zip_file));
  const std::filesystem::path extracted_cmake = temporary.Path() / "extracted-cmake";
  REQUIRE(huxerui::cli::RunProcessCapture(
              {"/usr/bin/ditto", {"-x", "-k", zip_file.string(), extracted_cmake.string()}, {}})
              .exit_code == 0);
  REQUIRE_FALSE(std::filesystem::exists(std::filesystem::symlink_status(extracted_cmake / "Applications")));
  verify_bundle(extracted_cmake / "Sample.app");

  const Invocation mcpp_app = Invoke(project, {"package", "macos", "--build-system", "mcpp", "-f", "app"});
  INFO(mcpp_app.error);
  REQUIRE(mcpp_app.result == 0);
  verify_bundle(project / "dist/macos/Sample.app");

  const Invocation mcpp_zip = Invoke(project, {"package", "macos", "--build-system", "mcpp", "-f", "zip"});
  INFO(mcpp_zip.error);
  REQUIRE(mcpp_zip.result == 0);
  REQUIRE(std::filesystem::is_regular_file(zip_file));
  const std::filesystem::path extracted_mcpp = temporary.Path() / "extracted-mcpp";
  REQUIRE(huxerui::cli::RunProcessCapture(
              {"/usr/bin/ditto", {"-x", "-k", zip_file.string(), extracted_mcpp.string()}, {}})
              .exit_code == 0);
  verify_bundle(extracted_mcpp / "Sample.app");

  const auto verify_dmg = [&](const std::filesystem::path& dmg_path, std::string_view expected_background,
                              std::string_view expected_volume) {
    REQUIRE(std::filesystem::is_regular_file(dmg_path));
    const std::filesystem::path mount_point = temporary.Path() / "dmg-verify-mount";
    std::filesystem::create_directories(mount_point);
    const auto attach = huxerui::cli::RunProcessCapture(
        {"/usr/bin/hdiutil",
         {"attach", "-readonly", "-noverify", "-noautoopen", "-nobrowse", "-mountpoint", mount_point.string(),
          dmg_path.string()},
         {}});
    INFO(attach.output);
    REQUIRE(attach.exit_code == 0);
    try {
      verify_bundle(mount_point / "Sample.app");
      REQUIRE(std::filesystem::is_symlink(mount_point / "Applications"));
      REQUIRE(std::filesystem::read_symlink(mount_point / "Applications") == "/Applications");
      REQUIRE(std::filesystem::is_regular_file(mount_point / ".background" / expected_background));
      REQUIRE(std::filesystem::is_regular_file(mount_point / ".VolumeIcon.icns"));
      REQUIRE(std::filesystem::is_regular_file(mount_point / ".DS_Store"));
      const std::string ds_store = ReadBinary(mount_point / ".DS_Store");
      REQUIRE(ds_store.starts_with(std::string("\0\0\0\1Bud1", 8)));
      REQUIRE(ds_store.find("bwsp") != std::string::npos);
      REQUIRE(ds_store.find("icvp") != std::string::npos);
      REQUIRE(ds_store.find("pBBk") != std::string::npos);
      REQUIRE(ds_store.find("/Volumes/" + std::string(expected_volume)) != std::string::npos);
      REQUIRE(ds_store.find(project.string()) == std::string::npos);
    } catch (...) {
      huxerui::cli::RunProcessCapture({"/usr/bin/hdiutil", {"detach", mount_point.string(), "-force"}, {}});
      throw;
    }
    REQUIRE(huxerui::cli::RunProcessCapture({"/usr/bin/hdiutil", {"detach", mount_point.string()}, {}}).exit_code == 0);
    std::filesystem::remove_all(mount_point);
  };

  std::filesystem::copy_file(project / "platform/macos/AppIcon.icns", contents / "Resources/AppIcon.icns",
                             std::filesystem::copy_options::overwrite_existing);
  REQUIRE(huxerui::cli::RunProcessCapture(
              {"/usr/bin/codesign", {"--force", "--sign", "-", source_bundle.string()}, {}})
              .exit_code == 0);

  const std::filesystem::path dmg_file = project / "dist/macos/sample-0.1.0.dmg";
  const Invocation cmake_dmg = Invoke(project, {"package", "macos", "--sdk", HUXERUI_TEST_SOURCE_DIRECTORY});
  INFO(cmake_dmg.error);
  REQUIRE(cmake_dmg.result == 0);
  verify_dmg(dmg_file, "background.tiff", "Sample");

  const Invocation mcpp_dmg = Invoke(project, {"package", "macos", "--build-system", "mcpp"});
  INFO(mcpp_dmg.error);
  REQUIRE(mcpp_dmg.result == 0);
  verify_dmg(dmg_file, "background.tiff", "sample");

  std::ofstream(project / "platform/macos/dmg-background.png", std::ios::binary) << "custom-png";
  std::filesystem::copy_file(project / "platform/macos/AppIcon.icns", project / "platform/macos/VolumeIcon.icns",
                             std::filesystem::copy_options::overwrite_existing);
  const Invocation custom_dmg = Invoke(project, {"package", "macos", "--sdk", HUXERUI_TEST_SOURCE_DIRECTORY});
  INFO(custom_dmg.error);
  REQUIRE(custom_dmg.result == 0);
  verify_dmg(dmg_file, "background.png", "Sample");
}
#endif
