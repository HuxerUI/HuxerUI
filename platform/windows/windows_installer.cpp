#include <windows.h>
#include <msi.h>
#include <msiquery.h>
#include <objbase.h>
#include <msxml.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <tlhelp32.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <huxerui/windows/installer.h>

namespace huxerui::detail {

namespace {

bool InstallerCanLaunch(const windows::InstallerStatus& status, bool interactive, bool elevated) {
  return interactive && !elevated && status.phase == windows::InstallerPhase::Completed &&
         status.action == windows::InstallerAction::Install && status.restart == windows::InstallerRestart::None &&
         !status.prompt && !status.failure;
}

windows::InstallerStep MsiActionStep(std::wstring_view action, bool upgrading) {
  using Step = windows::InstallerStep;
  if (action == L"InstallValidate") {
    return Step::Validating;
  }
  if (action == L"RemoveExistingProducts" && upgrading) {
    return Step::RemovingPreviousVersion;
  }
  if (action == L"InstallInitialize") {
    return Step::Preparing;
  }
  if (action == L"InstallFiles") {
    return Step::InstallingFiles;
  }
  if (action == L"RemoveFiles") {
    return Step::RemovingFiles;
  }
  if (action == L"CreateShortcuts" || action == L"RemoveShortcuts") {
    return Step::UpdatingShortcuts;
  }
  if (action == L"WriteRegistryValues" || action == L"RemoveRegistryValues") {
    return Step::UpdatingRegistry;
  }
  if (action == L"InstallFinalize") {
    return Step::Finalizing;
  }
  return Step::Executing;
}

// Burn can cache one package while executing another. The two percentages have separate denominators.
class InstallerProgress {
  using Step = windows::InstallerStep;

public:
  explicit InstallerProgress(unsigned phases = 0) : split_(phases > 1) {}

  void Cache(Step step, unsigned percent) {
    cache_ = std::min(percent, 100U);
    if (!executing_) {
      step_ = step;
    }
    Combine();
  }

  void Package(bool forward) {
    executing_ = true;
    step_ = forward ? Step::Executing : Step::RollingBack;
  }

  void Action(Step step) {
    if (step_ != Step::RollingBack) {
      step_ = step;
    }
  }

  void Execute(unsigned percent) {
    if (step_ == Step::Retrying) {
      step_ = Step::Executing;
    }
    execute_ = std::min(percent, 100U);
    Combine();
  }

  void Overall(unsigned percent) {
    if (!detailed_) {
      progress_ = std::max(progress_, std::min(percent, 100U) / 100.0F);
    }
  }

  bool Publish(windows::InstallerStatus& status) const {
    if (status.phase != windows::InstallerPhase::Applying) {
      return false;
    }
    const bool rollback = step_ == Step::RollingBack;
    Step step = step_;
    if (!rollback && status.busy_retry) {
      step = Step::Retrying;
    } else if (!rollback && progress_ >= 1.0F) {
      step = Step::WaitingForResult;
    }
    const bool known = progress_ > 0.0F && !rollback && !status.awaiting_elevation &&
                       step != Step::Retrying && step != Step::WaitingForResult;
    if (status.progress == progress_ && status.step == step && status.progress_known == known) {
      return false;
    }
    status.progress = progress_;
    status.step = step;
    status.progress_known = known;
    return true;
  }

private:
  void Combine() {
    detailed_ = true;
    // Match WixStdBA's cache weight. A retry may start a phase over without undoing prior work.
    const unsigned points = split_ ? 30 * cache_ + 70 * execute_ : 100 * std::max(cache_, execute_);
    if (step_ != Step::RollingBack) {
      progress_ = std::max(progress_, points / 10000.0F);
    }
  }

  bool split_;
  bool detailed_ = false;
  bool executing_ = false;
  unsigned cache_ = 0;
  unsigned execute_ = 0;
  float progress_ = 0.0F;
  Step step_ = Step::Preparing;
};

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

} // namespace

} // namespace huxerui::detail

#ifndef HUXERUI_INSTALLER_LOGIC_ONLY

#include <dutil.h>
#include <dictutil.h>
#include <BootstrapperApplicationBase.h>
#include <BootstrapperApplication.h>
#include <balutil.h>
#include <strutil.h>
#include <xmlutil.h>
#include <huxerui/app.h>
#include <huxerui/state.h>

#include "win32_application_runner.h"

