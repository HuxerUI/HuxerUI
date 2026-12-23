#include "win32_file_internal.h"

#include <ole2.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wrl.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <future>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <huxerui/app.h>
#include <huxerui/external_drop.h>

#include "win32_internal.h"
#include "io/file_internal.h"
#include "internal_access.h"
#include "macros_internal.h"
#include "runtime/gesture_internal.h"

namespace huxerui::detail {

Bytes Win32FileList(const std::vector<File>& files) {
  std::wstring paths;
  for (const auto& file : files) {
    auto path = StrictUtf8ToWide(file.Path());
    if (!path || path->empty()) return {};
    std::ranges::replace(*path, L'/', L'\\');
    paths += *path;
    paths += L'\0';
  }
  paths += L'\0';
  DROPFILES header{};
  header.pFiles = sizeof(DROPFILES);
  header.fWide = TRUE;
  Bytes data(sizeof(header) + paths.size() * sizeof(wchar_t));
  std::memcpy(data.data(), &header, sizeof(header));
  std::memcpy(data.data() + sizeof(header), paths.data(), paths.size() * sizeof(wchar_t));
  return data;
}

namespace {

UINT ApplicationDragFormat() {
  static const UINT format = RegisterClipboardFormatW(L"HuxerUI.ApplicationDrag");
  return format;
}

struct ApplicationReleasePosition {
  POINT position;
  DWORD process_id;
};

BOOL CALLBACK CheckApplicationReleaseWindow(HWND window, LPARAM data) {
  const auto& release = *reinterpret_cast<const ApplicationReleasePosition*>(data);
  DWORD process_id = 0;
  GetWindowThreadProcessId(window, &process_id);
  if (process_id != release.process_id || !IsWindowVisible(window) || IsIconic(window)) return TRUE;
  RECT bounds{};
  return GetWindowRect(window, &bounds) && !PtInRect(&bounds, release.position);
}

bool IsReleaseOutsideApplication() {
  ApplicationReleasePosition release{{}, GetCurrentProcessId()};
  // Include window chrome and disabled windows, which may belong to an active modal interaction.
  return GetCursorPos(&release.position) &&
         EnumWindows(CheckApplicationReleaseWindow, reinterpret_cast<LPARAM>(&release));
}

HRESULT FileContents(FilePromiseWriter& writer, STGMEDIUM& medium, HWND dispatcher) {
  auto ready = std::make_shared<std::promise<std::optional<File>>>();
  auto result = ready->get_future();
  writer.Request([ready](auto file) { ready->set_value(std::move(file)); });

  // OLE may synchronously call GetData on our own STA. Dispatch application tasks, never nested input.
  const auto deadline = GetTickCount64() + 300000;
  while (result.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
    if (GetTickCount64() >= deadline) return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    MSG message{};
    if (!IsWindow(dispatcher)) return E_ABORT;
    if (PeekMessageW(&message, dispatcher, WM_APP, 0xBFFF, PM_REMOVE)) {
      if (message.message == WM_QUIT) {
        PostQuitMessage(static_cast<int>(message.wParam));
        return E_ABORT;
      }
      DispatchMessageW(&message);
    } else {
      MsgWaitForMultipleObjects(0, nullptr, FALSE, 50, QS_POSTMESSAGE);
    }
  }
  auto file = result.get();
  if (!file) return STG_E_READFAULT;
  auto path = Utf8ToWide(file->Path());
  std::ranges::replace(path, L'/', L'\\');
  Microsoft::WRL::ComPtr<IShellItem> item;
  HRESULT hr = SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item));
  if (FAILED(hr)) return hr;
  hr = item->BindToHandler(nullptr, BHID_Stream, IID_PPV_ARGS(&medium.pstm));
  if (SUCCEEDED(hr)) medium.tymed = TYMED_ISTREAM;
  return hr;
}

