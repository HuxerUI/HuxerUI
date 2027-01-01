#include "platform.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "toolchain.h"

namespace huxerui::cli {
namespace {

struct Toolchain {
  std::string_view host;
  const char* tools;
  const char* compiler;
  const char* directory;
  const char* tools_sha256;
  const char* clang_sha256;
  const char* libcxx_sha256;
};

constexpr Toolchain toolchains[]{
    {"windows-x86_64", "windows-x64", "windows-x86_64", "windows",
     "fedd06dccfd6134e93ca7727b6d202fcf47c3bc9c3a26a61ae7f2ccb97cf159a",
     "2bb235968c6c1dedeb05f55d247a58072b5153cc7e9f1ed2d2c613a0aa8f6647",
     "99c3a31ca886da6e0803aa46476246e2396fdbfececdf6ea3e39e7ed454bd756"},
    {"linux-x86_64", "linux-x64", "linux-x86_64", "linux",
     "e5fda7d37eef11263588203d724d1b72380273d3c07535bb7d361a1d0e95cf34",
     "b718e3402be9ef07f42c7a3167332cd9b4e9d340166fae65c84dd72b494bf3fc",
     "906081e5deb3e8484ead36dfd5b6afdbfbe2f7e0d44d57846133e20a538d3d20"},
    {"macos-x86_64", "mac-x64", "darwin-x86_64", "darwin_x86_64",
     "120a5a5ae6503ab218966fc8ad6e4423200c97ef42e7fa08f2e2ce22f5f2ce37",
     "e29256a9e90dc0e0ca33ae2f23aaf2510b6b06897389369cba3f2c02595cb5b7",
     "0233eee2addeb2b15a8f455a798d163d0d2ce55a091f9040a87c61700450aca6"},
    {"macos-arm64", "mac-arm64", "darwin-arm64", "darwin_arm64",
     "6fd8293cccd2c9b430e019fc7388d4bdd1569c2afae303acc3f0972f640e3383",
     "299ebbf362ef4287964eb2c65d63777dbab0f80827a85aaea28d15953596e235",
     "d558a1fb35ed2c81d03487605730edd8d88f00b8ad4c29059ff8f29438c04bbf"},
};

constexpr const char* libcxx_files[]{
    "include/libcxx-ohos/include/c++/v1/__config_site",
    "lib/aarch64-linux-ohos/libc++.a", "lib/aarch64-linux-ohos/libc++experimental.a",
    "lib/x86_64-linux-ohos/libc++.a", "lib/x86_64-linux-ohos/libc++experimental.a",
};

std::filesystem::path ManagedTools() {
  // Hvigor cannot pass a toolchain path containing spaces, including the usual managed tools directory.
  const auto home = ReadEnvironmentVariable(CurrentHostId() == "windows" ? "USERPROFILE" : "HOME").value_or("");
  if (!std::filesystem::path(home).is_absolute() || home.find_first_of(" \t\r\n\f\v") != std::string::npos ||
      !ReadEnvironmentVariable("OHOS_NATIVE_SDK").value_or("").empty()) {
    return {};
  }
  return std::filesystem::path(home) / ".huxerui" / "ohos" / "26.0.0.865-79830f";
}

ProcessEnvironment ToolEnvironment(const std::filesystem::path& tools) {
  const auto sdk = tools / "sdk";
  const auto platform = sdk / "default" / "openharmony";
  ProcessEnvironment environment{{"DEVECO_SDK_HOME", sdk.string()},
                                 {"OHOS_NATIVE_SDK", (platform / "native").string()}};
  detail::PrependPath(environment, platform / "toolchains");
  detail::PrependPath(environment, tools / "bin");
  return environment;
}

EnvironmentDiagnostic DiagnoseNdk(const ProcessEnvironment& environment) {
  const auto sdk = detail::EnvironmentValue(environment, "OHOS_NATIVE_SDK");
  EnvironmentDiagnostic check{EnvironmentDiagnosticStatus::Missing, "ohos_ndk", "HarmonyOS NDK (OHOS_NATIVE_SDK)",
                              "Set OHOS_NATIVE_SDK to the prepared HarmonyOS NDK"};
  if (sdk.find_first_of(" \t\r\n\f\v") != std::string::npos) {
    check.detail = "OHOS_NATIVE_SDK requires a path without spaces for Hvigor";
  } else if (!sdk.empty()) {
    const auto missing = [&](const std::filesystem::path& file) {
      if (std::filesystem::is_regular_file(std::filesystem::path(sdk) / file)) {
        return false;
      }
      check.detail = "Missing " + file.generic_string() + " in OHOS_NATIVE_SDK. Use the prepared C++20 toolchain";
      return true;
    };
    if (missing("build/cmake/ohos.toolchain.cmake") || missing("llvm/include/c++/v1/source_location") ||
        missing("llvm/include/c++/v1/stop_token")) {
      return check;
    }
    for (const auto* file : libcxx_files) {
      if (missing(std::filesystem::path("llvm") / file)) {
        return check;
      }
    }
    check.status = EnvironmentDiagnosticStatus::Ready;
    check.detail = sdk;
    check.path = sdk;
  }
  return check;
}

std::filesystem::path RequireNdk(const ProcessEnvironment& environment) {
  const auto ndk = DiagnoseNdk(environment);
  if (ndk.status != EnvironmentDiagnosticStatus::Ready) {
    throw std::runtime_error(ndk.detail + ". Run 'huxerui doctor ohos' for environment checks");
  }
  return ndk.path;
}

std::string CommandLineToolsUrl(const Toolchain& toolchain) {
  // Only the expiring Huawei URL comes from the community index. The CLI pins the archive digest.
  const auto result = RunProcessCapture(
      {detail::RequireSetupTool("curl").string(),
       {"--fail", "--silent", "--show-error", "--location", "--proto", "=https", "--retry", "2", "--max-time", "60",
        "--max-filesize", "65536",
        "https://raw.githubusercontent.com/hhtczengjing/ohos_command_line_tools/master/versions/26.0.0.865.json"}, {}});
  const auto filename = std::string("commandline-tools-") + toolchain.tools + "-26.0.0.865.zip";
  const auto match = result.output.find("\"" + filename + "\"");
  if (result.exit_code != 0 || match == std::string::npos) {
    throw std::runtime_error("cannot locate " + filename + " in the HarmonyOS download index");
  }
  const auto start = result.output.rfind('{', match);
  const auto end = result.output.find('}', match);
  if (start != std::string::npos && end != std::string::npos) {
    const auto url = detail::JsonString(std::string_view(result.output).substr(start, end - start), "downloadUrl");
    if (url.starts_with("https://contentcenter-vali-drcn.dbankcdn.cn/") &&
        url.substr(0, url.find('?')).ends_with("/" + filename)) {
      return url;
    }
  }
  throw std::runtime_error("invalid Huawei download URL for " + filename);
}

int InstallToolchain(const Toolchain& toolchain, const std::filesystem::path& destination) {
  const detail::ToolArchive tools{CommandLineToolsUrl(toolchain), toolchain.tools_sha256, "command-line-tools",
                                  destination};
  return detail::InstallArchive(tools, [&](const std::filesystem::path& root) {
    const auto install = [&](std::string name, const char* checksum) {
      const auto directory = name + "_" + toolchain.compiler + "-79830f-20260223";
      const auto archive = directory + ".tar.gz";
      const auto path = root.parent_path() / name;
      detail::InstallArchive({std::string("https://repo.huaweicloud.com/openharmony/compiler/clang/19.1.4-79830f/") +
                                  toolchain.directory + "/" + archive,
                              checksum, directory, path,
                              "https://github.com/openharmony-rs/ohos-llvm-toolchains/releases/download/"
                              "toolchain-19.1.4-79830f/" + archive});
      return path;
    };
    const auto clang = install("clang", toolchain.clang_sha256);
    const auto libcxx = install("libcxx-ndk", toolchain.libcxx_sha256);
    // Replace only the staged compiler. The NDK headers and both static runtimes must use the same ABI.
    const auto llvm = root / "sdk/default/openharmony/native/llvm";
    std::filesystem::remove_all(llvm);
    std::filesystem::rename(clang, llvm);
    for (const auto* file : libcxx_files) {
      std::filesystem::copy_file(libcxx / file, llvm / file, std::filesystem::copy_options::overwrite_existing);
    }
    RequireNdk(ToolEnvironment(root));
  });
}

std::filesystem::path Shell(const PlatformCommandContext& context) {
  return context.project_root / "platform/ohos";
}

std::filesystem::path HapOutput(const PlatformCommandContext& context) {
  return Shell(context) / "entry/build/default/outputs/default";
}

std::filesystem::path Hap(const PlatformCommandContext& context) {
  const auto output = HapOutput(context);
  const auto signed_hap = output / "entry-default-signed.hap";
  const auto unsigned_hap = output / "entry-default-unsigned.hap";
  if (std::filesystem::is_regular_file(signed_hap) &&
      (!std::filesystem::is_regular_file(unsigned_hap) ||
       std::filesystem::last_write_time(signed_hap) >= std::filesystem::last_write_time(unsigned_hap))) {
    return signed_hap;
  }
  if (std::filesystem::is_regular_file(unsigned_hap)) {
    return unsigned_hap;
  }
  throw std::runtime_error("HarmonyOS HAP is missing in " + output.string());
}

ProcessCommand Hvigor(const std::filesystem::path& shell, std::string module, std::string mode, std::string task,
                      ProcessEnvironment environment = {}) {
  return {"hvigorw", {"--mode", "module", "-p", "product=default", "-p", "module=" + module + "@default",
                    "-p", "buildMode=" + mode, std::move(task), "--no-daemon"}, shell, std::move(environment)};
}

void StageHar(std::vector<ProcessCommand>& commands, const std::filesystem::path& source,
              const std::filesystem::path& destination) {
  commands.push_back({"cmake", {"-E", "make_directory", destination.parent_path().string()}, {}});
  commands.push_back({"cmake", {"-E", "copy_if_different", source.string(), destination.string()}, {}});
}

std::filesystem::path FrameworkHar(std::vector<ProcessCommand>& commands, const std::filesystem::path& home) {
  if (!IsSourceHome(home)) {
    return home / "share/huxerui/platform/ohos/huxerui.har";
  }
  const auto project = home / "platform/ohos";
  commands.push_back({"ohpm", {"install", "--all"}, project});
  commands.push_back(Hvigor(project, "huxerui", "release", "assembleHar"));
  return project / "huxerui/build/default/outputs/default/huxerui.har";
}

std::filesystem::path BuildLibraryHar(std::vector<ProcessCommand>& commands, const std::filesystem::path& project,
                                      const std::filesystem::path& framework) {
  StageHar(commands, framework, project / ".huxerui/huxerui.har");
  commands.push_back({"ohpm", {"install", "--all"}, project});
  commands.push_back(Hvigor(project, "library", "release", "assembleHar"));
  return project / "library/build/default/outputs/default/library.har";
}

std::vector<std::string> ApplicationAbis(const PlatformDriver& driver, const PlatformCommandContext& context) {
  if (!context.device) {
    return context.abis;
  }
  // A TCP connection can be a physical device or an emulator. Use the device's ABI preference order.
  const auto result = RunProcessCapture(detail::WithEnvironment(
      {"hdc", {"-t", context.device->id, "shell", "param", "get", "const.product.cpu.abilist"}, Shell(context)},
      context.environment));
  if (result.exit_code != 0) {
    throw std::runtime_error("Cannot query HarmonyOS device ABIs: " + result.output);
  }
  auto list = result.output;
  std::ranges::replace(list, ',', ' ');
  std::istringstream input(list);
  for (std::string name; input >> name;) {
    const auto abi = detail::NormalizeTargetAbi(driver, name);
    if (!abi.empty() && context.abis.empty()) {
      return {std::string(abi)};
    }
    if (std::ranges::find(context.abis, abi) != context.abis.end()) {
      return context.abis;
    }
  }
  throw std::runtime_error("No compatible HarmonyOS ABI for device " + context.device->id + ": " + result.output);
}

class OhosDriver final : public PlatformDriver {
public:
  std::string_view Id() const noexcept override {
    return "ohos";
  }

