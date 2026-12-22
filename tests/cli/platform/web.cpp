#include "support.h"

#include <cstdlib>

#include "toolchain.h"

using namespace huxerui::cli::test;

namespace {

class ScopedEnvironmentVariable final {
public:
  ScopedEnvironmentVariable(std::string_view name, std::string_view value)
      : name_(name), previous_(huxerui::cli::ReadEnvironmentVariable(name)) {
    huxerui::cli::SetProcessEnvironmentVariable(name_, value);
  }

  ~ScopedEnvironmentVariable() {
    if (previous_) {
      huxerui::cli::SetProcessEnvironmentVariable(name_, *previous_);
      return;
    }
#if defined(_WIN32)
    _putenv_s(name_.c_str(), "");
#else
    unsetenv(name_.c_str());
#endif
  }

  ScopedEnvironmentVariable(const ScopedEnvironmentVariable&) = delete;
  ScopedEnvironmentVariable& operator=(const ScopedEnvironmentVariable&) = delete;

private:
  std::string name_;
  std::optional<std::string> previous_;
};

void WriteStubTool(const std::filesystem::path& directory, std::string_view name, std::string_view output) {
  std::filesystem::create_directories(directory);
#if defined(_WIN32)
  const std::filesystem::path script = directory / (std::string(name) + ".cmd");
  std::ofstream(script) << "@echo off\r\necho " << output << "\r\n";
#else
  const std::filesystem::path script = directory / name;
  std::ofstream(script) << "#!/bin/sh\nprintf '%s\\n' '" << output << "'\n";
  std::filesystem::permissions(script, std::filesystem::perms::owner_all);
#endif
}

void PopulateBaseWebHostTools(const std::filesystem::path& bin_directory) {
  WriteStubTool(bin_directory, huxerui::cli::CurrentHostId() == "windows" ? "python" : "python3", "Python 3.12.10");
#if !defined(_WIN32)
  const std::filesystem::path env_wrapper = bin_directory / "env";
  std::ofstream(env_wrapper) << "#!/bin/sh\nexec /usr/bin/env \"$@\"\n";
  std::filesystem::permissions(env_wrapper, std::filesystem::perms::owner_all);
#endif
}

#if !defined(_WIN32)
void WriteManagedPosixEmsdk(const std::filesystem::path& root, std::string_view version) {
  std::filesystem::create_directories(root / "bin");
  std::ofstream(root / ".emscripten") << "LLVM_ROOT = '" << root.generic_string() << "'\n";
  WriteStubTool(root, "emsdk", "emsdk 6.0.13");
  WriteStubTool(root / "bin", "emcc", "emcc (Emscripten gcc/clang-like replacement) " + std::string(version));
  WriteStubTool(root / "bin", "emcmake", "emcmake");
  const std::filesystem::path env_script = root / "emsdk_env.sh";
  std::ofstream(env_script) << "export EMSDK=\"$PWD\"\nexport PATH=\"$PWD/bin:$PATH\"\n";
}
#endif

} // namespace

