#include <catch2/catch_amalgamated.hpp>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include "io/http_internal.h"
#include "linux_http_internal.h"
#include "macros_internal.h"

namespace huxerui::test {

namespace {

using namespace std::chrono_literals;

Bytes BytesFromString(std::string_view value) {
  Bytes bytes;
  bytes.reserve(value.size());
  for (const char character : value) {
    bytes.push_back(static_cast<std::byte>(character));
  }
  return bytes;
}

void CloseSocket(int socket) noexcept {
  if (socket >= 0) {
    close(socket);
  }
}

void SendAll(int socket, std::string_view data) noexcept {
  while (!data.empty()) {
    const ssize_t sent = send(socket, data.data(), data.size(), MSG_NOSIGNAL);
    if (sent <= 0) {
      return;
    }
    data.remove_prefix(static_cast<std::size_t>(sent));
  }
}

void SendResponse(
    int socket, int status, std::string_view phrase, const std::vector<HttpHeader>& headers, std::string_view body
) noexcept {
  std::string response = "HTTP/1.1 " + std::to_string(status) + " " + std::string(phrase) + "\r\n";
  for (const HttpHeader& header : headers) {
    response += header.name + ": " + header.value + "\r\n";
  }
  response += "Content-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n";
  response.append(body);
  SendAll(socket, response);
}

std::string LowerAscii(std::string value) {
  for (char& character : value) {
    if (character >= 'A' && character <= 'Z') {
      character = static_cast<char>(character + ('a' - 'A'));
    }
  }
  return value;
}

std::size_t RequestContentLength(std::string_view headers) {
  std::size_t line_begin = 0;
  while (line_begin < headers.size()) {
    const std::size_t line_end = headers.find("\r\n", line_begin);
    const std::string_view line = headers.substr(line_begin, line_end - line_begin);
    const std::size_t colon = line.find(':');
    if (colon != std::string_view::npos && LowerAscii(std::string(line.substr(0, colon))) == "content-length") {
      std::size_t value_begin = colon + 1;
      while (value_begin < line.size() && line[value_begin] == ' ') {
        ++value_begin;
      }
      return static_cast<std::size_t>(std::stoull(std::string(line.substr(value_begin))));
    }
    if (line_end == std::string_view::npos) {
      break;
    }
    line_begin = line_end + 2;
  }
  return 0;
}

std::string ReadRequest(int socket) {
  std::string request;
  char buffer[4096];
  std::size_t expected_size = 0;
  while (expected_size == 0 || request.size() < expected_size) {
    const ssize_t received = recv(socket, buffer, sizeof(buffer), 0);
    if (received <= 0) {
      break;
    }
    request.append(buffer, static_cast<std::size_t>(received));
    if (expected_size == 0) {
      const std::size_t header_end = request.find("\r\n\r\n");
      if (header_end != std::string::npos) {
        expected_size = header_end + 4 + RequestContentLength(std::string_view(request).substr(0, header_end));
      }
    }
  }
  return request;
}

class LoopbackHttpServer final {
public:
  using Handler = std::function<void(int, const std::string&)>;