  std::span<const std::string_view> TargetAbis() const noexcept override {
    static constexpr std::array abis{std::string_view{"arm64-v8a"}, std::string_view{"x86_64"}};
    return abis;
  }

  bool SupportsCurrentHost() const noexcept override {
    return CurrentHostId() == "windows" || CurrentHostId() == "macos" || CurrentHostId() == "linux";
  }

  ProcessEnvironment ResolveEnvironment(const EnvironmentRequest&) const override {
    const auto tools = ManagedTools();
    return !tools.empty() && std::filesystem::is_directory(tools) ? ToolEnvironment(tools) : ProcessEnvironment{};
  }

  std::vector<EnvironmentDiagnostic> DiagnoseEnvironment(const EnvironmentRequest& request) const override {
    if (!SupportsCurrentHost()) {
      return PlatformDriver::DiagnoseEnvironment(request);
    }
    const auto environment = ResolveEnvironment(request);
    std::vector<EnvironmentDiagnostic> checks;
    const auto check = [&](std::string name, std::string label) {
      const auto path = FindExecutable(name, environment);
      checks.push_back(detail::CheckTool(std::move(name), std::move(label), path.value_or("")));
    };
    if (request.operation != EnvironmentOperation::Devices) {
      checks.push_back(DiagnoseNdk(environment));
      check("ohpm", "DevEco ohpm");
      check("hvigorw", "DevEco Hvigor");
      if (!request.sdk_home.empty() && !IsSourceHome(request.sdk_home)) {
        const auto root = request.sdk_home / "share/huxerui/platform/ohos";
        EnvironmentDiagnostic sdk{EnvironmentDiagnosticStatus::Ready, "ohos_sdk", "HuxerUI HarmonyOS SDK",
                                  root.string()};
        const auto require = [&](const std::filesystem::path& file) {
          if (sdk.status == EnvironmentDiagnosticStatus::Ready && !std::filesystem::is_regular_file(file)) {
            sdk.status = EnvironmentDiagnosticStatus::Missing;
            sdk.detail = "Missing " + file.string();
          }
        };
        require(root / "huxerui.har");
        for (const auto abi : TargetAbis()) {
          require(root / abi / "libhuxerui_static.a");
          require(root / abi / "libhuxerui_testing.a");
        }
        checks.push_back(std::move(sdk));
      }
    }
    if (request.operation == EnvironmentOperation::Run || request.operation == EnvironmentOperation::Devices) {
      check("hdc", "HarmonyOS hdc");
    }
    return checks;
  }

