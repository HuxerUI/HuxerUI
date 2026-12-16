#pragma once

#include <windows.h>

#include <condition_variable>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace huxerui::detail {

struct Win32VsyncBackend {
  std::function<HRESULT()> flush_vsync;
  std::function<double()> query_refresh_interval_seconds;
  std::function<double()> now_seconds;
  std::function<bool(HWND, UINT, WPARAM)> post_vsync_message;
};

/// Coordinates display-paced frame wakeups for Win32 windows on one lazy background thread.
/// Waits on DWM VSync when available and falls back to a waitable timer when DWM composition is unavailable
/// or returns without pacing (such as locked sessions, occluded displays, or RDP).
class Win32VsyncPacer final {
public:
  explicit Win32VsyncPacer(UINT vsync_message);
  Win32VsyncPacer(UINT vsync_message, Win32VsyncBackend backend);
  ~Win32VsyncPacer();
  Win32VsyncPacer(const Win32VsyncPacer&) = delete;
  Win32VsyncPacer& operator=(const Win32VsyncPacer&) = delete;

  /// Requests one coalesced VSync wakeup carrying `token` for `window` on the next display tick.
  void Request(HWND window, WPARAM token, std::optional<double> frame_start_seconds = std::nullopt);

  /// Cancels any pending VSync wakeup for `window`. Must be called before destroying `window`.
  void Cancel(HWND window) noexcept;

  /// Stops and joins the worker thread; subsequent requests are ignored.
  void Shutdown() noexcept;

  /// Returns the current clamped display refresh interval in seconds.
  double RefreshIntervalSeconds() const noexcept;

  /// Queries DWM or display settings for the active refresh interval in seconds, clamped to [1/360, 1/30].
  static double QuerySystemRefreshIntervalSeconds() noexcept;

  /// Clamps a candidate display refresh interval in seconds to a safe pacing range.
  static double ClampRefreshIntervalSeconds(double interval_seconds) noexcept;

private:
  struct PendingRequest {
    HWND window = nullptr;
    WPARAM token = 0;
  };

  void RunLoop();
  void WaitForFallbackDuration(double seconds, HANDLE timer_handle, HANDLE shutdown_event) noexcept;

  UINT vsync_message_ = 0;
  Win32VsyncBackend backend_;
  mutable std::mutex mutex_;
  std::condition_variable cv_;
  std::vector<PendingRequest> pending_windows_;
  HANDLE shutdown_event_ = nullptr;
  std::thread worker_;
  bool started_ = false;
  bool stopping_ = false;
  bool has_last_tick_ = false;
  double last_tick_time_ = 0.0;
};

} // namespace huxerui::detail
