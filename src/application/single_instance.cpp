#include "application/single_instance_internal.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "io/data_internal.h"
#include "macros_internal.h"

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#if defined(__linux__) || (defined(__APPLE__) && TARGET_OS_OSX)
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <poll.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>
#endif

namespace huxerui::detail {

std::uint64_t HashSingleInstanceIdentity(std::string_view identity) noexcept {
  constexpr std::uint64_t offset_basis = 14695981039346656037ULL;
  constexpr std::uint64_t prime = 1099511628211ULL;
  std::uint64_t hash = offset_basis;
  for (const unsigned char byte : identity) {
    hash ^= byte;
    hash *= prime;
  }
  return hash;
}

std::string FormatSingleInstanceHash(std::uint64_t hash) {
  constexpr char digits[] = "0123456789abcdef";
  std::string result(16, '0');
  for (int index = 15; index >= 0; --index) {
    result[static_cast<std::size_t>(index)] = digits[hash & 0xFU];
    hash >>= 4U;
  }
  return result;
}

std::string ResolvePosixSingleInstanceIdentity(std::string_view app_image_env, std::string_view bundle_id,
                                               std::string_view executable_path) {
  if (!bundle_id.empty()) return std::string(bundle_id);
  if (!app_image_env.empty()) return std::string(app_image_env);
  return std::string(executable_path);
}

std::vector<std::string> ParseProcCmdlineArguments(std::span<const char> cmdline) {
  std::vector<std::string> arguments;
  std::size_t offset = 0;
  bool skipped_program = false;
  while (offset < cmdline.size()) {
    std::size_t end = offset;
    while (end < cmdline.size() && cmdline[end] != '\0') {
      ++end;
    }
    if (!skipped_program) {
      skipped_program = true;
    } else if (end > offset) {
      arguments.emplace_back(cmdline.data() + offset, end - offset);
    }
    offset = end + 1;
  }
  return arguments;
}

namespace {

// Legacy receivers reject counts above 1024 and reply with a negative acknowledgement.
constexpr std::uint32_t activation_token_flag = 1U << 31;
constexpr std::size_t max_activation_token_bytes = 4096;

} // namespace

std::optional<std::vector<std::byte>> EncodeSingleInstanceArguments(
    std::span<const std::string> arguments, std::string_view activation_token) {
  if (arguments.size() > single_instance_max_arguments) {
    return std::nullopt;
  }
  std::size_t total_size = sizeof(std::uint32_t);
  for (const std::string& argument : arguments) {
    if (!IsValidUtf8(argument) || argument.find('\0') != std::string::npos) {
      return std::nullopt;
    }
    if (argument.size() > single_instance_max_payload_bytes ||
        total_size + sizeof(std::uint32_t) + argument.size() > single_instance_max_payload_bytes) {
      return std::nullopt;
    }
    total_size += sizeof(std::uint32_t) + argument.size();
  }

  // Optional metadata must never prevent forwarding an otherwise valid launch.
  if (activation_token.size() > max_activation_token_bytes ||
      total_size + sizeof(std::uint32_t) + activation_token.size() > single_instance_max_payload_bytes ||
      !IsValidUtf8(activation_token) || activation_token.find('\0') != std::string_view::npos) {
    activation_token = {};
  }
  if (!activation_token.empty()) total_size += sizeof(std::uint32_t) + activation_token.size();

  std::vector<std::byte> payload;
  payload.reserve(total_size);
  const auto append_u32 = [&payload](std::uint32_t value) {
    payload.push_back(static_cast<std::byte>(value & 0xFFU));
    payload.push_back(static_cast<std::byte>((value >> 8U) & 0xFFU));
    payload.push_back(static_cast<std::byte>((value >> 16U) & 0xFFU));
    payload.push_back(static_cast<std::byte>((value >> 24U) & 0xFFU));
  };
  const auto append_string = [&](std::string_view argument) {
    append_u32(static_cast<std::uint32_t>(argument.size()));
    for (const char ch : argument) {
      payload.push_back(static_cast<std::byte>(static_cast<unsigned char>(ch)));
    }
  };
  append_u32(static_cast<std::uint32_t>(arguments.size()) | (activation_token.empty() ? 0U : activation_token_flag));
  for (const std::string& argument : arguments) append_string(argument);
  if (!activation_token.empty()) append_string(activation_token);
  return payload;
}

std::optional<SingleInstanceMessage> DecodeSingleInstanceArguments(std::span<const std::byte> payload) {
  if (payload.size() < sizeof(std::uint32_t) || payload.size() > single_instance_max_payload_bytes) {
    return std::nullopt;
  }
  std::size_t offset = 0;
  const auto read_u32 = [&](std::uint32_t& out) -> bool {
    if (offset + sizeof(std::uint32_t) > payload.size()) return false;
    out = static_cast<std::uint32_t>(payload[offset]) |
          (static_cast<std::uint32_t>(payload[offset + 1]) << 8U) |
          (static_cast<std::uint32_t>(payload[offset + 2]) << 16U) |
          (static_cast<std::uint32_t>(payload[offset + 3]) << 24U);
    offset += sizeof(std::uint32_t);
    return true;
  };
  std::uint32_t count = 0;
  if (!read_u32(count)) return std::nullopt;
  const bool has_token = (count & activation_token_flag) != 0;
  count &= ~activation_token_flag;
  if (count > single_instance_max_arguments) return std::nullopt;
  SingleInstanceMessage message;
  message.arguments.reserve(count);
  for (std::uint32_t index = 0; index < count + (has_token ? 1U : 0U); ++index) {
    std::uint32_t length = 0;
    if (!read_u32(length) || length > payload.size() - offset) {
      return std::nullopt;
    }
    std::string value(reinterpret_cast<const char*>(payload.data() + offset), length);
    offset += length;
    if (!IsValidUtf8(value) || value.find('\0') != std::string::npos) {
      return std::nullopt;
    }
    if (index == count) {
      if (value.empty() || value.size() > max_activation_token_bytes) return std::nullopt;
      message.activation_token = std::move(value);
    } else {
      message.arguments.push_back(std::move(value));
    }
  }
  if (offset != payload.size()) {
    return std::nullopt;
  }
  return message;
}

#if defined(__linux__) || (defined(__APPLE__) && TARGET_OS_OSX)

namespace {

bool SetPosixFdFlags(int fd, bool non_blocking) noexcept {
  const int cloexec = fcntl(fd, F_GETFD);
  if (cloexec < 0 || fcntl(fd, F_SETFD, cloexec | FD_CLOEXEC) < 0) {
    return false;
  }
  if (non_blocking) {
    const int flags = fcntl(fd, F_GETFL);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
      return false;
    }
  }
  return true;
}

bool WriteAllWithTimeout(int fd, std::span<const std::byte> data, int timeout_ms) noexcept {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  std::size_t written = 0;
  while (written < data.size()) {
    const auto now = std::chrono::steady_clock::now();
    if (now >= deadline) return false;
    const int remaining = static_cast<int>(
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count());
    pollfd pfd{.fd = fd, .events = POLLOUT, .revents = 0};
    const int ready = poll(&pfd, 1, std::max(1, remaining));
    if (ready < 0) {
      if (errno == EINTR) continue;
      return false;
    }
    if (ready == 0) return false;
#if defined(MSG_NOSIGNAL)
    const ssize_t count = send(fd, data.data() + written, data.size() - written, MSG_NOSIGNAL);
#else
    const ssize_t count = write(fd, data.data() + written, data.size() - written);
#endif
    if (count < 0) {
      if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
      return false;
    }
    if (count == 0) return false;
    written += static_cast<std::size_t>(count);
  }
  return true;
}

bool ReadExactWithTimeout(int fd, std::span<std::byte> buffer, int timeout_ms) noexcept {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  std::size_t received = 0;
  while (received < buffer.size()) {
    const auto now = std::chrono::steady_clock::now();
    if (now >= deadline) return false;
    const int remaining = static_cast<int>(
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count());
    pollfd pfd{.fd = fd, .events = POLLIN, .revents = 0};
    const int ready = poll(&pfd, 1, std::max(1, remaining));
    if (ready < 0) {
      if (errno == EINTR) continue;
      return false;
    }
    if (ready == 0) return false;
    const ssize_t count = read(fd, buffer.data() + received, buffer.size() - received);
    if (count < 0) {
      if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK) continue;
      return false;
    }
    if (count == 0) return false;
    received += static_cast<std::size_t>(count);
  }
  return true;
}