  std::vector<SetupAction> PlanSetup(std::span<const EnvironmentDiagnostic> diagnostics,
                                     const EnvironmentRequest& request) const override {
    auto actions = PlatformDriver::PlanSetup(diagnostics, request);
    const auto tools = ManagedTools();
    const auto host = std::string(CurrentHostId()) + "-" + std::string(detail::HostArchitecture());
    const auto toolchain = std::ranges::find(toolchains, host, &Toolchain::host);
    if (tools.empty() || toolchain == std::end(toolchains)) {
      return actions;
    }
    std::vector<std::string> provides;
    for (const auto* id : {"ohos_ndk", "ohpm", "hvigorw", "hdc"}) {
      if (detail::NeedsSetup(diagnostics, id)) {
        provides.emplace_back(id);
      }
    }
    if (!provides.empty()) {
      std::erase_if(actions, [&](const auto& action) {
        return std::ranges::find(provides, action.provides.front()) != provides.end();
      });
      actions.push_back({"Install DevEco Command Line Tools and OpenHarmony Clang with NDK libc++",
                         std::nullopt, "install_ohos", {}, std::move(provides),
                         [toolchain, tools] { return InstallToolchain(*toolchain, tools); }});
    }
    return actions;
  }

  std::vector<GeneratedFile> CreateShell(const ProjectTemplateContext& context) const override {
    return RenderTemplateTree("platform/ohos/app", context);
  }