class Win32ApplicationDrag final : public IDataObject, public IDropSource {
public:
  Win32ApplicationDrag(std::shared_ptr<WindowDrag> drag, bool swapped_buttons, HWND dispatcher)
      : drag_(std::move(drag)), button_(swapped_buttons ? MK_RBUTTON : MK_LBUTTON), dispatcher_(dispatcher) {
    const auto marker = static_cast<CLIPFORMAT>(ApplicationDragFormat());
    formats_.push_back({marker, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL});
    const auto& offer = drag_->Offer();
    if (!offer) return;
    if (const auto* item = offer->Content()) {
      if (!EncodeWin32Transfer(*item, content_)) return;
      for (const auto& entry : content_) {
        formats_.push_back({static_cast<CLIPFORMAT>(entry.first), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL});
      }
    } else if (const auto* promises = offer->Promises()) {
      if (promises->size() > LONG_MAX) return;
      Bytes group(offsetof(FILEGROUPDESCRIPTORW, fgd) + promises->size() * sizeof(FILEDESCRIPTORW));
      auto* metadata = reinterpret_cast<FILEGROUPDESCRIPTORW*>(group.data());
      metadata->cItems = static_cast<UINT>(promises->size());
      for (std::size_t i = 0; i < promises->size(); ++i) {
        auto name = Utf8ToWide((*promises)[i].name);
        if (name.empty() || name.size() >= MAX_PATH) return;
        auto& entry = metadata->fgd[i];
        entry.dwFlags = FD_ATTRIBUTES | FD_UNICODE;
        entry.dwFileAttributes = FILE_ATTRIBUTE_NORMAL;
        std::copy(name.begin(), name.end(), entry.cFileName);
      }
      const auto descriptor = static_cast<CLIPFORMAT>(RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW));
      const auto contents = static_cast<CLIPFORMAT>(RegisterClipboardFormatW(CFSTR_FILECONTENTS));
      if (!descriptor || !contents) return;
      data_ = std::move(group);
      formats_.push_back({descriptor, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL});
      formats_.push_back({contents, nullptr, DVASPECT_CONTENT, 0, TYMED_ISTREAM});
      for (const auto& promise : *promises) writers_.push_back(std::make_shared<FilePromiseWriter>(promise));
    } else if (auto paths = offer->LocalPaths()) {
      data_ = Win32FileList(*paths);
      if (!data_.empty()) formats_.push_back({CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL});
    }
  }

  const std::shared_ptr<WindowDrag>& Drag() const noexcept { return drag_; }

  bool Released() const noexcept { return released_; }

  bool ReleasedOutsideApplication() const noexcept { return released_outside_application_; }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** value) override {
    if (!value) return E_POINTER;
    *value = nullptr;
    if (IsEqualIID(iid, IID_IUnknown) || IsEqualIID(iid, IID_IDataObject)) {
      *value = static_cast<IDataObject*>(this);
    } else if (IsEqualIID(iid, IID_IDropSource)) {
      *value = static_cast<IDropSource*>(this);
    } else {
      return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
  }

  ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }

  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG remaining = --references_;
    if (!remaining) delete this;
    return remaining;
  }

  HRESULT STDMETHODCALLTYPE QueryContinueDrag(BOOL escape, DWORD keys) override {
    if (escape || !drag_->Active()) return DRAGDROP_S_CANCEL;
    if (!(keys & button_)) {
      if (!released_) released_outside_application_ = IsReleaseOutsideApplication();
      released_ = true;
      return DRAGDROP_S_DROP;
    }
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE GiveFeedback(DWORD) override { return DRAGDROP_S_USEDEFAULTCURSORS; }

  HRESULT STDMETHODCALLTYPE GetData(FORMATETC* format, STGMEDIUM* medium) override {
    if (!medium) return E_POINTER;
    *medium = {};
    const HRESULT match = QueryGetData(format);
    if (FAILED(match)) return match;
    if (format->lindex >= 0) {
      try {
        const HRESULT result = FileContents(*writers_[format->lindex], *medium, dispatcher_);
        if (SUCCEEDED(result)) {
          // ReleaseStgMedium releases the stream before its provider, keeping the staging file alive.
          medium->pUnkForRelease = static_cast<IDataObject*>(this);
          AddRef();
        }
        return result;
      } catch (...) {
        return E_FAIL;
      }
    }
    for (const auto& [type, block] : content_) {
      if (type != format->cfFormat) continue;
      medium->hGlobal = OleDuplicateData(block.get(), format->cfFormat, 0);
      if (!medium->hGlobal) return E_OUTOFMEMORY;
      medium->tymed = TYMED_HGLOBAL;
      return S_OK;
    }
    const bool marker = format->cfFormat == ApplicationDragFormat();
    medium->hGlobal = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, marker ? 1 : data_.size());
    if (!medium->hGlobal) return E_OUTOFMEMORY;
    if (!marker) {
      void* memory = GlobalLock(medium->hGlobal);
      if (!memory) {
        GlobalFree(medium->hGlobal);
        *medium = {};
        return E_OUTOFMEMORY;
      }
      std::memcpy(memory, data_.data(), data_.size());
      GlobalUnlock(medium->hGlobal);
    }
    medium->tymed = TYMED_HGLOBAL;
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*) override { return DV_E_FORMATETC; }

  HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* format) override {
    if (!format) return E_POINTER;
    for (const auto& offer : formats_) {
      if (format->cfFormat != offer.cfFormat) continue;
      if (!(format->tymed & offer.tymed)) return DV_E_TYMED;
      if (format->dwAspect != DVASPECT_CONTENT) return DV_E_DVASPECT;
      if (offer.lindex == -1) return format->lindex == -1 ? S_OK : DV_E_LINDEX;
      return format->lindex >= 0 && static_cast<std::size_t>(format->lindex) < writers_.size() ? S_OK : DV_E_LINDEX;
    }
    return DV_E_FORMATETC;
  }

  HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC* output) override {
    if (!output) return E_POINTER;
    *output = {};
    return DATA_S_SAMEFORMATETC;
  }

  HRESULT STDMETHODCALLTYPE SetData(FORMATETC*, STGMEDIUM*, BOOL) override { return E_NOTIMPL; }

  HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD direction, IEnumFORMATETC** value) override {
    if (!value) return E_POINTER;
    *value = nullptr;
    if (direction != DATADIR_GET) return E_NOTIMPL;
    return SHCreateStdEnumFmtEtc(static_cast<UINT>(formats_.size()), formats_.data(), value);
  }

  HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override {
    return OLE_E_ADVISENOTSUPPORTED;
  }

  HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }

  HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**) override { return OLE_E_ADVISENOTSUPPORTED; }