  explicit LoopbackHttpServer(std::vector<Handler> handlers) : handlers_(std::move(handlers)) {
    listen_socket_ = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (listen_socket_ < 0) {
      throw std::system_error(errno, std::generic_category(), "could not create loopback HTTP socket");
    }

    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    if (bind(listen_socket_, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
      const int error = errno;
      CloseSocket(std::exchange(listen_socket_, -1));
      throw std::system_error(error, std::generic_category(), "could not bind loopback HTTP socket");
    }
    socklen_t address_size = sizeof(address);
    if (getsockname(listen_socket_, reinterpret_cast<sockaddr*>(&address), &address_size) != 0 ||
        listen(listen_socket_, static_cast<int>(handlers_.size())) != 0) {
      const int error = errno;
      CloseSocket(std::exchange(listen_socket_, -1));
      throw std::system_error(error, std::generic_category(), "could not listen on loopback HTTP socket");
    }
    port_ = ntohs(address.sin_port);
    thread_ = std::thread([this] { Run(); });
  }

  LoopbackHttpServer(const LoopbackHttpServer&) = delete;
  LoopbackHttpServer& operator=(const LoopbackHttpServer&) = delete;

  ~LoopbackHttpServer() {
    stopping_ = true;
    if (listen_socket_ >= 0) {
      shutdown(listen_socket_, SHUT_RDWR);
    }
    if (thread_.joinable()) {
      thread_.join();
    }
    CloseSocket(std::exchange(listen_socket_, -1));
  }

  [[nodiscard]] std::string Url(std::string_view path) const {
    return "http://127.0.0.1:" + std::to_string(port_) + std::string(path);
  }

  [[nodiscard]] std::uint16_t Port() const noexcept {
    return port_;
  }

  [[nodiscard]] std::size_t RequestCount() const {
    std::scoped_lock lock(mutex_);
    return requests_.size();
  }

  [[nodiscard]] bool WaitForRequests(std::size_t count, std::chrono::milliseconds timeout = 2s) {
    std::unique_lock lock(mutex_);
    return condition_.wait_for(lock, timeout, [this, count] { return requests_.size() >= count || failure_; }) &&
           requests_.size() >= count;
  }

  [[nodiscard]] std::string Request(std::size_t index) const {
    std::scoped_lock lock(mutex_);
    if (failure_) {
      std::rethrow_exception(failure_);
    }
    return requests_.at(index);
  }

private:
  void Run() noexcept {
    try {
      for (const Handler& handler : handlers_) {
        int client = -1;
        do {
          client = accept4(listen_socket_, nullptr, nullptr, SOCK_CLOEXEC);
        } while (client < 0 && errno == EINTR);
        if (client < 0) {
          if (stopping_) {
            return;
          }
          throw std::system_error(errno, std::generic_category(), "could not accept loopback HTTP request");
        }
        const std::string request = ReadRequest(client);
        {
          std::lock_guard lock(mutex_);
          requests_.push_back(request);
        }
        condition_.notify_all();
        try {
          handler(client, request);
        } catch (...) {
          CloseSocket(client);
          throw;
        }
        CloseSocket(client);
      }
    } catch (...) {
      {
        std::lock_guard lock(mutex_);
        failure_ = std::current_exception();
      }
      condition_.notify_all();
    }
  }

  int listen_socket_ = -1;
  std::uint16_t port_ = 0;
  std::vector<Handler> handlers_;
  std::thread thread_;
  std::atomic<bool> stopping_ = false;
  mutable std::mutex mutex_;
  std::condition_variable condition_;
  std::vector<std::string> requests_;
  std::exception_ptr failure_;
};

struct PendingRequest {
  std::future<HttpResult<HttpResponse>> result;
  std::shared_ptr<detail::HttpTransportOperation> operation;
};

PendingRequest StartRequest(
    const std::shared_ptr<detail::HttpTransport>& transport, HttpRequest request,
    std::function<void()> terminal_observer = {}
) {
  struct State {
    void RequestRead() {
      std::shared_ptr<detail::HttpTransportOperation> current;
      {
        std::scoped_lock lock(mutex);
        if (operation) {
          current = operation;
        } else {
          read_pending = true;
        }
      }
      if (current) {
        current->RequestRead();
      }
    }

    void SetOperation(std::shared_ptr<detail::HttpTransportOperation> value) {
      bool request_read = false;
      {
        std::scoped_lock lock(mutex);
        operation = std::move(value);
        request_read = read_pending;
      }
      if (request_read) {
        operation->RequestRead();
      }
    }

    void Complete(HttpResult<HttpResponse> result) {
      if (terminal_observer) {
        terminal_observer();
      }
      bool publish = false;
      {
        std::scoped_lock lock(mutex);
        if (!finished) {
          finished = true;
          publish = true;
        }
      }
      if (publish) {
        promise.set_value(std::move(result));
      }
    }

    std::function<void()> terminal_observer;
    std::mutex mutex;
    std::promise<HttpResult<HttpResponse>> promise;
    std::shared_ptr<detail::HttpTransportOperation> operation;
    std::optional<detail::HttpTransportResponse> response;
    Bytes body;
    bool read_pending = false;
    bool finished = false;
  };

  auto state = std::make_shared<State>();
  state->terminal_observer = std::move(terminal_observer);
  std::future<HttpResult<HttpResponse>> future = state->promise.get_future();
  detail::HttpTransportCallbacks callbacks{
      .response = [state](detail::HttpTransportResponse response) {
        {
          std::scoped_lock lock(state->mutex);
          state->response.emplace(std::move(response));
        }
        state->RequestRead();
      },
      .body = [state](Bytes body) {
        {
          std::scoped_lock lock(state->mutex);
          state->body.insert(state->body.end(), body.begin(), body.end());
        }
        state->RequestRead();
      },
      .complete = [state] {
        detail::HttpTransportResponse metadata;
        Bytes body;
        {
          std::scoped_lock lock(state->mutex);
          metadata = std::move(*state->response);
          body = std::move(state->body);
        }
        state->Complete(HttpResult<HttpResponse>(HttpResponse{
            .url = std::move(metadata.url),
            .status_code = metadata.status_code,
            .headers = std::move(metadata.headers),
            .body = std::move(body),
        }));
      },
      .error = [state](HttpError error) { state->Complete(HttpResult<HttpResponse>(std::move(error))); },
  };
  auto operation = transport->Start(std::move(request), false, std::move(callbacks));
  state->SetOperation(operation);
  return {std::move(future), std::move(operation)};
}

std::uint16_t ClosedLoopbackPort() {
  const int socket_handle = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (socket_handle < 0) {
    throw std::system_error(errno, std::generic_category(), "could not create closed-port socket");
  }
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  address.sin_port = 0;
  if (bind(socket_handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
    const int error = errno;
    CloseSocket(socket_handle);
    throw std::system_error(error, std::generic_category(), "could not reserve closed loopback port");
  }
  socklen_t address_size = sizeof(address);
  if (getsockname(socket_handle, reinterpret_cast<sockaddr*>(&address), &address_size) != 0) {
    const int error = errno;
    CloseSocket(socket_handle);
    throw std::system_error(error, std::generic_category(), "could not read closed loopback port");
  }
  CloseSocket(socket_handle);
  return ntohs(address.sin_port);
}

std::string JoinedHeaderValues(const HttpResponse& response, std::string_view requested_name) {
  std::string result;
  for (const HttpHeader& header : response.headers) {
    if (LowerAscii(header.name) == LowerAscii(std::string(requested_name))) {
      result += header.value;
    }
  }
  return result;
}

} // namespace

TEST_CASE("Linux HTTP transport preserves buffered requests and responses") {
  const std::string response_body{'r', 'e', 'p', 'l', 'y', '\0', static_cast<char>(0xFF), 'b', 'y', 't', 'e', 's'};
  LoopbackHttpServer server({[&response_body](int socket, const std::string&) {
    SendResponse(socket, 201, "Created", {{"X-Repeat", "first"}, {"X-Repeat", "second"}}, response_body);
  }});
  const std::shared_ptr<detail::HttpTransport> transport = detail::CreateLinuxHttpTransport();
  const std::string request_body("payload\0bytes", 13);
  PendingRequest pending = StartRequest(
      transport,
      {
          .url = server.Url("/items"),
          .method = HttpMethod::Post,
          .headers = {{"Content-Type", "application/octet-stream"}, {"X-Trace", "first"}, {"X-Trace", "second"}},
          .body = BytesFromString(request_body),
          .timeout = 2s,
      });

  REQUIRE(pending.result.wait_for(2s) == std::future_status::ready);
  HttpResult<HttpResponse> result = pending.result.get();
  REQUIRE(result.Succeeded());
  const HttpResponse& response = result.Value();
  REQUIRE(response.status_code == 201);
  REQUIRE(response.url == server.Url("/items"));
  REQUIRE(response.body == BytesFromString(response_body));
  const std::string repeated_values = JoinedHeaderValues(response, "X-Repeat");
  REQUIRE(repeated_values.find("first") != std::string::npos);
  REQUIRE(repeated_values.find("second") != std::string::npos);

  REQUIRE(server.WaitForRequests(1));
  const std::string wire_request = server.Request(0);
  REQUIRE(wire_request.starts_with("POST /items HTTP/1.1\r\n"));
  REQUIRE(wire_request.find("X-Trace: first") != std::string::npos);
  REQUIRE(wire_request.find("second") != std::string::npos);
  REQUIRE(wire_request.ends_with(request_body));
}

TEST_CASE("Linux HTTP transport follows redirects and returns HTTP error statuses as responses") {
  LoopbackHttpServer server({
      [](int socket, const std::string&) { SendResponse(socket, 302, "Found", {{"Location", "/missing"}}, {}); },
      [](int socket, const std::string&) { SendResponse(socket, 404, "Not Found", {}, "missing"); },
  });
  const std::shared_ptr<detail::HttpTransport> transport = detail::CreateLinuxHttpTransport();
  PendingRequest pending = StartRequest(transport, {.url = server.Url("/redirect"), .timeout = 2s});

  REQUIRE(pending.result.wait_for(2s) == std::future_status::ready);
  HttpResult<HttpResponse> result = pending.result.get();
  REQUIRE(result.Succeeded());
  REQUIRE(result.Value().status_code == 404);
  REQUIRE(result.Value().url == server.Url("/missing"));
  REQUIRE(result.Value().body == BytesFromString("missing"));
  REQUIRE(server.WaitForRequests(2));
  REQUIRE(server.Request(0).starts_with("GET /redirect HTTP/1.1\r\n"));
  REQUIRE(server.Request(1).starts_with("GET /missing HTTP/1.1\r\n"));
}

TEST_CASE("Linux HTTP transport maps connection failures") {
  const std::shared_ptr<detail::HttpTransport> transport = detail::CreateLinuxHttpTransport();
  PendingRequest pending = StartRequest(
      transport,
      {
          .url = "http://127.0.0.1:" + std::to_string(ClosedLoopbackPort()) + "/unavailable",
          .timeout = 2s,
      });

  REQUIRE(pending.result.wait_for(2s) == std::future_status::ready);
  HttpResult<HttpResponse> result = pending.result.get();
  REQUIRE_FALSE(result.Succeeded());
  REQUIRE(result.Error().code == HttpErrorCode::Transport);
}

TEST_CASE("Linux HTTP transport enforces the complete request timeout") {
  LoopbackHttpServer server({[](int socket, const std::string&) {
    std::this_thread::sleep_for(200ms);
    SendResponse(socket, 200, "OK", {}, "late");
  }});
  const std::shared_ptr<detail::HttpTransport> transport = detail::CreateLinuxHttpTransport();
  PendingRequest pending = StartRequest(transport, {.url = server.Url("/slow"), .timeout = 20ms});

  REQUIRE(pending.result.wait_for(2s) == std::future_status::ready);
  HttpResult<HttpResponse> result = pending.result.get();
  REQUIRE_FALSE(result.Succeeded());
  REQUIRE(result.Error().code == HttpErrorCode::Timeout);
}

TEST_CASE("Linux HTTP transport suppresses completion after cancellation") {
  std::promise<void> release_response;
  const auto released = release_response.get_future().share();
  LoopbackHttpServer server({
      [released](int socket, const std::string&) {
        if (released.wait_for(2s) != std::future_status::ready) {
          throw std::runtime_error("HuxerUI test did not release the canceled response");
        }
        SendResponse(socket, 200, "OK", {}, "late");
      },
      [](int socket, const std::string&) { SendResponse(socket, 200, "OK", {}, "barrier"); },
  });
  auto transport = detail::CreateLinuxHttpTransport();
  auto completions = std::make_shared<std::atomic<int>>(0);
  PendingRequest canceled = StartRequest(
      transport, {.url = server.Url("/cancel"), .timeout = 2s}, [completions] { ++*completions; }
  );
  REQUIRE(server.WaitForRequests(1));
  canceled.operation->Cancel();
  release_response.set_value();

  PendingRequest barrier = StartRequest(transport, {.url = server.Url("/barrier"), .timeout = 2s});
  REQUIRE(barrier.result.wait_for(2s) == std::future_status::ready);
  REQUIRE(barrier.result.get().Succeeded());
  transport.reset();
  REQUIRE(completions->load() == 0);
}

TEST_CASE("Linux HTTP transport resolves cancellation and completion races once") {
  for (int iteration = 0; iteration < 20; ++iteration) {
    CAPTURE(iteration);
    std::promise<void> release_response;
    const auto released = release_response.get_future().share();
    LoopbackHttpServer server({[released](int socket, const std::string&) {
      if (released.wait_for(2s) != std::future_status::ready) {
        throw std::runtime_error("HuxerUI test did not release the racing response");
      }
      SendResponse(socket, 200, "OK", {}, "done");
    }});
    auto transport = detail::CreateLinuxHttpTransport();
    auto completions = std::make_shared<std::atomic<int>>(0);
    PendingRequest pending = StartRequest(
        transport, {.url = server.Url("/race"), .timeout = 2s}, [completions] { ++*completions; }
    );
    REQUIRE(server.WaitForRequests(1));

    std::jthread cancel_thread([operation = pending.operation, released] {
      if (released.wait_for(2s) == std::future_status::ready) {
        operation->Cancel();
      }
    });
    release_response.set_value();
    cancel_thread.join();
    transport.reset();
    REQUIRE(completions->load() <= 1);
    if (completions->load() == 1) {
      REQUIRE(pending.result.wait_for(0s) == std::future_status::ready);
      const auto result = pending.result.get();
      REQUIRE(result.Succeeded());
      REQUIRE(result.Value().body == BytesFromString("done"));
    }
  }
}

TEST_CASE("Destroying Linux HTTP transport cancels active requests and joins its network thread") {
  std::promise<void> release_response;
  const auto released = release_response.get_future().share();
  LoopbackHttpServer server({[released](int socket, const std::string&) {
    if (released.wait_for(2s) == std::future_status::ready) {
      SendResponse(socket, 200, "OK", {}, "late");
    }
  }});
  std::shared_ptr<detail::HttpTransport> transport = detail::CreateLinuxHttpTransport();
  auto completions = std::make_shared<std::atomic<int>>(0);
  const std::shared_ptr<detail::HttpTransportOperation> operation = transport->Start(
      {.url = server.Url("/shutdown"), .timeout = 2s},
      true,
      {
          .complete = [completions] { ++*completions; },
          .error = [completions](HttpError) { ++*completions; },
      });
  REQUIRE(server.WaitForRequests(1));

  const auto start = std::chrono::steady_clock::now();
  transport.reset();
  const auto elapsed = std::chrono::steady_clock::now() - start;
  release_response.set_value();
  REQUIRE(elapsed < 2s);
  REQUIRE(completions->load() == 0);
  HUXERUI_UNUSED(operation);
}

namespace {

class ScopedEnvVar final {
public:
  ScopedEnvVar(std::string name, std::string value) : name_(std::move(name)) {
    if (const char* existing = std::getenv(name_.c_str()); existing != nullptr) {
      had_previous_ = true;
      previous_ = existing;
    }
    setenv(name_.c_str(), value.c_str(), 1);
  }

