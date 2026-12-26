#pragma once

#include <windows.h>
#include <msi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace huxerui::detail::installer {

inline bool IsInstallerBusy(DWORD code) {
  return code == ERROR_INSTALL_ALREADY_RUNNING ||
         code == static_cast<DWORD>(HRESULT_FROM_WIN32(ERROR_INSTALL_ALREADY_RUNNING));
}

enum class AppClosePolicy { Fail, Close, Force };

inline AppClosePolicy ParseAppClosePolicy(std::wstring_view value) {
  if (value == L"fail") {
    return AppClosePolicy::Fail;
  }
  if (value == L"close") {
    return AppClosePolicy::Close;
  }
  if (value == L"force") {
    return AppClosePolicy::Force;
  }
  throw std::invalid_argument("HuxerUI installer requires an app close policy of fail, close or force");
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

// Use the registered location, never the editable destination or the cached MSI database.
// Related products can include advertised entries without an installation directory.
inline std::vector<std::filesystem::path> InstalledRoots(std::wstring upgrade) {
  if (!upgrade.starts_with(L"{")) {
    upgrade = L"{" + upgrade + L"}";
  }
  std::vector<std::filesystem::path> roots;
  std::wstring path(32768, L'\0');
  for (DWORD index = 0;; ++index) {
    wchar_t product[39]{};
    const UINT result = MsiEnumRelatedProductsW(upgrade.c_str(), 0, index, product);
    if (result == ERROR_NO_MORE_ITEMS) {
      return roots;
    }
    CheckResult(result);
    DWORD length = static_cast<DWORD>(path.size());
    if (MsiGetProductInfoW(product, L"InstallLocation", path.data(), &length) != ERROR_SUCCESS || !length) {
      continue;
    }
    std::filesystem::path root(path.c_str());
    if (!root.is_absolute() || root == root.root_path()) {
      continue;
    }
    if (!root.has_filename()) {
      root = root.parent_path();
    }
    if (std::ranges::none_of(roots, [&](const auto& entry) { return !_wcsicmp(entry.c_str(), root.c_str()); })) {
      roots.push_back(std::move(root));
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

  // A lower-integrity installer cannot post to an elevated window. Ask for manual closure
  // instead of treating a rejected message as an unresponsive application.
  bool RequestClose() const {
    return EnumWindows([](HWND window, LPARAM context) -> BOOL {
      const auto& process = *reinterpret_cast<const ApplicationProcess*>(context);
      DWORD owner = 0;
      GetWindowThreadProcessId(window, &owner);
      if (owner == process.id && process.Running() && !PostMessageW(window, WM_CLOSE, 0, 0) &&
          GetLastError() == ERROR_ACCESS_DENIED) {
        return FALSE;
      }
      return TRUE;
    }, reinterpret_cast<LPARAM>(this)) != FALSE;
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
