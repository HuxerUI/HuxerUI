#include <catch2/catch_amalgamated.hpp>

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <limits>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include <huxerui/huxerui.h>

#include "win32_application_runner.h"
#include "win32_internal.h"
#include "win32_vsync_pacer.h"

namespace huxerui::test {

namespace {

using SteadyClock = std::chrono::steady_clock;

double SteadyNowSeconds() noexcept {
  return std::chrono::duration<double>(SteadyClock::now().time_since_epoch()).count();
}

// Observe at least minimum_window to catch unpaced PostMessage spins, while tolerating transient headless DwmFlush
// stalls on CI VMs before stopping the message loop.
template <typename Predicate>
double WaitForContinuousPacingSample(std::chrono::milliseconds minimum_window, Predicate&& minimums_satisfied) {
  const SteadyClock::time_point start = SteadyClock::now();
  std::this_thread::sleep_for(minimum_window);
  constexpr auto maximum_window = std::chrono::milliseconds(2500);
  constexpr auto poll_step = std::chrono::milliseconds(25);
  while (!minimums_satisfied() && (SteadyClock::now() - start) < maximum_window) {
    std::this_thread::sleep_for(poll_step);
  }
  return std::chrono::duration<double>(SteadyClock::now() - start).count();
}

std::atomic<int>* g_canary_timer_hits = nullptr;

void CALLBACK CanaryTimerProc(HWND, UINT, UINT_PTR, DWORD) {
  if (g_canary_timer_hits != nullptr) {
    g_canary_timer_hits->fetch_add(1, std::memory_order_relaxed);
  }
}

struct ContinuousFrameModifier {
  struct Counters {
    std::atomic<int> on_frame{0};
    std::atomic<int> paint{0};
  };

  class Extension final : public NodeExtension {
  public:
    Extension(ViewNode&, const ContinuousFrameModifier& config)
        : counters_(config.counters), invalidate_paint_(config.invalidate_paint) {}

    void Update(ViewNode&, const ContinuousFrameModifier& config) {
      counters_ = config.counters;
      invalidate_paint_ = config.invalidate_paint;
    }

    FrameResult OnFrame(ViewNode&, const FrameInfo&) override {
      if (counters_ != nullptr) {
        counters_->on_frame.fetch_add(1, std::memory_order_relaxed);
      }
      if (invalidate_paint_) {
        ++frame_phase_;
        InvalidatePaint(PaintInvalidation::Foreground);
      }
      return {.needs_frame = true};
    }

    void PaintAboveContent(const ViewNode& node, PaintContext& context) const override {
      if (!invalidate_paint_) {
        return;
      }
      if (counters_ != nullptr) {
        counters_->paint.fetch_add(1, std::memory_order_relaxed);
      }
      const auto channel = static_cast<std::uint8_t>((frame_phase_ * 17U) & 0xFFU);
      const Rect bounds = node.Bounds();
      context.DrawRect({0.0F, 0.0F, bounds.width, bounds.height}, Color::Rgb(channel, 128, 200));
    }

  private:
    Counters* counters_ = nullptr;
    bool invalidate_paint_ = false;
    std::uint32_t frame_phase_ = 0;
  };

  Counters* counters = nullptr;
  bool invalidate_paint = false;

  void Configure(ModifierContext&) const {}

  bool operator==(const ContinuousFrameModifier&) const = default;
};

struct OneShotWakeModifier {
  class Extension final : public NodeExtension {
  public:
    Extension(ViewNode&, const OneShotWakeModifier& config)
        : on_frame_count_(config.on_frame_count), delay_seconds_(config.delay_seconds) {}

    void Update(ViewNode&, const OneShotWakeModifier& config) {
      on_frame_count_ = config.on_frame_count;
      delay_seconds_ = config.delay_seconds;
    }

    FrameResult OnFrame(ViewNode&, const FrameInfo&) override {
      const int count = on_frame_count_ ? on_frame_count_->fetch_add(1, std::memory_order_relaxed) + 1 : 1;
      if (count == 1) {
        return {.wake_after = delay_seconds_};
      }
      return {};
    }