private:
  std::atomic<ULONG> references_{1};
  std::shared_ptr<WindowDrag> drag_;
  DWORD button_;
  HWND dispatcher_;
  std::vector<FORMATETC> formats_;
  Bytes data_;
  Win32TransferFormats content_;
  std::vector<std::shared_ptr<FilePromiseWriter>> writers_;
  bool released_ = false;
  bool released_outside_application_ = false;
};

// OLE presents the source IDataObject directly to targets in the same thread.
thread_local Win32ApplicationDrag* current_application_drag = nullptr;

std::shared_ptr<WindowDrag> LocalApplicationDrag(IDataObject* object) {
  if (current_application_drag && object == static_cast<IDataObject*>(current_application_drag)) {
    return current_application_drag->Drag();
  }
  return {};
}

FORMATETC ShellFileFormat() {
  return {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
}

FileDropPreparation CaptureFiles(IDataObject* object) {
  FORMATETC format = ShellFileFormat();
  STGMEDIUM medium{};
  if (!object || FAILED(object->GetData(&format, &medium))) {
    throw std::runtime_error("HuxerUI could not obtain Windows dropped files");
  }
  struct ReleaseMedium {
    STGMEDIUM& medium;
    ~ReleaseMedium() { ReleaseStgMedium(&medium); }
  } release{medium};
  if (medium.tymed != TYMED_HGLOBAL || !medium.hGlobal) {
    throw std::runtime_error("HuxerUI received an invalid Windows file drop");
  }
  const auto drop = static_cast<HDROP>(medium.hGlobal);
  const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
  std::vector<std::wstring> paths;
  paths.reserve(count);
  for (UINT index = 0; index < count; ++index) {
    const UINT length = DragQueryFileW(drop, index, nullptr, 0);
    if (length == 0) {
      throw std::runtime_error("HuxerUI received an empty Windows file drop path");
    }
    std::wstring path(static_cast<std::size_t>(length) + 1, L'\0');
    if (DragQueryFileW(drop, index, path.data(), length + 1) != length) {
      throw std::runtime_error("HuxerUI could not read a Windows file drop path");
    }
    path.resize(length);
    paths.push_back(std::move(path));
  }
  return {[paths = std::move(paths)](FileDropCompletion completion) {
    auto canceled = std::make_shared<std::atomic<bool>>(false);
    EnqueueFileOperation([paths, canceled, completion = std::move(completion)]() mutable {
      std::vector<FileReference> files;
      for (const auto& path : paths) {
        if (*canceled) {
          return;
        }
        auto file = MakeWin32FileReference(path, std::nullopt, false);
        if (!file) {
          completion(IoResult<std::vector<FileReference>>(
              IoError{IoErrorCode::Io, "HuxerUI could not retain every dropped entry"}));
          return;
        }
        files.push_back(std::move(*file));
      }
      if (!*canceled) {
        completion(IoResult<std::vector<FileReference>>(std::move(files)));
      }
    });
    return [canceled] { *canceled = true; };
  }};
}

} // namespace

