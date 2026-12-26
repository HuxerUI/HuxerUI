#include <catch2/catch_amalgamated.hpp>

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <string>

#include "windows_installer_process.h"

namespace {

namespace installer = huxerui::detail::installer;

TEST_CASE("Installer recognizes a busy MSI transaction in both error formats") {
  CHECK(installer::IsInstallerBusy(1618));
  CHECK(installer::IsInstallerBusy(0x80070652U));
  CHECK_FALSE(installer::IsInstallerBusy(ERROR_INSTALL_USEREXIT));
  CHECK_FALSE(installer::IsInstallerBusy(ERROR_SHARING_VIOLATION));
}

TEST_CASE("Installer accepts only the named automatic app close policies") {
  using installer::AppClosePolicy;
  CHECK(installer::ParseAppClosePolicy(L"fail") == AppClosePolicy::Fail);
  CHECK(installer::ParseAppClosePolicy(L"close") == AppClosePolicy::Close);
  CHECK(installer::ParseAppClosePolicy(L"force") == AppClosePolicy::Force);
  CHECK_THROWS_AS(installer::ParseAppClosePolicy(L"2"), std::invalid_argument);
  CHECK_THROWS_AS(installer::ParseAppClosePolicy(L""), std::invalid_argument);
}

TEST_CASE("Installer requires a main image and confines helper paths to the installation") {
  CHECK(installer::ApplicationPaths(L"").empty());
  const auto paths = installer::ApplicationPaths(L"Probe.exe;engines/helper.EXE");
  REQUIRE(paths.size() == 2);
  CHECK(paths[0] == L"Probe.exe");
  CHECK(paths[1] == LR"(engines\helper.EXE)");
  for (const auto* invalid : {L"../probe.exe", L"app.exe;../bad.exe", L"app.exe;C:bad.exe", L"app.exe;/bad.exe",
                              L"app.exe;bad.dll", L"app.exe;bin/MSIEXEC.exe", L"bin/probe.exe", L"app.exe;;a.exe"}) {
    CHECK_THROWS_AS(installer::ApplicationPaths(invalid), std::invalid_argument);
  }
}

TEST_CASE("Installer displays application names from MSI records and unpaired notifications") {
  const wchar_t* fields[] = {L"123", L"Editor", L"456", nullptr, L"789", L"Player", L"0"};
  CHECK(installer::FilesInUseNames(fields, 7, true) == L"Editor\nPlayer");
  CHECK(installer::FilesInUseNames(fields + 1, 2, false) == L"Editor\n456");
  CHECK(installer::FilesInUseNames(nullptr, 1, false).empty());
}

TEST_CASE("Installer only targets the installed image and observes process exit") {
  std::wstring path(32768, L'\0');
  const DWORD size = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
  REQUIRE(size > 0);
  path.resize(size);
  const std::filesystem::path image(path);
  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION child{};
  REQUIRE(CreateProcessW(path.c_str(), nullptr, nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, nullptr,
                         &startup, &child));
  struct Cleanup {
    PROCESS_INFORMATION child;
    ~Cleanup() {
      if (WaitForSingleObject(child.hProcess, 0) == WAIT_TIMEOUT) {
        TerminateProcess(child.hProcess, 1);
      }
      CloseHandle(child.hThread);
      CloseHandle(child.hProcess);
    }
  } cleanup{child};
  CHECK(installer::FindApplications({image.parent_path() / "other"}, {image.filename()}).empty());
  auto processes = installer::FindApplications({image.parent_path()}, {image.filename()});
  const auto found = std::find_if(processes.begin(), processes.end(),
                                  [&](const auto& process) { return process.id == child.dwProcessId; });
  REQUIRE(found != processes.end());
  REQUIRE(found->Running());
  found->ForceClose();
  REQUIRE(WaitForSingleObject(child.hProcess, 5000) == WAIT_OBJECT_0);
  CHECK_FALSE(found->Running());
  CHECK_NOTHROW(found->ForceClose());
}

} // namespace