namespace huxerui::detail {

namespace {

using Microsoft::WRL::ComPtr;

std::string WideToUtf8(const wchar_t* value) {
  if (value == nullptr || *value == L'\0') {
    return {};
  }
  const int size = WideCharToMultiByte(CP_UTF8, 0, value, -1, nullptr, 0, nullptr, nullptr);
  if (size <= 1) {
    return {};
  }
  std::string result(static_cast<std::size_t>(size), '\0');
  WideCharToMultiByte(CP_UTF8, 0, value, -1, result.data(), size, nullptr, nullptr);
  result.pop_back();
  return result;
}

std::string ErrorMessage(HRESULT result) {
  wchar_t* message = nullptr;
  const DWORD length = FormatMessageW(
      FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
      static_cast<DWORD>(result), 0, reinterpret_cast<wchar_t*>(&message), 0, nullptr);
  std::string text = length == 0 ? "Windows installation engine operation failed" : WideToUtf8(message);
  if (message != nullptr) {
    LocalFree(message);
  }
  while (!text.empty() && (text.back() == '\r' || text.back() == '\n')) {
    text.pop_back();
  }
  return text;
}

DWORD InstallerExitCode(HRESULT result, BOOTSTRAPPER_APPLY_RESTART restart = BOOTSTRAPPER_APPLY_RESTART_NONE) {
  if (restart == BOOTSTRAPPER_APPLY_RESTART_INITIATED) {
    return SUCCEEDED(result) ? ERROR_SUCCESS_REBOOT_INITIATED : ERROR_FAIL_REBOOT_INITIATED;
  }
  if (restart == BOOTSTRAPPER_APPLY_RESTART_REQUIRED) {
    return SUCCEEDED(result) ? ERROR_SUCCESS_REBOOT_REQUIRED : ERROR_FAIL_REBOOT_REQUIRED;
  }
  if (HRESULT_SEVERITY(result) == SEVERITY_ERROR && HRESULT_FACILITY(result) == FACILITY_WIN32) {
    return HRESULT_CODE(result);
  }
  return static_cast<DWORD>(result);
}

std::optional<std::filesystem::path> ChooseInstallerPath(HWND owner, const std::filesystem::path& initial,
                                                        bool folder) {
  ComPtr<IFileOpenDialog> dialog;
  HRESULT result = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
  if (FAILED(result)) {
    throw std::runtime_error("HuxerUI Windows installer could not create the destination picker: " +
                             ErrorMessage(result));
  }
  FILEOPENDIALOGOPTIONS options = 0;
  result = dialog->GetOptions(&options);
  if (SUCCEEDED(result)) {
    result = dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
                                (folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
  }
  if (FAILED(result)) {
    throw std::runtime_error("HuxerUI Windows installer could not configure the destination picker: " +
                             ErrorMessage(result));
  }
  if (!folder) {
    if (!initial.empty() && FAILED(dialog->SetFileName(initial.filename().c_str()))) {
      return std::nullopt;
    }
  } else if (!initial.empty()) {
    ComPtr<IShellItem> initial_folder;
    if (SUCCEEDED(SHCreateItemFromParsingName(initial.c_str(), nullptr, IID_PPV_ARGS(&initial_folder)))) {
      dialog->SetFolder(initial_folder.Get());
    }
  }
  result = dialog->Show(owner);
  if (result == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
    return std::nullopt;
  }
  if (FAILED(result)) {
    throw std::runtime_error("HuxerUI Windows installer could not show the destination picker: " +
                             ErrorMessage(result));
  }
  ComPtr<IShellItem> selected_folder;
  result = dialog->GetResult(&selected_folder);
  PWSTR selected_path = nullptr;
  if (SUCCEEDED(result)) {
    result = selected_folder->GetDisplayName(SIGDN_FILESYSPATH, &selected_path);
  }
  std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> released_path(selected_path, &CoTaskMemFree);
  if (FAILED(result) || selected_path == nullptr || *selected_path == L'\0') {
    throw std::runtime_error("HuxerUI Windows installer could not read the selected destination: " +
                             ErrorMessage(FAILED(result) ? result : E_UNEXPECTED));
  }
  return std::filesystem::path(selected_path);
}

std::optional<windows::InstallerPromptChoice> PromptChoice(int value) {
  switch (value) {
  case IDOK:
    return windows::InstallerPromptChoice::Ok;
  case IDCANCEL:
    return windows::InstallerPromptChoice::Cancel;
  case IDABORT:
    return windows::InstallerPromptChoice::Abort;
  case IDRETRY:
    return windows::InstallerPromptChoice::Retry;
  case IDTRYAGAIN:
    return windows::InstallerPromptChoice::TryAgain;
  case IDIGNORE:
    return windows::InstallerPromptChoice::Ignore;
  case IDYES:
    return windows::InstallerPromptChoice::Yes;
  case IDNO:
    return windows::InstallerPromptChoice::No;
  case IDCONTINUE:
    return windows::InstallerPromptChoice::Continue;
  default:
    return std::nullopt;
  }
}

int NativePromptChoice(windows::InstallerPromptChoice choice) {
  switch (choice) {
  case windows::InstallerPromptChoice::Ok:
    return IDOK;
  case windows::InstallerPromptChoice::Cancel:
    return IDCANCEL;
  case windows::InstallerPromptChoice::Abort:
    return IDABORT;
  case windows::InstallerPromptChoice::Retry:
    return IDRETRY;
  case windows::InstallerPromptChoice::TryAgain:
    return IDTRYAGAIN;
  case windows::InstallerPromptChoice::Ignore:
    return IDIGNORE;
  case windows::InstallerPromptChoice::Yes:
    return IDYES;
  case windows::InstallerPromptChoice::No:
    return IDNO;
  case windows::InstallerPromptChoice::Continue:
    return IDCONTINUE;
  }
  return IDCANCEL;
}

std::vector<windows::InstallerPromptChoice> PromptChoices(DWORD hint) {
  switch (hint & MB_TYPEMASK) {
  case MB_OK:
    return {windows::InstallerPromptChoice::Ok};
  case MB_OKCANCEL:
    return {windows::InstallerPromptChoice::Ok, windows::InstallerPromptChoice::Cancel};
  case MB_ABORTRETRYIGNORE:
    return {windows::InstallerPromptChoice::Abort, windows::InstallerPromptChoice::Retry,
            windows::InstallerPromptChoice::Ignore};
  case MB_YESNOCANCEL:
    return {windows::InstallerPromptChoice::Yes, windows::InstallerPromptChoice::No,
            windows::InstallerPromptChoice::Cancel};
  case MB_YESNO:
    return {windows::InstallerPromptChoice::Yes, windows::InstallerPromptChoice::No};
  case MB_RETRYCANCEL:
    return {windows::InstallerPromptChoice::Retry, windows::InstallerPromptChoice::Cancel};
  case MB_CANCELTRYCONTINUE:
    return {windows::InstallerPromptChoice::Cancel, windows::InstallerPromptChoice::TryAgain,
            windows::InstallerPromptChoice::Continue};
  default:
    return {windows::InstallerPromptChoice::Cancel};
  }
}

std::wstring FilesInUseNames(const wchar_t* const* fields, DWORD count, bool paired) {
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

// Burn numeric versions may omit trailing zero fields. Invalid and overflowing fields must not
// escape an engine callback as exceptions or be mistaken for an equal version.
std::optional<int> InstallerCompareVersions(std::string_view candidate, std::string_view current) {
  const auto parse = [](std::string_view text, std::array<unsigned long long, 4>& fields) {
    for (std::size_t index = 0; index < fields.size(); ++index) {
      const std::size_t end = text.find('.');
      const std::string_view field = text.substr(0, end);
      if (field.empty()) {
        return false;
      }
      const auto result = std::from_chars(field.data(), field.data() + field.size(), fields[index]);
      if (result.ec != std::errc{} || result.ptr != field.data() + field.size()) {
        return false;
      }
      if (end == std::string_view::npos) {
        return true;
      }
      text.remove_prefix(end + 1);
    }
    return false;
  };
  std::array<unsigned long long, 4> left{};
  std::array<unsigned long long, 4> right{};
  if (!parse(candidate, left) || !parse(current, right)) {
    return std::nullopt;
  }
  return left < right ? -1 : left > right ? 1 : 0;
}

// Maps a detected package state to the observable product state. PRESENT means the detected
// ProductCode belongs to this exact release build, so it reports SameVersion. A superseded package
// during a commanded run still owns a live registration that must be removed — the related bundle
// asked to uninstall itself detects its own MSI as superseded while the newer MSI is being
// installed — so only interactive runs are gated behind NewerVersion.
windows::InstallerProductState
InstallerProductStateForPackage(BOOTSTRAPPER_PACKAGE_STATE package_state, bool preempts) {
  switch (package_state) {
  case BOOTSTRAPPER_PACKAGE_STATE_PRESENT:
    return windows::InstallerProductState::SameVersion;
  case BOOTSTRAPPER_PACKAGE_STATE_ABSENT:
    return windows::InstallerProductState::Absent;
  case BOOTSTRAPPER_PACKAGE_STATE_OBSOLETE:
  case BOOTSTRAPPER_PACKAGE_STATE_SUPERSEDED:
    return preempts ? windows::InstallerProductState::Present : windows::InstallerProductState::NewerVersion;
  default:
    return windows::InstallerProductState::Unknown;
  }
}

// A commanded repair reinstalls the detected registration; it applies to this exact build
// (SameVersion) and to a different, older registration (Present) alike.
bool InstallerRepairIsMeaningful(windows::InstallerProductState product) {
  return product == windows::InstallerProductState::Present ||
         product == windows::InstallerProductState::SameVersion;
}

bool InstallerUninstallIsMeaningful(windows::InstallerProductState product, bool bundle_registered) {
  // The bundle registration can survive removal of its MSI.
  return InstallerRepairIsMeaningful(product) || bundle_registered;
}

std::optional<windows::InstallerAction> InstallerCommandedAction(BOOTSTRAPPER_ACTION action,
                                                                 BOOTSTRAPPER_DISPLAY display,
                                                                 BOOTSTRAPPER_RELATION_TYPE relation) {
  const bool automatic_display = display == BOOTSTRAPPER_DISPLAY_NONE || display == BOOTSTRAPPER_DISPLAY_PASSIVE;
  // Burn also calls the old bundle in embedded mode when restoring it after a failed upgrade.
  const bool embedded_upgrade = display == BOOTSTRAPPER_DISPLAY_EMBEDDED && relation == BOOTSTRAPPER_RELATION_UPGRADE;
  if (!automatic_display && !embedded_upgrade) {
    return std::nullopt;
  }

  switch (action) {
  case BOOTSTRAPPER_ACTION_INSTALL:
    return windows::InstallerAction::Install;
  case BOOTSTRAPPER_ACTION_UNINSTALL:
  case BOOTSTRAPPER_ACTION_UNSAFE_UNINSTALL:
    return windows::InstallerAction::Uninstall;
  case BOOTSTRAPPER_ACTION_REPAIR:
    return windows::InstallerAction::Repair;
  default:
    return std::nullopt;
  }
}

enum class AppClosePolicy { Fail, Close, Force };

AppClosePolicy ParseAppClosePolicy(std::wstring_view value) {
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

std::vector<std::filesystem::path> ApplicationPaths(std::wstring_view names) {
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

void CheckResult(DWORD error) {
  if (error != ERROR_SUCCESS) {
    throw std::system_error(static_cast<int>(error), std::system_category(), "HuxerUI installer application check");
  }
}

// Use the registered location, never the editable destination or the cached MSI database.
// Related products can include advertised entries without an installation directory.
std::vector<std::filesystem::path> InstalledRoots(std::wstring upgrade, std::string& version) {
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
    wchar_t installed[128]{};
    DWORD size = static_cast<DWORD>(std::size(installed));
    if (MsiGetProductInfoW(product, L"VersionString", installed, &size) == ERROR_SUCCESS) {
      const auto candidate = WideToUtf8(installed);
      if (InstallerCompareVersions(candidate, version.empty() ? "0" : version).value_or(-1) >= 0) {
        version = candidate;
      }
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

bool ElevatedOrUnknown() {
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
    return true;
  }
  Handle owned(token);
  TOKEN_ELEVATION elevation{};
  DWORD size = 0;
  return !GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size) || elevation.TokenIsElevated;
}

std::optional<std::uint64_t> InstalledSize(const wchar_t* manifest) {
  if (!manifest || FAILED(XmlInitialize())) {
    return std::nullopt;
  }
  struct XmlScope {
    ~XmlScope() { XmlUninitialize(); }
  } scope;
  ComPtr<IXMLDOMDocument> document;
  ComPtr<IXMLDOMNodeList> packages;
  if (FAILED(XmlLoadDocumentFromFile(manifest, &document)) || !document ||
      FAILED(XmlSelectNodes(document.Get(), L"/*/WixPackageProperties", &packages)) || !packages) {
    return std::nullopt;
  }
  std::uint64_t total = 0;
  ComPtr<IXMLDOMNode> package;
  while (packages->nextNode(&package) == S_OK && package) {
    DWORD64 size = 0;
    if (XmlGetAttributeUInt64(package.Get(), L"InstalledSize", &size) != S_OK || size > UINT64_MAX - total) {
      return std::nullopt;
    }
    total += size;
    package.Reset();
  }
  return total ? std::optional{total} : std::nullopt;
}

void UpdateTaskbar(HWND window, const windows::InstallerStatus& status) {
  using windows::InstallerPhase;
  TBPFLAG state = TBPF_NOPROGRESS;
  if (status.phase == InstallerPhase::Failed) {
    state = TBPF_ERROR;
  } else if (status.prompt || status.awaiting_elevation || status.busy_retry) {
    state = TBPF_PAUSED;
  } else if (status.phase == InstallerPhase::Applying && status.progress_known) {
    state = TBPF_NORMAL;
  } else if (status.phase == InstallerPhase::Applying || status.phase == InstallerPhase::Planning ||
             status.phase == InstallerPhase::Canceling) {
    state = TBPF_INDETERMINATE;
  }
  ComPtr<ITaskbarList3> taskbar;
  if (!window || FAILED(CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&taskbar))) ||
      FAILED(taskbar->HrInit()) || FAILED(taskbar->SetProgressState(window, state))) {
    return;
  }
  if (state == TBPF_NORMAL || state == TBPF_ERROR || state == TBPF_PAUSED) {
    const auto progress = std::max(1ULL, static_cast<ULONGLONG>(status.progress * 100.0F));
    if (FAILED(taskbar->SetProgressValue(window, progress, 100))) {
      return;
    }
  }
}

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

std::vector<ApplicationProcess> FindApplications(const std::vector<std::filesystem::path>& roots,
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

// The hidden window gives Burn an owner during quiet and embedded runs.
class InstallerNativeWindow {
public:
  InstallerNativeWindow()
      : window_(CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"HuxerUI installer", WS_POPUP,
                                0, 0, 0, 0, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr)) {}
  ~InstallerNativeWindow() {
    if (window_ != nullptr) {
      DestroyWindow(window_);
    }
  }

  InstallerNativeWindow(const InstallerNativeWindow&) = delete;
  InstallerNativeWindow& operator=(const InstallerNativeWindow&) = delete;

  HWND Handle() const { return window_; }

  DWORD Run() const {
    MSG message{};
    for (;;) {
      const BOOL result = GetMessageW(&message, nullptr, 0, 0);
      if (result == -1) {
        return GetLastError();
      }
      if (result == 0 || (message.hwnd == window_ && message.message == exit_message)) {
        return static_cast<DWORD>(message.wParam);
      }
      TranslateMessage(&message);
      DispatchMessageW(&message);
    }
  }

  static bool RequestExit(HWND window, DWORD exit_code) {
    return PostMessageW(window, exit_message, exit_code, 0) != FALSE;
  }

private:
  static constexpr UINT exit_message = WM_APP + 1;
  HWND window_ = nullptr;
};

class HuxerUIBootstrapperApplication;

std::mutex& CurrentInstallerMutex() {
  static std::mutex mutex;
  return mutex;
}

std::weak_ptr<WindowsInstallerSession>& CurrentInstaller() {
  static std::weak_ptr<WindowsInstallerSession> installer;
  return installer;
}

} // namespace

class WindowsInstallerSession final : public std::enable_shared_from_this<WindowsInstallerSession> {
public:
  WindowsInstallerSession()
      : status_cell_(std::make_shared<StateCell<windows::InstallerStatus>>(windows::InstallerStatus{})) {}

  windows::InstallerStatus Status() const {
    ObserveState(status_cell_);
    return status_cell_->value;
  }

  void Attach(HuxerUIBootstrapperApplication& application, std::vector<std::filesystem::path> installed_roots,
              std::wstring_view applications, std::wstring_view policy) {
    application_ = &application;
    installed_roots_ = std::move(installed_roots);
    applications_ = ApplicationPaths(applications);
    close_policy_ = ParseAppClosePolicy(policy);
  }

  void Bind(UiThreadDispatcher dispatcher, HWND window) {
    if (!dispatcher || window == nullptr) {
      throw std::logic_error("HuxerUI Windows installer requires an attached UI dispatcher and window");
    }
    {
      std::lock_guard lock(mutex_);
      dispatcher_ = std::move(dispatcher);
      window_ = window;
    }
    SchedulePublish();
  }

  void BindHeadless(HWND window) {
    std::lock_guard lock(mutex_);
    window_ = window;
  }

  void Install(windows::InstallerInstallOptions options);

  std::optional<std::filesystem::path> ChooseDestination(const std::filesystem::path& initial) const;

  void Repair();

  void Uninstall();

  // Captures the engine command once at application creation, before detection starts.
  void SetCommand(const BOOTSTRAPPER_COMMAND& command) {
    command_action_ = command.action;
    command_display_ = command.display;
    command_relation_ = command.relationType;
    status_.recovering = command.resumeType == BOOTSTRAPPER_RESUME_TYPE_INTERRUPTED ||
                         command.resumeType == BOOTSTRAPPER_RESUME_TYPE_INVALID ||
                         command.resumeType == BOOTSTRAPPER_RESUME_TYPE_SUSPEND ||
                         command.resumeType == BOOTSTRAPPER_RESUME_TYPE_REBOOT;
  }

  bool CanChooseSource() const {
    return command_display_ == BOOTSTRAPPER_DISPLAY_FULL && command_relation_ == BOOTSTRAPPER_RELATION_NONE;
  }

  bool CommandPreemptsInteraction() const {
    return RunsHeadless() || command_display_ == BOOTSTRAPPER_DISPLAY_PASSIVE;
  }

  bool RunsHeadless() const {
    return command_display_ == BOOTSTRAPPER_DISPLAY_EMBEDDED || command_display_ == BOOTSTRAPPER_DISPLAY_NONE;
  }

  void Cancel();

  void SetDefaults(std::filesystem::path destination, bool create_desktop_shortcut) {
    Mutate([destination = std::move(destination), create_desktop_shortcut](windows::InstallerStatus& status) mutable {
      status.default_destination = std::move(destination);
      status.default_create_desktop_shortcut = create_desktop_shortcut;
    });
  }

  void Respond(std::uint64_t prompt_id, windows::InstallerPromptChoice choice) {
    {
      std::lock_guard lock(mutex_);
      if (ui_closed_ || cancel_requested_ || prompt_response_ || !status_.prompt || status_.prompt->id != prompt_id ||
          std::find(status_.prompt->choices.begin(), status_.prompt->choices.end(), choice) ==
              status_.prompt->choices.end()) {
        return;
      }
      if (status_.prompt->kind != windows::InstallerPromptKind::Restart) {
        prompt_response_ = choice;
        prompt_condition_.notify_all();
        return;
      }
      restart_confirmed_ = choice == windows::InstallerPromptChoice::Yes;
      status_.prompt.reset();
    }
    SchedulePublish();
    CloseInstallerWindow();
  }

  void Detecting(BOOTSTRAPPER_REGISTRATION_TYPE registration_type) {
    // Written once before package detection starts and read-only afterwards.
    bundle_registered_ = registration_type != BOOTSTRAPPER_REGISTRATION_TYPE_NONE;
    related_version_comparison_.reset();
    Mutate([registration_type](windows::InstallerStatus& status) {
      status.recovering |= registration_type == BOOTSTRAPPER_REGISTRATION_TYPE_INPROGRESS;
      status.phase = windows::InstallerPhase::Detecting;
      status.product = windows::InstallerProductState::Unknown;
      status.failure.reset();
    });
  }

  void PackageDetected(HRESULT result, BOOTSTRAPPER_PACKAGE_STATE package_state) {
    if (FAILED(result)) {
      Fail(result);
      return;
    }
    const bool preempts = CommandPreemptsInteraction();
    Mutate([package_state, preempts](windows::InstallerStatus& status) {
      if (status.product == windows::InstallerProductState::NewerVersion) {
        return;
      }
      const windows::InstallerProductState detected = InstallerProductStateForPackage(package_state, preempts);
      if (detected != windows::InstallerProductState::Unknown) {
        status.product = detected;
      }
    });
  }

  void DetectionComplete(HRESULT result) {
    if (FAILED(result)) {
      Fail(result);
      return;
    }
    Mutate([comparison = related_version_comparison_](windows::InstallerStatus& status) {
      using windows::InstallerProductState;
      if (comparison && status.product != InstallerProductState::NewerVersion) {
        if (*comparison > 0) {
          status.product = InstallerProductState::NewerVersion;
        } else if (*comparison == 0) {
          status.product = InstallerProductState::SameVersion;
        } else if (status.product == InstallerProductState::Unknown || status.product == InstallerProductState::Absent) {
          status.product = InstallerProductState::Present;
        }
      }
      status.phase = windows::InstallerPhase::Ready;
      status.progress = 0.0F;
    });
    RunCommandedAction();
  }

  void RelatedBundleDetected(BOOTSTRAPPER_RELATION_TYPE relation, std::string_view version) {
    if (relation != BOOTSTRAPPER_RELATION_UPGRADE) {
      return;
    }
    const auto comparison = InstallerCompareVersions(version, bundle_version_);
    // Automatic upgrade steps act on this bundle's own registration.
    if (!comparison || (CommandPreemptsInteraction() && *comparison >= 0)) {
      return;
    }
    if (!related_version_comparison_ || *comparison > *related_version_comparison_) {
      related_version_comparison_ = comparison;
    }
  }

  // Written once by OnCreate before the engine starts detecting; read on the engine thread only.
  void SetBundleInfo(std::string version, std::string installed, std::wstring upgrade_code,
                     std::optional<std::uint64_t> size) {
    status_.target_version = version;
    status_.installed_version = std::move(installed);
    status_.installed_size = size;
    bundle_version_ = std::move(version);
    upgrade_code_ = std::move(upgrade_code);
  }

  void Elevation(bool waiting, HRESULT result) {
    Mutate([this, waiting, result](windows::InstallerStatus& status) {
      status.awaiting_elevation = waiting;
      progress_.Publish(status);
      status.elevation_canceled = result == HRESULT_FROM_WIN32(ERROR_CANCELLED) ||
                                  result == HRESULT_FROM_WIN32(ERROR_INSTALL_USEREXIT);
    });
  }

  bool LaunchApplication() {
    {
      std::lock_guard lock(mutex_);
      if (!status_.can_launch || ui_closed_) {
        return false;
      }
      status_.can_launch = false;
      SchedulePublishLocked();
    }
    try {
      std::string version;
      const auto roots = InstalledRoots(upgrade_code_, version);
      if (roots.size() != 1 || InstallerCompareVersions(version, bundle_version_) != 0 || ElevatedOrUnknown()) {
        return false;
      }
      const auto image = roots.front() / applications_.front();
      const DWORD attributes = GetFileAttributesW(image.c_str());
      if (attributes == INVALID_FILE_ATTRIBUTES ||
          (attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) {
        return false;
      }
      STARTUPINFOW startup{sizeof(STARTUPINFOW)};
      PROCESS_INFORMATION process{};
      if (!CreateProcessW(image.c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr, roots.front().c_str(),
                          &startup, &process)) {
        return false;
      }
      Handle thread(process.hThread);
      Handle child(process.hProcess);
      return true;
    } catch (const std::exception&) {
      return false;
    }
  }

  void ApplyStarted(DWORD phases) {
    Mutate([this, phases](windows::InstallerStatus& status) {
      progress_ = InstallerProgress(phases);
      status.phase = cancel_requested_ ? windows::InstallerPhase::Canceling : windows::InstallerPhase::Applying;
      progress_.Publish(status);
      status.failure.reset();
    });
  }

  template <class Update> void UpdateProgress(Update update) {
    std::lock_guard lock(mutex_);
    update(progress_);
    if (progress_.Publish(status_)) {
      SchedulePublishLocked();
    }
  }

  void CacheProgress(windows::InstallerStep step, DWORD percentage) {
    UpdateProgress([=](InstallerProgress& progress) { progress.Cache(step, percentage); });
  }

  std::filesystem::path BundleLog() const {
    std::lock_guard lock(mutex_);
    return status_.bundle_log;
  }

  void SetBundleLog(std::filesystem::path path) {
    status_.bundle_log = std::move(path);
  }

  void PackageStarted(const wchar_t* package, bool forward, std::filesystem::path log) {
    Mutate([&](windows::InstallerStatus& status) {
      status.current_package = WideToUtf8(package);
      progress_.Package(forward);
      progress_.Publish(status);
      forward_ = forward;
      if (forward) {
        status.package_log = std::move(log);
      }
    });
  }

  bool WaitForInstaller(HRESULT result, BOOTSTRAPPER_APPLY_RESTART restart) {
    std::unique_lock lock(mutex_);
    const auto delay = InstallerRetryDelay(static_cast<DWORD>(result), retries_, forward_,
                                           restart != BOOTSTRAPPER_APPLY_RESTART_NONE,
                                           command_display_ == BOOTSTRAPPER_DISPLAY_EMBEDDED);
    if (delay.count() == 0 || cancel_requested_ || ui_closed_) {
      return false;
    }
    status_.busy_retry = ++retries_;
    progress_.Publish(status_);
    SchedulePublishLocked();
    const bool stopped = prompt_condition_.wait_for(lock, delay, [this] { return cancel_requested_ || ui_closed_; });
    status_.busy_retry = 0;
    progress_.Publish(status_);
    SchedulePublishLocked();
    return !stopped;
  }

  std::optional<std::filesystem::path> ChooseSource(std::filesystem::path suggested) {
    std::unique_lock lock(mutex_);
    if (!dispatcher_ || !window_ || ui_closed_ || cancel_requested_ || status_.prompt || choosing_source_) {
      return std::nullopt;
    }
    choosing_source_ = true;
    dispatcher_([weak = weak_from_this(), suggested = std::move(suggested)] {
      const auto session = weak.lock();
      if (!session) {
        return;
      }
      HWND owner = nullptr;
      {
        std::lock_guard guard(session->mutex_);
        if (session->ui_closed_ || session->cancel_requested_) {
          return;
        }
        owner = session->window_;
      }
      std::optional<std::filesystem::path> selected;
      try {
        selected = ChooseInstallerPath(owner, suggested, false);
      } catch (const std::exception&) {
        // Dismissing an unavailable picker must also release the cache callback.
      }
      std::lock_guard guard(session->mutex_);
      session->source_ = std::move(selected);
      session->choosing_source_ = false;
      session->prompt_condition_.notify_all();
    });
    prompt_condition_.wait(lock, [this] { return !choosing_source_ || cancel_requested_ || ui_closed_; });
    return cancel_requested_ || ui_closed_ ? std::nullopt : std::move(source_);
  }

  void ActionStarted(std::wstring_view action) {
    UpdateProgress([&](InstallerProgress& progress) {
      const bool upgrading = status_.action == windows::InstallerAction::Install &&
                             status_.product == windows::InstallerProductState::Present;
      progress.Action(MsiActionStep(action, upgrading));
    });
  }

  void ApplyComplete(HRESULT result, BOOTSTRAPPER_APPLY_RESTART restart, bool allow_restart_prompt) {
    DWORD exit_code = 0;
    {
      std::lock_guard lock(mutex_);
      // Declining a package retry leaves the original busy HRESULT in Burn.
      if (cancel_requested_ && IsInstallerBusy(static_cast<DWORD>(result))) {
        result = HRESULT_FROM_WIN32(ERROR_INSTALL_USEREXIT);
      }
      exit_code = InstallerExitCode(result, restart);
      status_.prompt.reset();
      status_.current_package.clear();
      status_.step = windows::InstallerStep::None;
      status_.progress_known = false;
      status_.restart = restart == BOOTSTRAPPER_APPLY_RESTART_NONE ? windows::InstallerRestart::None
                                                                   : windows::InstallerRestart::Required;
      restart_exit_code_ = restart == BOOTSTRAPPER_APPLY_RESTART_NONE ? std::nullopt : std::optional{exit_code};
      status_.awaiting_elevation = false;
      if (result == HRESULT_FROM_WIN32(ERROR_INSTALL_USEREXIT) ||
          (status_.elevation_canceled && result == HRESULT_FROM_WIN32(ERROR_CANCELLED))) {
        status_.phase = windows::InstallerPhase::Canceled;
        status_.failure.reset();
      } else if (FAILED(result)) {
        SetFailureLocked(result, ErrorMessage(result));
      } else {
        status_.phase = windows::InstallerPhase::Completed;
        status_.progress = 1.0F;
        status_.progress_known = true;
        status_.failure.reset();
        const bool interactive = command_display_ == BOOTSTRAPPER_DISPLAY_FULL &&
                                 command_relation_ == BOOTSTRAPPER_RELATION_NONE && !ui_closed_ && !cancel_requested_;
        status_.can_launch = !applications_.empty() && InstallerCanLaunch(status_, interactive, ElevatedOrUnknown());
        if (restart == BOOTSTRAPPER_APPLY_RESTART_REQUIRED && allow_restart_prompt && !ui_closed_ &&
            command_display_ == BOOTSTRAPPER_DISPLAY_FULL && command_relation_ == BOOTSTRAPPER_RELATION_NONE) {
          using windows::InstallerPromptChoice;
          status_.prompt = windows::InstallerPrompt{
              next_prompt_id_++,
              windows::InstallerPromptKind::Restart,
              {},
              {InstallerPromptChoice::No, InstallerPromptChoice::Yes},
              InstallerPromptChoice::No,
          };
        }
      }
      prompt_response_.reset();
      prompt_condition_.notify_all();
    }
    SchedulePublish();
    FinishRun(exit_code);
  }

  int Ask(windows::InstallerPromptKind kind, std::string message, std::vector<windows::InstallerPromptChoice> choices,
          std::optional<windows::InstallerPromptChoice> recommended,
          const std::vector<ApplicationProcess>* processes = nullptr) {
    std::unique_lock lock(mutex_);
    if (cancel_requested_ || ui_closed_ || !dispatcher_ || status_.prompt) {
      return IDCANCEL;
    }
    const std::uint64_t id = next_prompt_id_++;
    status_.prompt = windows::InstallerPrompt{id, kind, std::move(message), std::move(choices), recommended};
    prompt_response_.reset();
    SchedulePublishLocked();
    const auto answered = [this] { return prompt_response_.has_value() || cancel_requested_ || ui_closed_; };
    if (processes) {
      // No MSI transaction is active yet. The user can save work and close the apps manually.
      while (!answered()) {
        if (std::ranges::none_of(*processes, &ApplicationProcess::Running)) {
          prompt_response_ = windows::InstallerPromptChoice::Retry;
          break;
        }
        prompt_condition_.wait_for(lock, std::chrono::milliseconds(300));
      }
    } else if (kind == windows::InstallerPromptKind::FilesInUse) {
      prompt_condition_.wait_for(lock, std::chrono::minutes(5), answered);
    } else {
      prompt_condition_.wait(lock, answered);
    }
    const windows::InstallerPromptChoice response = prompt_response_.value_or(windows::InstallerPromptChoice::Cancel);
    prompt_response_.reset();
    status_.prompt.reset();
    if (response == windows::InstallerPromptChoice::Retry || response == windows::InstallerPromptChoice::TryAgain) {
      if (status_.phase == windows::InstallerPhase::Planning) {
        status_.step = windows::InstallerStep::Retrying;
      } else {
        progress_.Action(windows::InstallerStep::Retrying);
        progress_.Publish(status_);
      }
    }
    SchedulePublishLocked();
    return NativePromptChoice(response);
  }

  void PlanComplete(HRESULT result);

  void UiExited(DWORD exit_code) {
    bool active = false;
    DWORD engine_exit_code = exit_code;
    {
      std::lock_guard lock(mutex_);
      ui_closed_ = true;
      window_ = nullptr;
      active = status_.phase == windows::InstallerPhase::Planning ||
               status_.phase == windows::InstallerPhase::Applying ||
               status_.phase == windows::InstallerPhase::Canceling;
      if (active) {
        cancel_requested_ = true;
        status_.phase = windows::InstallerPhase::Canceling;
      } else if (restart_exit_code_) {
        engine_exit_code = *restart_exit_code_;
      } else if (status_.phase == windows::InstallerPhase::Failed && status_.failure) {
        engine_exit_code = InstallerExitCode(static_cast<HRESULT>(status_.failure->code));
      } else if (status_.phase == windows::InstallerPhase::Canceled) {
        engine_exit_code = ERROR_INSTALL_USEREXIT;
      }
      prompt_response_ = windows::InstallerPromptChoice::Cancel;
      prompt_condition_.notify_all();
    }
    if (active) {
      Cancel();
    } else {
      Quit(engine_exit_code);
    }
  }

  bool UiLoopExited() const {
    std::lock_guard lock(mutex_);
    return ui_closed_;
  }

  bool RestartConfirmed() const {
    std::lock_guard lock(mutex_);
    return restart_confirmed_;
  }

  void Fail(HRESULT result, std::string message = {}) {
    {
      std::lock_guard lock(mutex_);
      if (message.empty()) {
        message = ErrorMessage(result);
      }
      SetFailureLocked(result, std::move(message));
    }
    SchedulePublish();
    FinishRun(InstallerExitCode(result));
  }

private:
  void Start(windows::InstallerAction action, windows::InstallerInstallOptions options);

  bool WaitForApplications(std::vector<ApplicationProcess>& processes) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    for (;;) {
      std::erase_if(processes, [](const auto& process) { return !process.Running(); });
      std::unique_lock lock(mutex_);
      if (cancel_requested_ || ui_closed_) {
        return false;
      }
      if (processes.empty() || std::chrono::steady_clock::now() >= deadline) {
        return true;
      }
      prompt_condition_.wait_for(lock, std::chrono::milliseconds(100));
    }
  }

  int AskToClose(windows::InstallerPromptKind kind, const std::vector<ApplicationProcess>& processes) {
    using Choice = windows::InstallerPromptChoice;
    std::string names;
    for (const auto& process : processes) {
      if (!names.empty()) {
        names += '\n';
      }
      names += WideToUtf8(process.relative_path.c_str()) + " (" + std::to_string(process.id) + ")";
    }
    std::vector<Choice> choices{Choice::Cancel, Choice::Retry};
    if (kind != windows::InstallerPromptKind::FilesInUse) {
      choices.push_back(Choice::Yes);
    }
    return Ask(kind, std::move(names), std::move(choices), Choice::Cancel, &processes);
  }

  HRESULT CheckApplications() {
    // The parent owns the check when Burn calls the old bundle for removal or recovery.
    if (applications_.empty() || command_relation_ == BOOTSTRAPPER_RELATION_UPGRADE) {
      return S_OK;
    }
    using Kind = windows::InstallerPromptKind;
    const bool automatic = CommandPreemptsInteraction();
    constexpr HRESULT busy = HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION);
    constexpr HRESULT canceled = HRESULT_FROM_WIN32(ERROR_INSTALL_USEREXIT);
    auto processes = FindApplications(installed_roots_, applications_);
    while (!processes.empty()) {
      for (const auto kind : {Kind::CloseApplications, Kind::ForceCloseApplications}) {
        const bool force = kind == Kind::ForceCloseApplications;
        if (automatic && (close_policy_ == AppClosePolicy::Fail || (force && close_policy_ != AppClosePolicy::Force))) {
          return busy;
        }
        const int answer = automatic ? IDYES : AskToClose(kind, processes);
        if (answer == IDRETRY) {
          break;
        }
        if (answer != IDYES) {
          return canceled;
        }
        Mutate([force](windows::InstallerStatus& status) {
          status.step = force ? windows::InstallerStep::ForceClosingApplications
                              : windows::InstallerStep::ClosingApplications;
        });
        bool manual_close = false;
        for (const auto& process : processes) {
          {
            std::lock_guard lock(mutex_);
            if (cancel_requested_ || ui_closed_) {
              return canceled;
            }
          }
          if (force) {
            process.ForceClose();
          } else if (!process.RequestClose()) {
            manual_close = true;
          }
        }
        if (manual_close) {
          if (automatic) {
            return busy;
          }
          if (AskToClose(Kind::FilesInUse, processes) != IDRETRY) {
            return canceled;
          }
          break;
        }
        if (!WaitForApplications(processes)) {
          return canceled;
        }
        if (processes.empty()) {
          break;
        }
        if (force) {
          return busy;
        }
      }
      // Rescan for helpers started during shutdown. Never silently chase respawning processes.
      processes = FindApplications(installed_roots_, applications_);
      if (automatic && !processes.empty()) {
        return busy;
      }
    }
    return S_OK;
  }

  void Quit(DWORD exit_code);

  void FinishRun(DWORD exit_code) {
    if (RunsHeadless() || UiLoopExited()) {
      Quit(exit_code);
    } else if (CommandPreemptsInteraction()) {
      CloseInstallerWindow();
    }
  }

  // Close on the UI thread so UiExited can quit Burn after the window loop returns.
  void CloseInstallerWindow() {
    UiThreadDispatcher dispatcher;
    HWND window = nullptr;
    {
      std::lock_guard lock(mutex_);
      if (ui_closed_) {
        // The UI thread already exited and UiExited performed the engine quit; the window handle
        // must not be messaged anymore.
        return;
      }
      dispatcher = dispatcher_;
      window = window_;
    }
    if (dispatcher && window != nullptr) {
      dispatcher([window] { SendMessageW(window, WM_CLOSE, 0, 0); });
    }
  }

  // Starts the commanded action after detection when the engine command leaves no user to click.
  // Repair of an absent product and uninstall of a product with no registration left have nothing
  // to do, so the run ends quietly instead of parking an unreachable page.
  void RunCommandedAction() {
    if (!CommandPreemptsInteraction()) {
      return;
    }
    const std::optional<windows::InstallerAction> action =
        InstallerCommandedAction(command_action_, command_display_, command_relation_);
    if (!action) {
      Fail(E_NOTIMPL, "HuxerUI Windows installer does not support this automatic action");
      return;
    }
    windows::InstallerProductState product = windows::InstallerProductState::Unknown;
    {
      std::lock_guard lock(mutex_);
      product = status_.product;
    }
    if (*action == windows::InstallerAction::Repair && !InstallerRepairIsMeaningful(product)) {
      FinishRun(0);
      return;
    }
    if (*action == windows::InstallerAction::Uninstall &&
        !InstallerUninstallIsMeaningful(product, bundle_registered_)) {
      FinishRun(0);
      return;
    }
    try {
      Start(*action, {});
    } catch (const std::logic_error& error) {
      Fail(E_FAIL, error.what());
    }
  }

  template <class Function> void Mutate(Function&& mutation) {
    {
      std::lock_guard lock(mutex_);
      std::forward<Function>(mutation)(status_);
    }
    SchedulePublish();
  }

  void SetFailureLocked(HRESULT result, std::string message) {
    status_.phase = windows::InstallerPhase::Failed;
    status_.step = windows::InstallerStep::None;
    status_.progress_known = false;
    status_.failure = windows::InstallerFailure{static_cast<std::uint32_t>(result), std::move(message)};
  }

  void SchedulePublish() {
    std::lock_guard lock(mutex_);
    SchedulePublishLocked();
  }

  void SchedulePublishLocked() {
    if (publish_scheduled_ || !dispatcher_) {
      return;
    }
    publish_scheduled_ = true;
    const std::weak_ptr<WindowsInstallerSession> weak = weak_from_this();
    dispatcher_([weak] {
      if (const std::shared_ptr<WindowsInstallerSession> session = weak.lock()) {
        session->PublishOnUiThread();
      }
    });
  }

  /// Copies the latest locked installer status into observable State on the application thread.
  void PublishOnUiThread() {
    windows::InstallerStatus status;
    HWND window = nullptr;
    {
      std::lock_guard lock(mutex_);
      publish_scheduled_ = false;
      status = status_;
      window = window_;
    }
    UpdateTaskbar(window, status);
    status_cell_->value = std::move(status);
    ++status_cell_->version;
    NotifyState(status_cell_);
  }

  mutable std::mutex mutex_;
  std::condition_variable prompt_condition_;
  windows::InstallerStatus status_;
  InstallerProgress progress_;
  std::optional<DWORD> restart_exit_code_;
  bool restart_confirmed_ = false;
  // Written once by SetCommand before the engine starts detecting and read-only afterwards, so
  // the helpers above intentionally skip the mutex. bundle_registered_ is likewise written once
  // by Detecting before package detection starts.
  BOOTSTRAPPER_ACTION command_action_ = BOOTSTRAPPER_ACTION_UNKNOWN;
  BOOTSTRAPPER_DISPLAY command_display_ = BOOTSTRAPPER_DISPLAY_UNKNOWN;
  BOOTSTRAPPER_RELATION_TYPE command_relation_ = BOOTSTRAPPER_RELATION_NONE;
  bool bundle_registered_ = false;
  std::vector<std::filesystem::path> installed_roots_;
  std::vector<std::filesystem::path> applications_;
  AppClosePolicy close_policy_ = AppClosePolicy::Close;
  // Detection callbacks and DetectionComplete run on the same engine thread.
  std::string bundle_version_;
  std::wstring upgrade_code_;
  std::optional<int> related_version_comparison_;
  std::shared_ptr<StateCell<windows::InstallerStatus>> status_cell_;
  UiThreadDispatcher dispatcher_;
  HuxerUIBootstrapperApplication* application_ = nullptr;
  HWND window_ = nullptr;
  std::optional<windows::InstallerPromptChoice> prompt_response_;
  std::uint64_t next_prompt_id_ = 1;
  bool publish_scheduled_ = false;
  bool forward_ = false;
  std::uint32_t retries_ = 0;
  bool choosing_source_ = false;
  std::optional<std::filesystem::path> source_;
  bool cancel_requested_ = false;
  bool ui_closed_ = false;
  // Set by the first delivered engine quit so terminal paths racing with the UI exit cannot
  // request duplicate quits.
  bool engine_quit_started_ = false;
};

namespace {

class HuxerUIBootstrapperApplication final : public CBootstrapperApplicationBase {
public:
  explicit HuxerUIBootstrapperApplication(std::shared_ptr<WindowsInstallerSession> session)
      : session_(std::move(session)) {}