  std::vector<Diagnostic> Diagnose(const std::filesystem::path& shell_root) const override {
    static constexpr std::array required{std::string_view{"build-profile.json5"}, std::string_view{"hvigorfile.ts"},
        std::string_view{"AppScope/app.json5"}, std::string_view{"entry/build-profile.json5"},
        std::string_view{"entry/hvigorfile.ts"}, std::string_view{"entry/oh-package.json5"},
        std::string_view{"entry/src/main/module.json5"}};
    return detail::ValidateRequiredFiles(shell_root, required);
  }

  bool SupportsDeviceDiscovery() const noexcept override {
    return SupportsCurrentHost();
  }

  std::vector<PlatformDevice> DiscoverDevices(const EnvironmentRequest& request) const override {
    const auto hdc = FindExecutable("hdc", ResolveEnvironment(request));
    if (!hdc) {
      return {};
    }
    const ProcessResult result = RunProcessCapture({hdc->string(), {"list", "targets", "-v"}, {}});
    if (result.exit_code != 0) {
      throw std::runtime_error("hdc list targets failed: " + result.output);
    }
    std::vector<PlatformDevice> devices;
    std::istringstream output(result.output);
    for (std::string line; std::getline(output, line);) {
      std::istringstream fields(line);
      std::string id;
      std::string connection;
      std::string state;
      if (!(fields >> id >> connection >> state) || (connection != "USB" && connection != "TCP")) {
        continue;
      }
      const auto status = state == "Connected" ? DeviceState::Ready
                        : state == "Offline" ? DeviceState::Offline
                        : state == "Unauthorized" ? DeviceState::Unauthorized : DeviceState::Unavailable;
      const auto kind = connection == "USB" ? DeviceKind::Physical
                      : id.starts_with("127.0.0.1:") ? DeviceKind::Simulator : DeviceKind::Unspecified;
      devices.push_back({std::move(id), {}, status, kind, {}});
    }
    return devices;
  }

