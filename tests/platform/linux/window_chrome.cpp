#include "linux_internal.h"
#include "runtime_test_support.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>
#include <utility>
#include <vector>

#include "application/single_instance_internal.h"
#include "macros_internal.h"

namespace huxerui::test {

TEST_CASE("LinuxResizeEdgesUseWiderCornersWithoutConsumingNearbyControls") {
  using Edge = detail::LinuxResizeEdge;
  const Size viewport{800.0F, 600.0F};
  const std::pair<Point, Edge> cases[] = {
      {{14.0F, 14.0F}, Edge::NorthWest},
      {{400.0F, 10.0F}, Edge::North},
      {{786.0F, 14.0F}, Edge::NorthEast},
      {{790.0F, 300.0F}, Edge::East},
      {{786.0F, 586.0F}, Edge::SouthEast},
      {{400.0F, 590.0F}, Edge::South},
      {{14.0F, 586.0F}, Edge::SouthWest},
      {{10.0F, 300.0F}, Edge::West},
      {{0.0F, 0.0F}, Edge::NorthWest},
      {{800.0F, 600.0F}, Edge::SouthEast},
  };
  for (const auto& [point, edge] : cases) {
    CAPTURE(point.x, point.y);
    REQUIRE(detail::ResolveLinuxResizeEdge(point, viewport, false) == edge);
  }
  const Point interior[] = {
      {400.0F, 300.0F}, {10.01F, 300.0F}, {789.99F, 300.0F},
      {400.0F, 10.01F}, {400.0F, 589.99F}, {14.01F, 14.0F}, {14.0F, 14.01F},
      {785.99F, 586.0F}, {786.0F, 585.99F},
  };
  for (const Point point : interior) {
    CAPTURE(point.x, point.y);
    REQUIRE_FALSE(detail::ResolveLinuxResizeEdge(point, viewport, false));
  }
  const auto title_bar = detail::ResolveLinuxTitleBarMetrics(40.0F, viewport, false);
  for (int index = 0; index < 3; ++index) {
    const Point caption_center{
        viewport.width - detail::kLinuxCaptionButtonWidth * (static_cast<float>(index) + 0.5F),
        title_bar.height * 0.5F,
    };
    REQUIRE_FALSE(detail::ResolveLinuxResizeEdge(caption_center, viewport, false));
  }
}

TEST_CASE("LinuxResizeEdgesRejectDisabledAndInvalidGeometry") {
  const Size viewport{800.0F, 600.0F};
  const float nan = std::numeric_limits<float>::quiet_NaN();
  const float infinity = std::numeric_limits<float>::infinity();
  REQUIRE_FALSE(detail::ResolveLinuxResizeEdge({0.0F, 0.0F}, viewport, true));
  const Point invalid_points[] = {
      {-0.01F, 300.0F}, {800.01F, 300.0F}, {400.0F, -0.01F}, {400.0F, 600.01F},
      {nan, 0.0F}, {0.0F, nan}, {infinity, 0.0F}, {0.0F, infinity},
      {-infinity, 0.0F}, {0.0F, -infinity},
  };
  for (const Point point : invalid_points) {
    CAPTURE(point.x, point.y);
    REQUIRE_FALSE(detail::ResolveLinuxResizeEdge(point, viewport, false));
  }
  const Size invalid_sizes[] = {
      {0.0F, 600.0F}, {800.0F, 0.0F}, {-1.0F, 600.0F}, {800.0F, -1.0F},
      {nan, 600.0F}, {800.0F, nan}, {infinity, 600.0F}, {800.0F, infinity},
  };
  for (const Size size : invalid_sizes) {
    CAPTURE(size.width, size.height);
    REQUIRE_FALSE(detail::ResolveLinuxResizeEdge({0.0F, 0.0F}, size, false));
  }
}

TEST_CASE("LinuxResizeEdgesChooseNearestSideWhenSmallWindowZonesOverlap") {
  using Edge = detail::LinuxResizeEdge;
  REQUIRE(detail::ResolveLinuxResizeEdge({9.0F, 9.0F}, {20.0F, 20.0F}, false) == Edge::NorthWest);
  REQUIRE(detail::ResolveLinuxResizeEdge({11.0F, 9.0F}, {20.0F, 20.0F}, false) == Edge::NorthEast);
  REQUIRE(detail::ResolveLinuxResizeEdge({9.0F, 11.0F}, {20.0F, 20.0F}, false) == Edge::SouthWest);
  REQUIRE(detail::ResolveLinuxResizeEdge({11.0F, 11.0F}, {20.0F, 20.0F}, false) == Edge::SouthEast);
  REQUIRE(detail::ResolveLinuxResizeEdge({10.0F, 10.0F}, {20.0F, 20.0F}, false) == Edge::NorthWest);
  REQUIRE(detail::ResolveLinuxResizeEdge({9.0F, 50.0F}, {20.0F, 100.0F}, false) == Edge::West);
  REQUIRE(detail::ResolveLinuxResizeEdge({11.0F, 50.0F}, {20.0F, 100.0F}, false) == Edge::East);
  REQUIRE(detail::ResolveLinuxResizeEdge({50.0F, 9.0F}, {100.0F, 20.0F}, false) == Edge::North);
  REQUIRE(detail::ResolveLinuxResizeEdge({50.0F, 11.0F}, {100.0F, 20.0F}, false) == Edge::South);
  REQUIRE(detail::ResolveLinuxResizeEdge({1.0F, 1.0F}, {1.0F, 1.0F}, false) == Edge::SouthEast);
}

TEST_CASE("LinuxResizeEdgesMapToMatchingPointerCursors") {
  using Edge = detail::LinuxResizeEdge;
  REQUIRE(detail::LinuxResizePointerCursor(Edge::North) == PointerCursorKind::ResizeVertical);
  REQUIRE(detail::LinuxResizePointerCursor(Edge::South) == PointerCursorKind::ResizeVertical);
  REQUIRE(detail::LinuxResizePointerCursor(Edge::East) == PointerCursorKind::ResizeHorizontal);
  REQUIRE(detail::LinuxResizePointerCursor(Edge::West) == PointerCursorKind::ResizeHorizontal);
  REQUIRE(detail::LinuxResizePointerCursor(Edge::NorthEast) == PointerCursorKind::ResizeNorthEastSouthWest);
  REQUIRE(detail::LinuxResizePointerCursor(Edge::SouthWest) == PointerCursorKind::ResizeNorthEastSouthWest);
  REQUIRE(detail::LinuxResizePointerCursor(Edge::NorthWest) == PointerCursorKind::ResizeNorthWestSouthEast);
  REQUIRE(detail::LinuxResizePointerCursor(Edge::SouthEast) == PointerCursorKind::ResizeNorthWestSouthEast);
}

TEST_CASE("LinuxTitleBarMetricsResolvePreferredHeightAndReserveControls") {
  const WindowTitleBarMetrics preferred = detail::ResolveLinuxTitleBarMetrics(40.0F, {320.0F, 200.0F}, false);
  REQUIRE(preferred.height == 40.0F);
  REQUIRE(preferred.left_inset == 0.0F);
  REQUIRE(preferred.right_inset == 3.0F * detail::kLinuxCaptionButtonWidth);
  REQUIRE_FALSE(preferred.maximized);

  const WindowTitleBarMetrics floored = detail::ResolveLinuxTitleBarMetrics(12.0F, {320.0F, 200.0F}, false);
  REQUIRE(floored.height == detail::kLinuxMinTitleBarHeight);

  const WindowTitleBarMetrics constrained = detail::ResolveLinuxTitleBarMetrics(40.0F, {100.0F, 20.0F}, false);
  REQUIRE(constrained.height == 20.0F);
  REQUIRE(constrained.right_inset == 100.0F);

  const WindowTitleBarMetrics maximized = detail::ResolveLinuxTitleBarMetrics(40.0F, {320.0F, 200.0F}, true);
  REQUIRE(maximized.maximized);

  const WindowTitleBarMetrics non_finite =
      detail::ResolveLinuxTitleBarMetrics(std::numeric_limits<float>::quiet_NaN(), {320.0F, 200.0F}, false);
  REQUIRE(non_finite.height == detail::kLinuxMinTitleBarHeight);
}

TEST_CASE("LinuxApplicationLifecycleIncludesMinimizedToplevelState") {
  REQUIRE(
      detail::ResolveLinuxApplicationLifecycleState(true, true, false) == ApplicationLifecycleState::Active
  );
  REQUIRE(
      detail::ResolveLinuxApplicationLifecycleState(true, false, false) == ApplicationLifecycleState::Inactive
  );
  REQUIRE(
      detail::ResolveLinuxApplicationLifecycleState(true, true, true) == ApplicationLifecycleState::Background
  );
  REQUIRE(
      detail::ResolveLinuxApplicationLifecycleState(false, true, false) == ApplicationLifecycleState::Background
  );
}

TEST_CASE("LinuxKeyTrackingBalancesInputMethodFilteringAndRepeat") {
  detail::LinuxKeyTracker keys;
  REQUIRE(keys.Press(38, false) == (detail::LinuxKeyPressResult{true, false}));
  REQUIRE(keys.Press(38, false) == (detail::LinuxKeyPressResult{true, true}));
  REQUIRE(keys.Release(38, false));

  REQUIRE(keys.Press(39, true) == (detail::LinuxKeyPressResult{}));
  REQUIRE_FALSE(keys.Release(39, false));
  REQUIRE(keys.Press(39, false) == (detail::LinuxKeyPressResult{true, false}));
  keys.Reset();
  REQUIRE(keys.Press(39, false) == (detail::LinuxKeyPressResult{true, false}));
}

TEST_CASE("LinuxDisplayInfoNormalizesIdentifiersNamesAndFractionalScale") {
  const DisplayInfo primary = detail::ResolveLinuxDisplayInfo(
      "DP-1", "Dell U2723QE", "U2723QE", {0.0F, 0.0F, 2560.0F, 1440.0F}, 1.5, 2, 0, true);
  REQUIRE(primary.id == "DP-1");
  REQUIRE(primary.name == "Dell U2723QE");
  REQUIRE((primary.bounds == Rect{0.0F, 0.0F, 2560.0F, 1440.0F}));
  REQUIRE((primary.work_area == primary.bounds));
  REQUIRE(primary.scale_factor == 1.5F);
  REQUIRE(primary.is_primary);

  const DisplayInfo model_fallback = detail::ResolveLinuxDisplayInfo(
      "HDMI-1", "", "LG UltraFine", {2560.0F, 0.0F, 1920.0F, 1080.0F}, 0.0, 2, 1, false);
  REQUIRE(model_fallback.id == "HDMI-1");
  REQUIRE(model_fallback.name == "LG UltraFine");
  REQUIRE(model_fallback.scale_factor == 2.0F);
  REQUIRE_FALSE(model_fallback.is_primary);

  const DisplayInfo index_fallback = detail::ResolveLinuxDisplayInfo(
      "", "", "", {0.0F, 0.0F, -10.0F, 800.0F}, std::numeric_limits<double>::quiet_NaN(), 0, 2, false);
  REQUIRE(index_fallback.id == "display-2");
  REQUIRE(index_fallback.name == "display-2");
  REQUIRE((index_fallback.bounds == Rect{0.0F, 0.0F, 0.0F, 800.0F}));
  REQUIRE(index_fallback.scale_factor == 1.0F);
}

TEST_CASE("LinuxWindowPixelSizeClampsRoundingAndCeilingToAtLeastOnePixel") {
  REQUIRE((detail::ResolveLinuxWindowPixelSize({800.4F, 600.6F}) == std::pair{800, 601}));
  REQUIRE((detail::ResolveLinuxWindowPixelSize({0.1F, 0.2F}) == std::pair{1, 1}));
  REQUIRE((detail::ResolveLinuxMinimumPixelSize({320.1F, 240.0F}) == std::pair{321, 240}));
  REQUIRE((detail::ResolveLinuxMinimumPixelSize({0.1F, 0.0F}) == std::pair{1, 1}));
}

TEST_CASE("PosixSingleInstancePathsAndRelativeArgumentNormalization") {
  const detail::PosixSingleInstancePaths trimmed =
      detail::ResolvePosixSingleInstancePaths("/tmp/huxerui-dir///", 1000, "0123456789abcdef");
  REQUIRE(trimmed.lock_path == "/tmp/huxerui-dir/hui-1000-0123456789abcdef.lock");
  REQUIRE(trimmed.socket_path == "/tmp/huxerui-dir/hui-1000-0123456789abcdef.sock");

  const detail::PosixSingleInstancePaths empty_fallback =
      detail::ResolvePosixSingleInstancePaths("", 1000, "0123456789abcdef");
  REQUIRE(empty_fallback.lock_path == "/tmp/hui-1000-0123456789abcdef.lock");
  REQUIRE(empty_fallback.socket_path == "/tmp/hui-1000-0123456789abcdef.sock");

  const std::string oversized_dir = "/" + std::string(sizeof(sockaddr_un::sun_path), 'a');
  const detail::PosixSingleInstancePaths long_fallback =
      detail::ResolvePosixSingleInstancePaths(oversized_dir, 1000, "0123456789abcdef");
  REQUIRE(long_fallback.socket_path == "/tmp/hui-1000-0123456789abcdef.sock");

  const std::filesystem::path temp_dir =
      std::filesystem::temp_directory_path() /
      ("huxerui-posix-norm-" + std::to_string(static_cast<long long>(getpid())) + "-" +
       std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  REQUIRE(std::filesystem::create_directories(temp_dir));
  const std::filesystem::path file_path = temp_dir / "note.txt";
  std::ofstream(file_path, std::ios::binary) << "data";
  struct Cleanup {
    std::filesystem::path previous;
    std::filesystem::path directory;
    ~Cleanup() {
      std::error_code error;
      std::filesystem::current_path(previous, error);
      std::filesystem::remove_all(directory, error);
    }
  } cleanup{std::filesystem::current_path(), temp_dir};
  std::filesystem::current_path(temp_dir);

  const std::vector<std::string> inputs{"note.txt", "missing.txt", "huxerui://open/42"};
  const std::vector<std::string> normalized = detail::NormalizePosixForwardedArguments(inputs);
  REQUIRE(normalized.size() == 3);
  REQUIRE(std::filesystem::path(normalized[0]).is_absolute());
  REQUIRE(std::filesystem::equivalent(std::filesystem::path(normalized[0]), file_path));
  REQUIRE(normalized[1] == "missing.txt");
  REQUIRE(normalized[2] == "huxerui://open/42");
}

TEST_CASE("PosixSingleInstanceHostAcquiresForwardsRejectsMalformedAndPromotesOnExit") {
  static std::atomic<std::uint64_t> sequence = 0;
  const std::string unique = "linux-" + std::to_string(static_cast<long long>(getpid())) + "-" +
                             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
                             std::to_string(sequence.fetch_add(1));
  const detail::PosixSingleInstancePaths paths = detail::ResolvePosixSingleInstancePaths(
      "/tmp", static_cast<std::uint32_t>(geteuid()),
      detail::FormatSingleInstanceHash(detail::HashSingleInstanceIdentity(unique)));

  // Leave a stale socket file on disk to verify primary startup cleans it up before binding.
  { std::ofstream stale(paths.socket_path, std::ios::binary); }

  detail::PosixSingleInstanceHost primary;
  REQUIRE(primary.AcquireOrForward(paths, {}) == detail::PosixSingleInstanceAcquireResult::Primary);
  REQUIRE(primary.ServerFd() >= 0);

  const auto drain_one = [&](std::vector<detail::SingleInstanceMessage>& out) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    while (out.empty() && std::chrono::steady_clock::now() < deadline) {
      pollfd pfd{.fd = primary.ServerFd(), .events = POLLIN, .revents = 0};
      if (poll(&pfd, 1, 50) > 0) {
        auto batches = primary.DrainPendingConnections();
        out.insert(out.end(), std::make_move_iterator(batches.begin()), std::make_move_iterator(batches.end()));
      }
    }
  };

  // Forward an empty argument list (ordinary secondary launch -> LaunchActivation).
  detail::PosixSingleInstanceAcquireResult empty_result = detail::PosixSingleInstanceAcquireResult::Failed;
  std::thread empty_sender([&] {
    detail::PosixSingleInstanceHost secondary;
    empty_result = secondary.AcquireOrForward(paths, {}, "launch-token", std::chrono::milliseconds(1500));
  });
  std::vector<detail::SingleInstanceMessage> empty_received;
  drain_one(empty_received);
  empty_sender.join();
  REQUIRE(empty_result == detail::PosixSingleInstanceAcquireResult::Forwarded);
  REQUIRE(empty_received.size() == 1);
  REQUIRE(empty_received[0].arguments.empty());
  REQUIRE(empty_received[0].activation_token == "launch-token");

  // Malformed client payload must receive ACK 0 without producing a batch or breaking subsequent forwards.
  std::byte malformed_ack{1};
  std::thread malformed_client([&] {
    const int client = socket(AF_UNIX, SOCK_STREAM, 0);
    if (client < 0) return;
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    std::memcpy(address.sun_path, paths.socket_path.data(), paths.socket_path.size());
    if (connect(client, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0) {
      const unsigned char bad_frame[] = {10, 0, 0, 0, 1, 0, 0, 0, 2, 0, 0, 0, 0xFF, 0xFE};
      HUXERUI_DISCARD(write(client, bad_frame, sizeof(bad_frame)));
      HUXERUI_DISCARD(read(client, &malformed_ack, 1));
    }
    close(client);
  });
  {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
    while (std::chrono::steady_clock::now() < deadline) {
      pollfd pfd{.fd = primary.ServerFd(), .events = POLLIN, .revents = 0};
      if (poll(&pfd, 1, 50) > 0) {
        REQUIRE(primary.DrainPendingConnections().empty());
        break;
      }
    }
  }
  malformed_client.join();
  REQUIRE(malformed_ack == std::byte{0});

  const std::vector<std::string> forwarded_args{"huxerui://open/42"};
  detail::PosixSingleInstanceAcquireResult secondary_result = detail::PosixSingleInstanceAcquireResult::Failed;
  std::thread secondary_thread([&] {
    detail::PosixSingleInstanceHost secondary;
    secondary_result = secondary.AcquireOrForward(paths, forwarded_args, "url-token", std::chrono::milliseconds(1500));
  });
  std::vector<detail::SingleInstanceMessage> received;
  drain_one(received);
  secondary_thread.join();
  REQUIRE(secondary_result == detail::PosixSingleInstanceAcquireResult::Forwarded);
  REQUIRE(received.size() == 1);
  REQUIRE(received[0].arguments == forwarded_args);
  REQUIRE(received[0].activation_token == "url-token");

  // An older primary rejects the extended count before dispatching any arguments.
  const auto packet = detail::EncodeSingleInstanceArguments(forwarded_args, "retry-token");
  REQUIRE(packet);
  std::thread retry_sender([&] {
    detail::PosixSingleInstanceHost secondary;
    secondary_result = secondary.AcquireOrForward(paths, forwarded_args, "retry-token");
  });
  pollfd incoming{.fd = primary.ServerFd(), .events = POLLIN, .revents = 0};
  bool rejected = false;
  if (poll(&incoming, 1, 1500) > 0) {
    const int client = accept(primary.ServerFd(), nullptr, nullptr);
    if (client >= 0) {
      std::vector<std::byte> bytes(4 + packet->size());
      const std::byte nack{0};
      rejected = recv(client, bytes.data(), bytes.size(), MSG_WAITALL) == static_cast<ssize_t>(bytes.size()) &&
                 bytes[7] == std::byte{0x80} && send(client, &nack, 1, MSG_NOSIGNAL) == 1;
      close(client);
    }
  }
  received.clear();
  drain_one(received);
  retry_sender.join();
  REQUIRE(rejected);
  REQUIRE(secondary_result == detail::PosixSingleInstanceAcquireResult::Forwarded);
  REQUIRE(received.size() == 1);
  REQUIRE(received[0].arguments == forwarded_args);
  REQUIRE(received[0].activation_token.empty());

  // Primary exiting while a secondary is retrying should smoothly promote the secondary to Primary.
  detail::PosixSingleInstanceAcquireResult promoted_result = detail::PosixSingleInstanceAcquireResult::Failed;
  detail::PosixSingleInstanceHost promoted;
  std::thread promoter([&] {
    promoted_result = promoted.AcquireOrForward(paths, {}, {}, std::chrono::milliseconds(1500));
  });
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  primary.Release();
  promoter.join();
  REQUIRE(promoted_result == detail::PosixSingleInstanceAcquireResult::Primary);
  promoted.Release();
  unlink(paths.lock_path.c_str());
}

} // namespace huxerui::test