bool TryForwardPosixSingleInstance(std::string_view socket_path, std::span<const std::string> arguments,
                                   std::string_view& activation_token) {
  if (socket_path.empty() || socket_path.size() >= sizeof(sockaddr_un::sun_path)) {
    return false;
  }
  const std::vector<std::string> normalized = NormalizePosixForwardedArguments(arguments);
  const auto encoded = EncodeSingleInstanceArguments(normalized, activation_token);
  if (!encoded.has_value()) {
    return false;
  }
  const int client = socket(AF_UNIX, SOCK_STREAM, 0);
  if (client < 0) {
    return false;
  }
  struct FdGuard {
    int fd;
    ~FdGuard() { if (fd >= 0) close(fd); }
  } guard{client};
  if (!SetPosixFdFlags(client, false)) {
    return false;
  }
#if defined(SO_NOSIGPIPE)
  const int nosigpipe = 1;
  setsockopt(client, SOL_SOCKET, SO_NOSIGPIPE, &nosigpipe, sizeof(nosigpipe));
#endif
  sockaddr_un address{};
  address.sun_family = AF_UNIX;
  std::memcpy(address.sun_path, socket_path.data(), socket_path.size());
  if (connect(client, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
    return false;
  }
  const auto payload_size = static_cast<std::uint32_t>(encoded->size());
  const std::byte header[4]{
      static_cast<std::byte>(payload_size & 0xFFU),
      static_cast<std::byte>((payload_size >> 8U) & 0xFFU),
      static_cast<std::byte>((payload_size >> 16U) & 0xFFU),
      static_cast<std::byte>((payload_size >> 24U) & 0xFFU),
  };
  if (!WriteAllWithTimeout(client, header, 1000) || !WriteAllWithTimeout(client, *encoded, 1000)) {
    return false;
  }
  std::byte ack{};
  if (!ReadExactWithTimeout(client, std::span(&ack, 1), 1500)) return false;
  // Only an explicit refusal allows the next attempt to downgrade to an argument-only frame.
  if (ack == std::byte{0}) activation_token = {};
  return ack == std::byte{1};
}

} // namespace

