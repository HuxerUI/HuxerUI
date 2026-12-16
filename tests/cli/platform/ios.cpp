#include "support.h"

#include <cstdlib>

#include "ios_signing.h"

using namespace huxerui::cli::test;

TEST_CASE("HuxerUICliCreatesIosBuildAndRunCommands") {
  TemporaryDirectory temporary;
  const huxerui::cli::PlatformDriver* ios = huxerui::cli::FindPlatformDriver("ios");
  REQUIRE(ios != nullptr);
  const std::vector<huxerui::cli::GeneratedFile> shell =
      ios->CreateShell(huxerui::cli::MakeProjectTemplateContext("Sample-App"));
  const auto base_configuration = std::find_if(shell.begin(), shell.end(), [](const huxerui::cli::GeneratedFile& file) {
    return file.path == "Config/Base.xcconfig";
  });
  REQUIRE(base_configuration != shell.end());
  REQUIRE(base_configuration->content.find("com.example.sampleapp") != std::string::npos);
  REQUIRE(base_configuration->content.find("HUXERUI_LINK_OPTIONS_FILE") != std::string::npos);
  REQUIRE(base_configuration->content.find("IPHONEOS_DEPLOYMENT_TARGET = 15.0") != std::string::npos);
  REQUIRE(base_configuration->content.find("HEADER_SEARCH_PATHS") != std::string::npos);
  REQUIRE(base_configuration->content.find("@\"$(HUXERUI_LINK_OPTIONS_FILE)\"") != std::string::npos);
  REQUIRE(base_configuration->content.find("-framework UIKit") == std::string::npos);
  const auto app_icon = std::find_if(shell.begin(), shell.end(), [](const huxerui::cli::GeneratedFile& file) {
    return file.path == "App/Assets.xcassets/AppIcon.appiconset/AppIcon-1024.png";
  });
  REQUIRE(app_icon != shell.end());
  REQUIRE(app_icon->content.starts_with(std::string("\x89PNG\r\n\x1a\n", 8)));
  const auto launch_screen = std::find_if(shell.begin(), shell.end(), [](const huxerui::cli::GeneratedFile& file) {
    return file.path == "App/LaunchScreen.storyboard";
  });
  REQUIRE(launch_screen != shell.end());
  REQUIRE(launch_screen->content.find("initialViewController=\"hux-controller\"") != std::string::npos);
  const auto xcode_project_file = std::find_if(shell.begin(), shell.end(), [](const huxerui::cli::GeneratedFile& file) {
    return file.path == "sample_app.xcodeproj/project.pbxproj";
  });
  REQUIRE(xcode_project_file != shell.end());
  REQUIRE(xcode_project_file->content.find("XCLocalSwiftPackageReference") != std::string::npos);
  REQUIRE(xcode_project_file->content.find("../../.huxerui/generated/ios/libraries") != std::string::npos);
  REQUIRE(xcode_project_file->content.find("productName = HuxerUILibraries") != std::string::npos);
  REQUIRE(xcode_project_file->content.find("productName = \"Sample-App\"") != std::string::npos);
  REQUIRE(xcode_project_file->content.find("Scripts/build_huxerui_core.sh") != std::string::npos);
  REQUIRE(xcode_project_file->content.find("Scripts/stage_huxerui_resources.sh") != std::string::npos);
  const auto build_script = std::find_if(shell.begin(), shell.end(), [](const huxerui::cli::GeneratedFile& file) {
    return file.path == "Scripts/build_huxerui_core.sh";
  });
  REQUIRE(build_script != shell.end());
  REQUIRE(build_script->content.find("sample_app_huxerui_ios_core") != std::string::npos);
  REQUIRE(build_script->content.find("-DHUXERUI_ENABLE_PROFILING=\"${HUXERUI_ENABLE_PROFILING:-OFF}\"") !=
          std::string::npos);
  const auto resource_script = std::find_if(shell.begin(), shell.end(), [](const huxerui::cli::GeneratedFile& file) {
    return file.path == "Scripts/stage_huxerui_resources.sh";
  });
  REQUIRE(resource_script != shell.end());
  REQUIRE(
      resource_script->content.find("$HUXERUI_CORE_BUILD_DIR/huxerui-ios/sample_app/resources/package") !=
      std::string::npos
  );
  REQUIRE(resource_script->content.find("HuxerUI resource package is missing") != std::string::npos);
  REQUIRE(std::find_if(shell.begin(), shell.end(), [](const huxerui::cli::GeneratedFile& file) {
            return file.path == "App/main.mm";
          }) != shell.end());
  REQUIRE(std::none_of(shell.begin(), shell.end(), [](const huxerui::cli::GeneratedFile& file) {
    return file.path == "huxerui.cmake";
  }));
  const std::filesystem::path project = temporary.Path() / "sample";
  std::filesystem::create_directories(project);
  std::ofstream(project / "CMakeLists.txt") << "cmake_minimum_required(VERSION 3.20)\nproject(sample)\n";
  const std::filesystem::path xcode_project = project / "platform" / "ios" / "sample.xcodeproj";
  std::filesystem::create_directories(xcode_project);
  const std::filesystem::path build = project / ".huxerui/build/ios-simulator/debug";
  const huxerui::cli::PlatformCommandContext context{
      project,
      temporary.Path() / "sdk",
      build,
      {},
      "debug",
      {},
  };

  const std::vector<huxerui::cli::ProcessCommand> library_commands = ios->LibraryGraphCommands(context);
  const std::vector<huxerui::cli::ProcessCommand> build_commands = ios->BuildCommands(context);

  REQUIRE(library_commands.size() == 1);
  REQUIRE(library_commands[0].executable == "cmake");
  REQUIRE(library_commands[0].arguments == ExpectedLibraryGraphArguments(context));
  REQUIRE(build_commands.size() == 1);
  REQUIRE(build_commands[0].executable == "xcodebuild");
  REQUIRE(
      build_commands[0].arguments ==
      std::vector<std::string>{
          "-project",
          xcode_project.string(),
          "-scheme",
          "sample",
          "-configuration",
          "Debug",
          "-derivedDataPath",
          (build / "DerivedData").string(),
          "-destination",
          "generic/platform=iOS Simulator",
          "HUXERUI_HOME=" + context.huxerui_home.string(),
          "HUXERUI_BUILD_SYSTEM=cmake",
          "HUXERUI_INTEGRATION_PLAN=" + (build / "huxerui-integration/app.json").string(),
          "build",
      }
  );

  // The Xcode shell builds an mcpp core too: mcpp builds it first, which records the framework it resolved, and
  // the shell compiles its entry against that framework.
  auto mcpp_context = context;
  mcpp_context.build_system = huxerui::cli::BuildSystem::Mcpp;
  mcpp_context.mcpp_options = huxerui::cli::mcpp::CommandOptions{
      .project_root = project,
      .platform = "ios",
      .profile_name = "dev",
      .features = {"huxerui/profiling"},
  };
  const auto mcpp_graph = ios->LibraryGraphCommands(mcpp_context);
  REQUIRE(mcpp_graph.size() == 1);
  REQUIRE(mcpp_graph[0].executable == "mcpp");
  REQUIRE(mcpp_graph[0].arguments ==
          std::vector<std::string>{"build", "--target", "aarch64-ios-sim", "--features", "huxerui/profiling"});
  REQUIRE_THROWS_WITH(ios->BuildCommands(mcpp_context), Catch::Matchers::ContainsSubstring("framework record"));
  const std::filesystem::path framework = temporary.Path() / "resolved";
  std::filesystem::create_directories(project / ".huxerui/generated");
  std::ofstream(project / ".huxerui/generated/framework.json")
      << "{\n  \"schema\": 1,\n  \"sourceRoot\": \"" << framework.generic_string() << "\"\n}\n";
  const auto mcpp_build = ios->BuildCommands(mcpp_context).front().arguments;
  REQUIRE(std::ranges::find(mcpp_build, "HUXERUI_HOME=" + framework.generic_string()) != mcpp_build.end());
  REQUIRE(std::ranges::find(mcpp_build, "HUXERUI_BUILD_SYSTEM=mcpp") != mcpp_build.end());
  REQUIRE(std::ranges::find(mcpp_build, "HUXERUI_MCPP_PROFILE=dev") != mcpp_build.end());
  REQUIRE(std::ranges::find(mcpp_build, "HUXERUI_MCPP_FEATURES=huxerui/profiling") != mcpp_build.end());
  REQUIRE(std::ranges::find(mcpp_build, "ARCHS=arm64") != mcpp_build.end());
  auto intel_context = mcpp_context;
  intel_context.abis = {"x86_64"};
  REQUIRE_THROWS_WITH(ios->ValidateBuildAbis(intel_context), Catch::Matchers::ContainsSubstring("arm64 ABI only"));

  auto profiling_context = context;
  profiling_context.profiling = true;
  const auto profiling_commands = ios->BuildCommands(profiling_context);
  const auto& profiling_arguments = profiling_commands.front().arguments;
  REQUIRE(std::find(profiling_arguments.begin(), profiling_arguments.end(), "HUXERUI_ENABLE_PROFILING=ON") !=
          profiling_arguments.end());

  const std::filesystem::path bundle = build / "bin/Debug/sample.app";
  const std::filesystem::path plan = build / "huxerui-integration/sample/Debug/app.json";
  std::filesystem::create_directories(bundle);
  std::filesystem::create_directories(plan.parent_path());
  std::ofstream(plan) << "{\n"
                         "  \"bundle\": \""
                      << bundle.generic_string() << "\",\n"
                      << "  \"bundleIdentifier\": \"com.example.sample\"\n}\n";

  const std::vector<huxerui::cli::ProcessCommand> run_commands = ios->RunCommands(context);

  REQUIRE(run_commands.size() == 2);
  REQUIRE(run_commands[0].executable == "xcrun");
  REQUIRE(
      run_commands[0].arguments == std::vector<std::string>{"simctl", "install", "booted", bundle.generic_string()}
  );
  REQUIRE(run_commands[1].executable == "xcrun");
  REQUIRE(run_commands[1].arguments == std::vector<std::string>{"simctl", "launch", "booted", "com.example.sample"});

  const huxerui::cli::PlatformCommandContext physical_context{
      project,
      temporary.Path() / "sdk",
      project / ".huxerui/build/ios-device/debug",
      {},
      "debug",
      huxerui::cli::PlatformDevice{
          "AC622B12-7BDD-5F92-9091-A0673B827C3A",
          "iPhone",
          huxerui::cli::DeviceState::Ready,
          huxerui::cli::DeviceKind::Physical,
          "00008130-000C048A1A90001C",
      },
  };

  const std::vector<huxerui::cli::ProcessCommand> physical_build_commands = ios->BuildCommands(physical_context);

  auto universal_context = context;
  universal_context.abis = {"arm64", "x86_64"};
  REQUIRE_NOTHROW(ios->ValidateBuildAbis(universal_context));
  const auto universal_commands = ios->BuildCommands(universal_context);
  const auto& arguments = universal_commands.front().arguments;
  REQUIRE(std::ranges::find(arguments, "ARCHS=arm64 x86_64") != arguments.end());
  REQUIRE(std::ranges::find(arguments, "ONLY_ACTIVE_ARCH=NO") != arguments.end());
  universal_context.device = physical_context.device;
  REQUIRE_THROWS_AS(ios->ValidateBuildAbis(universal_context), std::invalid_argument);

  REQUIRE(physical_build_commands.size() == 1);
  REQUIRE(
      physical_build_commands[0].arguments ==
      std::vector<std::string>{
          "-project",
          xcode_project.string(),
          "-scheme",
          "sample",
          "-configuration",
          "Debug",
          "-derivedDataPath",
          (physical_context.build_directory / "DerivedData").string(),
          "-destination",
          "id=00008130-000C048A1A90001C",
          "HUXERUI_HOME=" + physical_context.huxerui_home.string(),
          "HUXERUI_BUILD_SYSTEM=cmake",
          "HUXERUI_INTEGRATION_PLAN=" + (physical_context.build_directory / "huxerui-integration/app.json").string(),
          "-allowProvisioningUpdates",
          "build",
      }
  );

  const std::filesystem::path physical_bundle = physical_context.build_directory / "bin/Debug/sample.app";
  const std::filesystem::path physical_plan =
      physical_context.build_directory / "huxerui-integration/sample/Debug/app.json";
  std::filesystem::create_directories(physical_bundle);
  std::filesystem::create_directories(physical_plan.parent_path());
  std::ofstream(physical_plan) << "{\n"
                                  "  \"bundle\": \""
                               << physical_bundle.generic_string() << "\",\n"
                               << "  \"bundleIdentifier\": \"com.example.sample\"\n}\n";

  const std::vector<huxerui::cli::ProcessCommand> physical_run_commands = ios->RunCommands(physical_context);

  REQUIRE(physical_run_commands.size() == 2);
  REQUIRE(
      physical_run_commands[0].arguments ==
      std::vector<std::string>{
          "devicectl",
          "device",
          "install",
          "app",
          "--device",
          physical_context.device->id,
          physical_bundle.generic_string(),
      }
  );
  REQUIRE(
      physical_run_commands[1].arguments ==
      std::vector<std::string>{
          "devicectl",
          "device",
          "process",
          "launch",
          "--device",
          physical_context.device->id,
          "--terminate-existing",
          "com.example.sample",
      }
  );

  const std::vector<huxerui::cli::ProcessCommand> open_commands = ios->OpenCommands(physical_context);

  REQUIRE(open_commands.size() == 1);
  REQUIRE(
      open_commands[0].arguments ==
      std::vector<std::string>{
          "-a",
          "Xcode",
          xcode_project.string(),
      }
  );
}

