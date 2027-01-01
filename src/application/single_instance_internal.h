#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace huxerui::detail {

inline constexpr std::size_t single_instance_max_payload_bytes = 64 * 1024;
inline constexpr std::uint32_t single_instance_max_arguments = 1024;
inline constexpr std::size_t single_instance_max_token_bytes = 4096;

/// A forwarded launch keeps its activation token separate from the arguments. An empty token means no grant.
struct SingleInstanceMessage {
  std::vector<std::string> arguments;
  std::string activation_token;
};

std::uint64_t HashSingleInstanceIdentity(std::string_view identity) noexcept;

std::string FormatSingleInstanceHash(std::uint64_t hash);

std::string ResolvePosixSingleInstanceIdentity(std::string_view app_image_env, std::string_view bundle_id,
                                               std::string_view executable_path);

std::vector<std::string> ParseProcCmdlineArguments(std::span<const char> cmdline);

std::optional<std::vector<std::byte>> EncodeSingleInstanceMessage(std::span<const std::string> arguments,
                                                                std::string_view activation_token = {});

std::optional<SingleInstanceMessage> DecodeSingleInstanceMessage(std::span<const std::byte> payload);

enum class PosixSingleInstanceAcquireResult {
  Primary,
  Forwarded,
  Failed,
};

struct PosixSingleInstancePaths {
  std::string lock_path;
  std::string socket_path;
};

class PosixSingleInstanceHost final {
public:
  PosixSingleInstanceHost() = default;
  ~PosixSingleInstanceHost();
  PosixSingleInstanceHost(const PosixSingleInstanceHost&) = delete;
  PosixSingleInstanceHost& operator=(const PosixSingleInstanceHost&) = delete;

  PosixSingleInstanceAcquireResult AcquireOrForward(
      const PosixSingleInstancePaths& paths, std::span<const std::string> arguments,
      std::string_view activation_token = {}, std::chrono::milliseconds timeout = std::chrono::milliseconds(2000));

  int ServerFd() const noexcept { return server_fd_; }

  std::vector<SingleInstanceMessage> DrainPendingConnections();

  void Release() noexcept;

private:
  bool StartServer(const std::string& socket_path);

  int lock_fd_ = -1;
  int server_fd_ = -1;
  std::string owned_socket_path_;
};

PosixSingleInstancePaths ResolvePosixSingleInstancePaths(std::string_view preferred_dir, std::uint32_t uid,
                                                         std::string_view identity_hash);

std::vector<std::string> NormalizePosixForwardedArguments(std::span<const std::string> arguments);

} // namespace huxerui::detail
