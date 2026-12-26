#pragma once

#include <windows.h>
#include <msi.h>
#include <msiquery.h>
#include <tlhelp32.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

namespace huxerui::detail::installer {

inline bool IsInstallerBusy(DWORD code) {
  return code == ERROR_INSTALL_ALREADY_RUNNING ||
         code == static_cast<DWORD>(HRESULT_FROM_WIN32(ERROR_INSTALL_ALREADY_RUNNING));
}

inline std::vector<std::filesystem::path> ApplicationPaths(std::wstring_view names) {
  std::vector<std::filesystem::path> paths;
  while (!names.empty()) {
    const auto separator = names.find(L';');
    std::filesystem::path path(names.substr(0, separator));
    if (path.empty() || path.has_root_path() || path.native().find(L':') != std::wstring::npos ||
        std::find(path.begin(), path.end(), L"..") != path.end() || _wcsicmp(path.extension().c_str(), L".exe") ||
        !_wcsicmp(path.filename().c_str(), L"msiexec.exe") || (paths.empty() && path.has_parent_path())) {
      throw std::invalid_argument("HuxerUI installer requires a main executable name and relative helper paths");
    }
    paths.push_back(path.lexically_normal());
    if (separator == std::wstring_view::npos) {
      break;
    }
    names.remove_prefix(separator + 1);
  }
  return paths;
}

inline void CheckResult(DWORD error) {
  if (error != ERROR_SUCCESS) {
    throw std::system_error(static_cast<int>(error), std::system_category(), "HuxerUI installer application check");
  }
}

// The old MSI may predate this bootstrapper and may have been installed to a custom directory.
// Resolve its main file's component key path instead of trusting the new destination or a process name.
inline std::vector<std::filesystem::path> InstalledRoots(std::wstring upgrade, const std::filesystem::path& main) {
  if (!upgrade.starts_with(L"{")) {
    upgrade = L"{" + upgrade + L"}";
  }
  std::vector<std::filesystem::path> roots;
  for (DWORD index = 0;; ++index) {
    wchar_t product[39]{};
    const UINT result = MsiEnumRelatedProductsW(upgrade.c_str(), 0, index, product);
    if (result == ERROR_NO_MORE_ITEMS) {
      return roots;
    }
    CheckResult(result);
    std::wstring path(32768, L'\0');
    DWORD length = static_cast<DWORD>(path.size());
    CheckResult(MsiGetProductInfoW(product, L"LocalPackage", path.data(), &length));
    PMSIHANDLE database;
    CheckResult(MsiOpenDatabaseW(path.c_str(), nullptr, &database));
    PMSIHANDLE view;
    constexpr auto query = L"SELECT ComponentId FROM Component WHERE Directory_ = 'INSTALLFOLDER'";
    CheckResult(MsiDatabaseOpenViewW(database, query, &view));
    CheckResult(MsiViewExecute(view, 0));
    for (;;) {
      PMSIHANDLE row;
      const UINT fetched = MsiViewFetch(view, &row);
      if (fetched == ERROR_NO_MORE_ITEMS) {
        break;
      }
      CheckResult(fetched);
      wchar_t component[39]{};
      length = 39;
      CheckResult(MsiRecordGetStringW(row, 1, component, &length));
      length = static_cast<DWORD>(path.size());
      if (MsiGetComponentPathW(product, component, path.data(), &length) == INSTALLSTATE_LOCAL) {
        const std::filesystem::path file(path.c_str());
        if (!_wcsicmp(file.filename().c_str(), main.c_str())) {
          roots.push_back(file.parent_path());
          break;
        }
      }
    }
  }
}

struct CloseHandleDeleter {
  void operator()(HANDLE handle) const {
    CloseHandle(handle);
  }
};

using Handle = std::unique_ptr<void, CloseHandleDeleter>;

struct ApplicationProcess {
  Handle handle;
  DWORD id;
  std::filesystem::path relative_path;

  bool Running() const {
    return WaitForSingleObject(handle.get(), 0) == WAIT_TIMEOUT;
  }

  void RequestClose() const {
    EnumWindows([](HWND window, LPARAM context) -> BOOL {
      const auto& process = *reinterpret_cast<const ApplicationProcess*>(context);
      DWORD owner = 0;
      GetWindowThreadProcessId(window, &owner);
      if (owner == process.id && process.Running()) {
        PostMessageW(window, WM_CLOSE, 0, 0);
      }
      return TRUE;
    }, reinterpret_cast<LPARAM>(this));
  }

  void ForceClose() const {
    // Check the original process after opening the termination handle to reject a reused PID.
    Handle target(OpenProcess(PROCESS_TERMINATE, FALSE, id));
    const DWORD open_error = target ? ERROR_SUCCESS : GetLastError();
    if (!Running()) {
      return;
    }
    CheckResult(open_error);
    if (!TerminateProcess(target.get(), ERROR_INSTALL_USEREXIT)) {
      const DWORD error = GetLastError();
      if (Running()) {
        CheckResult(error);
      }
    }
  }
};

inline std::vector<ApplicationProcess> FindApplications(const std::vector<std::filesystem::path>& roots,
                                                        const std::vector<std::filesystem::path>& paths) {
  std::vector<ApplicationProcess> matches;
  if (roots.empty()) {
    return matches;
  }
  HANDLE raw = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (raw == INVALID_HANDLE_VALUE) {
    CheckResult(GetLastError());
  }
  Handle snapshot(raw);
  PROCESSENTRY32W entry{};
  entry.dwSize = sizeof(entry);
  std::wstring image(32768, L'\0');
  for (BOOL more = Process32FirstW(raw, &entry); more; more = Process32NextW(raw, &entry)) {
    if (entry.th32ProcessID == GetCurrentProcessId()) {
      continue;
    }
    for (const auto& path : paths) {
      if (_wcsicmp(entry.szExeFile, path.filename().c_str())) {
        continue;
      }
      Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, entry.th32ProcessID));
      DWORD length = static_cast<DWORD>(image.size());
      if (!process || !QueryFullProcessImageNameW(process.get(), 0, image.data(), &length)) {
        // An inaccessible process is never a termination candidate. MSI still checks file sharing.
        continue;
      }
      const bool installed = std::any_of(roots.begin(), roots.end(), [&](const auto& root) {
        return !_wcsicmp((root / path).c_str(), image.c_str());
      });
      if (installed) {
        matches.push_back({std::move(process), entry.th32ProcessID, path});
        break;
      }
    }
  }
  const DWORD error = GetLastError();
  if (error != ERROR_NO_MORE_FILES) {
    CheckResult(error);
  }
  return matches;
}

inline std::wstring FilesInUseNames(const wchar_t* const* fields, DWORD count, bool paired) {
  std::wstring names;
  for (DWORD i = paired ? 1 : 0; fields && i < count; i += paired ? 2 : 1) {
    if (fields[i] && *fields[i]) {
      if (!names.empty()) {
        names += L'\n';
      }
      names += fields[i];
    }
  }
  return names;
}

} // namespace huxerui::detail::installer