TEST_CASE("HuxerUICliGeneratesIosLibraryIntegrationFromTheCommonGraph") {
  TemporaryDirectory temporary;
  const std::filesystem::path project = temporary.Path() / "sample";
  const std::filesystem::path camera = temporary.Path() / "camera library";
  const std::filesystem::path maps = temporary.Path() / "maps";
  const std::filesystem::path common = temporary.Path() / "common";
  const std::filesystem::path camera_package = camera / "platform/ios/HuxerUICameraKit";
  const std::filesystem::path maps_package = maps / "platform/ios/MapView";
  std::filesystem::create_directories(project / ".huxerui/generated");
  std::filesystem::create_directories(camera_package);
  std::filesystem::create_directories(maps_package);
  std::filesystem::create_directories(common / "platform/ios/src");
  std::ofstream(camera_package / "Package.swift") << "// camera\n";
  std::ofstream(maps_package / "Package.swift") << "// maps\n";
  std::filesystem::create_directories(project / "platform/ios/Config");
  std::ofstream(project / ".huxerui/generated/libraries.json")
      << "{\n  \"schema\": 1,\n  \"libraries\": [\n"
      << "    {\"target\": \"HuxerUICameraKit::HuxerUICameraKit\", \"sourceRoot\": \"" << camera.generic_string()
      << "\"},\n"
      << "    {\"target\": \"CommonTools::CommonTools\", \"sourceRoot\": \"" << common.generic_string() << "\"},\n"
      << "    {\"target\": \"map_view\", \"sourceRoot\": \"" << maps.generic_string() << "\"}\n"
      << "  ]\n}\n";

  const huxerui::cli::PlatformDriver* ios = huxerui::cli::FindPlatformDriver("ios");
  REQUIRE(ios != nullptr);
  const huxerui::cli::PlatformCommandContext context{project, temporary.Path() / "sdk", {}, {}, "debug", {}};
  ios->UpdateProjectIntegration(context);

  REQUIRE_FALSE(std::filesystem::exists(project / "platform/ios/Config/Local.xcconfig"));
  const std::filesystem::path integration = project / ".huxerui/generated/ios/libraries";
  const std::string manifest = Read(integration / "Package.swift");
  const std::size_t camera_dependency = manifest.find(".package(name: \"HuxerUICameraKit\"");
  const std::size_t maps_dependency = manifest.find(".package(name: \"MapView\"");
  REQUIRE(camera_dependency != std::string::npos);
  REQUIRE(maps_dependency != std::string::npos);
  REQUIRE(camera_dependency < maps_dependency);
  REQUIRE(manifest.find(".iOS(.v15)") != std::string::npos);
  REQUIRE(manifest.find("HuxerUICameraKit") != std::string::npos);
  REQUIRE(manifest.find("MapView") != std::string::npos);
  REQUIRE(manifest.find("CommonTools") == std::string::npos);
  REQUIRE(manifest.find(camera_package.generic_string()) != std::string::npos);
  REQUIRE(manifest.find(maps_package.generic_string()) != std::string::npos);
  REQUIRE(std::filesystem::is_regular_file(integration / "Sources/HuxerUILibraries/HuxerUILibraries.swift"));
  const std::array unchanged_files{
      integration / "Package.swift",
      integration / "Sources/HuxerUILibraries/HuxerUILibraries.swift",
  };
  const auto previous_time = std::filesystem::file_time_type::clock::now() - std::chrono::hours(24);
  for (const auto& file : unchanged_files) {
    std::filesystem::last_write_time(file, previous_time);
  }
  ios->UpdateProjectIntegration(context);
  for (const auto& file : unchanged_files) {
    // Keep Catch2 from formatting filesystem clocks with a non-streamable representation.
    REQUIRE((std::filesystem::last_write_time(file) == previous_time));
  }
}

