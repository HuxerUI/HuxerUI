#pragma once

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace huxerui::cli {

/// Ordered child environment overrides. Later entries for the same variable take precedence.
using ProcessEnvironment = std::vector<std::pair<std::string, std::string>>;

/// Describes a child process without invoking a shell.
struct ProcessCommand {
  /// Executable name or path.
  std::string executable;
  /// Arguments passed directly to the executable, excluding `argv[0]`.
  std::vector<std::string> arguments;
  /// Working directory for the child, or an empty path to inherit the current directory.
  std::filesystem::path working_directory;
  /// Overrides inherited values for this child only.
  ProcessEnvironment environment = {};
  /// Success marker required by CLI command execution when the tool may report failures with exit code zero.
  std::string required_output = {};
};

/// Captured child-process completion state.
struct ProcessResult {
  /// Native process exit code.
  int exit_code = 0;
  /// Captured standard output decoded as UTF-8.
  std::string output;
};

/// Owns one long-running child launched by a development session.
class ManagedProcess {
public:
  ManagedProcess() = default;
  ~ManagedProcess();
  ManagedProcess(const ManagedProcess&) = delete;
  ManagedProcess& operator=(const ManagedProcess&) = delete;

  /// Starts a child with inherited streams. Stop the previous child before starting another.
  /// @throws std::runtime_error if the child cannot be launched.
  void Start(const ProcessCommand& command);

  /// Returns true while the child is alive and reaps a completed child.
  bool Running() noexcept;

  /// Stops only the process owned by this handle and reaps it.
  void Stop() noexcept;

private:
  std::intptr_t process_ = 0;
#if defined(_WIN32)
  std::intptr_t job_ = 0;
#endif
};

/// Reads a process environment variable.
/// @param name Environment variable name.
/// @return The variable value, or `std::nullopt` when it is not defined.
std::optional<std::string> ReadEnvironmentVariable(std::string_view name);

/// Sets an environment variable for the current process and subsequently launched children.
/// @param name Environment variable name.
/// @param value New value.
/// @throws std::runtime_error if the operating system rejects the update.
void SetProcessEnvironmentVariable(std::string_view name, std::string_view value);

/// Resolves an executable using the child PATH override when present and the current process PATH otherwise.
/// @param name Executable name without shell syntax.
/// @param environment Overrides for the child that will run the executable.
/// @return The resolved path, or `std::nullopt` when no executable is found.
std::optional<std::filesystem::path> FindExecutable(std::string_view name, const ProcessEnvironment& environment = {});

/// Formats a command for human-readable CLI output.
/// @param command Command to describe.
/// @return A quoted display string. The result is diagnostic text and is not intended for shell execution.
std::string DescribeProcess(const ProcessCommand& command);

/// Runs a command with inherited standard streams.
/// @param command Command to execute.
/// @return The native process exit code.
/// @throws std::runtime_error if the process cannot be created or observed.
int RunProcess(const ProcessCommand& command);

/// Runs a command and captures its standard output.
/// @param command Command to execute.
/// @return Exit code and UTF-8 output.
/// @throws std::runtime_error if the process cannot be created or observed.
ProcessResult RunProcessCapture(const ProcessCommand& command);

/// Runs a command, forwarding captured output when a success marker is required.
/// @throws std::runtime_error if the process fails or the required marker is missing.
void ExecuteCommand(const ProcessCommand& command, std::ostream& output);

} // namespace huxerui::cli
