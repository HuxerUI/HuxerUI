#include "support.h"

using namespace huxerui::cli::test;

TEST_CASE("HuxerUICliBuildSelectionRequiresAnExplicitSdkOverrideForSource") {
  using namespace huxerui::cli;
  TemporaryDirectory temporary;
  const auto source = std::filesystem::path(HUXERUI_TEST_SOURCE_DIRECTORY);
  REQUIRE_THROWS_WITH(ResolveBuildHome(source, std::nullopt, temporary.Path()),
                      Catch::Matchers::ContainsSubstring("--sdk"));
  REQUIRE_THROWS_AS(ResolveBuildHome({}, std::nullopt, temporary.Path()), std::runtime_error);
  const auto selected = ResolveBuildHome(temporary.Path() / "missing-sdk", source, temporary.Path());
  REQUIRE(std::filesystem::equivalent(selected, source));
  REQUIRE(BuildHomeKey(selected) == BuildHomeKey(source / "."));
  REQUIRE(BuildHomeKey(selected) != BuildHomeKey(temporary.Path()));
}

TEST_CASE("HuxerUICliValidatesSdkOptionsBeforeLocatingSdk") {
  TemporaryDirectory temporary;
  REQUIRE(Invoke(temporary.Path(), {"--help"}).output.find("huxerui sdk update") != std::string::npos);
  const auto help = Invoke(temporary.Path(), {"sdk", "--help"});
  REQUIRE(help.result == 0);
  REQUIRE(help.output.find("huxerui sdk list") != std::string::npos);
  REQUIRE(help.output.find("huxerui sdk use <version>") != std::string::npos);
  for (const auto arguments : {std::initializer_list<std::string_view>{"sdk", "use"},
                               {"sdk", "use", ""}, {"sdk", "use", "../0.4.0"}, {"sdk", "use", "0.4..0"},
                               {"sdk", "use", "0.4.0", "--check"}, {"sdk", "list", "--yes"},
                               {"sdk", "update", "--check", "--check"}, {"sdk", "update", "--yes", "--yes"},
                               {"sdk", "update", "--version", "0.4.0"}, {"update", "--check"}}) {
    REQUIRE(Invoke(temporary.Path(), arguments).result == 2);
  }
  const auto missing = Invoke(temporary.Path(), {"sdk", "update", "--check"});
  REQUIRE(missing.result == 1);
  REQUIRE(missing.error.find("require an installed SDK") != std::string::npos);
}

TEST_CASE("HuxerUICliSdkManagementRequiresTheSelectedInstallationsExecutable") {
  using namespace huxerui::cli;
  TemporaryDirectory temporary;
  const auto root = temporary.Path();
  for (const auto path : {"bin", "include/huxerui", "lib/cmake/HuxerUI", "share/huxerui/tools",
                          "share/huxerui/resources/huxerui", "share/huxerui/skills/huxerui-app-development"}) {
    std::filesystem::create_directories(root / path);
  }
#if defined(_WIN32)
  const auto executable = root / "bin/huxerui.exe";
#else
  const auto executable = root / "bin/huxerui";
#endif
  for (const auto& path : {executable, root / "include/huxerui/huxerui.h",
                          root / "lib/cmake/HuxerUI/HuxerUIConfig.cmake",
                          root / "share/huxerui/resources/huxerui/resources.bin"}) {
    std::ofstream(path) << "fixture";
  }
  const SdkLocation sdk{root, SdkLocationSource::Environment};
  REQUIRE_NOTHROW(ValidateManagedSdk(sdk, executable));
  REQUIRE_THROWS_WITH(ValidateManagedSdk(sdk, ExecutablePath({})),
                      Catch::Matchers::ContainsSubstring("different installations"));
  REQUIRE_THROWS_WITH(ValidateManagedSdk({HUXERUI_TEST_SOURCE_DIRECTORY, SdkLocationSource::Environment}, executable),
                      Catch::Matchers::ContainsSubstring("source workflow"));
}