TEST_CASE("HuxerUICliRejectsIncompleteAndLegacyIosLibraryPackages") {
  TemporaryDirectory temporary;
  const std::filesystem::path project = temporary.Path() / "sample";
  const std::filesystem::path library = temporary.Path() / "camera";
  std::filesystem::create_directories(project / ".huxerui/generated");
  std::filesystem::create_directories(library / "platform/ios");
  std::ofstream(project / ".huxerui/generated/libraries.json")
      << "{\n  \"schema\": 1,\n  \"libraries\": [\n"
      << "    {\"target\": \"CameraKit::CameraKit\", \"sourceRoot\": \"" << library.generic_string() << "\"}\n"
      << "  ]\n}\n";

  const huxerui::cli::PlatformDriver* ios = huxerui::cli::FindPlatformDriver("ios");
  REQUIRE(ios != nullptr);
  const huxerui::cli::PlatformCommandContext context{project, {}, {}, {}, "debug", {}};
  SECTION("Product directory without a manifest") {
    std::filesystem::create_directories(library / "platform/ios/CameraKit");
    REQUIRE_THROWS_WITH(
        ios->UpdateProjectIntegration(context),
        Catch::Matchers::ContainsSubstring("iOS library package is missing Package.swift")
    );
  }
  SECTION("Manifest in the old package directory") {
    std::ofstream(library / "platform/ios/Package.swift") << "// camera\n";
    REQUIRE_THROWS_WITH(
        ios->UpdateProjectIntegration(context),
        Catch::Matchers::ContainsSubstring("Move the package to: " + (library / "platform/ios/CameraKit").generic_string())
    );
  }
}

TEST_CASE("HuxerUICliPreservesIosLocalSettings") {
  TemporaryDirectory temporary;
  const std::filesystem::path configuration = temporary.Path() / "platform/ios/Config/Local.xcconfig";
  const std::filesystem::path huxerui_home = temporary.Path() / "installed sdk";
  std::filesystem::create_directories(configuration.parent_path());
  std::filesystem::create_directories(temporary.Path() / ".huxerui/generated");
  std::ofstream(temporary.Path() / ".huxerui/generated/libraries.json") << "{\"schema\":1,\"libraries\":[]}";
  const std::string original = "DEVELOPMENT_TEAM = ABC123\nHUXERUI_HOME = /ide/sdk\n";
  std::ofstream(configuration) << original;
  const auto timestamp = std::filesystem::last_write_time(configuration);

  const huxerui::cli::PlatformDriver* ios = huxerui::cli::FindPlatformDriver("ios");
  REQUIRE(ios != nullptr);
  huxerui::cli::PlatformCommandContext context{temporary.Path(), huxerui_home, {}, {}, "debug", {}};
  ios->UpdateProjectIntegration(context);
  REQUIRE(Read(configuration) == original);
  REQUIRE((std::filesystem::last_write_time(configuration) == timestamp));
  context.huxerui_home = HUXERUI_TEST_SOURCE_DIRECTORY;
  ios->UpdateProjectIntegration(context);
  REQUIRE(Read(configuration) == original);
  REQUIRE((std::filesystem::last_write_time(configuration) == timestamp));
}