  STDMETHODIMP OnCreate(IBootstrapperEngine* pEngine, BOOTSTRAPPER_COMMAND* pCommand) override {
    if (pCommand != nullptr) {
      session_->SetCommand(*pCommand);
    }
    const HRESULT created = CBootstrapperApplicationBase::OnCreate(pEngine, pCommand);
    if (SUCCEEDED(created)) {
      try {
        auto upgrade_code = EngineVariableString(L"HuxerUIMsiUpgradeCode");
        std::string installed;
        auto roots = InstalledRoots(upgrade_code, installed);
        // Seed Burn before either UI mode starts. A later selection changes only the destination.
        if (roots.size() == 1) {
          const HRESULT result = SetInstallFolder(roots.front());
          if (FAILED(result)) {
            return result;
          }
        }
        session_->Attach(*this, std::move(roots), EngineVariableString(L"HuxerUIApplications"),
                         EngineVariableString(L"HuxerUIAppClosePolicy"));
        session_->SetBundleLog(EngineVariableString(L"WixBundleLog"));
        session_->SetBundleInfo(WideToUtf8(EngineVariableString(L"WixBundleVersion").c_str()), std::move(installed),
                                std::move(upgrade_code), InstalledSize(pCommand->wzBootstrapperApplicationDataPath));
      } catch (const std::system_error& error) {
        return HRESULT_FROM_WIN32(error.code().value());
      } catch (const std::exception&) {
        return E_INVALIDARG;
      }
    }
    return created;
  }