  std::vector<ProcessCommand> LibraryGraphCommands(const PlatformCommandContext& context) const override {
    return detail::LibraryGraphConfigureCommands(context);
  }

  void ValidateBuildAbis(const PlatformCommandContext& context) const override {
    if (context.build_system != BuildSystem::CMake) {
      throw std::invalid_argument("HarmonyOS builds require CMake");
    }
    if (context.watch || !context.cmake_generator.empty()) {
      throw std::invalid_argument("HarmonyOS Hvigor builds do not support --watch or --generator");
    }
  }

  void VerifyBuildAbis(const PlatformCommandContext& context) const override {
    const auto hap = Hap(context);
    const auto result = RunProcessCapture({"cmake", {"-E", "tar", "tf", hap.string()}, Shell(context)});
    if (result.exit_code != 0) {
      throw std::runtime_error("Cannot inspect HarmonyOS HAP: " + result.output);
    }
    std::istringstream files(result.output);
    std::set<std::string> actual;
    for (std::string file; files >> file;) {
      const std::filesystem::path path(file);
      if (path.parent_path().parent_path() == "libs" && path.extension() == ".so") {
        actual.insert(path.parent_path().filename().string());
      }
    }
    if (actual.empty() ||
        (!context.abis.empty() && actual != std::set<std::string>(context.abis.begin(), context.abis.end()))) {
      throw std::runtime_error("HarmonyOS HAP does not contain the expected native ABIs: " + hap.string());
    }
  }