TEST_CASE("HuxerUICliParsesIosDeviceStates") {
  const std::vector<huxerui::cli::PlatformDevice> physical = huxerui::cli::ParseIosPhysicalDevices(
      "iPhone         AC622B12-7BDD-5F92-9091-A0673B827C3A   available (paired)   "
      "00008130-000C048A1A90001C\n"
      "iPhone 15 test  9B6DBEB2-CF66-5977-9548-F1913028F37C   unavailable          "
      "00008120-001158460C50A01E\n"
  );
  REQUIRE(
      physical ==
      std::vector<huxerui::cli::PlatformDevice>{
          {"AC622B12-7BDD-5F92-9091-A0673B827C3A",
           "iPhone",
           huxerui::cli::DeviceState::Ready,
           huxerui::cli::DeviceKind::Physical,
           "00008130-000C048A1A90001C"},
          {"9B6DBEB2-CF66-5977-9548-F1913028F37C",
           "iPhone 15 test",
           huxerui::cli::DeviceState::Unavailable,
           huxerui::cli::DeviceKind::Physical,
           "00008120-001158460C50A01E"},
      }
  );

  const std::vector<huxerui::cli::PlatformDevice> simulators =
      huxerui::cli::ParseIosSimulatorDevices("== Devices ==\n"
                                             "-- iOS 26.5 --\n"
                                             "    iPhone 17 Pro (14C02540-D279-474E-8D33-06363B85A5B6) (Booted)\n"
                                             "    iPad (A16) (AE3792D8-0370-4B69-94F4-FF5A26C51A38) (Shutdown)\n"
                                             "-- Unavailable: com.apple.CoreSimulator.SimRuntime.iOS-16-4 --\n"
                                             "    Old iPhone (0A3792D8-0370-4B69-94F4-FF5A26C51A38) (Shutdown)\n");
  REQUIRE(
      simulators ==
      std::vector<huxerui::cli::PlatformDevice>{
          {"14C02540-D279-474E-8D33-06363B85A5B6",
           "iPhone 17 Pro — iOS 26.5",
           huxerui::cli::DeviceState::Ready,
           huxerui::cli::DeviceKind::Simulator,
           "14C02540-D279-474E-8D33-06363B85A5B6"},
          {"AE3792D8-0370-4B69-94F4-FF5A26C51A38",
           "iPad (A16) — iOS 26.5",
           huxerui::cli::DeviceState::Offline,
           huxerui::cli::DeviceKind::Simulator,
           "AE3792D8-0370-4B69-94F4-FF5A26C51A38"},
      }
  );
}

#if !defined(_WIN32)
TEST_CASE("HuxerUICliDiscoversOneDestinationPerIosDevice") {
  using namespace huxerui::cli;
  bool legacy = false;
  SECTION("devicectl supports physical-device filtering") {}
  SECTION("devicectl requires the legacy device table") {
    legacy = true;
  }

  TemporaryDirectory temporary;
  const auto xcrun = temporary.Path() / "xcrun";
  {
    std::ofstream script(xcrun);
    script << "#!/bin/sh\ncase \"$1 $2 $3\" in\n  'devicectl list devices')\n";
    if (legacy) {
      script << R"(    case " $* " in *" --filter "*) exit 1 ;; esac
    printf '%s\n' \
      'Paired iPhone  AC622B12-7BDD-5F92-9091-A0673B827C3A   available (paired)   00008130-000C048A1A90001C' \
      'Stale simulator  AE3792D8-0370-4B69-94F4-FF5A26C51A38   unavailable   AE3792D8-0370-4B69-94F4-FF5A26C51A38'
)";
    } else {
      script << R"(    case " $* " in
      *" CoreDevice ID "*" --filter Reality = 'physical' "*) ;;
      *) exit 1 ;;
    esac
    printf '%s\n' \
      'Paired iPhone   available (paired)   AC622B12-7BDD-5F92-9091-A0673B827C3A   00008130-000C048A1A90001C'
)";
    }
    script << R"(    ;;
  'simctl list devices')
    printf '%s\n' '-- iOS 26.5 --' \
      '    iPad (AE3792D8-0370-4B69-94F4-FF5A26C51A38) (Shutdown)' \
      '-- iOS 27.2 --' \
      '    iPad (AE3792D8-0370-4B69-94F4-FF5A26C51A38) (Booted)' \
      '    iPhone (14C02540-D279-474E-8D33-06363B85A5B6) (Shutdown)'
    ;;
  *) exit 1 ;;
esac
)";
  }
  std::filesystem::permissions(xcrun, std::filesystem::perms::owner_exec, std::filesystem::perm_options::add);

  struct RestorePath {
    std::optional<std::string> value = ReadEnvironmentVariable("PATH");
    ~RestorePath() {
      if (value) {
        setenv("PATH", value->c_str(), 1);
      } else {
        unsetenv("PATH");
      }
    }
  } previous_path;
  SetProcessEnvironmentVariable("PATH", temporary.Path().string() + ":" + previous_path.value.value_or(""));

  const PlatformDriver* ios = FindPlatformDriver("ios");
  REQUIRE(ios != nullptr);
  REQUIRE(ios->DiscoverDevices({}) ==
          std::vector<PlatformDevice>{
              {"AC622B12-7BDD-5F92-9091-A0673B827C3A", "Paired iPhone", DeviceState::Ready, DeviceKind::Physical,
               "00008130-000C048A1A90001C"},
              {"AE3792D8-0370-4B69-94F4-FF5A26C51A38", "iPad — iOS 27.2", DeviceState::Ready,
               DeviceKind::Simulator, "AE3792D8-0370-4B69-94F4-FF5A26C51A38"},
              {"14C02540-D279-474E-8D33-06363B85A5B6", "iPhone — iOS 27.2", DeviceState::Offline,
               DeviceKind::Simulator, "14C02540-D279-474E-8D33-06363B85A5B6"},
          });
}
#endif