  STDMETHODIMP OnStartup() override {
    AddRef();
    ui_thread_ = CreateThread(nullptr, 0, session_->RunsHeadless() ? RunHeadless : RunUi, this, 0, nullptr);
    if (ui_thread_ == nullptr) {
      const HRESULT result = HRESULT_FROM_WIN32(GetLastError());
      Release();
      return result;
    }
    return S_OK;
  }

  STDMETHODIMP OnShutdown(BOOTSTRAPPER_SHUTDOWN_ACTION* action) override {
    if (ui_thread_ != nullptr) {
      // UiExited calls Engine::Quit after the window loop returns. Burn can synchronously enter
      // OnShutdown from that call, while the UI thread is still inside Quit. Waiting for the
      // thread here then waits for the very call that cannot return until OnShutdown finishes.
      // The UI loop is already gone in this case; RunUi keeps this BA alive across Quit.
      if (!session_->UiLoopExited()) {
        WaitForSingleObject(ui_thread_, INFINITE);
      }
      CloseHandle(ui_thread_);
      ui_thread_ = nullptr;
    }
    *action = session_->RestartConfirmed() ? BOOTSTRAPPER_SHUTDOWN_ACTION_RESTART : BOOTSTRAPPER_SHUTDOWN_ACTION_NONE;
    return S_OK;
  }