  private:
    std::atomic<int>* on_frame_count_ = nullptr;
    double delay_seconds_ = 0.05;
  };

  std::atomic<int>* on_frame_count = nullptr;
  double delay_seconds = 0.05;

  void Configure(ModifierContext&) const {}

  bool operator==(const OneShotWakeModifier&) const = default;
};

ContinuousFrameModifier::Counters* g_continuous_counters = nullptr;
bool g_continuous_invalidate_paint = false;
std::atomic<int>* g_one_shot_frame_count = nullptr;
double g_one_shot_delay_seconds = 0.05;

} // namespace

#if !defined(HUXERUI_WINDOWS_7_COMPAT)
TEST_CASE("Direct Manipulation only suppresses duplicate touchpad wheels during an active gesture", "[scroll-input]") {
  detail::Win32ManipulationFrames frames;
  REQUIRE_FALSE(frames.NeedsFrame(1.0));
  frames.Contact(1.0);
  REQUIRE(frames.NeedsFrame(1.01));
  REQUIRE_FALSE(frames.SuppressWheel(IMDT_TOUCHPAD, false));
  REQUIRE_FALSE(frames.NeedsFrame(1.3));

  frames.Activate();
  REQUIRE(frames.NeedsFrame(3.0));
  REQUIRE(frames.SuppressWheel(IMDT_TOUCHPAD, false));
  REQUIRE_FALSE(frames.SuppressWheel(IMDT_TOUCHPAD, true));
  REQUIRE_FALSE(frames.SuppressWheel(IMDT_MOUSE, false));
  REQUIRE_FALSE(frames.SuppressWheel(IMDT_UNAVAILABLE, false));
  frames.Stop();
  REQUIRE_FALSE(frames.NeedsFrame(3.0));
  REQUIRE_FALSE(frames.SuppressWheel(IMDT_TOUCHPAD, false));
}
#endif

TEST_CASE("Win32VsyncPacerClampsRefreshIntervalsSafely") {
  using detail::Win32VsyncPacer;
  REQUIRE(Win32VsyncPacer::ClampRefreshIntervalSeconds(0.0) == Catch::Approx(1.0 / 60.0));
  REQUIRE(Win32VsyncPacer::ClampRefreshIntervalSeconds(-0.01) == Catch::Approx(1.0 / 60.0));
  REQUIRE(Win32VsyncPacer::ClampRefreshIntervalSeconds(std::numeric_limits<double>::quiet_NaN()) ==
          Catch::Approx(1.0 / 60.0));
  REQUIRE(Win32VsyncPacer::ClampRefreshIntervalSeconds(0.0005) == Catch::Approx(1.0 / 360.0));
  REQUIRE(Win32VsyncPacer::ClampRefreshIntervalSeconds(0.5) == Catch::Approx(1.0 / 30.0));
  REQUIRE(Win32VsyncPacer::ClampRefreshIntervalSeconds(1.0 / 144.0) == Catch::Approx(1.0 / 144.0));
}

TEST_CASE("Win32VsyncPacerFallsBackWhenDwmFlushFailsOrReturnsImmediately") {
  constexpr UINT kTestMessage = WM_APP + 40;
  const HWND fake_window = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(0x1234));

  for (const HRESULT simulated_result : {E_FAIL, S_OK}) {
    std::mutex mutex;
    std::condition_variable cv;
    std::vector<WPARAM> received_tokens;

    detail::Win32VsyncPacer pacer(
        kTestMessage,
        detail::Win32VsyncBackend{
            .flush_vsync = [simulated_result]() -> HRESULT { return simulated_result; },
            .query_refresh_interval_seconds = []() -> double { return 1.0 / 60.0; },
            .now_seconds = []() -> double { return SteadyNowSeconds(); },
            .post_vsync_message =
                [&](HWND window, UINT message, WPARAM token) -> bool {
                  REQUIRE(window == fake_window);
                  REQUIRE(message == kTestMessage);
                  {
                    std::lock_guard lock(mutex);
                    received_tokens.push_back(token);
                  }
                  cv.notify_all();
                  return true;
                },
        });

    const auto start = SteadyClock::now();
    for (WPARAM token = 1; token <= 4; ++token) {
      pacer.Request(fake_window, token, SteadyNowSeconds());
      std::unique_lock lock(mutex);
      REQUIRE(cv.wait_for(lock, std::chrono::seconds(2), [&] { return received_tokens.size() >= token; }));
    }
    const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(SteadyClock::now() - start).count();

    REQUIRE(received_tokens == std::vector<WPARAM>{1, 2, 3, 4});
    // Four 60 Hz fallback intervals must be paced rather than spinning instantaneously.
    REQUIRE(elapsed_ms >= 45);

    const auto shutdown_start = SteadyClock::now();
    pacer.Request(fake_window, 99, SteadyNowSeconds());
    pacer.Shutdown();
    const auto shutdown_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(SteadyClock::now() - shutdown_start).count();
    REQUIRE(shutdown_ms < 200);
  }
}