TEST_CASE("HuxerUICliPlansIosLibraryBuildCommands") {
  TemporaryDirectory temporary;
  const huxerui::cli::PlatformDriver* ios = huxerui::cli::FindPlatformDriver("ios");
  REQUIRE(ios != nullptr);

  huxerui::cli::PlatformCommandContext context;
  context.project_root = temporary.Path() / "camera_lib";
  context.huxerui_home = temporary.Path() / "huxerui-sdk";
  context.build_directory = temporary.Path() / "camera_lib/.huxerui/build/ios-simulator/debug";
  context.cmake_generator = "Ninja";
  context.profile = "debug";
  std::filesystem::create_directories(context.project_root);

  const auto simulator = ios->LibraryBuildCommands(context);
  REQUIRE(simulator.size() == 2);
  REQUIRE(simulator[0].executable == "cmake");
  REQUIRE(std::ranges::find(simulator[0].arguments, "-DCMAKE_SYSTEM_NAME=iOS") != simulator[0].arguments.end());
  REQUIRE(std::ranges::find(simulator[0].arguments, "-DCMAKE_OSX_SYSROOT=iphonesimulator") !=
          simulator[0].arguments.end());
  REQUIRE(std::ranges::find(simulator[0].arguments, "-DCMAKE_OSX_DEPLOYMENT_TARGET=15.0") !=
          simulator[0].arguments.end());
  REQUIRE(std::ranges::find(simulator[0].arguments, "-DCMAKE_OSX_ARCHITECTURES=arm64") !=
          simulator[0].arguments.end());
  REQUIRE(simulator[1].arguments ==
          std::vector<std::string>{"--build", context.build_directory.string(), "--config", "Debug"});

  auto universal = context;
  universal.abis = {"arm64", "x86_64"};
  const auto universal_commands = ios->LibraryBuildCommands(universal);
  REQUIRE(std::ranges::find(universal_commands[0].arguments, "-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64") !=
          universal_commands[0].arguments.end());

  auto physical = context;
  physical.profile = "release";
  physical.optimization = "minsize";
  physical.lto = false;
  physical.profiling = true;
  physical.device = huxerui::cli::PlatformDevice{
      "AC622B12-7BDD-5F92-9091-A0673B827C3A",
      "iPhone",
      huxerui::cli::DeviceState::Ready,
      huxerui::cli::DeviceKind::Physical,
      "00008130-000C048A1A90001C",
  };
  const auto physical_commands = ios->LibraryBuildCommands(physical);
  REQUIRE(std::ranges::find(physical_commands[0].arguments, "-DCMAKE_OSX_SYSROOT=iphoneos") !=
          physical_commands[0].arguments.end());
  REQUIRE(std::ranges::find(physical_commands[0].arguments, "-DCMAKE_BUILD_TYPE=Release") !=
          physical_commands[0].arguments.end());
  REQUIRE(std::ranges::find(physical_commands[0].arguments, "-DHUXERUI_OPTIMIZATION=minsize") !=
          physical_commands[0].arguments.end());
  REQUIRE(std::ranges::find(physical_commands[0].arguments, "-DHUXERUI_ENABLE_LTO=OFF") !=
          physical_commands[0].arguments.end());
  REQUIRE(std::ranges::find(physical_commands[0].arguments, "-DHUXERUI_ENABLE_PROFILING=ON") !=
          physical_commands[0].arguments.end());

  std::filesystem::create_directories(context.project_root / "platform/ios");
  std::ofstream(context.project_root / "platform/ios/Package.swift") << "// legacy\n";
  REQUIRE_THROWS_WITH(ios->LibraryBuildCommands(context),
                      "HuxerUI iOS library uses the old Swift package layout under platform/ios");
}

TEST_CASE("HuxerUICliParsesIosSigningCatalogAndExportOptions") {
  using namespace huxerui::cli;

  const std::vector<IosSigningCertificate> certs = ParseIosCodesignIdentities(
      "  1) 0123456789abcdef0123456789abcdef01234567 \"Apple Development: dev@acme.com (54ZLQUXXJN)\"\n"
      "  2) 0123456789ABCDEF0123456789ABCDEF01234567 \"Apple Development: dev@acme.com (54ZLQUXXJN)\"\n"
      "  3) FEDCBA9876543210FEDCBA9876543210FEDCBA98 \"Apple Distribution: Acme, Inc. (7FBWN97Q4S)\"\n"
      "  4) AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA \"Apple Development: expired@acme.com\" (CSSMERR_TP_CERT_EXPIRED)\n"
      "     3 valid identities found\n");
  REQUIRE(certs.size() == 2);
  REQUIRE(certs[0].sha1 == "0123456789ABCDEF0123456789ABCDEF01234567");
  REQUIRE(certs[0].name == "Apple Development: dev@acme.com (54ZLQUXXJN)");
  REQUIRE(certs[1].sha1 == "FEDCBA9876543210FEDCBA9876543210FEDCBA98");

  IosSigningCertificate enriched = certs[1];
  ParseOpensslRfc2253Metadata(
      "subject= C=US,O=Acme\\, Inc.,OU=7FBWN97Q4S,CN=Apple Distribution: Acme\\, Inc. (7FBWN97Q4S)\n"
      "notAfter=Dec 25 08:23:27 2027 GMT\n",
      enriched);
  REQUIRE(enriched.team_id == "7FBWN97Q4S");
  REQUIRE(enriched.team_name == "Acme, Inc.");
  REQUIRE(enriched.expires == "Dec 25 08:23:27 2027 GMT");

  const std::vector<IosSigningTeam> teams = ParseXcodeProvisioningTeamsPlist(R"(<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0">
<dict>
  <key>dev@acme.com</key>
  <array>
    <dict>
      <key>isFreeProvisioningTeam</key>
      <true/>
      <key>teamID</key>
      <string>FREE123456</string>
      <key>teamName</key>
      <string>Personal &amp; Sandbox</string>
      <key>teamType</key>
      <string>Personal Team</string>
    </dict>
    <dict>
      <key>isFreeProvisioningTeam</key>
      <false/>
      <key>teamID</key>
      <string>7FBWN97Q4S</string>
      <key>teamName</key>
      <string>Acme, Inc.</string>
      <key>teamType</key>
      <string>Company/Organization</string>
    </dict>
  </array>
</dict>
</plist>)");
  REQUIRE(teams.size() == 2);
  REQUIRE(teams[0] == IosSigningTeam{"7FBWN97Q4S", "Acme, Inc.", "Company/Organization", false});
  REQUIRE(teams[1] == IosSigningTeam{"FREE123456", "Personal & Sandbox", "Personal Team", true});

  const auto make_profile_xml = [](std::string_view platform, bool get_task_allow, bool has_devices, bool all_devices) {
    std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\"><dict>"
                      "<key>UUID</key><string>320d9e10-0317-4239-b7af-bd4e20f813f6</string>"
                      "<key>Name</key><string>Acme &amp; Friends Profile</string>"
                      "<key>TeamName</key><string>Acme, Inc.</string>"
                      "<key>TeamIdentifier</key><array><string>7FBWN97Q4S</string></array>"
                      "<key>Platform</key><array><string>" +
                      std::string(platform) +
                      "</string></array>"
                      "<key>ExpirationDate</key><date>2027-04-29T03:00:56Z</date>"
                      "<key>DeveloperCertificates</key><array><data>AAAA</data></array>"
                      "<key>Entitlements</key><dict>"
                      "<key>application-identifier</key><string>7FBWN97Q4S.com.acme.*</string>"
                      "<key>get-task-allow</key>" +
                      std::string(get_task_allow ? "<true/>" : "<false/>") + "</dict>";
    if (has_devices) {
      xml += "<key>ProvisionedDevices</key><array><string>00008130-000C048A1A90001C</string></array>";
    }
    if (all_devices) {
      xml += "<key>ProvisionsAllDevices</key><true/>";
    }
    xml += "</dict></plist>";
    return xml;
  };

  REQUIRE_FALSE(ParseIosProvisioningProfilePlist(make_profile_xml("OSX", true, true, false)).has_value());

  const auto dev_profile = ParseIosProvisioningProfilePlist(make_profile_xml("iOS", true, true, false));
  REQUIRE(dev_profile.has_value());
  REQUIRE(dev_profile->name == "Acme & Friends Profile");
  REQUIRE(dev_profile->team_id == "7FBWN97Q4S");
  REQUIRE(dev_profile->bundle_id_pattern == "com.acme.*");
  REQUIRE(dev_profile->export_method == "development");

  const auto adhoc_profile = ParseIosProvisioningProfilePlist(make_profile_xml("iOS", false, true, false));
  REQUIRE(adhoc_profile.has_value());
  REQUIRE(adhoc_profile->export_method == "ad-hoc");

  const auto appstore_profile = ParseIosProvisioningProfilePlist(make_profile_xml("iOS", false, false, false));
  REQUIRE(appstore_profile.has_value());
  REQUIRE(appstore_profile->export_method == "app-store-connect");

  const auto enterprise_profile = ParseIosProvisioningProfilePlist(make_profile_xml("iOS", false, false, true));
  REQUIRE(enterprise_profile.has_value());
  REQUIRE(enterprise_profile->export_method == "enterprise");

  REQUIRE(IosBundleIdMatchesPattern("com.acme.badge", "*"));
  REQUIRE(IosBundleIdMatchesPattern("com.acme.badge", "com.acme.badge"));
  REQUIRE(IosBundleIdMatchesPattern("com.acme.badge.pro", "com.acme.*"));
  REQUIRE_FALSE(IosBundleIdMatchesPattern("com.acme", "com.acme.*"));
  REQUIRE_FALSE(IosBundleIdMatchesPattern("com.other.badge", "com.acme.*"));

  const std::string manual_plist =
      RenderIosExportOptionsPlist("ad-hoc", "7FBWN97Q4S", true, "com.acme.badge", "Acme & Friends Profile",
                                  "Apple Distribution");
  REQUIRE(manual_plist.find("<string>ad-hoc</string>") != std::string::npos);
  REQUIRE(manual_plist.find("<string>manual</string>") != std::string::npos);
  REQUIRE(manual_plist.find("<string>7FBWN97Q4S</string>") != std::string::npos);
  REQUIRE(manual_plist.find("<string>Apple Distribution</string>") != std::string::npos);
  REQUIRE(manual_plist.find("<key>com.acme.badge</key>") != std::string::npos);
  REQUIRE(manual_plist.find("<string>Acme &amp; Friends Profile</string>") != std::string::npos);

  TemporaryDirectory temporary;
  const std::filesystem::path project = temporary.Path() / "app";
  std::filesystem::create_directories(project / "platform/ios/Config");
  std::filesystem::create_directories(project / "platform/ios/app.xcodeproj");
  std::ofstream(project / "platform/ios/Config/Base.xcconfig")
      << "PRODUCT_BUNDLE_IDENTIFIER = com.acme.base\nDEVELOPMENT_TEAM = YOUR_TEAM_ID\n";
  std::ofstream(project / "platform/ios/app.xcodeproj/project.pbxproj") << "DEVELOPMENT_TEAM = PBXTEAM999;\n";
  IosProjectSigningConfig parsed_config = ReadIosProjectSigningConfig(project);
  REQUIRE(parsed_config.bundle_identifier == "com.acme.base");
  REQUIRE(parsed_config.team_id == "PBXTEAM999");

  std::ofstream(project / "platform/ios/Config/Local.xcconfig")
      << "PRODUCT_BUNDLE_IDENTIFIER = com.acme.override // comment\nDEVELOPMENT_TEAM = LOCAL12345\n";
  parsed_config = ReadIosProjectSigningConfig(project);
  REQUIRE(parsed_config.bundle_identifier == "com.acme.override");
  REQUIRE(parsed_config.team_id == "LOCAL12345");
}