PosixSingleInstanceHost::~PosixSingleInstanceHost() {
  Release();
}

PosixSingleInstanceAcquireResult PosixSingleInstanceHost::AcquireOrForward(
    const PosixSingleInstancePaths& paths, std::span<const std::string> arguments,
    std::string_view activation_token, std::chrono::milliseconds timeout) {
  Release();
  if (paths.lock_path.empty() || paths.socket_path.empty() ||
      paths.socket_path.size() >= sizeof(sockaddr_un::sun_path)) {
    return PosixSingleInstanceAcquireResult::Failed;
  }

  lock_fd_ = open(paths.lock_path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
  if (lock_fd_ < 0) {
    return PosixSingleInstanceAcquireResult::Failed;
  }
  HUXERUI_DISCARD(chmod(paths.lock_path.c_str(), 0600));

  const auto deadline = std::chrono::steady_clock::now() + timeout;
  while (true) {
    if (flock(lock_fd_, LOCK_EX | LOCK_NB) == 0) {
      if (!StartServer(paths.socket_path)) {
        Release();
        return PosixSingleInstanceAcquireResult::Failed;
      }
      return PosixSingleInstanceAcquireResult::Primary;
    }
    if (errno != EWOULDBLOCK && errno != EAGAIN) {
      Release();
      return PosixSingleInstanceAcquireResult::Failed;
    }
    if (TryForwardPosixSingleInstance(paths.socket_path, arguments, activation_token)) {
      Release();
      return PosixSingleInstanceAcquireResult::Forwarded;
    }
    if (std::chrono::steady_clock::now() >= deadline) {
      Release();
      return PosixSingleInstanceAcquireResult::Failed;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(25));
  }
}

std::vector<SingleInstanceMessage> PosixSingleInstanceHost::DrainPendingConnections() {
  std::vector<SingleInstanceMessage> batches;
  if (server_fd_ < 0) return batches;
  while (true) {
    const int client = accept(server_fd_, nullptr, nullptr);
    if (client < 0) {
      if (errno == EINTR) continue;
      break;
    }
    struct FdGuard {
      int fd;
      ~FdGuard() { if (fd >= 0) close(fd); }
    } guard{client};
    if (!SetPosixFdFlags(client, false)) continue;
#if defined(SO_NOSIGPIPE)
    const int nosigpipe = 1;
    setsockopt(client, SOL_SOCKET, SO_NOSIGPIPE, &nosigpipe, sizeof(nosigpipe));
#endif
    std::byte header[4]{};
    std::byte ack{0};
    if (ReadExactWithTimeout(client, header, 250)) {
      const std::uint32_t length =
          static_cast<std::uint32_t>(header[0]) | (static_cast<std::uint32_t>(header[1]) << 8U) |
          (static_cast<std::uint32_t>(header[2]) << 16U) | (static_cast<std::uint32_t>(header[3]) << 24U);
      if (length >= sizeof(std::uint32_t) && length <= single_instance_max_payload_bytes) {
        std::vector<std::byte> payload(length);
        if (ReadExactWithTimeout(client, payload, 250)) {
          if (auto decoded = DecodeSingleInstanceArguments(payload)) {
            batches.push_back(std::move(*decoded));
            ack = std::byte{1};
          }
        }
      }
    }
    HUXERUI_DISCARD(WriteAllWithTimeout(client, std::span(&ack, 1), 250));
  }
  return batches;
}

void PosixSingleInstanceHost::Release() noexcept {
  if (server_fd_ >= 0) {
    close(server_fd_);
    server_fd_ = -1;
  }
  if (!owned_socket_path_.empty()) {
    unlink(owned_socket_path_.c_str());
    owned_socket_path_.clear();
  }
  if (lock_fd_ >= 0) {
    close(lock_fd_);
    lock_fd_ = -1;
  }
}

bool PosixSingleInstanceHost::StartServer(const std::string& socket_path) {
  unlink(socket_path.c_str());
  const int fd = socket(AF_UNIX, SOCK_STREAM, 0);
  if (fd < 0) return false;
  if (!SetPosixFdFlags(fd, true)) {
    close(fd);
    return false;
  }
  sockaddr_un address{};
  address.sun_family = AF_UNIX;
  std::memcpy(address.sun_path, socket_path.data(), socket_path.size());
  if (bind(fd, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0 ||
      chmod(socket_path.c_str(), 0600) != 0 || listen(fd, 16) != 0) {
    close(fd);
    unlink(socket_path.c_str());
    return false;
  }
  server_fd_ = fd;
  owned_socket_path_ = socket_path;
  return true;
}

PosixSingleInstancePaths ResolvePosixSingleInstancePaths(std::string_view preferred_dir, std::uint32_t uid,
                                                         std::string_view identity_hash) {
  const std::string stem = "hui-" + std::to_string(uid) + "-" + std::string(identity_hash);
  const auto fits_sun_path = [](const std::string& candidate) noexcept {
    return candidate.size() < sizeof(sockaddr_un::sun_path);
  };
  const auto make_paths = [&stem](std::string_view base) {
    std::string prefix(base);
    while (prefix.size() > 1 && prefix.back() == '/') {
      prefix.pop_back();
    }
    return PosixSingleInstancePaths{
        .lock_path = prefix + "/" + stem + ".lock",
        .socket_path = prefix + "/" + stem + ".sock",
    };
  };
  if (!preferred_dir.empty()) {
    PosixSingleInstancePaths preferred = make_paths(preferred_dir);
    if (fits_sun_path(preferred.socket_path)) {
      return preferred;
    }
  }
  return make_paths("/tmp");
}

std::vector<std::string> NormalizePosixForwardedArguments(std::span<const std::string> arguments) {
  std::vector<std::string> normalized;
  normalized.reserve(arguments.size());
  for (const std::string& argument : arguments) {
    if (argument.empty()) continue;
    std::error_code error;
    const std::filesystem::path candidate(argument);
    if (std::filesystem::exists(candidate, error) && !error) {
      std::filesystem::path resolved = std::filesystem::weakly_canonical(candidate, error);
      if (!error && !resolved.empty()) {
        normalized.push_back(resolved.string());
        continue;
      }
      resolved = std::filesystem::absolute(candidate, error);
      if (!error && !resolved.empty()) {
        normalized.push_back(resolved.string());
        continue;
      }
    }
    normalized.push_back(argument);
  }
  return normalized;
}

#endif

} // namespace huxerui::detail