  STDMETHODIMP OnDetectBegin(BOOL cached, BOOTSTRAPPER_REGISTRATION_TYPE registration_type, DWORD packages,
                             BOOL* cancel) override {
    session_->Detecting(registration_type);
    return CBootstrapperApplicationBase::OnDetectBegin(cached, registration_type, packages, cancel);
  }

  STDMETHODIMP OnDetectPackageComplete(const wchar_t* package, HRESULT result, BOOTSTRAPPER_PACKAGE_STATE state,
                                        BOOL cached) override {
    session_->PackageDetected(result, state);
    return CBootstrapperApplicationBase::OnDetectPackageComplete(package, result, state, cached);
  }

  STDMETHODIMP OnDetectRelatedBundle(const wchar_t* bundle, BOOTSTRAPPER_RELATION_TYPE relation,
                                     const wchar_t* tag, BOOL per_machine, const wchar_t* version,
                                     BOOL missing_from_cache, BOOL* cancel) override {
    session_->RelatedBundleDetected(relation, WideToUtf8(version));
    return CBootstrapperApplicationBase::OnDetectRelatedBundle(bundle, relation, tag, per_machine, version,
                                                               missing_from_cache, cancel);
  }

  STDMETHODIMP OnDetectComplete(HRESULT result, BOOL eligible_for_cleanup) override {
    session_->DetectionComplete(result);
    return CBootstrapperApplicationBase::OnDetectComplete(result, eligible_for_cleanup);
  }