TEST_CASE("HuxerUICliWebDiagnosisUsesTheSelectedSdkArchiveVersion") {
  using namespace huxerui::cli;
  TemporaryDirectory temporary;
  const std::filesystem::path user_root = temporary.Path() / "user";
  const std::filesystem::path bin_directory = temporary.Path() / "bin";
  std::filesystem::create_directories(user_root);
  PopulateBaseWebHostTools(bin_directory);
  const ScopedEnvironmentVariable scoped_home("HOME", user_root.string());
  const ScopedEnvironmentVariable scoped_xdg("XDG_DATA_HOME", user_root.string());
  const ScopedEnvironmentVariable scoped_appdata("LOCALAPPDATA", user_root.string());
  const ScopedEnvironmentVariable scoped_emsdk("EMSDK", (temporary.Path() / "no-emsdk").string());
  const ScopedPath scoped_path(bin_directory);

  const auto archive = temporary.Path() / "sdk/share/huxerui/platform/web/emscripten-6.0.13/libhuxerui.a";
  std::filesystem::create_directories(archive.parent_path());
  std::ofstream(archive) << "fixture";
  EnvironmentRequest request;
  request.sdk_home = temporary.Path() / "sdk";
  const PlatformDriver* web = FindPlatformDriver("web");
  REQUIRE(web != nullptr);

  WriteStubTool(bin_directory, "emcc", "emcc (Emscripten gcc/clang-like replacement) 6.0.12");
  WriteStubTool(bin_directory, "emcmake", "emcmake");
  const auto outdated = web->DiagnoseEnvironment(request);
  const auto outdated_compiler = std::ranges::find(outdated, std::string_view{"emcc"}, &EnvironmentDiagnostic::id);
  REQUIRE(outdated_compiler != outdated.end());
  REQUIRE(outdated_compiler->required_version == "6.0.13");
  REQUIRE(outdated_compiler->host_toolchain);
  REQUIRE(outdated_compiler->status == EnvironmentDiagnosticStatus::Missing);
  REQUIRE(outdated_compiler->detail.find("requires 6.0.13 or later") != std::string::npos);
  REQUIRE_THROWS_WITH(
      web->ResolveEnvironment(request),
      Catch::Matchers::ContainsSubstring("the selected HuxerUI SDK requires Emscripten 6.0.13 or later"));
  const auto actions = web->PlanSetup(outdated, request);
  const auto install_action = std::ranges::find(actions, std::string_view{"install_emscripten"}, &SetupAction::id);
  REQUIRE(install_action != actions.end());
  REQUIRE(install_action->description == "Install and activate Emscripten 6.0.13");

  WriteStubTool(bin_directory, "emcc", "emcc (Emscripten gcc/clang-like replacement) 7.0.5");
  const auto newer = web->DiagnoseEnvironment(request);
  const auto newer_compiler = std::ranges::find(newer, std::string_view{"emcc"}, &EnvironmentDiagnostic::id);
  REQUIRE(newer_compiler != newer.end());
  REQUIRE(newer_compiler->required_version == "6.0.13");
  REQUIRE(newer_compiler->host_toolchain);
  REQUIRE(newer_compiler->status == EnvironmentDiagnosticStatus::Ready);
  REQUIRE(newer_compiler->version == "7.0.5");
  REQUIRE(newer_compiler->detail.find("SDK archive built with 6.0.13") != std::string::npos);
  REQUIRE(web->PlanSetup(newer, request).empty());
  REQUIRE_NOTHROW(web->ResolveEnvironment(request));

  WriteStubTool(bin_directory, "emcc", "emcc (Emscripten gcc/clang-like replacement) 6.0.13");
  const auto matched = web->DiagnoseEnvironment(request);
  const auto matched_compiler = std::ranges::find(matched, std::string_view{"emcc"}, &EnvironmentDiagnostic::id);
  REQUIRE(matched_compiler != matched.end());
  REQUIRE(matched_compiler->status == EnvironmentDiagnosticStatus::Ready);
  REQUIRE(matched_compiler->version == "6.0.13");
  REQUIRE(matched_compiler->detail.find("SDK archive built with") == std::string::npos);
  REQUIRE(web->PlanSetup(matched, request).empty());
  REQUIRE_NOTHROW(web->ResolveEnvironment(request));
}