TEST_CASE("Win32VsyncPacerAvoidsFalseFallbackAfterLongFrameAndRespectsCancel") {
  constexpr UINT kTestMessage = WM_APP + 41;
  const HWND fake_window = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(0x5678));

  std::mutex mutex;
  std::condition_variable cv;
  std::vector<WPARAM> received_tokens;

  detail::Win32VsyncPacer pacer(
      kTestMessage,
      detail::Win32VsyncBackend{
          .flush_vsync = []() -> HRESULT { return S_OK; },
          .query_refresh_interval_seconds = []() -> double { return 1.0 / 60.0; },
          .now_seconds = []() -> double { return SteadyNowSeconds(); },
          .post_vsync_message =
              [&](HWND, UINT, WPARAM token) -> bool {
                {
                  std::lock_guard lock(mutex);
                  received_tokens.push_back(token);
                }
                cv.notify_all();
                return true;
              },
      });

  // Simulate a frame that started 16 ms ago and finished just before the real VSync arrived.
  const double started_long_ago = SteadyNowSeconds() - 0.016;
  const auto before_request = SteadyClock::now();
  pacer.Request(fake_window, 7, started_long_ago);
  {
    std::unique_lock lock(mutex);
    REQUIRE(cv.wait_for(lock, std::chrono::seconds(1), [&] { return !received_tokens.empty(); }));
  }
  const auto latency_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(SteadyClock::now() - before_request).count();
  REQUIRE(received_tokens == std::vector<WPARAM>{7});
  REQUIRE(latency_ms < 12);

  // Cancelling a pending fallback-paced request must suppress delivery.
  pacer.Request(fake_window, 8, SteadyNowSeconds());
  pacer.Cancel(fake_window);
  std::this_thread::sleep_for(std::chrono::milliseconds(35));
  {
    std::lock_guard lock(mutex);
    REQUIRE(received_tokens == std::vector<WPARAM>{7});
  }
  pacer.Shutdown();
}

TEST_CASE("Win32VsyncPacerRetriesOnlyFailedDeliveriesAndRespectsCancellation") {
  const HWND first = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(1));
  const HWND second = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(2));
  std::mutex mutex;
  std::condition_variable cv;
  std::vector<WPARAM> attempts;
  detail::Win32VsyncPacer pacer(WM_APP + 42, {
      .flush_vsync = [] { return E_FAIL; },
      .query_refresh_interval_seconds = [] { return 1.0 / 60.0; },
      .post_vsync_message = [&](HWND, UINT, WPARAM token) {
        std::lock_guard lock(mutex);
        attempts.push_back(token);
        cv.notify_one();
        if (token == 1) return std::ranges::count(attempts, token) > 1;
        return token != 3;
      },
  });
  const auto wait_for = [&](WPARAM token, int count) {
    std::unique_lock lock(mutex);
    return cv.wait_for(lock, std::chrono::seconds(2), [&] { return std::ranges::count(attempts, token) >= count; });
  };

  pacer.Request(first, 1);
  pacer.Request(second, 2);
  REQUIRE(wait_for(1, 2));
  REQUIRE(wait_for(2, 1));
  pacer.Request(first, 3);
  REQUIRE(wait_for(3, 1));
  pacer.Cancel(first);
  {
    std::lock_guard lock(mutex);
    CHECK(std::ranges::count(attempts, 1) == 2);
    CHECK(std::ranges::count(attempts, 2) == 1);
    attempts.clear();
  }
  pacer.Request(second, 4);
  REQUIRE(wait_for(4, 1));
  pacer.Shutdown();
  CHECK(attempts == std::vector<WPARAM>{4});
}

