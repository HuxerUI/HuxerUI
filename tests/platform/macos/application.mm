#import <AppKit/AppKit.h>

#include <catch2/catch_amalgamated.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <sys/un.h>
#include <thread>
#include <unistd.h>
#include <variant>
#include <vector>

#include "application/single_instance_internal.h"
#include "macos_application_internal.h"
#include "macros_internal.h"

namespace huxerui::test {

namespace {

NSURL* MakeActivationTemporaryDirectory() {
  NSString* name = [@"huxerui-mac-activation-tests-" stringByAppendingString:NSUUID.UUID.UUIDString];
  return [NSURL fileURLWithPath:[NSTemporaryDirectory() stringByAppendingPathComponent:name] isDirectory:YES];
}

} // namespace

TEST_CASE("MacGestureDefaultsUseTheSystemDoubleClickInterval") {
  const GestureSettings settings = detail::MacGestureDefaults();

  REQUIRE(settings.multi_tap_interval.count() == Catch::Approx([NSEvent doubleClickInterval]));
}

TEST_CASE("MacApplicationActivationPreservesOrderedUrlsAndFileCapabilities") {
  @autoreleasepool {
    NSURL* directory = MakeActivationTemporaryDirectory();
    REQUIRE([NSFileManager.defaultManager createDirectoryAtURL:directory
                                   withIntermediateDirectories:YES
                                                    attributes:nil
                                                         error:nil]);
    NSURL* first_file = [directory URLByAppendingPathComponent:@"first.txt"];
    NSURL* second_file = [directory URLByAppendingPathComponent:@"第二.txt"];
    NSURL* third_file = [directory URLByAppendingPathComponent:@"third.txt"];
    REQUIRE([@"first" writeToURL:first_file atomically:YES encoding:NSUTF8StringEncoding error:nil]);
    REQUIRE([@"second" writeToURL:second_file atomically:YES encoding:NSUTF8StringEncoding error:nil]);
    REQUIRE([@"third" writeToURL:third_file atomically:YES encoding:NSUTF8StringEncoding error:nil]);

    NSURL* first_url = [NSURL URLWithString:@"huxerui-example://documents/%E6%B5%8B%E8%AF%95"];
    NSURL* second_url = [NSURL URLWithString:@"huxerui-example://documents/42"];
    std::optional<std::vector<ApplicationActivation>> activations =
        detail::DecodeMacApplicationActivations(@[ first_file, second_file, first_url, second_url, third_file ]);
    REQUIRE(activations.has_value());
    REQUIRE(activations->size() == 4);

    const FileActivation& first_files = std::get<FileActivation>((*activations)[0]);
    REQUIRE(first_files.files.size() == 2);
    REQUIRE(first_files.files[0].Name() == "first.txt");
    REQUIRE(first_files.files[1].Name() == "第二.txt");
    REQUIRE(
        std::get<UrlActivation>((*activations)[1]).url.ToString() ==
        "huxerui-example://documents/%E6%B5%8B%E8%AF%95"
    );
    REQUIRE(std::get<UrlActivation>((*activations)[2]).url.ToString() == "huxerui-example://documents/42");
    const FileActivation& last_files = std::get<FileActivation>((*activations)[3]);
    REQUIRE(last_files.files.size() == 1);
    REQUIRE(last_files.files[0].Name() == "third.txt");

    REQUIRE([NSFileManager.defaultManager removeItemAtURL:directory error:nil]);
  }
}

TEST_CASE("MacApplicationActivationRejectsIncompleteNativeInput") {
  @autoreleasepool {
    NSURL* directory = MakeActivationTemporaryDirectory();
    REQUIRE([NSFileManager.defaultManager createDirectoryAtURL:directory
                                   withIntermediateDirectories:YES
                                                    attributes:nil
                                                         error:nil]);
    NSURL* url = [NSURL URLWithString:@"huxerui-example://documents/42"];

    REQUIRE_FALSE(detail::DecodeMacApplicationActivations(@[ url, directory ]).has_value());
    REQUIRE_FALSE(detail::DecodeMacApplicationActivations(@[ url, @"not a URL" ]).has_value());
    REQUIRE(detail::DecodeMacApplicationActivations(@[])->empty());
    REQUIRE_FALSE(detail::DecodeMacApplicationActivations(nil).has_value());

    REQUIRE([NSFileManager.defaultManager removeItemAtURL:directory error:nil]);
  }
}

TEST_CASE("MacPosixSingleInstancePathsAndRelativeArgumentNormalization") {
  const detail::PosixSingleInstancePaths trimmed =
      detail::ResolvePosixSingleInstancePaths("/tmp/huxerui-dir///", 501, "0123456789abcdef");
  REQUIRE(trimmed.lock_path == "/tmp/huxerui-dir/hui-501-0123456789abcdef.lock");
  REQUIRE(trimmed.socket_path == "/tmp/huxerui-dir/hui-501-0123456789abcdef.sock");

  const detail::PosixSingleInstancePaths empty_fallback =
      detail::ResolvePosixSingleInstancePaths("", 501, "0123456789abcdef");
  REQUIRE(empty_fallback.socket_path == "/tmp/hui-501-0123456789abcdef.sock");

  const std::string oversized_dir = "/" + std::string(sizeof(sockaddr_un::sun_path), 'a');
  const detail::PosixSingleInstancePaths long_fallback =
      detail::ResolvePosixSingleInstancePaths(oversized_dir, 501, "0123456789abcdef");
  REQUIRE(long_fallback.socket_path == "/tmp/hui-501-0123456789abcdef.sock");

  const std::filesystem::path temp_dir =
      std::filesystem::temp_directory_path() /
      ("huxerui-mac-posix-norm-" + std::to_string(static_cast<long long>(getpid())) + "-" +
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

TEST_CASE("MacPosixSingleInstanceHostAcquiresForwardsRejectsMalformedAndPromotesOnExit") {
  static std::atomic<std::uint64_t> sequence = 0;
  const std::string unique = "macos-" + std::to_string(static_cast<long long>(getpid())) + "-" +
                             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "-" +
                             std::to_string(sequence.fetch_add(1));
  const detail::PosixSingleInstancePaths paths = detail::ResolvePosixSingleInstancePaths(
      "/tmp", static_cast<std::uint32_t>(geteuid()),
      detail::FormatSingleInstanceHash(detail::HashSingleInstanceIdentity(unique)));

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

  detail::PosixSingleInstanceAcquireResult empty_result = detail::PosixSingleInstanceAcquireResult::Failed;
  std::thread empty_sender([&] {
    detail::PosixSingleInstanceHost secondary;
    empty_result = secondary.AcquireOrForward(paths, {}, {}, std::chrono::milliseconds(1500));
  });
  std::vector<detail::SingleInstanceMessage> empty_received;
  drain_one(empty_received);
  empty_sender.join();
  REQUIRE(empty_result == detail::PosixSingleInstanceAcquireResult::Forwarded);
  REQUIRE(empty_received.size() == 1);
  REQUIRE(empty_received[0].arguments.empty());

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
    secondary_result = secondary.AcquireOrForward(paths, forwarded_args, {}, std::chrono::milliseconds(1500));
  });
  std::vector<detail::SingleInstanceMessage> received;
  drain_one(received);
  secondary_thread.join();
  REQUIRE(secondary_result == detail::PosixSingleInstanceAcquireResult::Forwarded);
  REQUIRE(received.size() == 1);
  REQUIRE(received[0].arguments == forwarded_args);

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