TEST_CASE("HuxerUICliPlansIosArchiveAndIpaPackaging") {
  using namespace huxerui::cli;
  TemporaryDirectory temporary;
  const PlatformDriver* ios = FindPlatformDriver("ios");
  REQUIRE(ios != nullptr);

  const std::filesystem::path project = temporary.Path() / "sample";
  std::filesystem::create_directories(project / "platform/ios/Config");
  std::filesystem::create_directories(project / "platform/ios/sample.xcodeproj");
  std::ofstream(project / "platform/ios/Config/Base.xcconfig") << "PRODUCT_BUNDLE_IDENTIFIER = com.acme.sample\n";

  PlatformCommandContext package_context;
  package_context.project_root = project;
  package_context.huxerui_home = temporary.Path() / "sdk";
  package_context.build_directory = project / ".huxerui/build/ios-device/release";
  package_context.profile = "release";
  package_context.package = true;

  // Unsigned device packaging fails fast before running CMake or xcodebuild.
  REQUIRE_THROWS_WITH(ios->BuildCommands(package_context),
                      Catch::Matchers::ContainsSubstring("iOS device packaging requires code signing"));
  auto x86_device_pkg = package_context;
  x86_device_pkg.abis = {"x86_64"};
  REQUIRE_THROWS_AS(ios->ValidateBuildAbis(x86_device_pkg), std::invalid_argument);

  // Explicit --format simulator packages an unsigned Simulator .app bundle without signing credentials.
  auto simulator_pkg = package_context;
  simulator_pkg.build_directory = project / ".huxerui/build/ios-simulator/release";
  simulator_pkg.package_format = "simulator";
  simulator_pkg.abis = {"x86_64"};
  REQUIRE_NOTHROW(ios->ValidateBuildAbis(simulator_pkg));
  const auto sim_build = ios->BuildCommands(simulator_pkg);
  REQUIRE(std::ranges::find(sim_build[0].arguments, "generic/platform=iOS Simulator") != sim_build[0].arguments.end());
  REQUIRE(sim_build[0].arguments.back() == "build");
  REQUIRE(ios->PackageCommands(simulator_pkg).empty());
  const std::filesystem::path sim_bundle = simulator_pkg.build_directory / "DerivedData/sample.app";
  const std::filesystem::path sim_plan = simulator_pkg.build_directory / "huxerui-integration/app.json";
  std::filesystem::create_directories(sim_bundle);
  std::filesystem::create_directories(sim_plan.parent_path());
  std::ofstream(sim_plan) << "{\"bundle\":\"" << sim_bundle.generic_string()
                          << "\",\"bundleIdentifier\":\"com.acme.sample\"}\n";
  REQUIRE(ios->PackageArtifacts(simulator_pkg) == std::vector<PackageArtifact>{{sim_bundle, "sample.app"}});

  // Automatic signing with --team archives for generic/platform=iOS and exports an .ipa.
  auto auto_pkg = package_context;
  auto_pkg.ios_signing.team_id = "7FBWN97Q4S";
  const auto auto_archive = ios->BuildCommands(auto_pkg);
  const std::filesystem::path expected_archive = auto_pkg.build_directory / "package" / "sample.xcarchive";
  REQUIRE(std::ranges::find(auto_archive[0].arguments, "generic/platform=iOS") != auto_archive[0].arguments.end());
  REQUIRE(std::ranges::find(auto_archive[0].arguments, "DEVELOPMENT_TEAM=7FBWN97Q4S") !=
          auto_archive[0].arguments.end());
  REQUIRE(std::ranges::find(auto_archive[0].arguments, "-allowProvisioningUpdates") !=
          auto_archive[0].arguments.end());
  REQUIRE(std::ranges::find(auto_archive[0].arguments, expected_archive.string()) != auto_archive[0].arguments.end());
  REQUIRE(auto_archive[0].arguments.back() == "archive");

  const auto auto_export = ios->PackageCommands(auto_pkg);
  REQUIRE(auto_export.size() == 1);
  REQUIRE(auto_export[0].executable == "xcodebuild");
  REQUIRE(std::ranges::find(auto_export[0].arguments, "-exportArchive") != auto_export[0].arguments.end());
  REQUIRE(std::ranges::find(auto_export[0].arguments, "-allowProvisioningUpdates") != auto_export[0].arguments.end());
  const std::string generated_auto_plist = Read(auto_pkg.build_directory / "package/ExportOptions.plist");
  REQUIRE(generated_auto_plist.find("<string>development</string>") != std::string::npos);
  REQUIRE(generated_auto_plist.find("<string>automatic</string>") != std::string::npos);
  REQUIRE(generated_auto_plist.find("<string>7FBWN97Q4S</string>") != std::string::npos);

  const std::filesystem::path exported_ipa = auto_pkg.build_directory / "package/export/Sample-App.ipa";
  std::filesystem::create_directories(exported_ipa.parent_path());
  std::ofstream(exported_ipa) << "ipa";
  REQUIRE(ios->PackageArtifacts(auto_pkg) == std::vector<PackageArtifact>{{exported_ipa, "Sample-App.ipa"}});

  // Manual CI signing (--provisioning-profile) disables -allowProvisioningUpdates and maps bundle ID -> profile.
  auto manual_pkg = package_context;
  manual_pkg.package_format = "app-store";
  manual_pkg.ios_signing.team_id = "7FBWN97Q4S";
  manual_pkg.ios_signing.sign_identity = "Apple Distribution";
  manual_pkg.ios_signing.provisioning_profile = "Acme AppStore Profile";
  const auto manual_archive = ios->BuildCommands(manual_pkg);
  REQUIRE(std::ranges::find(manual_archive[0].arguments, "CODE_SIGN_STYLE=Manual") !=
          manual_archive[0].arguments.end());
  REQUIRE(std::ranges::find(manual_archive[0].arguments, "PROVISIONING_PROFILE_SPECIFIER=Acme AppStore Profile") !=
          manual_archive[0].arguments.end());
  REQUIRE(std::ranges::find(manual_archive[0].arguments, "CODE_SIGN_IDENTITY=Apple Distribution") !=
          manual_archive[0].arguments.end());
  REQUIRE(std::ranges::find(manual_archive[0].arguments, "-allowProvisioningUpdates") ==
          manual_archive[0].arguments.end());

  const auto manual_export = ios->PackageCommands(manual_pkg);
  REQUIRE(manual_export.size() == 1);
  REQUIRE(std::ranges::find(manual_export[0].arguments, "-allowProvisioningUpdates") ==
          manual_export[0].arguments.end());
  const std::string generated_manual_plist = Read(manual_pkg.build_directory / "package/ExportOptions.plist");
  REQUIRE(generated_manual_plist.find("<string>app-store-connect</string>") != std::string::npos);
  REQUIRE(generated_manual_plist.find("<string>manual</string>") != std::string::npos);
  REQUIRE(generated_manual_plist.find("<key>com.acme.sample</key>") != std::string::npos);
  REQUIRE(generated_manual_plist.find("<string>Acme AppStore Profile</string>") != std::string::npos);

  // Archive-only format skips -exportArchive and publishes the .xcarchive directory.
  auto xcarchive_pkg = auto_pkg;
  xcarchive_pkg.package_format = "xcarchive";
  REQUIRE(ios->PackageCommands(xcarchive_pkg).empty());
  REQUIRE(ios->PackageArtifacts(xcarchive_pkg) ==
          std::vector<PackageArtifact>{{expected_archive, "sample.xcarchive"}});

  // UpdateProjectIntegration records explicit CLI signing settings in integration.xcconfig without touching Local.
  std::filesystem::create_directories(project / ".huxerui/generated");
  std::ofstream(project / ".huxerui/generated/libraries.json") << "{\"schema\":1,\"libraries\":[]}";
  ios->UpdateProjectIntegration(manual_pkg);
  const std::string integration_xcconfig = Read(project / ".huxerui/generated/ios/integration.xcconfig");
  REQUIRE(integration_xcconfig.find("CODE_SIGN_STYLE = Manual") != std::string::npos);
  REQUIRE(integration_xcconfig.find("DEVELOPMENT_TEAM = 7FBWN97Q4S") != std::string::npos);
  REQUIRE(integration_xcconfig.find("CODE_SIGN_IDENTITY = Apple Distribution") != std::string::npos);
  REQUIRE(integration_xcconfig.find("PROVISIONING_PROFILE_SPECIFIER = Acme AppStore Profile") != std::string::npos);
  REQUIRE_FALSE(std::filesystem::exists(project / "platform/ios/Config/Local.xcconfig"));
}

