#include <catch2/catch_amalgamated.hpp>

#include "windows_installer_recovery.h"

using namespace huxerui::detail;
using namespace std::chrono_literals;

TEST_CASE("Windows Installer busy retries are bounded and forward only") {
  for (const auto code : {1618U, 0x80070652U}) {
    auto total = 0s;
    for (unsigned retry = 0; retry < 5; ++retry) {
      const auto delay = InstallerRetryDelay(code, retry, true, false, false);
      REQUIRE(delay > 0s);
      total += delay;
    }
    REQUIRE(total == 30s);
    REQUIRE(InstallerRetryDelay(code, 5, true, false, false) == 0s);
    REQUIRE(InstallerRetryDelay(code, 0, false, false, false) == 0s);
    REQUIRE(InstallerRetryDelay(code, 0, true, true, false) == 0s);
    REQUIRE(InstallerRetryDelay(code, 0, true, false, true) == 0s);
  }
  for (const auto code : {0U, 1602U, 1603U, 0x80070652U + 1, 0x80040652U}) {
    REQUIRE(InstallerRetryDelay(code, 0, true, false, false) == 0s);
  }
}
