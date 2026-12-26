#include "win32_vsync_pacer.h"

#include <dwmapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

#include "macros_internal.h"

namespace huxerui::detail {

namespace {

constexpr double kDefaultRefreshIntervalSeconds = 1.0 / 60.0;
constexpr double kMinimumRefreshIntervalSeconds = 1.0 / 360.0;
constexpr double kMaximumRefreshIntervalSeconds = 1.0 / 30.0;
constexpr DWORD kCreateWaitableTimerManualReset = 0x00000001U;
constexpr DWORD kCreateWaitableTimerHighResolution = 0x00000002U;

double SteadyClockSeconds() noexcept {
  using Clock = std::chrono::steady_clock;
  return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
}

HANDLE CreateBestWaitableTimer() noexcept {
  // High-resolution waitable timers require Windows 10 1803+; fall back to a standard timer on older hosts.
  if (HANDLE timer = CreateWaitableTimerExW(
          nullptr, nullptr, kCreateWaitableTimerManualReset | kCreateWaitableTimerHighResolution, TIMER_ALL_ACCESS);
      timer != nullptr) {
    return timer;
  }
  return CreateWaitableTimerW(nullptr, TRUE, nullptr);
}

Win32VsyncBackend DefaultVsyncBackend() {
  return Win32VsyncBackend{
      .flush_vsync = []() -> HRESULT { return DwmFlush(); },
      .query_refresh_interval_seconds = []() -> double { return Win32VsyncPacer::QuerySystemRefreshIntervalSeconds(); },
      .now_seconds = []() -> double { return SteadyClockSeconds(); },
      .post_vsync_message =
          [](HWND window, UINT message, WPARAM token) -> bool {
            return PostMessageW(window, message, token, 0) != FALSE;
          },
  };
}

} // namespace

Win32VsyncPacer::Win32VsyncPacer(UINT vsync_message)
    : Win32VsyncPacer(vsync_message, DefaultVsyncBackend()) {}

Win32VsyncPacer::Win32VsyncPacer(UINT vsync_message, Win32VsyncBackend backend)
    : vsync_message_(vsync_message), backend_(std::move(backend)) {
  if (!backend_.flush_vsync) {
    backend_.flush_vsync = []() -> HRESULT { return DwmFlush(); };
  }
  if (!backend_.query_refresh_interval_seconds) {
    backend_.query_refresh_interval_seconds = []() -> double { return QuerySystemRefreshIntervalSeconds(); };
  }
  if (!backend_.now_seconds) {
    backend_.now_seconds = []() -> double { return SteadyClockSeconds(); };
  }
  if (!backend_.post_vsync_message) {
    backend_.post_vsync_message = [](HWND window, UINT message, WPARAM token) -> bool {
      return PostMessageW(window, message, token, 0) != FALSE;
    };
  }
  shutdown_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
}

Win32VsyncPacer::~Win32VsyncPacer() {
  Shutdown();
  if (shutdown_event_ != nullptr) {
    CloseHandle(shutdown_event_);
    shutdown_event_ = nullptr;
  }
}

void Win32VsyncPacer::Request(HWND window, WPARAM token, std::optional<double> frame_start_seconds) {
  if (window == nullptr) {
    return;
  }
  {
    std::lock_guard lock(mutex_);
    if (stopping_) {
      return;
    }
    if (frame_start_seconds.has_value() && std::isfinite(*frame_start_seconds) &&
        (!has_last_tick_ || *frame_start_seconds > last_tick_time_)) {
      last_tick_time_ = *frame_start_seconds;
      has_last_tick_ = true;
    }
    const auto existing = std::find_if(
        pending_windows_.begin(), pending_windows_.end(),
        [window](const PendingRequest& entry) { return entry.window == window; });
    if (existing != pending_windows_.end()) {
      existing->token = token;
    } else {
      pending_windows_.push_back(PendingRequest{.window = window, .token = token});
    }
    if (!started_) {
      started_ = true;
      worker_ = std::thread([this] { RunLoop(); });
    }
  }
  cv_.notify_one();
}

void Win32VsyncPacer::Cancel(HWND window) noexcept {
  if (window == nullptr) {
    return;
  }
  std::lock_guard lock(mutex_);
  std::erase_if(pending_windows_, [window](const PendingRequest& entry) { return entry.window == window; });
}

void Win32VsyncPacer::Shutdown() noexcept {
  std::thread worker_to_join;
  {
    std::lock_guard lock(mutex_);
    if (stopping_) {
      return;
    }
    stopping_ = true;
    pending_windows_.clear();
    if (shutdown_event_ != nullptr) {
      HUXERUI_DISCARD(SetEvent(shutdown_event_));
    }
    worker_to_join = std::move(worker_);
  }
  cv_.notify_all();
  if (worker_to_join.joinable()) {
    worker_to_join.join();
  }
}

double Win32VsyncPacer::RefreshIntervalSeconds() const noexcept {
  try {
    return ClampRefreshIntervalSeconds(backend_.query_refresh_interval_seconds());
  } catch (...) {
    return kDefaultRefreshIntervalSeconds;
  }
}

double Win32VsyncPacer::QuerySystemRefreshIntervalSeconds() noexcept {
  DWM_TIMING_INFO timing{};
  timing.cbSize = sizeof(timing);
  if (SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &timing))) {
    LARGE_INTEGER frequency{};
    if (timing.qpcRefreshPeriod > 0 && QueryPerformanceFrequency(&frequency) != FALSE && frequency.QuadPart > 0) {
      const double interval =
          static_cast<double>(timing.qpcRefreshPeriod) / static_cast<double>(frequency.QuadPart);
      if (std::isfinite(interval) && interval > 0.0) {
        return ClampRefreshIntervalSeconds(interval);
      }
    }
    if (timing.rateCompose.uiNumerator > 0 && timing.rateCompose.uiDenominator > 0) {
      const double interval =
          static_cast<double>(timing.rateCompose.uiDenominator) / static_cast<double>(timing.rateCompose.uiNumerator);
      if (std::isfinite(interval) && interval > 0.0) {
        return ClampRefreshIntervalSeconds(interval);
      }
    }
  }

  DEVMODEW mode{};
  mode.dmSize = sizeof(mode);
  if (EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode) != FALSE && mode.dmDisplayFrequency > 1) {
    return ClampRefreshIntervalSeconds(1.0 / static_cast<double>(mode.dmDisplayFrequency));
  }
  return kDefaultRefreshIntervalSeconds;
}