#if defined(__APPLE__)
TEST_CASE("HuxerUICliDiscoversIosSigningAndForwardsAppStoreConnectKeys") {
  TemporaryDirectory temporary;
  const std::filesystem::path fake_home = temporary.Path() / "home";
  const std::filesystem::path tools = temporary.Path() / "tools";
  std::filesystem::create_directories(fake_home / "Library/Preferences");
  std::filesystem::create_directories(fake_home / "Library/Developer/Xcode/UserData/Provisioning Profiles");
  std::filesystem::create_directories(tools);
  std::ofstream(fake_home / "Library/Preferences/com.apple.dt.Xcode.plist") << "plist";
  std::ofstream(fake_home /
                "Library/Developer/Xcode/UserData/Provisioning Profiles/320d9e10-0317-4239-b7af-bd4e20f813f6.mobileprovision")
      << "profile";

  const auto make_tool = [&](std::string_view name, std::string_view body) {
    const std::filesystem::path script_path = tools / name;
    std::ofstream script(script_path);
    script << "#!/bin/sh\n" << body;
    script.close();
    std::filesystem::permissions(script_path, std::filesystem::perms::owner_exec, std::filesystem::perm_options::add);
  };

  make_tool("plutil", R"(cat <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
  <key>ci@acme.com</key>
  <array><dict>
    <key>isFreeProvisioningTeam</key><false/>
    <key>teamID</key><string>7FBWN97Q4S</string>
    <key>teamName</key><string>Acme CI Team</string>
    <key>teamType</key><string>Company/Organization</string>
  </dict></array>
</dict></plist>
EOF
)");

  make_tool("security", R"SH(case "$1" in
  find-identity)
    printf '  1) 0123456789ABCDEF0123456789ABCDEF01234567 "Apple Distribution: Acme CI Team (7FBWN97Q4S)"\n'
    printf '     1 valid identities found\n'
    ;;
  find-certificate)
    printf 'SHA-1 hash: 0123456789ABCDEF0123456789ABCDEF01234567\n'
    printf -- '-----BEGIN CERTIFICATE-----\nMIIB\n-----END CERTIFICATE-----\n'
    ;;
  cms)
    cat <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
  <key>UUID</key><string>320d9e10-0317-4239-b7af-bd4e20f813f6</string>
  <key>Name</key><string>Acme AdHoc CI</string>
  <key>TeamName</key><string>Acme CI Team</string>
  <key>TeamIdentifier</key><array><string>7FBWN97Q4S</string></array>
  <key>Platform</key><array><string>iOS</string></array>
  <key>ExpirationDate</key><date>2027-08-01T00:00:00Z</date>
  <key>ProvisionedDevices</key><array><string>UDID1</string></array>
  <key>Entitlements</key><dict>
    <key>application-identifier</key><string>7FBWN97Q4S.com.example.*</string>
    <key>get-task-allow</key><false/>
  </dict>