TEST_CASE("HuxerUICliDoctorAcceptsAReorganizedSourceDirectory") {
  TemporaryDirectory temporary;
  REQUIRE(Invoke(temporary.Path(), {"create", "app", "sample", "--platform", "windows"}).result == 0);
  const std::filesystem::path project = temporary.Path() / "sample";
  std::filesystem::rename(project / "src/app.cpp", project / "src/application.cpp");

  const Invocation invocation = Invoke(project, {"doctor", "windows"});

  REQUIRE(invocation.output.find("missing src") == std::string::npos);
}

TEST_CASE("HuxerUICliDoctorReportsTheResolvedSdk") {
  TemporaryDirectory temporary;
  for (const auto directory : {"include/huxerui", "lib/cmake/HuxerUI", "share/huxerui/tools",
                               "share/huxerui/resources/huxerui", "share/huxerui/skills/huxerui-app-development"}) {
    std::filesystem::create_directories(temporary.Path() / directory);
  }
  for (const auto file : {"include/huxerui/huxerui.h", "lib/cmake/HuxerUI/HuxerUIConfig.cmake",
                          "share/huxerui/resources/huxerui/resources.bin"}) {
    std::ofstream(temporary.Path() / file) << "fixture";
  }
  const std::optional<std::filesystem::path> cmake = huxerui::cli::FindExecutable("cmake");
  REQUIRE(cmake);
  const std::vector<std::string_view> arguments{"doctor"};
  std::ostringstream output;
  std::ostringstream error;
  std::istringstream input;

  const int result = huxerui::cli::Run(
      arguments,
      temporary.Path(),
      {temporary.Path(), huxerui::cli::SdkLocationSource::Environment},
      input,
      output,
      error
  );

  REQUIRE(result == 0);
  REQUIRE(output.str().find("[ok] HUXERUI_HOME (environment): " + temporary.Path().string()) != std::string::npos);
  REQUIRE(output.str().find("[ok] cmake: " + cmake->string()) != std::string::npos);
  REQUIRE(error.str().empty());
}