TEST_CASE("Win32WindowResumesPendingFramesAfterDisplayAndVisibilityChanges") {
  static std::optional<WindowHandle> handle;
  ContinuousFrameModifier::Counters counters;
  g_continuous_counters = &counters;
  const Application application(
      +[]() -> View {
        handle = UseWindow();
        return Spacer().With(
            Frame{.width = 120.0F, .height = 80.0F},
            ContinuousFrameModifier{.counters = g_continuous_counters, .invalidate_paint = true}
        );
      },
      AppOptions{.window = {.title = "Win32 Frame Recovery", .initial_size = {180.0F, 120.0F}},
                 .show_debug_overlay = false});

  const int exit_code = detail::RunWin32PlatformApplication(application, [&](UiThreadDispatcher post, HWND window) {
    post([&, window] {
      const auto next_tick = [window] {
        constexpr UINT vsync_message = WM_APP + 6;
        const auto deadline = SteadyClock::now() + std::chrono::seconds(2);
        MSG message{};
        while (SteadyClock::now() < deadline) {
          if (!PeekMessageW(&message, window, 0, 0, PM_REMOVE)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
          }
          if (message.message == vsync_message) return message;
          DispatchMessageW(&message);
        }
        return MSG{};
      };

      // Hold one real VSync message across the display change, then deliver it late.
      const MSG tick = next_tick();
      CHECK(tick.hwnd == window);
      CHECK(handle.has_value());
      if (tick.hwnd && handle) {
        const int before = counters.on_frame.load();
        const LPARAM size = MAKELPARAM(GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
        SendMessageW(window, WM_DISPLAYCHANGE, 32, size);
        CHECK(GetUpdateRect(window, nullptr, FALSE));
        DispatchMessageW(&tick);
        CHECK(counters.on_frame.load() == before);
        UpdateWindow(window);
        CHECK(counters.on_frame.load() > before);

        ShowWindow(window, SW_HIDE);
        CHECK(handle->LifecycleState() == WindowLifecycleState::Background);
        ShowWindow(window, SW_SHOWNA);
        CHECK(handle->LifecycleState() != WindowLifecycleState::Background);
        ShowWindow(window, SW_MINIMIZE);
        CHECK(handle->LifecycleState() == WindowLifecycleState::Background);
        ShowWindow(window, SW_RESTORE);
        CHECK(handle->LifecycleState() != WindowLifecycleState::Background);
        const int restored = counters.on_frame.load();
        const MSG resumed = next_tick();
        CHECK(resumed.hwnd == window);
        DispatchMessageW(&resumed);
        CHECK(counters.on_frame.load() > restored);

        // Simulate a pending paint whose update region disappeared while the window was inactive.
        ValidateRect(window, nullptr);
        SendMessageW(window, WM_ACTIVATE, WA_ACTIVE, 0);
        CHECK(GetUpdateRect(window, nullptr, FALSE));
        CHECK(next_tick().hwnd == window);
      }
      UseApplication().Quit();
    });
  });
  handle.reset();
  g_continuous_counters = nullptr;
  REQUIRE(exit_code == 0);
}

TEST_CASE("Win32ContinuousEmptyNeedsFramePacesToDisplayAndPreservesWmTimer") {
  ContinuousFrameModifier::Counters counters{};
  std::atomic<int> canary_hits{0};
  g_canary_timer_hits = &canary_hits;
  g_continuous_counters = &counters;
  g_continuous_invalidate_paint = false;
  UINT_PTR canary_timer = 0;
  std::thread stopper;

  const Application application(
      +[]() -> View {
        return Spacer().With(
            Frame{.width = 160.0F, .height = 120.0F},
            ContinuousFrameModifier{.counters = g_continuous_counters,
                                    .invalidate_paint = g_continuous_invalidate_paint}
        );
      },
      AppOptions{
          .window = {.title = "Win32 Empty NeedsFrame Pacing", .initial_size = {240.0F, 180.0F}},
          .show_debug_overlay = false,
      });

  std::atomic<double> elapsed_seconds{0.35};

  const int exit_code = detail::RunWin32PlatformApplication(
      application, [&](UiThreadDispatcher dispatcher, HWND) {
        canary_timer = SetTimer(nullptr, 0, 16, CanaryTimerProc);
        REQUIRE(canary_timer != 0);
        stopper = std::thread([&, dispatcher = std::move(dispatcher)] {
          const double elapsed = WaitForContinuousPacingSample(std::chrono::milliseconds(350), [&] {
            return counters.on_frame.load(std::memory_order_relaxed) >= 5 &&
                   canary_hits.load(std::memory_order_relaxed) >= 5;
          });
          elapsed_seconds.store(elapsed, std::memory_order_relaxed);
          dispatcher([&] {
            if (canary_timer != 0) {
              KillTimer(nullptr, canary_timer);
              canary_timer = 0;
            }
            UseApplication().Quit();
          });
        });
      });

  if (stopper.joinable()) {
    stopper.join();
  }
  if (canary_timer != 0) {
    KillTimer(nullptr, canary_timer);
  }
  g_canary_timer_hits = nullptr;
  g_continuous_counters = nullptr;

  const int max_expected_frames = std::max(200, static_cast<int>(std::ceil(elapsed_seconds.load() * 570.0)));
  REQUIRE(exit_code == 0);
  REQUIRE(counters.on_frame.load() >= 5);
  REQUIRE(counters.on_frame.load() <= max_expected_frames);
  REQUIRE(canary_hits.load() >= 5);
}

TEST_CASE("Win32ContinuousPaintedAnimationPreservesWmTimer") {
  ContinuousFrameModifier::Counters counters{};
  std::atomic<int> canary_hits{0};
  g_canary_timer_hits = &canary_hits;
  g_continuous_counters = &counters;
  g_continuous_invalidate_paint = true;
  UINT_PTR canary_timer = 0;
  std::thread stopper;
  std::atomic<double> elapsed_seconds{0.35};

  const Application application(
      +[]() -> View {
        return Spacer().With(
            Frame{.width = 160.0F, .height = 120.0F},
            ContinuousFrameModifier{.counters = g_continuous_counters,
                                    .invalidate_paint = g_continuous_invalidate_paint}
        );
      },
      AppOptions{
          .window = {.title = "Win32 Painted Animation Pacing", .initial_size = {240.0F, 180.0F}},
          .show_debug_overlay = false,
      });

  const int exit_code = detail::RunWin32PlatformApplication(
      application, [&](UiThreadDispatcher dispatcher, HWND) {
        canary_timer = SetTimer(nullptr, 0, 16, CanaryTimerProc);
        REQUIRE(canary_timer != 0);
        stopper = std::thread([&, dispatcher = std::move(dispatcher)] {
          const double elapsed = WaitForContinuousPacingSample(std::chrono::milliseconds(350), [&] {
            return counters.on_frame.load(std::memory_order_relaxed) >= 5 &&
                   counters.paint.load(std::memory_order_relaxed) >= 3 &&
                   canary_hits.load(std::memory_order_relaxed) >= 5;
          });
          elapsed_seconds.store(elapsed, std::memory_order_relaxed);
          dispatcher([&] {
            if (canary_timer != 0) {
              KillTimer(nullptr, canary_timer);
              canary_timer = 0;
            }
            UseApplication().Quit();
          });
        });
      });

  if (stopper.joinable()) {
    stopper.join();
  }
  if (canary_timer != 0) {
    KillTimer(nullptr, canary_timer);
  }
  g_canary_timer_hits = nullptr;
  g_continuous_counters = nullptr;

  const int max_expected_frames = std::max(200, static_cast<int>(std::ceil(elapsed_seconds.load() * 570.0)));
  REQUIRE(exit_code == 0);
  REQUIRE(counters.on_frame.load() >= 5);
  REQUIRE(counters.on_frame.load() <= max_expected_frames);
  REQUIRE(counters.paint.load() >= 3);
  REQUIRE(canary_hits.load() >= 5);
}

TEST_CASE("Win32MinimizedContinuousNeedsFrameDoesNotSpin") {
  ContinuousFrameModifier::Counters counters{};
  std::atomic<int> canary_hits{0};
  g_canary_timer_hits = &canary_hits;
  g_continuous_counters = &counters;
  g_continuous_invalidate_paint = true;
  UINT_PTR canary_timer = 0;
  std::thread stopper;
  std::atomic<double> elapsed_seconds{0.30};

  const Application application(
      +[]() -> View {
        return Spacer().With(
            Frame{.width = 160.0F, .height = 120.0F},
            ContinuousFrameModifier{.counters = g_continuous_counters,
                                    .invalidate_paint = g_continuous_invalidate_paint}
        );
      },
      AppOptions{
          .window = {.title = "Win32 Minimized Pacing", .initial_size = {240.0F, 180.0F}},
          .show_debug_overlay = false,
      });

  const int exit_code = detail::RunWin32PlatformApplication(
      application, [&](UiThreadDispatcher dispatcher, HWND window) {
        ShowWindow(window, SW_MINIMIZE);
        canary_timer = SetTimer(nullptr, 0, 16, CanaryTimerProc);
        REQUIRE(canary_timer != 0);
        stopper = std::thread([&, dispatcher = std::move(dispatcher)] {
          const double elapsed = WaitForContinuousPacingSample(std::chrono::milliseconds(300), [&] {
            return counters.on_frame.load(std::memory_order_relaxed) >= 3 &&
                   canary_hits.load(std::memory_order_relaxed) >= 4;
          });
          elapsed_seconds.store(elapsed, std::memory_order_relaxed);
          dispatcher([&] {
            if (canary_timer != 0) {
              KillTimer(nullptr, canary_timer);
              canary_timer = 0;
            }
            UseApplication().Quit();
          });
        });
      });

  if (stopper.joinable()) {
    stopper.join();
  }
  if (canary_timer != 0) {
    KillTimer(nullptr, canary_timer);
  }
  g_canary_timer_hits = nullptr;
  g_continuous_counters = nullptr;

  const int max_expected_frames = std::max(180, static_cast<int>(std::ceil(elapsed_seconds.load() * 600.0)));
  REQUIRE(exit_code == 0);
  REQUIRE(counters.on_frame.load() >= 3);
  REQUIRE(counters.on_frame.load() <= max_expected_frames);
  REQUIRE(canary_hits.load() >= 4);
}

TEST_CASE("Win32WakeAfterDeliversDelayedFrameAndReturnsToIdle") {
  std::atomic<int> on_frame_count{0};
  g_one_shot_frame_count = &on_frame_count;
  g_one_shot_delay_seconds = 0.05;
  std::thread stopper;

  const Application application(
      +[]() -> View {
        return Spacer().With(
            Frame{.width = 160.0F, .height = 120.0F},
            OneShotWakeModifier{.on_frame_count = g_one_shot_frame_count, .delay_seconds = g_one_shot_delay_seconds}
        );
      },
      AppOptions{
          .window = {.title = "Win32 WakeAfter Idle", .initial_size = {240.0F, 180.0F}},
          .show_debug_overlay = false,
      });

  const int exit_code = detail::RunWin32PlatformApplication(
      application, [&](UiThreadDispatcher dispatcher, HWND) {
        stopper = std::thread([dispatcher = std::move(dispatcher)] {
          std::this_thread::sleep_for(std::chrono::milliseconds(250));
          dispatcher([] { UseApplication().Quit(); });
        });
      });

  if (stopper.joinable()) {
    stopper.join();
  }
  g_one_shot_frame_count = nullptr;

  REQUIRE(exit_code == 0);
  REQUIRE(on_frame_count.load() >= 2);
  REQUIRE(on_frame_count.load() <= 6);
}

} // namespace huxerui::test