TEST_CASE("HuxerUICliWebSourceModeAcceptsMinimumOrNewerEmscripten") {
  using namespace huxerui::cli;
  TemporaryDirectory temporary;
  const std::filesystem::path user_root = temporary.Path() / "user";
  const std::filesystem::path bin_directory = temporary.Path() / "bin";
  std::filesystem::create_directories(user_root);
  PopulateBaseWebHostTools(bin_directory);
  const ScopedEnvironmentVariable scoped_home("HOME", user_root.string());
  const ScopedEnvironmentVariable scoped_xdg("XDG_DATA_HOME", user_root.string());
  const ScopedEnvironmentVariable scoped_appdata("LOCALAPPDATA", user_root.string());
  const ScopedEnvironmentVariable scoped_emsdk("EMSDK", (temporary.Path() / "no-emsdk").string());
  const ScopedPath scoped_path(bin_directory);

  const PlatformDriver* web = FindPlatformDriver("web");
  REQUIRE(web != nullptr);
  WriteStubTool(bin_directory, "emcmake", "emcmake");

  EnvironmentRequest source_checkout_request;
  source_checkout_request.sdk_home = HUXERUI_TEST_SOURCE_DIRECTORY;
  const std::array requests{
      source_checkout_request,
      EnvironmentRequest{},
  };
  for (const EnvironmentRequest& request : requests) {
    for (const std::string_view accepted_version : {"4.0.19", "6.0.5-git", "7.0.5"}) {
      WriteStubTool(bin_directory, "emcc",
                    "emcc (Emscripten gcc/clang-like replacement) " + std::string(accepted_version));
      const auto diagnostics = web->DiagnoseEnvironment(request);
      const auto compiler = std::ranges::find(diagnostics, std::string_view{"emcc"}, &EnvironmentDiagnostic::id);
      REQUIRE(compiler != diagnostics.end());
      REQUIRE(compiler->required_version == "4.0.19");
      REQUIRE(compiler->status == EnvironmentDiagnosticStatus::Ready);
      REQUIRE(web->PlanSetup(diagnostics, request).empty());
      REQUIRE_NOTHROW(web->ResolveEnvironment(request));
    }

    WriteStubTool(bin_directory, "emcc", "emcc (Emscripten gcc/clang-like replacement) 3.1.70");
    const auto outdated = web->DiagnoseEnvironment(request);
    const auto outdated_compiler = std::ranges::find(outdated, std::string_view{"emcc"}, &EnvironmentDiagnostic::id);
    REQUIRE(outdated_compiler != outdated.end());
    REQUIRE(outdated_compiler->required_version == "4.0.19");
    REQUIRE(outdated_compiler->status == EnvironmentDiagnosticStatus::Missing);
    REQUIRE_THROWS_WITH(web->ResolveEnvironment(request),
                        Catch::Matchers::ContainsSubstring("HuxerUI Web requires Emscripten 4.0.19 or later"));
    const auto actions = web->PlanSetup(outdated, request);
    const auto install_action = std::ranges::find(actions, std::string_view{"install_emscripten"}, &SetupAction::id);
    REQUIRE(install_action != actions.end());
    REQUIRE(install_action->description == "Install and activate Emscripten 6.0.13");
  }

#if !defined(_WIN32)
  std::filesystem::remove(bin_directory / "emcc");
  std::filesystem::remove(bin_directory / "emcmake");
  const std::filesystem::path managed_root = detail::ManagedToolDirectory();
  REQUIRE_FALSE(managed_root.empty());
  WriteManagedPosixEmsdk(managed_root / "emsdk/6.0.5", "6.0.5");
  WriteManagedPosixEmsdk(managed_root / "emsdk/6.0.9", "6.0.9");
  EnvironmentRequest source_request;
  source_request.sdk_home = HUXERUI_TEST_SOURCE_DIRECTORY;
  const auto managed_diagnostics = web->DiagnoseEnvironment(source_request);
  const auto managed_compiler =
      std::ranges::find(managed_diagnostics, std::string_view{"emcc"}, &EnvironmentDiagnostic::id);
  const auto managed_emsdk =
      std::ranges::find(managed_diagnostics, std::string_view{"emsdk"}, &EnvironmentDiagnostic::id);
  REQUIRE(managed_compiler != managed_diagnostics.end());
  REQUIRE(managed_compiler->status == EnvironmentDiagnosticStatus::Ready);
  REQUIRE(managed_compiler->version == "6.0.9");
  REQUIRE(managed_emsdk != managed_diagnostics.end());
  REQUIRE(managed_emsdk->status == EnvironmentDiagnosticStatus::Ready);
  REQUIRE(managed_emsdk->path == managed_root / "emsdk/6.0.9/emsdk");
  REQUIRE(web->PlanSetup(managed_diagnostics, source_request).empty());
  const ProcessEnvironment resolved_env = web->ResolveEnvironment(source_request);
  REQUIRE_FALSE(resolved_env.empty());
#endif
}

