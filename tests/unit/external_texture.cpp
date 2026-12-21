#include <catch2/catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <future>
#include <limits>
#include <memory>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <utility>

#include <huxerui/external_texture.h>

#include "external_texture_test_support.h"

namespace huxerui::test {
namespace {

static_assert(!std::is_copy_constructible_v<ExternalTexture>);
static_assert(!std::is_copy_assignable_v<ExternalTexture>);
static_assert(!std::is_copy_constructible_v<ExternalTexture::FrameSubscription>);
static_assert(!std::is_copy_assignable_v<ExternalTexture::FrameSubscription>);
static_assert(std::is_nothrow_move_constructible_v<ExternalTexture::FrameSubscription>);
static_assert(std::is_nothrow_move_assignable_v<ExternalTexture::FrameSubscription>);

TEST_CASE("ExternalTextureHasStableSharedIdentity") {
  const auto texture = std::make_shared<ExternalTextureTestTexture>(Size{640.0F, 480.0F});
  const std::shared_ptr<ExternalTexture> copy = texture;
  const std::shared_ptr<ExternalTexture> other = MakeTestExternalTexture({640.0F, 480.0F});

  REQUIRE(texture->IntrinsicSize() == Size{640.0F, 480.0F});
  REQUIRE(copy == texture);
  REQUIRE(other != texture);
}

TEST_CASE("ExternalTextureRequiresPositiveFiniteIntrinsicSize") {
  REQUIRE_THROWS_AS(std::make_shared<ExternalTextureTestTexture>(Size{0.0F, 480.0F}), std::invalid_argument);
  REQUIRE_THROWS_AS(std::make_shared<ExternalTextureTestTexture>(Size{640.0F, -1.0F}), std::invalid_argument);
  REQUIRE_THROWS_AS(
      std::make_shared<ExternalTextureTestTexture>(Size{std::numeric_limits<float>::infinity(), 480.0F}),
      std::invalid_argument
  );
}

TEST_CASE("Frame subscriptions observe future publications without retaining or activating the texture") {
  ExternalTexture::FrameSubscription retained;
  std::weak_ptr<ExternalTexture> weak;
  int calls = 0;
  int replaced = 0;
  {
    auto texture = std::make_shared<ExternalTextureTestTexture>(Size{1, 1});
    weak = texture;
    const ExternalTexture& source = *texture;
    REQUIRE_THROWS_AS(source.SubscribeFrameAvailable({}), std::invalid_argument);
    texture->PublishFrame();
    auto first = source.SubscribeFrameAvailable([&] { ++calls; });
    REQUIRE(calls == 0);
    REQUIRE(source.Revision() == 1);
    REQUIRE_FALSE(source.IsActive());

    auto moved = std::move(first);
    first.Cancel();
    retained = source.SubscribeFrameAvailable([&] { ++replaced; });
    retained = std::move(moved);
    {
      auto scoped = source.SubscribeFrameAvailable([&] { ++calls; });
      texture->PublishFrame();
      REQUIRE(calls == 2);
    }
    texture->PublishFrame();
    REQUIRE(calls == 3);
    REQUIRE(replaced == 0);
  }
  REQUIRE(weak.expired());
  retained.Cancel();
  retained.Cancel();
}

TEST_CASE("Frame handlers can cancel, subscribe and publish again during delivery") {
  ExternalTextureTestTexture texture({1, 1});
  ExternalTexture::FrameSubscription self;
  ExternalTexture::FrameSubscription next;
  int original_calls = 0;
  int new_calls = 0;
  int other_calls = 0;
  std::uint64_t revision = 0;
  self = texture.SubscribeFrameAvailable([&] {
    if (++original_calls != 1) return;
    self.Cancel();
    next = texture.SubscribeFrameAvailable([&] {
      ++new_calls;
      revision = texture.Revision();
    });
    texture.PublishFrame();
  });
  auto failing = texture.SubscribeFrameAvailable([] { throw std::runtime_error("consumer failed"); });
  auto other = texture.SubscribeFrameAvailable([&] { ++other_calls; });
  texture.PublishFrame();
  REQUIRE(original_calls == 1);
  REQUIRE(new_calls == 1);
  REQUIRE(revision == 2);
  REQUIRE(other_calls == 2);
}

#if !defined(__EMSCRIPTEN__)
TEST_CASE("Canceling during publication skips pending handlers and lets an in-flight handler finish") {
  using namespace std::chrono_literals;
  ExternalTextureTestTexture texture({1, 1});
  std::promise<std::thread::id> entered;
  auto started = entered.get_future();
  std::promise<void> resume;
  auto ready = resume.get_future();
  std::atomic<int> calls = 0;
  std::atomic<int> pending_calls = 0;
  bool resumed = false;
  auto resource = std::make_shared<int>(42);
  std::weak_ptr<int> weak = resource;
  auto running = texture.SubscribeFrameAvailable([&, resource = std::move(resource)] {
    if (++calls != 1) return;
    entered.set_value(std::this_thread::get_id());
    resumed = ready.wait_for(5s) == std::future_status::ready && *resource == 42;
  });
  auto pending = texture.SubscribeFrameAvailable([&] { ++pending_calls; });
  std::thread publisher([&] { texture.PublishFrame(); });
  const auto publisher_id = publisher.get_id();
  const bool started_on_publisher = started.wait_for(5s) == std::future_status::ready && started.get() == publisher_id;

  // The first publisher still holds the callback. A second publication must already see the cancellation.
  running.Cancel();
  pending.Cancel();
  texture.PublishFrame();
  resume.set_value();
  publisher.join();
  REQUIRE(started_on_publisher);
  REQUIRE(resumed);
  REQUIRE(weak.expired());
  REQUIRE(calls.load() == 1);
  REQUIRE(pending_calls.load() == 0);
  REQUIRE(texture.Revision() == 2);
}
#endif

} // namespace
} // namespace huxerui::test