  ~ScopedEnvVar() {
    if (had_previous_) {
      setenv(name_.c_str(), previous_.c_str(), 1);
    } else {
      unsetenv(name_.c_str());
    }
  }

  ScopedEnvVar(const ScopedEnvVar&) = delete;
  ScopedEnvVar& operator=(const ScopedEnvVar&) = delete;

private:
  std::string name_;
  std::string previous_;
  bool had_previous_ = false;
};

class LoopbackSocks5Server final {
public:
  LoopbackSocks5Server() {
    listen_socket_ = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (listen_socket_ < 0) {
      throw std::system_error(errno, std::generic_category(), "could not create SOCKS5 loopback socket");
    }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    if (bind(listen_socket_, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
      const int error = errno;
      CloseSocket(std::exchange(listen_socket_, -1));
      throw std::system_error(error, std::generic_category(), "could not bind SOCKS5 loopback socket");
    }
    socklen_t address_size = sizeof(address);
    if (getsockname(listen_socket_, reinterpret_cast<sockaddr*>(&address), &address_size) != 0 ||
        listen(listen_socket_, 4) != 0) {
      const int error = errno;
      CloseSocket(std::exchange(listen_socket_, -1));
      throw std::system_error(error, std::generic_category(), "could not listen on SOCKS5 loopback socket");
    }
    port_ = ntohs(address.sin_port);
    thread_ = std::thread([this] { Run(); });
  }

  ~LoopbackSocks5Server() {
    stopping_ = true;
    if (listen_socket_ >= 0) {
      shutdown(listen_socket_, SHUT_RDWR);
    }
    if (thread_.joinable()) {
      thread_.join();
    }
    CloseSocket(std::exchange(listen_socket_, -1));
  }

  LoopbackSocks5Server(const LoopbackSocks5Server&) = delete;
  LoopbackSocks5Server& operator=(const LoopbackSocks5Server&) = delete;

  [[nodiscard]] std::string ProxyUrl() const {
    return "socks5://127.0.0.1:" + std::to_string(port_);
  }

  [[nodiscard]] int HandshakeCount() const noexcept {
    return handshakes_.load();
  }

private:
  static bool RecvExact(int socket, std::uint8_t* buffer, std::size_t length) noexcept {
    while (length != 0) {
      const ssize_t received = recv(socket, buffer, length, 0);
      if (received <= 0) {
        return false;
      }
      buffer += received;
      length -= static_cast<std::size_t>(received);
    }
    return true;
  }

  static bool SendExact(int socket, const std::uint8_t* buffer, std::size_t length) noexcept {
    while (length != 0) {
      const ssize_t sent = send(socket, buffer, length, MSG_NOSIGNAL);
      if (sent <= 0) {
        return false;
      }
      buffer += sent;
      length -= static_cast<std::size_t>(sent);
    }
    return true;
  }

  void Run() noexcept {
    int client = -1;
    do {
      client = accept4(listen_socket_, nullptr, nullptr, SOCK_CLOEXEC);
    } while (client < 0 && errno == EINTR);
    if (client < 0) {
      return;
    }

    std::uint8_t greeting[2]{};
    if (!RecvExact(client, greeting, 2) || greeting[0] != 0x05) {
      CloseSocket(client);
      return;
    }
    std::vector<std::uint8_t> methods(greeting[1]);
    if (!methods.empty() && !RecvExact(client, methods.data(), methods.size())) {
      CloseSocket(client);
      return;
    }
    const std::uint8_t auth_reply[2]{0x05, 0x00};
    if (!SendExact(client, auth_reply, 2)) {
      CloseSocket(client);
      return;
    }

    std::uint8_t header[4]{};
    if (!RecvExact(client, header, 4) || header[0] != 0x05 || header[1] != 0x01) {
      CloseSocket(client);
      return;
    }
    sockaddr_in target{};
    target.sin_family = AF_INET;
    if (header[3] == 0x01) {
      std::uint8_t ipv4[4]{};
      if (!RecvExact(client, ipv4, 4)) {
        CloseSocket(client);
        return;
      }
      std::memcpy(&target.sin_addr.s_addr, ipv4, 4);
    } else if (header[3] == 0x03) {
      std::uint8_t len = 0;
      if (!RecvExact(client, &len, 1)) {
        CloseSocket(client);
        return;
      }
      std::vector<std::uint8_t> host(len);
      if (!RecvExact(client, host.data(), host.size())) {
        CloseSocket(client);
        return;
      }
      target.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    } else {
      CloseSocket(client);
      return;
    }
    std::uint8_t port_bytes[2]{};
    if (!RecvExact(client, port_bytes, 2)) {
      CloseSocket(client);
      return;
    }
    target.sin_port = htons(static_cast<std::uint16_t>((port_bytes[0] << 8) | port_bytes[1]));

    int upstream = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (upstream < 0 || connect(upstream, reinterpret_cast<const sockaddr*>(&target), sizeof(target)) != 0) {
      CloseSocket(upstream);
      CloseSocket(client);
      return;
    }
    ++handshakes_;
    const std::uint8_t reply[10]{0x05, 0x00, 0x00, 0x01, 127, 0, 0, 1, port_bytes[0], port_bytes[1]};
    if (!SendExact(client, reply, sizeof(reply))) {
      CloseSocket(upstream);
      CloseSocket(client);
      return;
    }

    std::thread client_to_upstream([client, upstream] {
      std::uint8_t buffer[4096];
      while (true) {
        const ssize_t received = recv(client, buffer, sizeof(buffer), 0);
        if (received <= 0) {
          shutdown(upstream, SHUT_WR);
          return;
        }
        if (!SendExact(upstream, buffer, static_cast<std::size_t>(received))) {
          return;
        }
      }
    });
    std::uint8_t buffer[4096];
    while (true) {
      const ssize_t received = recv(upstream, buffer, sizeof(buffer), 0);
      if (received <= 0) {
        shutdown(client, SHUT_WR);
        break;
      }
      if (!SendExact(client, buffer, static_cast<std::size_t>(received))) {
        break;
      }
    }
    client_to_upstream.join();
    CloseSocket(upstream);
    CloseSocket(client);
  }

  int listen_socket_ = -1;
  std::uint16_t port_ = 0;
  std::thread thread_;
  std::atomic<bool> stopping_ = false;
  std::atomic<int> handshakes_ = 0;
};

} // namespace

TEST_CASE("Linux HTTP transport supports custom WebDAV methods with XML bodies") {
  const std::string propfind_body =
      R"(<?xml version="1.0" encoding="utf-8"?><D:propfind xmlns:D="DAV:"><D:allprop/></D:propfind>)";
  const std::string multistatus_body =
      R"(<?xml version="1.0" encoding="utf-8"?><D:multistatus xmlns:D="DAV:"/>)";
  LoopbackHttpServer server({
      [&multistatus_body](int socket, const std::string&) {
        SendResponse(socket, 207, "Multi-Status", {{"Content-Type", "application/xml"}}, multistatus_body);
      },
      [](int socket, const std::string&) { SendResponse(socket, 201, "Created", {}, {}); },
  });
  const std::shared_ptr<detail::HttpTransport> transport = detail::CreateLinuxHttpTransport();

  PendingRequest propfind = StartRequest(
      transport,
      {
          .url = server.Url("/dav/"),
          .headers = {{"Depth", "1"}, {"Content-Type", "application/xml"}},
          .body = BytesFromString(propfind_body),
          .timeout = 2s,
          .custom_method = "PROPFIND",
      });
  REQUIRE(propfind.result.wait_for(2s) == std::future_status::ready);
  const HttpResult<HttpResponse> propfind_result = propfind.result.get();
  REQUIRE(propfind_result.Succeeded());
  REQUIRE(propfind_result.Value().status_code == 207);
  REQUIRE(propfind_result.Value().body == BytesFromString(multistatus_body));

  PendingRequest mkcol = StartRequest(
      transport,
      {
          .url = server.Url("/dav/new-folder"),
          .timeout = 2s,
          .custom_method = "MKCOL",
      });
  REQUIRE(mkcol.result.wait_for(2s) == std::future_status::ready);
  const HttpResult<HttpResponse> mkcol_result = mkcol.result.get();
  REQUIRE(mkcol_result.Succeeded());
  REQUIRE(mkcol_result.Value().status_code == 201);

  REQUIRE(server.WaitForRequests(2));
  REQUIRE(server.Request(0).starts_with("PROPFIND /dav/ HTTP/1.1\r\n"));
  REQUIRE(server.Request(0).find("Depth: 1\r\n") != std::string::npos);
  REQUIRE(server.Request(0).ends_with(propfind_body));
  REQUIRE(server.Request(1).starts_with("MKCOL /dav/new-folder HTTP/1.1\r\n"));
}

TEST_CASE("Linux HTTP transport returns 3xx responses directly when redirects are Manual") {
  LoopbackHttpServer server({
      [](int socket, const std::string&) {
        SendResponse(socket, 302, "Found", {{"Location", "/next"}}, "redirect-body");
      },
  });
  const std::shared_ptr<detail::HttpTransport> transport = detail::CreateLinuxHttpTransport();
  PendingRequest pending = StartRequest(
      transport,
      {
          .url = server.Url("/manual"),
          .timeout = 2s,
          .redirect_policy = HttpRedirectPolicy::Manual,
      });

  REQUIRE(pending.result.wait_for(2s) == std::future_status::ready);
  const HttpResult<HttpResponse> result = pending.result.get();
  REQUIRE(result.Succeeded());
  REQUIRE(result.Value().status_code == 302);
  REQUIRE(result.Value().url == server.Url("/manual"));
  REQUIRE(JoinedHeaderValues(result.Value(), "Location") == "/next");
  REQUIRE(result.Value().body == BytesFromString("redirect-body"));
  REQUIRE(server.WaitForRequests(1));
  REQUIRE(server.RequestCount() == 1);
}

TEST_CASE("Linux HTTP transport strips credentials and blocks bodies on cross-origin redirects") {
  LoopbackHttpServer target_server({
      [](int socket, const std::string&) { SendResponse(socket, 200, "OK", {}, "cross-origin-ok"); },
  });
  LoopbackHttpServer origin_server({
      [&target_server](int socket, const std::string&) {
        SendResponse(socket, 302, "Found", {{"Location", target_server.Url("/dest")}}, {});
      },
      [&target_server](int socket, const std::string&) {
        SendResponse(socket, 307, "Temporary Redirect", {{"Location", target_server.Url("/upload")}}, {});
      },
      [&target_server](int socket, const std::string&) {
        SendResponse(socket, 302, "Found", {{"Location", target_server.Url("/blocked")}}, {});
      },
  });
  const std::shared_ptr<detail::HttpTransport> transport = detail::CreateLinuxHttpTransport();

  PendingRequest follow = StartRequest(
      transport,
      {
          .url = origin_server.Url("/start"),
          .headers = {{"Authorization", "Bearer top-secret"}, {"Cookie", "sid=123"}, {"X-Keep", "yes"}},
          .timeout = 2s,
          .redirect_policy = HttpRedirectPolicy::Follow,
      });
  REQUIRE(follow.result.wait_for(2s) == std::future_status::ready);
  const HttpResult<HttpResponse> follow_result = follow.result.get();
  REQUIRE(follow_result.Succeeded());
  REQUIRE(follow_result.Value().status_code == 200);
  REQUIRE(follow_result.Value().url == target_server.Url("/dest"));
  REQUIRE(origin_server.WaitForRequests(1));
  REQUIRE(target_server.WaitForRequests(1));
  REQUIRE(origin_server.Request(0).find("Authorization: Bearer top-secret") != std::string::npos);
  REQUIRE(origin_server.Request(0).find("Cookie: sid=123") != std::string::npos);
  REQUIRE(target_server.Request(0).find("Authorization") == std::string::npos);
  REQUIRE(target_server.Request(0).find("top-secret") == std::string::npos);
  REQUIRE(target_server.Request(0).find("Cookie") == std::string::npos);
  REQUIRE(target_server.Request(0).find("X-Keep: yes") != std::string::npos);

  PendingRequest cross_body = StartRequest(
      transport,
      {
          .url = origin_server.Url("/upload-redirect"),
          .headers = {{"Authorization", "Bearer top-secret"}},
          .body = BytesFromString("<D:propfind/>"),
          .timeout = 2s,
          .custom_method = "PROPFIND",
          .redirect_policy = HttpRedirectPolicy::Follow,
      });
  REQUIRE(cross_body.result.wait_for(2s) == std::future_status::ready);
  const HttpResult<HttpResponse> cross_body_result = cross_body.result.get();
  REQUIRE_FALSE(cross_body_result.Succeeded());
  REQUIRE(cross_body_result.Error().code == HttpErrorCode::Transport);

  PendingRequest same_origin_only = StartRequest(
      transport,
      {
          .url = origin_server.Url("/same-origin-only"),
          .timeout = 2s,
          .redirect_policy = HttpRedirectPolicy::FollowSameOriginOnly,
      });
  REQUIRE(same_origin_only.result.wait_for(2s) == std::future_status::ready);
  const HttpResult<HttpResponse> same_origin_result = same_origin_only.result.get();
  REQUIRE_FALSE(same_origin_result.Succeeded());
  REQUIRE(same_origin_result.Error().code == HttpErrorCode::Transport);
  REQUIRE(target_server.RequestCount() == 1);
}

TEST_CASE("Linux HTTP transport preserves method, body, and credentials on same-origin redirects") {
  const std::string xml = R"(<D:propfind xmlns:D="DAV:"/>)";
  LoopbackHttpServer server({
      [](int socket, const std::string&) { SendResponse(socket, 301, "Moved Permanently", {{"Location", "/dav/"}}, {}); },
      [](int socket, const std::string&) { SendResponse(socket, 207, "Multi-Status", {}, "<D:multistatus/>"); },
  });
  const std::shared_ptr<detail::HttpTransport> transport = detail::CreateLinuxHttpTransport();
  PendingRequest pending = StartRequest(
      transport,
      {
          .url = server.Url("/dav"),
          .headers = {{"Authorization", "Bearer same-origin-token"}, {"Depth", "1"}},
          .body = BytesFromString(xml),
          .timeout = 2s,
          .custom_method = "PROPFIND",
          .redirect_policy = HttpRedirectPolicy::FollowSameOriginOnly,
      });

  REQUIRE(pending.result.wait_for(2s) == std::future_status::ready);
  const HttpResult<HttpResponse> result = pending.result.get();
  REQUIRE(result.Succeeded());
  REQUIRE(result.Value().status_code == 207);
  REQUIRE(result.Value().url == server.Url("/dav/"));
  REQUIRE(server.WaitForRequests(2));
  REQUIRE(server.Request(0).starts_with("PROPFIND /dav HTTP/1.1\r\n"));
  REQUIRE(server.Request(1).starts_with("PROPFIND /dav/ HTTP/1.1\r\n"));
  REQUIRE(server.Request(1).find("Authorization: Bearer same-origin-token") != std::string::npos);
  REQUIRE(server.Request(1).ends_with(xml));
}

TEST_CASE("Linux HTTP transport honors Direct, HTTP proxy, and SOCKS5 proxy modes") {
  LoopbackHttpServer target_server({
      [](int socket, const std::string&) { SendResponse(socket, 200, "OK", {}, "direct-ok"); },
      [](int socket, const std::string&) { SendResponse(socket, 200, "OK", {}, "socks5-ok"); },
  });
  LoopbackHttpServer http_proxy_server({
      [](int socket, const std::string&) { SendResponse(socket, 200, "OK", {}, "proxied-http-ok"); },
  });
  LoopbackSocks5Server socks5_server;

  const std::string dead_proxy = "http://127.0.0.1:" + std::to_string(ClosedLoopbackPort());
  ScopedEnvVar env_lower("http_proxy", dead_proxy);
  ScopedEnvVar env_upper("HTTP_PROXY", dead_proxy);

  const std::shared_ptr<detail::HttpTransport> transport = detail::CreateLinuxHttpTransport();

  PendingRequest direct = StartRequest(
      transport,
      {
          .url = target_server.Url("/direct"),
          .timeout = 2s,
          .proxy_mode = HttpProxyMode::Direct,
      });
  REQUIRE(direct.result.wait_for(2s) == std::future_status::ready);
  const HttpResult<HttpResponse> direct_result = direct.result.get();
  REQUIRE(direct_result.Succeeded());
  REQUIRE(direct_result.Value().body == BytesFromString("direct-ok"));

  PendingRequest via_http_proxy = StartRequest(
      transport,
      {
          .url = "http://example.invalid/proxied",
          .timeout = 2s,
          .proxy_mode = HttpProxyMode::Custom,
          .proxy_url = "http://127.0.0.1:" + std::to_string(http_proxy_server.Port()),
      });
  REQUIRE(via_http_proxy.result.wait_for(2s) == std::future_status::ready);
  const HttpResult<HttpResponse> http_proxy_result = via_http_proxy.result.get();
  REQUIRE(http_proxy_result.Succeeded());
  REQUIRE(http_proxy_result.Value().body == BytesFromString("proxied-http-ok"));
  REQUIRE(http_proxy_server.WaitForRequests(1));
  REQUIRE(http_proxy_server.Request(0).starts_with("GET http://example.invalid/proxied HTTP/1.1\r\n"));

  PendingRequest via_socks5 = StartRequest(
      transport,
      {
          .url = target_server.Url("/via-socks5"),
          .timeout = 2s,
          .proxy_mode = HttpProxyMode::Custom,
          .proxy_url = socks5_server.ProxyUrl(),
      });
  REQUIRE(via_socks5.result.wait_for(2s) == std::future_status::ready);
  const HttpResult<HttpResponse> socks5_result = via_socks5.result.get();
  REQUIRE(socks5_result.Succeeded());
  REQUIRE(socks5_result.Value().body == BytesFromString("socks5-ok"));
  REQUIRE(socks5_server.HandshakeCount() == 1);
}

} // namespace huxerui::test