#if defined(_WIN32)
TEST_CASE("HuxerUIWindowsInstallerVerifiesChecksumsAndIsolatesPSModulePath") {
  using namespace huxerui::cli;
  TemporaryDirectory temporary;
  const std::filesystem::path source_root(HUXERUI_TEST_SOURCE_DIRECTORY);
  const std::filesystem::path installer = source_root / "install.ps1";

  const std::filesystem::path fake_modules = temporary.Path() / "fake-ps7-modules";
  const std::filesystem::path fake_utility = fake_modules / "Microsoft.PowerShell.Utility";
  std::filesystem::create_directories(fake_utility);
  std::ofstream(fake_utility / "Microsoft.PowerShell.Utility.psd1")
      << "@{ ModuleVersion = '7.0.0.0'; CompatiblePSEditions = @('Core'); FunctionsToExport = @() }\n";

  // Verify clearing PSModulePath via ProcessEnvironment prevents a parent pwsh path from leaking into powershell.exe.
  {
    const std::optional<std::string> previous_module_path = ReadEnvironmentVariable("PSModulePath");
    const std::string sentinel = fake_modules.string();
    struct RestoreModulePath {
      std::optional<std::string> previous;
      ~RestoreModulePath() {
        SetProcessEnvironmentVariable("PSModulePath", previous.value_or(""));
      }
    } restore{previous_module_path};
    SetProcessEnvironmentVariable(
        "PSModulePath",
        previous_module_path && !previous_module_path->empty() ? sentinel + ";" + *previous_module_path : sentinel);
    const ProcessResult isolated = RunProcessCapture(
        {"powershell.exe",
         {"-NoProfile", "-Command",
          "Write-Output $env:PSModulePath; "
          "Write-Output ([bool](Get-Command Get-FileHash -ErrorAction SilentlyContinue))"},
         temporary.Path(),
         {{"PSModulePath", ""}}});
    REQUIRE(isolated.exit_code == 0);
    REQUIRE(isolated.output.find("fake-ps7-modules") == std::string::npos);
    REQUIRE(isolated.output.find("True") != std::string::npos);
  }

  // Verify scripts/install.cmd clears PSModulePath before launching Windows PowerShell 5.1.
  {
    const std::filesystem::path wrapper_dir = temporary.Path() / "cmd-wrapper";
    std::filesystem::create_directories(wrapper_dir);
    std::filesystem::copy_file(source_root / "scripts" / "install.cmd", wrapper_dir / "install.cmd");
    std::ofstream(wrapper_dir / "install.ps1")
        << "Write-Output $env:PSModulePath\n"
        << "Write-Output ([bool](Get-Command Get-FileHash -ErrorAction SilentlyContinue))\n";
    const ProcessResult wrapped = RunProcessCapture(
        {(wrapper_dir / "install.cmd").string(),
         {},
         wrapper_dir,
         {{"PSModulePath", fake_modules.string()}, {"HUXERUI_NO_PAUSE", "1"}}});
    REQUIRE(wrapped.exit_code == 0);
    REQUIRE(wrapped.output.find("fake-ps7-modules") == std::string::npos);
    REQUIRE(wrapped.output.find("True") != std::string::npos);
  }

  // Verify install.ps1 computes SHA-256 directly via .NET (without Get-FileHash) under a polluted PSModulePath.
  const std::string archive_root = "huxerui-sdk-0.8.0-windows-x86_64";
  const std::string archive_name = archive_root + ".zip";
  const std::filesystem::path payload_dir = temporary.Path() / archive_root;
  std::filesystem::create_directories(payload_dir);
  std::ofstream(payload_dir / "placeholder.txt") << "huxerui-installer-checksum-test\n";

  const ProcessResult zipped = RunProcessCapture(
      {"cmake", {"-E", "tar", "cf", archive_name, "--format=zip", archive_root}, temporary.Path()});
  REQUIRE(zipped.exit_code == 0);

  const ProcessResult sha = RunProcessCapture({"cmake", {"-E", "sha256sum", archive_name}, temporary.Path()});
  REQUIRE(sha.exit_code == 0);
  const std::size_t space = sha.output.find(' ');
  REQUIRE(space != std::string::npos);
  const std::string expected_hash = sha.output.substr(0, space);
  REQUIRE(expected_hash.size() == 64);

  const std::filesystem::path archive_path = temporary.Path() / archive_name;
  const std::filesystem::path checksum_path = temporary.Path() / (archive_name + ".sha256");
  const std::filesystem::path prefix_path = temporary.Path() / "install-prefix";
  const ProcessEnvironment polluted{{"PSModulePath", fake_modules.string()}};
  const auto quote_ps = [](const std::filesystem::path& path) {
    std::string escaped = "'";
    for (const char ch : path.string()) {
      if (ch == '\'') {
        escaped.push_back('\'');
      }
      escaped.push_back(ch);
    }
    escaped.push_back('\'');
    return escaped;
  };
  const std::string invoke_installer =
      "$ErrorActionPreference = 'Stop'; try { & " + quote_ps(installer) + " -Yes -Archive " + quote_ps(archive_path) +
      " -Prefix " + quote_ps(prefix_path) + " } catch { Write-Output $_.Exception.Message; exit 1 }";

  {
    std::ofstream(checksum_path) << std::string(64, '0') << "  " << archive_name << '\n';
    const ProcessResult mismatch = RunProcessCapture(
        {"powershell.exe",
         {"-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", invoke_installer},
         temporary.Path(),
         polluted});
    REQUIRE(mismatch.exit_code != 0);
    REQUIRE(mismatch.output.find("archive checksum does not match") != std::string::npos);
    REQUIRE(mismatch.output.find("Get-FileHash") == std::string::npos);
  }

  {
    std::ofstream(checksum_path) << expected_hash << "  " << archive_name << '\n';
    const ProcessResult matched = RunProcessCapture(
        {"powershell.exe",
         {"-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", invoke_installer},
         temporary.Path(),
         polluted});
    REQUIRE(matched.exit_code != 0);
    REQUIRE(matched.output.find("archive does not contain a complete HuxerUI SDK") != std::string::npos);
    REQUIRE(matched.output.find("Get-FileHash") == std::string::npos);
  }
}
#endif