  STDMETHODIMP OnPlanComplete(HRESULT result) override {
    session_->PlanComplete(result);
    return CBootstrapperApplicationBase::OnPlanComplete(result);
  }

  STDMETHODIMP OnElevateBegin(BOOL* cancel) override {
    const HRESULT hr = CBootstrapperApplicationBase::OnElevateBegin(cancel);
    if (SUCCEEDED(hr) && !*cancel) {
      session_->Elevation(true, S_OK);
    }
    return hr;
  }

  STDMETHODIMP OnElevateComplete(HRESULT result) override {
    session_->Elevation(false, result);
    return CBootstrapperApplicationBase::OnElevateComplete(result);
  }

  STDMETHODIMP OnApplyBegin(DWORD phases, BOOL* cancel) override {
    session_->ApplyStarted(phases);
    return CBootstrapperApplicationBase::OnApplyBegin(phases, cancel);
  }

  STDMETHODIMP OnProgress(DWORD progress, DWORD overall_progress, BOOL* cancel) override {
    session_->UpdateProgress([=](InstallerProgress& value) { value.Overall(overall_progress); });
    return CBootstrapperApplicationBase::OnProgress(progress, overall_progress, cancel);
  }

  STDMETHODIMP OnCacheAcquireProgress(const wchar_t* package_or_container, const wchar_t* payload, DWORD64 progress,
                                      DWORD64 total, DWORD overall_percentage, BOOL* cancel) override {
    session_->CacheProgress(windows::InstallerStep::Acquiring, overall_percentage);
    return CBootstrapperApplicationBase::OnCacheAcquireProgress(package_or_container, payload, progress, total,
                                                                overall_percentage, cancel);
  }

  STDMETHODIMP OnCacheContainerOrPayloadVerifyProgress(const wchar_t* package_or_container, const wchar_t* payload,
                                                       DWORD64 progress, DWORD64 total, DWORD overall_percentage,
                                                       BOOL* cancel) override {
    session_->CacheProgress(windows::InstallerStep::Verifying, overall_percentage);
    return CBootstrapperApplicationBase::OnCacheContainerOrPayloadVerifyProgress(
        package_or_container, payload, progress, total, overall_percentage, cancel);
  }

  STDMETHODIMP OnCachePayloadExtractProgress(const wchar_t* package_or_container, const wchar_t* payload,
                                             DWORD64 progress, DWORD64 total, DWORD overall_percentage,
                                             BOOL* cancel) override {
    session_->CacheProgress(windows::InstallerStep::Extracting, overall_percentage);
    return CBootstrapperApplicationBase::OnCachePayloadExtractProgress(package_or_container, payload, progress, total,
                                                                       overall_percentage, cancel);
  }

  STDMETHODIMP OnCacheVerifyProgress(const wchar_t* package_or_container, const wchar_t* payload, DWORD64 progress,
                                     DWORD64 total, DWORD overall_percentage, BOOTSTRAPPER_CACHE_VERIFY_STEP step,
                                     BOOL* cancel) override {
    session_->CacheProgress(windows::InstallerStep::Verifying, overall_percentage);
    return CBootstrapperApplicationBase::OnCacheVerifyProgress(package_or_container, payload, progress, total,
                                                               overall_percentage, step, cancel);
  }

  STDMETHODIMP OnCacheComplete(HRESULT result) override {
    if (SUCCEEDED(result)) {
      session_->CacheProgress(windows::InstallerStep::Preparing, 100);
    }
    return CBootstrapperApplicationBase::OnCacheComplete(result);
  }

  STDMETHODIMP OnExecutePackageBegin(const wchar_t* package, BOOL execute, BOOTSTRAPPER_ACTION_STATE action,
                                      INSTALLUILEVEL ui_level, BOOL disable_external_ui, BOOL* cancel) override {
    const auto log = package && execute ? EngineVariableString((std::wstring(L"WixBundleLog_") + package).c_str())
                                        : std::wstring{};
    session_->PackageStarted(package, execute != FALSE, log);
    return CBootstrapperApplicationBase::OnExecutePackageBegin(package, execute, action, ui_level, disable_external_ui,
                                                               cancel);
  }

  STDMETHODIMP OnExecutePackageComplete(const wchar_t* package, HRESULT result, BOOTSTRAPPER_APPLY_RESTART restart,
                                         BOOTSTRAPPER_EXECUTEPACKAGECOMPLETE_ACTION recommendation,
                                         BOOTSTRAPPER_EXECUTEPACKAGECOMPLETE_ACTION* action) override {
    const HRESULT hr = CBootstrapperApplicationBase::OnExecutePackageComplete(package, result, restart,
                                                                              recommendation, action);
    if (SUCCEEDED(hr) && IsInstallerBusy(static_cast<DWORD>(result))) {
      *action = session_->WaitForInstaller(result, restart) ? BOOTSTRAPPER_EXECUTEPACKAGECOMPLETE_ACTION_RETRY
                                                            : BOOTSTRAPPER_EXECUTEPACKAGECOMPLETE_ACTION_NONE;
    }
    return hr;
  }

  STDMETHODIMP OnCacheAcquireResolving(const wchar_t* package, const wchar_t* payload, const wchar_t** paths,
                                       DWORD count, BOOL found, DWORD index, const wchar_t* url,
                                       const wchar_t* container, BOOTSTRAPPER_CACHE_RESOLVE_OPERATION recommendation,
                                       DWORD* chosen, BOOTSTRAPPER_CACHE_RESOLVE_OPERATION* action,
                                       BOOL* cancel) override {
    const HRESULT hr = CBootstrapperApplicationBase::OnCacheAcquireResolving(
        package, payload, paths, count, found, index, url, container, recommendation, chosen, action, cancel);
    if (FAILED(hr) || *cancel || *action != BOOTSTRAPPER_CACHE_RESOLVE_NONE ||
        !session_->CanChooseSource()) {
      return hr;
    }
    const auto path = session_->ChooseSource(paths && index < count && paths[index] ? paths[index] : L"");
    if (!path) {
      *cancel = TRUE;
      return S_OK;
    }
    const HRESULT source = m_pEngine->SetLocalSource(package, payload, path->c_str());
    if (SUCCEEDED(source)) {
      *action = BOOTSTRAPPER_CACHE_RESOLVE_RETRY;
    }
    return source;
  }

  STDMETHODIMP OnExecuteProgress(const wchar_t* package, DWORD percentage, DWORD overall, BOOL* cancel) override {
    session_->UpdateProgress([=](InstallerProgress& progress) { progress.Execute(overall); });
    return CBootstrapperApplicationBase::OnExecuteProgress(package, percentage, overall, cancel);
  }

