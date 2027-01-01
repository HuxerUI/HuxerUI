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

EnvironmentDiagnostic DiagnoseNdk() {
  const auto sdk = ReadEnvironmentVariable("OHOS_NATIVE_SDK").value_or("");
  EnvironmentDiagnostic check{EnvironmentDiagnosticStatus::Missing, "ohos_ndk", "HarmonyOS NDK (OHOS_NATIVE_SDK)",
                              "Set OHOS_NATIVE_SDK to the prepared HarmonyOS NDK"};
  if (sdk.find_first_of(" \t\r\n\f\v") != std::string::npos) {
    check.detail = "OHOS_NATIVE_SDK requires a path without spaces for Hvigor";
  } else if (!sdk.empty()) {
    for (const auto* file : {"build/cmake/ohos.toolchain.cmake", "llvm/include/c++/v1/source_location",
                             "llvm/include/c++/v1/stop_token", "llvm/lib/aarch64-linux-ohos/libc++experimental.a",
                             "llvm/lib/x86_64-linux-ohos/libc++experimental.a"}) {
      if (!std::filesystem::is_regular_file(std::filesystem::path(sdk) / file)) {
        check.detail = "Missing " + std::string(file) + " in OHOS_NATIVE_SDK. Use the prepared C++20 toolchain";
        return check;
      }
    }
    check.status = EnvironmentDiagnosticStatus::Ready;
    check.detail = sdk;
    check.path = sdk;
  }
  return check;
}

std::filesystem::path RequireNdk() {
  const auto ndk = DiagnoseNdk();
  if (ndk.status != EnvironmentDiagnosticStatus::Ready) {
    throw std::runtime_error(ndk.detail + ". Run 'huxerui doctor ohos' for environment checks");
  }
  return ndk.path;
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
  const auto result = RunProcessCapture(
      {"hdc", {"-t", context.device->id, "shell", "param", "get", "const.product.cpu.abilist"}, Shell(context)});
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

  std::vector<EnvironmentDiagnostic> DiagnoseEnvironment(const EnvironmentRequest& request) const override {
    if (!SupportsCurrentHost()) {
      return PlatformDriver::DiagnoseEnvironment(request);
    }
    std::vector<EnvironmentDiagnostic> checks;
    const auto check = [&](std::string name, std::string label) {
      const auto path = FindExecutable(name);
      checks.push_back({path ? EnvironmentDiagnosticStatus::Ready : EnvironmentDiagnosticStatus::Missing,
                        std::move(name), std::move(label), path ? path->string() : std::string{}});
    };
    if (request.operation != EnvironmentOperation::Devices) {
      checks.push_back(DiagnoseNdk());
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

  std::vector<PlatformDevice> DiscoverDevices(const EnvironmentRequest&) const override {
    const auto hdc = FindExecutable("hdc");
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
    RequireNdk();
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
    const auto toolchain = RequireNdk() / "build/cmake/ohos.toolchain.cmake";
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
