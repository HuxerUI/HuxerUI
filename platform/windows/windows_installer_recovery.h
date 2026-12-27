#pragma once

#include <array>
#include <chrono>
#include <cstdint>

namespace huxerui::detail {

constexpr bool IsInstallerBusy(std::uint32_t code) {
  return code == 1618 || code == 0x80070652U;
}

constexpr std::chrono::seconds InstallerRetryDelay(std::uint32_t code, std::uint32_t retries, bool forward,
                                                 bool restarting, bool embedded) {
  constexpr std::array delays{1, 2, 4, 8, 15};
  if (!IsInstallerBusy(code) || retries >= delays.size() || !forward || restarting || embedded) {
    return std::chrono::seconds::zero();
  }
  return std::chrono::seconds(delays[retries]);
}

} // namespace huxerui::detail