</dict></plist>
EOF
    ;;
  *) exit 1 ;;
esac
)SH");

  make_tool("openssl", R"(printf 'subject= C=US,O=Acme CI Team,OU=7FBWN97Q4S,CN=Apple Distribution\nnotAfter=Aug  1 00:00:00 2027 GMT\n'
)");

  struct EnvGuard {
    std::string key;
    std::optional<std::string> old_value;
    EnvGuard(std::string k, std::string_view v) : key(std::move(k)), old_value(huxerui::cli::ReadEnvironmentVariable(key)) {
      setenv(key.c_str(), std::string(v).c_str(), 1);
    }
    ~EnvGuard() {
      if (old_value) {
        setenv(key.c_str(), old_value->c_str(), 1);
      } else {
        unsetenv(key.c_str());
      }
    }
  };

  const std::string old_path = huxerui::cli::ReadEnvironmentVariable("PATH").value_or("");
  EnvGuard home_guard("HOME", fake_home.string());
  EnvGuard path_guard("PATH", tools.string() + ":" + old_path);

  REQUIRE(Invoke(temporary.Path(), {"create", "app", "sample", "--id", "com.example.sample"}).result == 0);
  const std::filesystem::path project = temporary.Path() / "sample";

  const Invocation human_signing = Invoke(project, {"signing", "ios"});
  REQUIRE(human_signing.result == 0);
  REQUIRE(human_signing.output.find("Platform ios (bundle ID: com.example.sample):") != std::string::npos);
  REQUIRE(human_signing.output.find("7FBWN97Q4S  Acme CI Team") != std::string::npos);
  REQUIRE(human_signing.output.find("0123456789ABCDEF0123456789ABCDEF01234567") != std::string::npos);
  REQUIRE(human_signing.output.find("320d9e10-0317-4239-b7af-bd4e20f813f6  \"Acme AdHoc CI\" [ad-hoc]") !=
          std::string::npos);
  REQUIRE(human_signing.output.find("[matches project]") != std::string::npos);

  const Invocation json_signing = Invoke(project, {"signing", "ios", "--json"});
  REQUIRE(json_signing.result == 0);
  REQUIRE(json_signing.output.find("\"bundleIdentifier\":\"com.example.sample\"") != std::string::npos);
  REQUIRE(json_signing.output.find("\"exportMethod\":\"ad-hoc\"") != std::string::npos);
  REQUIRE(json_signing.output.find("\"matchesProject\":true") != std::string::npos);

  // Passing a profile UUID automatically resolves its canonical Name, Team ID, and ad-hoc export method.
  const huxerui::cli::PlatformDriver* ios = huxerui::cli::FindPlatformDriver("ios");
  huxerui::cli::PlatformCommandContext uuid_pkg;
  uuid_pkg.project_root = project;
  uuid_pkg.huxerui_home = temporary.Path() / "sdk";
  uuid_pkg.build_directory = project / ".huxerui/build/ios-device/release";
  uuid_pkg.profile = "release";
  uuid_pkg.package = true;
  uuid_pkg.ios_signing.provisioning_profile = "320d9e10-0317-4239-b7af-bd4e20f813f6";
  const auto uuid_build = ios->BuildCommands(uuid_pkg);
  REQUIRE(std::ranges::find(uuid_build[0].arguments, "DEVELOPMENT_TEAM=7FBWN97Q4S") != uuid_build[0].arguments.end());
  REQUIRE(std::ranges::find(uuid_build[0].arguments, "PROVISIONING_PROFILE_SPECIFIER=Acme AdHoc CI") !=
          uuid_build[0].arguments.end());
  const auto uuid_export = ios->PackageCommands(uuid_pkg);
  REQUIRE(uuid_export.size() == 1);
  const std::string inferred_plist = Read(uuid_pkg.build_directory / "package/ExportOptions.plist");
  REQUIRE(inferred_plist.find("<string>ad-hoc</string>") != std::string::npos);
  REQUIRE(inferred_plist.find("<string>7FBWN97Q4S</string>") != std::string::npos);
  REQUIRE(inferred_plist.find("<string>Acme AdHoc CI</string>") != std::string::npos);

  // Headless App Store Connect API key environment variables forward -authenticationKey* flags on automatic signing.
  const std::filesystem::path p8_file = temporary.Path() / "AuthKey_2X9R4HXF34.p8";
  std::ofstream(p8_file) << "PRIVATE KEY";
  EnvGuard asc_path("APP_STORE_CONNECT_API_KEY_PATH", p8_file.string());
  EnvGuard asc_id("APP_STORE_CONNECT_API_KEY_ID", "2X9R4HXF34");
  EnvGuard asc_issuer("APP_STORE_CONNECT_API_ISSUER_ID", "69a6de7e-0000-47e3-e053-5b8c7c11a4d1");

  huxerui::cli::PlatformCommandContext asc_pkg = uuid_pkg;
  asc_pkg.ios_signing = {};
  asc_pkg.ios_signing.team_id = "7FBWN97Q4S";
  asc_pkg.package_format = "app-store";
  const auto asc_archive = ios->BuildCommands(asc_pkg);
  REQUIRE(std::ranges::find(asc_archive[0].arguments, "-authenticationKeyPath") != asc_archive[0].arguments.end());
  REQUIRE(std::ranges::find(asc_archive[0].arguments, p8_file.string()) != asc_archive[0].arguments.end());
  REQUIRE(std::ranges::find(asc_archive[0].arguments, "2X9R4HXF34") != asc_archive[0].arguments.end());
  const auto asc_export = ios->PackageCommands(asc_pkg);
  REQUIRE(std::ranges::find(asc_export[0].arguments, "-authenticationKeyIssuerID") != asc_export[0].arguments.end());
}
#endif