void RunWin32ApplicationDrag(const std::shared_ptr<WindowDrag>& drag, bool swapped_buttons, HWND dispatcher) {
  if (current_application_drag || !drag->Active()) {
    drag->Finish(true);
    return;
  }
  struct ReleaseDrag {
    void operator()(Win32ApplicationDrag* drag) const noexcept { drag->Release(); }
  };
  std::unique_ptr<Win32ApplicationDrag, ReleaseDrag> operation(
      new Win32ApplicationDrag(drag, swapped_buttons, dispatcher)
  );
  current_application_drag = operation.get();
  DWORD effect = DROPEFFECT_NONE;
  const HRESULT result = DoDragDrop(operation.get(), operation.get(), DROPEFFECT_COPY, &effect);
  current_application_drag = nullptr;
  if (result == DRAGDROP_S_DROP && (effect & DROPEFFECT_COPY)) {
    drag->FinishCopy();
    return;
  }
  drag->Finish(FAILED(result) || (result == DRAGDROP_S_CANCEL && !operation->Released()),
               operation->ReleasedOutsideApplication());
}

class Win32ExternalDrop::Target final : public IDropTarget {
public:
  Target(HWND platform_window, UiWindow& ui_window, std::function<float()> scale)
      : platform_window_(platform_window), ui_window_(&ui_window), scale_(std::move(scale)) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** object) override {
    if (!object) {
      return E_POINTER;
    }
    *object = nullptr;
    if (!IsEqualIID(iid, IID_IUnknown) && !IsEqualIID(iid, IID_IDropTarget)) {
      return E_NOINTERFACE;
    }
    *object = static_cast<IDropTarget*>(this);
    AddRef();
    return S_OK;
  }

  ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }

  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG remaining = --references_;
    if (remaining == 0) {
      delete this;
    }
    return remaining;
  }

  HRESULT STDMETHODCALLTYPE DragEnter(IDataObject* object, DWORD, POINTL point, DWORD* effect) override {
    if (!effect) {
      return E_POINTER;
    }
    const bool copy = (*effect & DROPEFFECT_COPY) != 0;
    *effect = DROPEFFECT_NONE;
    Leave();
    if (auto drag = LocalApplicationDrag(object)) {
      application_drag_ = std::move(drag);
      MoveApplicationDrag(point, copy, effect);
      return S_OK;
    }
    if (!ui_window_ || !object || !copy) {
      return S_OK;
    }
    ++session_;
    hovering_ = true;
    try {
      formats_ = Win32DropFormats(object, offer_);
      offered_ = true;
      const bool accepted = ui_window_->HandleExternalDragEntered(session_, offer_, Position(point), formats_);
      *effect = copy && accepted ? DROPEFFECT_COPY : DROPEFFECT_NONE;
    } catch (...) {
      Leave();
    }
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL point, DWORD* effect) override {
    if (!effect) {
      return E_POINTER;
    }
    const bool copy = (*effect & DROPEFFECT_COPY) != 0;
    *effect = DROPEFFECT_NONE;
    if (application_drag_) {
      MoveApplicationDrag(point, copy, effect);
      return S_OK;
    }
    if (!copy) {
      EndHover();
      return S_OK;
    }
    if (ui_window_ && offered_) {
      try {
        const bool entered = !hovering_;
        if (entered) {
          ++session_;
          hovering_ = true;
        }
        const bool accepted = entered
                                  ? ui_window_->HandleExternalDragEntered(session_, offer_, Position(point), formats_)
                                  : ui_window_->HandleExternalDragMoved(session_, offer_, Position(point), formats_);
        *effect = copy && accepted ? DROPEFFECT_COPY : DROPEFFECT_NONE;
      } catch (...) {
        Leave();
      }
    }
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE DragLeave() override {
    Leave();
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE Drop(IDataObject* object, DWORD, POINTL point, DWORD* effect) override {
    if (!effect) {
      return E_POINTER;
    }
    const bool copy = (*effect & DROPEFFECT_COPY) != 0;
    *effect = DROPEFFECT_NONE;
    if (auto drag = std::exchange(application_drag_, {})) {
      if (ui_window_ && copy && LocalApplicationDrag(object) == drag) {
        ExecutionGuard guard(InternalAccess::WindowExecution(*ui_window_));
        try {
          if (drag->Drop(*ui_window_, Position(point))) *effect = DROPEFFECT_COPY;
        } catch (...) {}
      }
      return S_OK;
    }
    if (ui_window_ && offered_ && copy) {
      try {
        ExternalDropOffer offer;
        auto formats = object ? Win32DropFormats(object, offer) : DropFormats{};
        if (object && ui_window_->HandleExternalDrop(session_, std::move(offer), Position(point),
                [object](auto done) { return CaptureFiles(object)(std::move(done)); },
                [object](const auto& options) { return CaptureWin32Content(object, options); }, std::move(formats))) {
          *effect = DROPEFFECT_COPY;
        }
      } catch (...) {
        Leave();
      }
    }
    Leave();
    return S_OK;
  }

  void Detach() noexcept {
    Leave();
    ui_window_ = nullptr;
    scale_ = {};
  }

private:
  void MoveApplicationDrag(POINTL point, bool copy, DWORD* effect) noexcept {
    if (!ui_window_) return;
    const auto drag = application_drag_;
    ExecutionGuard guard(InternalAccess::WindowExecution(*ui_window_));
    try {
      if (copy) {
        if (drag->Move(*ui_window_, Position(point))) *effect = DROPEFFECT_COPY;
      } else {
        drag->Leave(*ui_window_);
      }
    } catch (...) {}
  }

  Point Position(POINTL point) const {
    POINT client{point.x, point.y};
    if (!ScreenToClient(platform_window_, &client)) {
      throw std::runtime_error("HuxerUI could not map the Windows drop position");
    }
    const float scale = scale_();
    if (!std::isfinite(scale) || scale <= 0.0F) {
      throw std::runtime_error("HuxerUI Windows drop has an invalid DPI scale");
    }
    return {static_cast<float>(client.x) / scale, static_cast<float>(client.y) / scale};
  }

  void EndHover() noexcept {
    const bool hovering = std::exchange(hovering_, false);
    if (ui_window_ && hovering) {
      try {
        ui_window_->HandleExternalDragExited(session_);
      } catch (...) {
      }
    }
  }

  void Leave() noexcept {
    if (auto drag = std::exchange(application_drag_, {}); drag && ui_window_) {
      ExecutionGuard guard(InternalAccess::WindowExecution(*ui_window_));
      try { drag->Leave(*ui_window_); } catch (...) {}
    }
    offered_ = false;
    offer_ = {};
    formats_ = {};
    EndHover();
  }

  std::atomic<ULONG> references_{1};
  HWND platform_window_;
  UiWindow* ui_window_;
  std::function<float()> scale_;
  std::shared_ptr<WindowDrag> application_drag_;
  std::uint64_t session_ = 0;
  ExternalDropOffer offer_;
  DropFormats formats_;
  bool offered_ = false;
  bool hovering_ = false;
};

Win32ExternalDrop::Win32ExternalDrop(HWND platform_window, UiWindow& ui_window, std::function<float()> scale)
    : platform_window_(platform_window), target_(new Target(platform_window, ui_window, std::move(scale))) {
  if (FAILED(RegisterDragDrop(platform_window_, target_))) {
    target_->Release();
    throw std::runtime_error("HuxerUI could not register Windows drop target");
  }
}

Win32ExternalDrop::~Win32ExternalDrop() {
  target_->Detach();
  HUXERUI_DISCARD(RevokeDragDrop(platform_window_));
  target_->Release();
}

} // namespace huxerui::detail
