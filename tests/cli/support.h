#pragma once

#include <catch2/catch_amalgamated.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "cli.h"
#include "platform.h"
#include "process_runner.h"
#include "project.h"
#include "sdk.h"
#include "template.h"

namespace huxerui::cli::test {

class TemporaryDirectory final {
public:
  TemporaryDirectory() {
    path_ = std::filesystem::temp_directory_path() /
            ("huxerui-cli-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(path_);
  }

  ~TemporaryDirectory() {
    std::error_code error;
    std::filesystem::remove_all(path_, error);
  }

  const std::filesystem::path& Path() const noexcept {
    return path_;
  }

private:
  std::filesystem::path path_;
};

// Replaces PATH for one scope, so that which tools a test finds does not depend on the machine running it.
class ScopedPath final {
public:
  explicit ScopedPath(const std::filesystem::path& directory)
      : previous_(huxerui::cli::ReadEnvironmentVariable("PATH").value_or("")) {
    huxerui::cli::SetProcessEnvironmentVariable("PATH", directory.string());
  }

  ~ScopedPath() {
    huxerui::cli::SetProcessEnvironmentVariable("PATH", previous_);
  }

  ScopedPath(const ScopedPath&) = delete;
  ScopedPath& operator=(const ScopedPath&) = delete;

private:
  std::string previous_;
};

class ScopedEnvironmentVariable final {
public:
  explicit ScopedEnvironmentVariable(std::string_view name, std::string_view value = {})
      : name_(name), previous_(huxerui::cli::ReadEnvironmentVariable(name)) {
    if (value.empty()) {
      Unset();
    } else {
      huxerui::cli::SetProcessEnvironmentVariable(name_, value);
    }
  }

  ~ScopedEnvironmentVariable() {
    if (previous_) {
      huxerui::cli::SetProcessEnvironmentVariable(name_, *previous_);
    } else {
      Unset();
    }
  }

  ScopedEnvironmentVariable(const ScopedEnvironmentVariable&) = delete;
  ScopedEnvironmentVariable& operator=(const ScopedEnvironmentVariable&) = delete;

private:
  void Unset() const {
#if defined(_WIN32)
    _putenv_s(name_.c_str(), "");
#else
    unsetenv(name_.c_str());
#endif
  }

  std::string name_;
  std::optional<std::string> previous_;
};

inline void WriteStubTool(const std::filesystem::path& directory, std::string_view name, std::string_view output) {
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

struct Invocation {
  int result = 0;
  std::string output;
  std::string error;
};

inline Invocation Invoke(const std::filesystem::path& directory, std::initializer_list<std::string_view> arguments) {
  const std::vector<std::string_view> values(arguments);
  std::ostringstream output;
  std::ostringstream error;
  std::istringstream input("n\n");
  huxerui::cli::SdkLocation sdk;
  if (!values.empty() && values.front() == "create") {
    sdk = {HUXERUI_TEST_SOURCE_DIRECTORY, huxerui::cli::SdkLocationSource::Executable};
  }
  const int result = huxerui::cli::Run(values, directory, sdk, input, output, error);
  return {result, output.str(), error.str()};
}

inline std::string NormalizeLineEndings(std::string content) {
  std::erase(content, '\r');
  return content;
}

inline std::string ReadBinary(const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary);
  REQUIRE(stream);
  return {std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
}

inline std::string Read(const std::filesystem::path& path) {
  return NormalizeLineEndings(ReadBinary(path));
}

inline std::vector<std::string> ExpectedLibraryGraphArguments(const huxerui::cli::PlatformCommandContext& context) {
  std::vector<std::string> arguments{
      "-S",
      context.project_root.string(),
      "-B",
      (context.project_root / ".huxerui/build" /
       huxerui::cli::BuildHomeKey(context.huxerui_home) / "library-graph").string(),
      "-DHUXERUI_LIBRARY_GRAPH_ONLY=ON",
      "-DHUXERUI_LIBRARY_GRAPH_OUTPUT=" + (context.project_root / ".huxerui/generated/libraries.json").string(),
      "-DHUXERUI_HOME=" + context.huxerui_home.string(),
  };
  if (!huxerui::cli::ReadEnvironmentVariable("CMAKE_GENERATOR") && huxerui::cli::FindExecutable("ninja")) {
    arguments.insert(arguments.begin(), {"-G", "Ninja"});
  }
  return arguments;
}

#if !defined(_WIN32)
inline bool IsExecutable(const std::filesystem::path& path) {
  const std::filesystem::perms permissions = std::filesystem::status(path).permissions();
  return (permissions & (std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec |
                         std::filesystem::perms::others_exec)) != std::filesystem::perms::none;
}
#endif

} // namespace huxerui::cli::test