TEST_CASE("HuxerUICliCreatesWebPlatformShell") {
  TemporaryDirectory temporary;
  const auto invocation = Invoke(temporary.Path(),
      {"create", "app", "Sample-App", "--id", "dev.example.sampleapp", "--platform", "web"});
  REQUIRE(invocation.result == 0);
  const auto project = temporary.Path() / "Sample-App";
  REQUIRE(std::filesystem::is_regular_file(project / "platform/web/index.html.in"));
  REQUIRE(std::filesystem::is_regular_file(project / "platform/web/favicon.svg"));
  REQUIRE(std::filesystem::is_regular_file(project / "platform/web/apple-touch-icon.png"));
  const std::string web_html = Read(project / "platform/web/index.html.in");
  REQUIRE(web_html.find("<div id=\"huxerui-root\"></div>") != std::string::npos);
  REQUIRE(web_html.find("id=\"huxerui-splash\"") != std::string::npos);
  REQUIRE(web_html.find("src=\"./@HUXERUI_WEB_FAVICON_FILE@\"") != std::string::npos);
  REQUIRE(web_html.find("rel=\"icon\"") != std::string::npos);
  REQUIRE(web_html.find("rel=\"apple-touch-icon\"") != std::string::npos);
  REQUIRE(web_html.find("rel=\"modulepreload\"") != std::string::npos);
  REQUIRE(web_html.find("mountHuxerUI(\"#huxerui-root\")") != std::string::npos);
  REQUIRE(web_html.find("huxerui-canvas") == std::string::npos);
}

