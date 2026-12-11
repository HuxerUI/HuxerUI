#pragma once

#include <windows.h>
#include <objbase.h>
#include <UIAutomation.h>

#include <memory>

#include <huxerui/semantics.h>

namespace huxerui {

class UiWindow;

namespace detail {

class Win32PlatformViews;
class Win32SemanticProvider;

class Win32Accessibility final {
public:
  static constexpr UINT action_message = WM_APP + 2;

  Win32Accessibility();
  ~Win32Accessibility();
  Win32Accessibility(const Win32Accessibility&) = delete;
  Win32Accessibility& operator=(const Win32Accessibility&) = delete;

  /// Binds native callbacks to their shared window state on the application thread.
  /// @param ui_window Borrowed original window, or null to clear the binding before its destruction.
  void SetUiWindow(UiWindow* ui_window) noexcept;

  void SetWindow(HWND window) noexcept;

  void SetDpiScale(float scale) noexcept;

  void Commit(std::shared_ptr<const SemanticFrame> frame, const Win32PlatformViews* platform_views);

  void Reset() noexcept;

  LRESULT HandleGetObject(WPARAM w_param, LPARAM l_param);

  LRESULT HandleActionMessage(LPARAM l_param);

  HRESULT ProviderForNode(SemanticNodeId id, IRawElementProviderSimple** provider);

private:
  struct Impl;
  std::shared_ptr<Impl> impl_;

  friend class Win32SemanticProvider;
};

} // namespace detail

} // namespace huxerui