  STDMETHODIMP OnExecuteMsiMessage(const wchar_t* package, INSTALLMESSAGE type, DWORD hint, const wchar_t* message,
                                    DWORD count, const wchar_t** data, int recommendation, int* result) override {
    // The first ACTIONSTART field is the stable action name. Formatted text can contain private paths.
    if (type == INSTALLMESSAGE_ACTIONSTART) {
      session_->ActionStarted(count && data && data[0] ? data[0] : L"");
    }
    return CBootstrapperApplicationBase::OnExecuteMsiMessage(package, type, hint, message, count, data,
                                                             recommendation, result);
  }

  STDMETHODIMP OnExecuteComplete(HRESULT result) override {
    if (SUCCEEDED(result)) {
      session_->UpdateProgress([](InstallerProgress& progress) { progress.Execute(100); });
    }
    return CBootstrapperApplicationBase::OnExecuteComplete(result);
  }

  STDMETHODIMP OnError(BOOTSTRAPPER_ERROR_TYPE type, const wchar_t* package, DWORD code, const wchar_t* message,
                       DWORD ui_hint, DWORD data_count, const wchar_t** data, int recommendation,
                       int* result) override {
    int engine_result = recommendation;
    const HRESULT engine_status = CBootstrapperApplicationBase::OnError(
        type, package, code, message, ui_hint, data_count, data, recommendation, &engine_result);
    if (FAILED(engine_status)) {
      return engine_status;
    }
    // The terminal page localizes this result without another synchronous engine prompt.
    if (IsInstallerBusy(code)) {
      *result = engine_result;
      return S_OK;
    }
    if (session_->CommandPreemptsInteraction()) {
      // No local user can answer: the base implementation already resolved the response (embedded
      // runs answer through the parent bundle via SendEmbeddedError), so return it deterministically
      // instead of blocking on a prompt nobody can click.
      *result = engine_result;
      return S_OK;
    }
    const std::vector<windows::InstallerPromptChoice> choices = PromptChoices(ui_hint);
    std::optional<windows::InstallerPromptChoice> recommended = PromptChoice(recommendation);
    if (recommended && std::find(choices.begin(), choices.end(), *recommended) == choices.end()) {
      recommended.reset();
    }
    *result = session_->Ask(windows::InstallerPromptKind::Error, WideToUtf8(message), choices, recommended);
    return S_OK;
  }

  STDMETHODIMP OnExecuteFilesInUse(const wchar_t* package, DWORD file_count, const wchar_t** files, int recommendation,
                                   BOOTSTRAPPER_FILES_IN_USE_TYPE source, int* result) override {
    const HRESULT engine_status =
        CBootstrapperApplicationBase::OnExecuteFilesInUse(package, file_count, files, recommendation, source, result);
    if (FAILED(engine_status)) {
      return engine_status;
    }
    if (CheckCanceled() || session_->CommandPreemptsInteraction()) {
      *result = IDCANCEL;
      return S_OK;
    }
    const bool restart_manager = source == BOOTSTRAPPER_FILES_IN_USE_TYPE_MSI_RM;
    std::vector<windows::InstallerPromptChoice> choices{
        windows::InstallerPromptChoice::Retry,
        windows::InstallerPromptChoice::Cancel,
    };
    if (restart_manager) {
      choices.push_back(windows::InstallerPromptChoice::Ok);
    }
    std::optional<windows::InstallerPromptChoice> recommended = PromptChoice(recommendation);
    if (recommended && std::find(choices.begin(), choices.end(), *recommended) == choices.end()) {
      recommended.reset();
    }
    const bool paired = restart_manager || source == BOOTSTRAPPER_FILES_IN_USE_TYPE_MSI;
    const auto names = FilesInUseNames(files, file_count, paired);
    *result = session_->Ask(windows::InstallerPromptKind::FilesInUse, WideToUtf8(names.c_str()), choices, recommended);
    return S_OK;
  }

  STDMETHODIMP OnApplyComplete(HRESULT result, BOOTSTRAPPER_APPLY_RESTART restart,
                               BOOTSTRAPPER_APPLYCOMPLETE_ACTION,
                               BOOTSTRAPPER_APPLYCOMPLETE_ACTION* action) override {
    // The engine callback returns before the user decides whether to restart.
    *action = BOOTSTRAPPER_APPLYCOMPLETE_ACTION_NONE;
    session_->ApplyComplete(result, restart, m_BalInfoCommand.restart != BAL_INFO_RESTART_NEVER);
    return S_OK;
  }

  HRESULT Detect(HWND window) {
    return m_pEngine->Detect(window);
  }

  HRESULT Plan(BOOTSTRAPPER_ACTION action) {
    return m_pEngine->Plan(action);
  }

  HRESULT Apply(HWND window) {
    return m_pEngine->Apply(window);
  }

  std::filesystem::path DefaultDestination() {
    LPWSTR formatted_path = nullptr;
    const HRESULT result = BalFormatStringFromEngine(m_pEngine, L"[InstallFolder]", &formatted_path);
    std::unique_ptr<wchar_t, decltype(&StrFree)> released_path(formatted_path, &StrFree);
    if (FAILED(result) || formatted_path == nullptr || *formatted_path == L'\0') {
      throw std::runtime_error("HuxerUI Windows installer could not resolve the default destination: " +
                               ErrorMessage(FAILED(result) ? result : E_UNEXPECTED));
    }
    std::filesystem::path destination(formatted_path);
    if (!destination.is_absolute()) {
      throw std::runtime_error("HuxerUI Windows installer default destination must resolve to an absolute path");
    }
    return destination;
  }

  bool DefaultCreateDesktopShortcut() {
    LONGLONG value = 0;
    const HRESULT result = m_pEngine->GetVariableNumeric(L"CreateDesktopShortcut", &value);
    if (FAILED(result)) {
      throw std::runtime_error("HuxerUI Windows installer could not resolve the desktop shortcut default: " +
                               ErrorMessage(result));
    }
    return value != 0;
  }

  // Reads one engine string variable with the two-call size probe. A missing variable yields an
  // empty string instead of an error: WixBundleVersion is absent in layout/design runs.
  std::wstring EngineVariableString(const wchar_t* variable) {
    SIZE_T length = 0;
    const HRESULT probe = m_pEngine->GetVariableString(variable, nullptr, &length);
    if ((FAILED(probe) && probe != E_MOREDATA) || length == 0) {
      return {};
    }
    // Burn reports the character count without the terminating null.
    ++length;
    std::wstring value(length, L'\0');
    if (FAILED(m_pEngine->GetVariableString(variable, value.data(), &length))) {
      return {};
    }
    while (!value.empty() && value.back() == L'\0') {
      value.pop_back();
    }
    return value;
  }

  HRESULT SetInstallFolder(const std::filesystem::path& destination) {
    return m_pEngine->SetVariableString(L"InstallFolder", destination.c_str(), FALSE);
  }

  HRESULT SetCreateDesktopShortcut(bool enabled) {
    return m_pEngine->SetVariableNumeric(L"CreateDesktopShortcut", enabled ? 1 : 0);
  }

  void Cancel() {
    PromptCancel(nullptr, TRUE, nullptr, nullptr);
  }

  void Quit(DWORD exit_code) {
    AddRef();
    m_pEngine->Quit(exit_code);
    Release();
  }

private:
  static DWORD WINAPI RunHeadless(void* context) {
    auto& application = *static_cast<HuxerUIBootstrapperApplication*>(context);
    const std::shared_ptr<WindowsInstallerSession> session = application.session_;
    DWORD exit_code = 0;
    {
      InstallerNativeWindow window;
      const DWORD creation_error = window.Handle() == nullptr ? GetLastError() : ERROR_SUCCESS;
      session->BindHeadless(window.Handle());
      if (window.Handle() == nullptr) {
        exit_code = creation_error == ERROR_SUCCESS ? ERROR_INVALID_WINDOW_HANDLE : creation_error;
      } else {
        const HRESULT result = application.Detect(window.Handle());
        if (FAILED(result)) {
          session->Fail(result);
        }
        exit_code = window.Run();
      }
    }
    // Destroy the HWND on its owning thread before Quit can synchronously shut Burn down.
    session->UiExited(exit_code);
    application.Release();
    return exit_code;
  }

  /// Runs the installer application's native UI loop on its dedicated application thread.
  /// @param context Bootstrapper instance kept alive until the UI thread exits.
  /// @return Native UI exit code, also reported to the installer session for shutdown coordination.
  static DWORD WINAPI RunUi(void* context) {
    auto& application = *static_cast<HuxerUIBootstrapperApplication*>(context);
    DWORD exit_code = 1;
    try {
      exit_code = static_cast<DWORD>(RunWin32PlatformApplication(
          CurrentApplication(), [&application](UiThreadDispatcher dispatcher, HWND window) {
            application.session_->Bind(std::move(dispatcher), window);
            std::filesystem::path default_destination = application.DefaultDestination();
            const bool default_create_desktop_shortcut = application.DefaultCreateDesktopShortcut();
            application.session_->SetDefaults(std::move(default_destination), default_create_desktop_shortcut);
            const HRESULT result = application.Detect(window);
            if (FAILED(result)) {
              application.session_->Fail(result);
            }
          }));
    } catch (const std::exception& error) {
      application.session_->Fail(E_FAIL, error.what());
    } catch (...) {
      application.session_->Fail(E_FAIL, "HuxerUI Windows installer interface failed");
    }
    // Quit may synchronously run OnShutdown and OnDestroy. Keep both objects alive until it
    // returns; neither the UI thread nor the session may use a destroyed BA during that call.
    const std::shared_ptr<WindowsInstallerSession> session = application.session_;
    session->UiExited(exit_code);
    application.Release();
    return exit_code;
  }