TEST_CASE("HuxerUICliCreatesWebBuildAndRunCommands") {
  TemporaryDirectory temporary;
  const huxerui::cli::PlatformDriver* web = huxerui::cli::FindPlatformDriver("web");
  REQUIRE(web != nullptr);
  const std::vector<huxerui::cli::GeneratedFile> shell =
      web->CreateShell(huxerui::cli::MakeProjectTemplateContext("Sample-App"));
  const auto configuration = std::find_if(shell.begin(), shell.end(), [](const huxerui::cli::GeneratedFile& file) {
    return file.path == "huxerui.cmake";
  });
  REQUIRE(configuration != shell.end());
  REQUIRE(configuration->content.find("${target_name}.js") != std::string::npos);
  REQUIRE(configuration->content.find("${target_name}.favicon.svg") != std::string::npos);
  REQUIRE(configuration->content.find("${target_name}.apple-touch-icon.png") != std::string::npos);
  REQUIRE(configuration->content.find(".mjs") == std::string::npos);
  const std::filesystem::path project = temporary.Path() / "sample";
  const std::filesystem::path build = project / ".huxerui/build/web/debug";
  const huxerui::cli::PlatformCommandContext context{
      project,
      temporary.Path() / "sdk",
      build,
      "Ninja",
      "debug",
      {},
  };

  const std::vector<huxerui::cli::ProcessCommand> build_commands = web->BuildCommands(context);

  REQUIRE(build_commands.size() == 2);
  REQUIRE(build_commands[0].executable == "emcmake");
  REQUIRE(
      build_commands[0].arguments ==
      std::vector<std::string>{
          "cmake",
          "-G",
          "Ninja",
          "-S",
          project.string(),
          "-B",
          build.string(),
          "-DCMAKE_BUILD_TYPE=Debug",
          "-DHUXERUI_HOME=" + context.huxerui_home.string(),
      }
  );
  REQUIRE(build_commands[1].executable == "cmake");

  std::filesystem::create_directories(build);
  std::ofstream(build / "CMakeCache.txt") << "CMAKE_GENERATOR:INTERNAL=Ninja\n";
  huxerui::cli::PlatformCommandContext cached_context = context;
  cached_context.cmake_generator.clear();
  const std::vector<huxerui::cli::ProcessCommand> cached_build_commands = web->BuildCommands(cached_context);
  REQUIRE(cached_build_commands[0].arguments == build_commands[0].arguments);
  cached_context.profiling = true;
  const auto profiling_build_commands = web->BuildCommands(cached_context);
  REQUIRE(profiling_build_commands[0].arguments.back() == "-DHUXERUI_ENABLE_PROFILING=ON");

  const std::filesystem::path artifact = build / "sample.js";
  const std::filesystem::path entry = build / "sample.html";
  const std::filesystem::path module = build / "sample.wasm";
  const std::array web_icon_files{
      build / "sample.favicon.svg",
      build / "sample.apple-touch-icon.png",
  };
  const std::filesystem::path plan = build / "huxerui-integration/sample/Debug/app.json";
  std::filesystem::create_directories(plan.parent_path());
  std::ofstream(artifact) << "export default {};\n";
  std::ofstream(entry) << "<!doctype html>\n";
  std::ofstream(module) << "wasm\n";
  for (const std::filesystem::path& icon : web_icon_files) {
    std::ofstream(icon) << "icon\n";
  }
  std::ofstream(plan) << "{\n"
                         "  \"target\": \"sample\",\n"
                         "  \"artifact\": \""
                      << artifact.generic_string() << "\"\n}\n";

  const std::vector<huxerui::cli::ProcessCommand> windows_run_commands =
      huxerui::cli::detail::WebRunCommands(context, "windows");

  REQUIRE(windows_run_commands.size() == 1);
  REQUIRE(windows_run_commands[0].executable == "emrun");
  REQUIRE(windows_run_commands[0].arguments.size() == 3);
  REQUIRE(windows_run_commands[0].arguments[0] == "--browser");
  REQUIRE(windows_run_commands[0].arguments[1] == "explorer.exe");
  REQUIRE(std::filesystem::equivalent(windows_run_commands[0].arguments[2], entry));
  REQUIRE(std::filesystem::equivalent(windows_run_commands[0].working_directory, build));

  const std::vector<huxerui::cli::ProcessCommand> posix_run_commands =
      huxerui::cli::detail::WebRunCommands(context, "linux");
  REQUIRE(posix_run_commands.size() == 1);
  REQUIRE(posix_run_commands[0].executable == "emrun");
  REQUIRE(posix_run_commands[0].arguments.size() == 1);
  REQUIRE(std::filesystem::equivalent(posix_run_commands[0].arguments[0], entry));
  REQUIRE(std::filesystem::equivalent(posix_run_commands[0].working_directory, build));

  const std::vector<huxerui::cli::ProcessCommand> termux_run_commands =
      huxerui::cli::detail::WebRunCommands(context, "android");
  REQUIRE(termux_run_commands.size() == 1);
  REQUIRE(termux_run_commands[0].executable == "python");
  REQUIRE(termux_run_commands[0].arguments.size() == 3);
  REQUIRE(termux_run_commands[0].arguments[0] == "-c");
  REQUIRE(termux_run_commands[0].arguments[1].find("ThreadingHTTPServer") != std::string::npos);
  REQUIRE(termux_run_commands[0].arguments[1].find("127.0.0.1") != std::string::npos);
  REQUIRE(termux_run_commands[0].arguments[1].find("termux-open") != std::string::npos);
  REQUIRE(termux_run_commands[0].arguments[1].find("serve_forever") != std::string::npos);
  REQUIRE(termux_run_commands[0].arguments[2] == entry.filename());
  REQUIRE(std::filesystem::equivalent(termux_run_commands[0].working_directory, build));

  const std::vector<huxerui::cli::PackageArtifact> package_artifacts = web->PackageArtifacts(context);
  REQUIRE(package_artifacts.size() == 5);
  REQUIRE(std::any_of(package_artifacts.begin(), package_artifacts.end(), [&module](const auto& packaged) {
    return packaged.source == module && packaged.destination == module.filename();
  }));
  for (const std::filesystem::path& icon : web_icon_files) {
    REQUIRE(std::any_of(package_artifacts.begin(), package_artifacts.end(), [&icon](const auto& packaged) {
      return packaged.source == icon && packaged.destination == icon.filename();
    }));
  }
}