  std::vector<ProcessCommand> BuildCommands(const PlatformCommandContext& context) const override {
    RequireNdk(context.environment);
    const auto shell = Shell(context);
    const auto abis = ApplicationAbis(*this, context);
    std::vector<ProcessCommand> commands;
    const auto framework = FrameworkHar(commands, context.huxerui_home);
    StageHar(commands, framework, shell / ".huxerui/huxerui.har");
    commands.push_back({"ohpm", {"install", "--all"}, shell});
    ProcessEnvironment environment;
    ProcessCommand install{"ohpm", {"install", "--no-save"}, shell / "entry"};
    int count = 0;
    for (const auto& root : detail::LibrarySourceRoots(context.project_root)) {
      const auto project = root / "platform/ohos";
      auto har = project / "library.har";
      if (std::filesystem::is_regular_file(project / "build-profile.json5")) {
        har = BuildLibraryHar(commands, project, framework);
      } else if (!std::filesystem::is_regular_file(har)) {
        continue;
      }
      const auto path = ".huxerui/libraries/" + std::to_string(count++) + ".har";
      StageHar(commands, har, shell / path);
      install.arguments.push_back("../" + path);
    }
    if (count) {
      commands.push_back(std::move(install));
      environment.emplace_back("HUXERUI_OHOS_HARS", std::to_string(count));
    }
    if (!abis.empty()) {
      environment.emplace_back("HUXERUI_OHOS_ABIS", detail::JoinTargetAbis(abis, ','));
    }
    if (context.optimization) {
      environment.emplace_back("HUXERUI_OPTIMIZATION", *context.optimization);
    }
    if (context.lto) {
      environment.emplace_back("HUXERUI_ENABLE_LTO", *context.lto ? "ON" : "OFF");
    }
    if (context.profiling) {
      environment.emplace_back("HUXERUI_ENABLE_PROFILING", "ON");
    }
    commands.push_back(Hvigor(shell, "entry", context.profile, "assembleHap", std::move(environment)));
    return commands;
  }

  std::vector<ProcessCommand> LibraryBuildCommands(const PlatformCommandContext& context) const override {
    const auto toolchain = RequireNdk(context.environment) / "build/cmake/ohos.toolchain.cmake";
    std::vector<ProcessCommand> commands;
    auto build = context;
    build.cmake_generator = "Ninja";
    build.package = false;
    for (const auto abi : TargetAbis()) {
      if (!context.abis.empty() && std::ranges::find(context.abis, abi) == context.abis.end()) {
        continue;
      }
      build.build_directory = context.abis.size() == 1 ? context.build_directory : context.build_directory / abi;
      auto steps = detail::DesktopBuildCommands(build);
      auto& args = steps.front().arguments;
      std::erase(args, "-DHUXERUI_PACKAGE=OFF");
      args.insert(args.end(), {"-DCMAKE_TOOLCHAIN_FILE=" + toolchain.generic_string(),
                               "-DOHOS_ARCH=" + std::string(abi), "-DOHOS_COMPATIBLE_SDK_VERSION=22.0.0",
                               "-DOHOS_STL=c++_static"});
      std::move(steps.begin(), steps.end(), std::back_inserter(commands));
    }
    if (std::filesystem::is_regular_file(Shell(context) / "build-profile.json5")) {
      const auto framework = FrameworkHar(commands, context.huxerui_home);
      const auto har = BuildLibraryHar(commands, Shell(context), framework);
      StageHar(commands, har, context.build_directory / "huxerui-package-ohos/library.har");
    }
    return commands;
  }

  std::vector<ProcessCommand> RunCommands(const PlatformCommandContext& context) const override {
    const auto hap = Hap(context);
    const std::string bundle = detail::JsonString(detail::ReadFile(HapOutput(context) / "pack.info"), "bundleName");
    const std::string device = context.device.value().id;
    if (hap.filename() == "entry-default-unsigned.hap" && context.device->kind != DeviceKind::Simulator) {
      throw std::runtime_error("Configure HarmonyOS application signing in DevEco Studio before running on a device");
    }
    return {
        {.executable = "hdc", .arguments = {"-t", device, "install", "-r", hap.string()},
         .working_directory = Shell(context), .required_output = "msg:install bundle successfully"},
        {.executable = "hdc",
         .arguments = {"-t", device, "shell", "aa", "start", "-b", bundle, "-m", "entry", "-a", "EntryAbility"},
         .working_directory = Shell(context), .required_output = "start ability successfully"},
    };
  }

  std::vector<PackageArtifact> PackageArtifacts(const PlatformCommandContext& context) const override {
    const auto hap = Hap(context);
    return {{hap, hap.filename()}};
  }
};

} // namespace

namespace detail {

const PlatformDriver& OhosPlatformDriver() noexcept {
  static const OhosDriver driver;
  return driver;
}

} // namespace detail
} // namespace huxerui::cli