  std::shared_ptr<WindowsInstallerSession> session_;
  HANDLE ui_thread_ = nullptr;
};

} // namespace

std::optional<std::filesystem::path>
WindowsInstallerSession::ChooseDestination(const std::filesystem::path& initial) const {
  HWND window = nullptr;
  {
    std::lock_guard lock(mutex_);
    if (status_.phase != windows::InstallerPhase::Ready) {
      throw std::logic_error("HuxerUI Windows installer destination picker requires a ready session");
    }
    window = window_;
  }
  if (window == nullptr) {
    throw std::logic_error("HuxerUI Windows installer destination picker requires an attached window");
  }
  return ChooseInstallerPath(window, initial, true);
}

Task<std::optional<std::filesystem::path>>
ChooseInstallerDestinationTask(std::shared_ptr<WindowsInstallerSession> session, std::filesystem::path initial) {
  co_return session->ChooseDestination(initial);
}

void WindowsInstallerSession::Install(windows::InstallerInstallOptions options) {
  Start(windows::InstallerAction::Install, std::move(options));
}

void WindowsInstallerSession::Repair() {
  Start(windows::InstallerAction::Repair, {});
}

void WindowsInstallerSession::Uninstall() {
  Start(windows::InstallerAction::Uninstall, {});
}

void WindowsInstallerSession::Start(windows::InstallerAction action, windows::InstallerInstallOptions options) {
  HuxerUIBootstrapperApplication* application = nullptr;
  HWND window = nullptr;
  {
    std::lock_guard lock(mutex_);
    if (status_.phase != windows::InstallerPhase::Ready) {
      throw std::logic_error("HuxerUI Windows installer action requires a ready session");
    }
    if (action == windows::InstallerAction::Repair && !InstallerRepairIsMeaningful(status_.product)) {
      throw std::logic_error("HuxerUI Windows installer cannot repair an absent product");
    }
    if (action == windows::InstallerAction::Uninstall &&
        !InstallerUninstallIsMeaningful(status_.product, bundle_registered_)) {
      throw std::logic_error("HuxerUI Windows installer cannot uninstall an absent product");
    }
    application = application_;
    window = window_;
    status_.phase = windows::InstallerPhase::Planning;
    status_.step = windows::InstallerStep::Preparing;
    status_.action = action;
    status_.progress = 0.0F;
    status_.failure.reset();
    cancel_requested_ = false;
  }
  SchedulePublish();
  if (application == nullptr || window == nullptr) {
    Fail(E_UNEXPECTED, "HuxerUI Windows installer engine is not attached");
    return;
  }
  if (options.destination && action == windows::InstallerAction::Install) {
    const HRESULT result = application->SetInstallFolder(*options.destination);
    if (FAILED(result)) {
      Fail(result);
      return;
    }
  }
  if (options.create_desktop_shortcut && action == windows::InstallerAction::Install) {
    const HRESULT result = application->SetCreateDesktopShortcut(*options.create_desktop_shortcut);
    if (FAILED(result)) {
      Fail(result);
      return;
    }
  }
  BOOTSTRAPPER_ACTION native_action = BOOTSTRAPPER_ACTION_INSTALL;
  if (action == windows::InstallerAction::Repair) {
    native_action = BOOTSTRAPPER_ACTION_REPAIR;
  } else if (action == windows::InstallerAction::Uninstall) {
    native_action = BOOTSTRAPPER_ACTION_UNINSTALL;
  }
  const HRESULT result = application->Plan(native_action);
  if (FAILED(result)) {
    Fail(result);
  }
}

void WindowsInstallerSession::PlanComplete(HRESULT result) {
  // Burn invokes this on its callback thread. No MSI execution or elevation has started.
  if (SUCCEEDED(result)) {
    try {
      result = CheckApplications();
    } catch (const std::system_error& error) {
      result = HRESULT_FROM_WIN32(error.code().value());
    } catch (const std::exception&) {
      result = E_FAIL;
    }
  }
  HuxerUIBootstrapperApplication* application = nullptr;
  HWND window = nullptr;
  bool canceled = false;
  {
    std::lock_guard lock(mutex_);
    application = application_;
    window = window_;
    canceled = result == HRESULT_FROM_WIN32(ERROR_INSTALL_USEREXIT) || (cancel_requested_ && SUCCEEDED(result));
    if (canceled) {
      status_.step = windows::InstallerStep::None;
      status_.phase = windows::InstallerPhase::Canceled;
    }
  }
  if (canceled) {
    SchedulePublish();
    FinishRun(ERROR_INSTALL_USEREXIT);
    return;
  }
  if (FAILED(result)) {
    Fail(result);
    return;
  }
  if (application == nullptr || window == nullptr) {
    Fail(E_UNEXPECTED, "HuxerUI Windows installer engine is not attached");
    return;
  }
  Mutate([](windows::InstallerStatus& status) { status.step = windows::InstallerStep::Preparing; });
  const HRESULT apply_result = application->Apply(window);
  if (FAILED(apply_result)) {
    Fail(apply_result);
  }
}

void WindowsInstallerSession::Cancel() {
  HuxerUIBootstrapperApplication* application = nullptr;
  {
    std::lock_guard lock(mutex_);
    if (status_.phase != windows::InstallerPhase::Planning && status_.phase != windows::InstallerPhase::Applying &&
        status_.phase != windows::InstallerPhase::Canceling) {
      return;
    }
    cancel_requested_ = true;
    status_.phase = windows::InstallerPhase::Canceling;
    status_.step = windows::InstallerStep::None;
    status_.progress_known = false;
    prompt_response_ = windows::InstallerPromptChoice::Cancel;
    prompt_condition_.notify_all();
    application = application_;
  }
  SchedulePublish();
  if (application != nullptr) {
    application->Cancel();
  }
}

void WindowsInstallerSession::Quit(DWORD exit_code) {
  HuxerUIBootstrapperApplication* application = nullptr;
  {
    std::lock_guard lock(mutex_);
    if (engine_quit_started_) {
      return;
    }
    application = application_;
    if (application == nullptr) {
      return;
    }
    if (RunsHeadless() && !ui_closed_ && window_ != nullptr) {
      if (InstallerNativeWindow::RequestExit(window_, exit_code)) {
        return;
      }
    }
    engine_quit_started_ = true;
  }
  application->Quit(exit_code);
}

} // namespace huxerui::detail

namespace huxerui::windows {

InstallerStatus InstallerHandle::Status() const {
  return session_->Status();
}

Task<std::optional<std::filesystem::path>>
InstallerHandle::ChooseDestinationAsync(const std::filesystem::path& initial) const {
  if (!initial.empty() && !initial.is_absolute()) {
    throw std::invalid_argument("HuxerUI Windows installer destination picker requires an absolute initial path");
  }
  return detail::ChooseInstallerDestinationTask(session_, initial);
}

void InstallerHandle::Install(InstallerInstallOptions options) const {
  if (options.destination && (options.destination->empty() || !options.destination->is_absolute())) {
    throw std::invalid_argument("HuxerUI Windows installer destination must be an absolute path");
  }
  session_->Install(std::move(options));
}

std::optional<std::uint64_t> InstallerHandle::AvailableSpace(const std::filesystem::path& destination) {
  const auto root = destination.root_path();
  ULARGE_INTEGER available{};
  if (!destination.is_absolute() || root.native().size() != 3 || GetDriveTypeW(root.c_str()) != DRIVE_FIXED ||
      !GetDiskFreeSpaceExW(root.c_str(), &available, nullptr, nullptr)) {
    return std::nullopt;
  }
  return available.QuadPart;
}

bool InstallerHandle::LaunchApplication() const {
  return session_->LaunchApplication();
}

void InstallerHandle::Repair() const {
  session_->Repair();
}

void InstallerHandle::Uninstall() const {
  session_->Uninstall();
}

void InstallerHandle::Cancel() const {
  session_->Cancel();
}

bool InstallerHandle::RevealLog() const {
  const auto path = session_->BundleLog();
  if (!path.is_absolute()) {
    return false;
  }
  PIDLIST_ABSOLUTE item = nullptr;
  const HRESULT result = SHParseDisplayName(path.c_str(), nullptr, &item, 0, nullptr);
  if (FAILED(result) || !item) {
    return false;
  }
  const HRESULT opened = SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
  ILFree(item);
  return SUCCEEDED(opened);
}

void InstallerHandle::Respond(std::uint64_t prompt_id, InstallerPromptChoice choice) const {
  session_->Respond(prompt_id, choice);
}

InstallerHandle UseInstaller() {
  return InstallerHandle{UseService<detail::WindowsInstallerSession>()};
}

void InstallInstallerSession(WindowContext& root) {
  std::shared_ptr<detail::WindowsInstallerSession> session;
  {
    std::lock_guard lock(detail::CurrentInstallerMutex());
    session = detail::CurrentInstaller().lock();
  }
  if (!session) {
    throw std::logic_error("HuxerUI Windows installer session is not running");
  }
  root.Provide(std::move(session));
}

int RunInstallerApplication() {
  const std::shared_ptr<detail::WindowsInstallerSession> session = std::make_shared<detail::WindowsInstallerSession>();
  {
    std::lock_guard lock(detail::CurrentInstallerMutex());
    if (!detail::CurrentInstaller().expired()) {
      throw std::logic_error("HuxerUI Windows installer session is already running");
    }
    detail::CurrentInstaller() = session;
  }

  auto* application = new detail::HuxerUIBootstrapperApplication(session);
  IBootstrapperApplication* bootstrapper = nullptr;
  HRESULT result = application->QueryInterface(IID_PPV_ARGS(&bootstrapper));
  application->Release();
  if (SUCCEEDED(result)) {
    result = BootstrapperApplicationRun(bootstrapper);
  }
  if (bootstrapper != nullptr) {
    bootstrapper->Release();
  }
  {
    std::lock_guard lock(detail::CurrentInstallerMutex());
    detail::CurrentInstaller().reset();
  }
  return FAILED(result) ? 1 : 0;
}

} // namespace huxerui::windows

#endif