double Win32VsyncPacer::ClampRefreshIntervalSeconds(double interval_seconds) noexcept {
  if (!std::isfinite(interval_seconds) || interval_seconds <= 0.0) {
    return kDefaultRefreshIntervalSeconds;
  }
  return std::clamp(interval_seconds, kMinimumRefreshIntervalSeconds, kMaximumRefreshIntervalSeconds);
}

void Win32VsyncPacer::RunLoop() {
  const HANDLE timer_handle = CreateBestWaitableTimer();
  while (true) {
    double last_tick = 0.0;
    bool has_last_tick = false;
    {
      std::unique_lock lock(mutex_);
      cv_.wait(lock, [this] { return stopping_ || !pending_windows_.empty(); });
      if (stopping_) {
        break;
      }
      last_tick = last_tick_time_;
      has_last_tick = has_last_tick_;
    }

    const double interval = RefreshIntervalSeconds();
    const double minimum_spacing = interval * 0.5;
    HRESULT flush_result = E_FAIL;
    try {
      flush_result = backend_.flush_vsync();
    } catch (...) {
      flush_result = E_FAIL;
    }

    {
      std::lock_guard lock(mutex_);
      if (stopping_) {
        break;
      }
    }

    double now = backend_.now_seconds();
    // Fall back when DWM composition is disabled or returns without pacing (for example, occluded/locked sessions).
    // Comparing against the previous tick instead of DwmFlush duration avoids false fallbacks after long frames.
    const bool flush_unpaced = FAILED(flush_result) || (has_last_tick && (now - last_tick) < minimum_spacing);
    if (flush_unpaced) {
      const double target =
          (has_last_tick && (last_tick + interval) > now) ? (last_tick + interval) : (now + interval);
      const double remaining = target - now;
      if (remaining > 0.0) {
        WaitForFallbackDuration(remaining, timer_handle, shutdown_event_);
      }
      now = backend_.now_seconds();
    }

    {
      std::lock_guard lock(mutex_);
      if (stopping_) {
        break;
      }
      if (!pending_windows_.empty()) {
        last_tick_time_ = now;
        has_last_tick_ = true;
        // A window coalesces requests until delivery. Retry failed posts on the next paced tick.
        std::erase_if(pending_windows_, [&](const PendingRequest& entry) {
          return backend_.post_vsync_message(entry.window, vsync_message_, entry.token);
        });
      }
    }
  }
  if (timer_handle != nullptr) {
    CloseHandle(timer_handle);
  }
}

void Win32VsyncPacer::WaitForFallbackDuration(double seconds, HANDLE timer_handle, HANDLE shutdown_event) noexcept {
  if (seconds <= 0.0) {
    return;
  }
  if (timer_handle != nullptr) {
    constexpr double kTicksPerSecond = 10'000'000.0;
    const auto relative_ticks = std::max<LONGLONG>(1, static_cast<LONGLONG>(std::llround(seconds * kTicksPerSecond)));
    LARGE_INTEGER due_time{};
    due_time.QuadPart = -relative_ticks;
    if (SetWaitableTimer(timer_handle, &due_time, 0, nullptr, nullptr, FALSE) != FALSE) {
      if (shutdown_event != nullptr) {
        const HANDLE handles[2]{shutdown_event, timer_handle};
        HUXERUI_DISCARD(WaitForMultipleObjects(2, handles, FALSE, INFINITE));
      } else {
        HUXERUI_DISCARD(WaitForSingleObject(timer_handle, INFINITE));
      }
      HUXERUI_DISCARD(CancelWaitableTimer(timer_handle));
      return;
    }
  }
  std::unique_lock lock(mutex_);
  const auto duration = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
      std::chrono::duration<double>(seconds));
  cv_.wait_for(lock, duration, [this] { return stopping_; });
}

} // namespace huxerui::detail
