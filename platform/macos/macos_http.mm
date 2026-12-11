#import <CoreFoundation/CoreFoundation.h>
#import <Foundation/Foundation.h>
#import <dispatch/dispatch.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "macos_http_internal.h"
#include "io/http_internal.h"

namespace huxerui::detail {
class MacHttpRequest;
}

// URLSession drains the input stream on its own queue. The output end requests one application chunk at a time.
@interface HuxerUIMacHttpUpload : NSObject <NSStreamDelegate> {
  huxerui::detail::HttpUploadRead read_;
  std::function<void(huxerui::IoError)> fail_;
  NSOutputStream* output_;
  huxerui::Bytes bytes_;
  std::size_t offset_;
  BOOL pending_;
  BOOL closed_;
}

- (instancetype)initWithReader:(huxerui::detail::HttpUploadRead)reader
                         error:(std::function<void(huxerui::IoError)>)error;

- (NSInputStream*)openInput;

- (void)stop;

@end

@interface HuxerUIMacHttpDelegate : NSObject <NSURLSessionDataDelegate> {
  std::weak_ptr<huxerui::detail::MacHttpRequest> request_;
}

- (instancetype)initWithRequest:(std::weak_ptr<huxerui::detail::MacHttpRequest>)request;

@end

namespace huxerui::detail {

namespace {

NSString* MakeString(std::string_view value) {
  return [[NSString alloc] initWithBytes:value.data() length:value.size() encoding:NSUTF8StringEncoding];
}

std::string MakeString(NSString* value) {
  if (value == nil) {
    return {};
  }
  NSData* data = [value dataUsingEncoding:NSUTF8StringEncoding];
  if (data == nil || data.length == 0) {
    return {};
  }
  return std::string(static_cast<const char*>(data.bytes), data.length);
}

std::string ErrorMessage(NSError* error) {
  const std::string description = MakeString(error.localizedDescription);
  return description.empty() ? "HuxerUI HTTP request failed" : "HuxerUI HTTP request failed: " + description;
}

bool EqualsAsciiCaseInsensitive(std::string_view first, std::string_view second) noexcept {
  if (first.size() != second.size()) {
    return false;
  }
  for (std::size_t index = 0; index < first.size(); ++index) {
    unsigned char left = first[index];
    unsigned char right = second[index];
    if (left >= 'A' && left <= 'Z') {
      left = static_cast<unsigned char>(left + ('a' - 'A'));
    }
    if (right >= 'A' && right <= 'Z') {
      right = static_cast<unsigned char>(right + ('a' - 'A'));
    }
    if (left != right) {
      return false;
    }
  }
  return true;
}

} // namespace

class MacHttpRequest final : public HttpTransportOperation, public std::enable_shared_from_this<MacHttpRequest> {
public:
  MacHttpRequest(HttpRequest request, HttpTransportCallbacks callbacks)
      : request_(std::move(request)), callbacks_(std::move(callbacks)) {}
  ~MacHttpRequest() override {
    Cancel();
  }

  void Start() noexcept {
    @autoreleasepool {
      try {
        NSString* url_text = MakeString(request_.url);
        NSURL* url = url_text == nil ? nil : [NSURL URLWithString:url_text];
        if (url == nil) {
          FinishError(HttpError{HttpErrorCode::Transport, "HuxerUI HTTP URL is not valid UTF-8"}, false);
          return;
        }

        const std::string resolved_method = ResolveHttpMethod(request_);
        NSString* method_name = MakeString(resolved_method);
        if (method_name == nil) {
          FinishError(HttpError{HttpErrorCode::Transport, "HuxerUI HTTP method is not valid UTF-8"}, false);
          return;
        }
        const auto buffered = HttpBodyAccess::BufferedBytes(request_.body);
        const auto* source = HttpBodyAccess::Stream(request_.body);
        {
          std::scoped_lock lock(mutex_);
          current_url_ = request_.url;
          current_method_ = resolved_method;
          has_body_ = !buffered.empty() || source;
        }

        const NSTimeInterval native_timeout = request_.timeout.has_value()
                                                    ? std::chrono::duration<double>(*request_.timeout).count()
                                                    : std::numeric_limits<NSTimeInterval>::max();
        NSMutableURLRequest* native_request = [[NSMutableURLRequest alloc]
                initWithURL:url
                cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
            timeoutInterval:native_timeout];
        native_request.HTTPMethod = method_name;
        for (const HttpHeader& header : request_.headers) {
          NSString* name = MakeString(header.name);
          NSString* value = MakeString(header.value);
          if (name == nil || value == nil) {
            FinishError(HttpError{HttpErrorCode::Transport, "HuxerUI HTTP header is not valid UTF-8"}, false);
            return;
          }
          [native_request addValue:value forHTTPHeaderField:name];
        }
        if (!buffered.empty()) {
          native_request.HTTPBody = [NSData dataWithBytes:buffered.data() length:buffered.size()];
        }

        NSURLSessionConfiguration* configuration = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        configuration.URLCache = nil;
        configuration.HTTPCookieStorage = nil;
        configuration.HTTPShouldSetCookies = NO;
        configuration.requestCachePolicy = NSURLRequestReloadIgnoringLocalCacheData;
        configuration.timeoutIntervalForRequest = native_timeout;
        configuration.timeoutIntervalForResource = native_timeout;
        if (request_.proxy.mode == HttpProxyMode::Direct) {
          configuration.connectionProxyDictionary = @{
            @"HTTPEnable" : @0,
            @"HTTPSEnable" : @0,
            @"SOCKSEnable" : @0,
            @"ProxyAutoConfigEnable" : @0,
            @"ProxyAutoDiscoveryEnable" : @0,
          };
        } else if (request_.proxy.mode == HttpProxyMode::Custom) {
          const std::optional<ParsedHttpProxy> parsed = ParseHttpProxyUrl(request_.proxy.url);
          if (!parsed.has_value()) {
            FinishError(HttpError{HttpErrorCode::Transport, "HuxerUI macOS HTTP proxy URL is invalid"}, false);
            return;
          }
          NSString* proxy_host = MakeString(parsed->host);
          if (proxy_host == nil) {
            FinishError(HttpError{HttpErrorCode::Transport, "HuxerUI macOS HTTP proxy host is not valid UTF-8"}, false);
            return;
          }
          configuration.connectionProxyDictionary = @{
            @"HTTPEnable" : @1,
            @"HTTPProxy" : proxy_host,
            @"HTTPPort" : @(parsed->port),
            @"HTTPSEnable" : @1,
            @"HTTPSProxy" : proxy_host,
            @"HTTPSPort" : @(parsed->port),
            @"SOCKSEnable" : @0,
            @"ProxyAutoConfigEnable" : @0,
            @"ProxyAutoDiscoveryEnable" : @0,
          };
        }

        std::weak_ptr<MacHttpRequest> weak = shared_from_this();
        HuxerUIMacHttpDelegate* delegate = [[HuxerUIMacHttpDelegate alloc] initWithRequest:weak];
        NSURLSession* session =
            [NSURLSession sessionWithConfiguration:configuration delegate:delegate delegateQueue:nil];
        HuxerUIMacHttpUpload* upload = nil;
        NSURLSessionDataTask* task;
        if (source) {
          if (const auto length = source->content_length; length && *length != 0) {
            [native_request setValue:MakeString(std::to_string(*length)) forHTTPHeaderField:@"Content-Length"];
          }
          upload = [[HuxerUIMacHttpUpload alloc] initWithReader:callbacks_.read_upload error:[weak](IoError error) {
            if (const auto request = weak.lock()) {
              const auto code = error.code == IoErrorCode::Timeout ? HttpErrorCode::Timeout : HttpErrorCode::Transport;
              request->FinishError({code, std::move(error.message)}, true);
            }
          }];
          task = [session uploadTaskWithStreamedRequest:native_request];
        } else {
          task = [session dataTaskWithRequest:native_request];
        }

        __strong dispatch_source_t timeout = nil;
        if (request_.timeout.has_value()) {
          const double seconds = std::chrono::duration<double>(*request_.timeout).count();
          const double maximum_seconds =
              static_cast<double>(std::numeric_limits<std::int64_t>::max()) / static_cast<double>(NSEC_PER_SEC);
          const auto nanoseconds =
              static_cast<std::int64_t>(std::min(seconds, maximum_seconds) * static_cast<double>(NSEC_PER_SEC));
          timeout =
              dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_global_queue(QOS_CLASS_UTILITY, 0));
          dispatch_source_set_timer(timeout, dispatch_time(DISPATCH_TIME_NOW, nanoseconds), DISPATCH_TIME_FOREVER, 0);
          dispatch_source_set_event_handler(timeout, ^{
            if (auto request = weak.lock()) {
              request->Timeout();
            }
          });
          dispatch_resume(timeout);
        }

        bool cancel = false;
        {
          std::scoped_lock lock(mutex_);
          if (finished_) {
            cancel = true;
          } else {
            delegate_ = delegate;
            upload_ = upload;
            session_ = session;
            task_ = task;
            timeout_ = timeout;
            [task resume];
          }
        }
        if (cancel) {
          if (timeout != nil) {
            dispatch_source_cancel(timeout);
          }
          [session invalidateAndCancel];
          return;
        }
      } catch (const std::exception& exception) {
        FinishError(HttpError{
            HttpErrorCode::Transport,
            "HuxerUI macOS HTTP request could not be started: " + std::string(exception.what()),
        }, true);
      } catch (...) {
        FinishError(HttpError{HttpErrorCode::Transport, "HuxerUI macOS HTTP request could not be started"}, true);
      }
    }
  }

  void RequestRead() override {
    std::scoped_lock lock(mutex_);
    if (finished_ || !response_published_ || !paused_for_read_) {
      return;
    }
    paused_for_read_ = false;
    [task_ resume];
  }

  void Cancel() noexcept override {
    __strong NSURLSession* session = nil;
    __strong dispatch_source_t timeout = nil;
    HuxerUIMacHttpUpload* upload = nil;
    {
      std::scoped_lock lock(mutex_);
      if (finished_) {
        return;
      }
      finished_ = true;
      callbacks_ = {};
      paused_for_read_ = false;
      session = std::exchange(session_, nil);
      task_ = nil;
      delegate_ = nil;
      upload = std::exchange(upload_, nil);
      timeout = std::exchange(timeout_, nil);
    }
    [upload stop];
    if (timeout != nil) {
      dispatch_source_cancel(timeout);
    }
    [session invalidateAndCancel];
  }

  NSURLRequest* HandleRedirect(NSHTTPURLResponse* response, NSURLRequest* new_request) noexcept {
    @autoreleasepool {
      if (request_.redirect_policy == HttpRedirectPolicy::Manual) {
        return nil;
      }

      std::string previous_url;
      std::string previous_method;
      bool had_body = false;
      bool already_stripped = false;
      {
        std::scoped_lock lock(mutex_);
        if (finished_) {
          return nil;
        }
        previous_url = current_url_;
        previous_method = current_method_;
        had_body = has_body_;
        already_stripped = credentials_stripped_;
      }

      if (response.URL != nil) {
        const std::string response_url = MakeString(response.URL.absoluteString);
        if (!response_url.empty()) {
          previous_url = response_url;
        }
      }
      const std::string target_url = new_request.URL != nil ? MakeString(new_request.URL.absoluteString) : "";
      if (!ParseHttpOrigin(target_url).has_value()) {
        FinishError(
            HttpError{HttpErrorCode::Transport, "HuxerUI macOS HTTP redirect target must use an HTTP or HTTPS URL"},
            true
        );
        return nil;
      }

      const bool cross_origin = !SameHttpOrigin(previous_url, target_url);
      if (cross_origin && request_.redirect_policy == HttpRedirectPolicy::FollowSameOriginOnly) {
        FinishError(HttpError{HttpErrorCode::Transport, "HuxerUI HTTP blocked cross-origin redirect"}, true);
        return nil;
      }

      const int status_code = static_cast<int>(response.statusCode);
      const bool preserves_body = RedirectPreservesBody(status_code, previous_method);
      if (HttpBodyAccess::Stream(request_.body) && preserves_body && had_body) {
        FinishError(HttpError{HttpErrorCode::Transport, "HuxerUI HTTP redirect requires replaying the upload"}, true);
        return nil;
      }

      const std::string next_method = RedirectMethod(status_code, previous_method);
      NSMutableURLRequest* mutable_request = [new_request mutableCopy];
      if (NSString* next_method_name = MakeString(next_method); next_method_name != nil) {
        mutable_request.HTTPMethod = next_method_name;
      }

      const bool strip_credentials = cross_origin || already_stripped;
      if (strip_credentials) {
        NSArray<NSString*>* header_keys = mutable_request.allHTTPHeaderFields.allKeys;
        for (NSString* key in header_keys) {
          if (IsSensitiveRedirectHeader(MakeString(key))) {
            [mutable_request setValue:nil forHTTPHeaderField:key];
          }
        }
      }

      if (!preserves_body && had_body) {
        mutable_request.HTTPBody = nil;
        mutable_request.HTTPBodyStream = nil;
        NSArray<NSString*>* header_keys = mutable_request.allHTTPHeaderFields.allKeys;
        for (NSString* key in header_keys) {
          if (IsRedirectBodyHeader(MakeString(key))) {
            [mutable_request setValue:nil forHTTPHeaderField:key];
          }
        }
      } else if (preserves_body && had_body && mutable_request.HTTPBody == nil &&
                 mutable_request.HTTPBodyStream == nil) {
        const auto buffered = HttpBodyAccess::BufferedBytes(request_.body);
        mutable_request.HTTPBody = [NSData dataWithBytes:buffered.data() length:buffered.size()];
      }

      {
        std::scoped_lock lock(mutex_);
        if (finished_) {
          return nil;
        }
        current_url_ = target_url;
        current_method_ = next_method;
        has_body_ = preserves_body && had_body;
        credentials_stripped_ = strip_credentials;
      }
      return mutable_request;
    }
  }

  NSInputStream* OpenUploadStream() {
    HuxerUIMacHttpUpload* upload = nil;
    {
      std::scoped_lock lock(mutex_);
      if (finished_ || !has_body_ || !upload_) {
        return nil;
      }
      if (!upload_opened_) {
        upload_opened_ = true;
        upload = upload_;
      }
    }
    if (!upload) {
      FinishError({HttpErrorCode::Transport, "HuxerUI HTTP authentication or redirect requires replaying the upload"},
                  true);
      return nil;
    }
    NSInputStream* stream = [upload openInput];
    if (!stream) {
      FinishError({HttpErrorCode::Transport, "HuxerUI HTTP upload stream could not be opened"}, true);
    }
    return stream;
  }

  bool ReceiveResponse(NSURLSessionDataTask* task, NSURLResponse* response) noexcept {
    @autoreleasepool {
      if (![response isKindOfClass:[NSHTTPURLResponse class]]) {
        FinishError(HttpError{HttpErrorCode::Transport, "HuxerUI HTTP response is invalid"}, true);
        return false;
      }
      NSHTTPURLResponse* http_response = static_cast<NSHTTPURLResponse*>(response);
      HttpTransportResponse result{
          .url = MakeString(http_response.URL.absoluteString),
          .status_code = static_cast<int>(http_response.statusCode),
          .headers = {},
          .body_size = std::nullopt,
      };
      result.headers.reserve(http_response.allHeaderFields.count);
      bool encoded = false;
      bool transfer_encoded = false;
      for (id key in http_response.allHeaderFields) {
        id value = http_response.allHeaderFields[key];
        const std::string name = MakeString([key description]);
        const std::string header_value = MakeString([value description]);
        if (EqualsAsciiCaseInsensitive(name, "Content-Encoding") && !header_value.empty()) {
          encoded = true;
        }
        if (EqualsAsciiCaseInsensitive(name, "Transfer-Encoding") && !header_value.empty()) {
          transfer_encoded = true;
        }
        result.headers.push_back({name, header_value});
      }
      bool is_head = false;
      {
        std::scoped_lock lock(mutex_);
        is_head = current_method_ == "HEAD";
      }
      if (is_head || (result.status_code >= 100 && result.status_code < 200) ||
          result.status_code == 204 || result.status_code == 304) {
        result.body_size = 0;
      } else if (!encoded && !transfer_encoded && response.expectedContentLength >= 0) {
        result.body_size = static_cast<std::uint64_t>(response.expectedContentLength);
      }

      std::function<void(HttpTransportResponse)> callback;
      {
        std::scoped_lock lock(mutex_);
        if (finished_ || response_published_) {
          return false;
        }
        response_published_ = true;
        PauseForReadLocked(task);
        callback = callbacks_.response;
      }
      if (callback) {
        callback(std::move(result));
      }
      return true;
    }
  }

  void ReceiveBody(NSURLSessionDataTask* task, NSData* data) noexcept {
    @autoreleasepool {
      if (data == nil || data.length == 0) {
        FinishError(HttpError{HttpErrorCode::Transport, "HuxerUI macOS HTTP response body is invalid"}, true);
        return;
      }
      std::function<void(Bytes)> callback;
      {
        std::scoped_lock lock(mutex_);
        if (finished_) {
          return;
        }
        PauseForReadLocked(task);
        callback = callbacks_.body;
      }
      if (callback) {
        const auto* bytes = static_cast<const std::byte*>(data.bytes);
        callback(Bytes(bytes, bytes + data.length));
      }
    }
  }

  void Upload(std::uint64_t transferred_bytes) noexcept {
    std::function<void(std::uint64_t)> callback;
    {
      std::scoped_lock lock(mutex_);
      if (!finished_ && !response_published_) {
        callback = callbacks_.upload_progress;
      }
    }
    if (callback) {
      callback(transferred_bytes);
    }
  }

  void Complete(NSError* error) noexcept {
    if (error != nil) {
      const HttpErrorCode code = error.code == NSURLErrorTimedOut ? HttpErrorCode::Timeout : HttpErrorCode::Transport;
      FinishError(HttpError{code, ErrorMessage(error)}, false);
      return;
    }
    FinishComplete();
  }

  void Timeout() noexcept {
    FinishError(HttpError{HttpErrorCode::Timeout, "HuxerUI HTTP request timed out"}, true);
  }

private:
  void PauseForReadLocked(NSURLSessionDataTask* task) {
    // In-flight delegate calls can still arrive while suspended; they share one backpressure pause.
    if (!paused_for_read_) {
      paused_for_read_ = true;
      [task suspend];
    }
  }

  void FinishComplete() noexcept {
    __strong NSURLSession* session = nil;
    __strong dispatch_source_t timeout = nil;
    HuxerUIMacHttpUpload* upload = nil;
    HttpTransportCallbacks callbacks;
    {
      std::scoped_lock lock(mutex_);
      if (finished_) {
        return;
      }
      finished_ = true;
      callbacks = std::move(callbacks_);
      paused_for_read_ = false;
      session = std::exchange(session_, nil);
      task_ = nil;
      delegate_ = nil;
      upload = std::exchange(upload_, nil);
      timeout = std::exchange(timeout_, nil);
    }
    [upload stop];
    if (timeout != nil) {
      dispatch_source_cancel(timeout);
    }
    [session finishTasksAndInvalidate];
    if (callbacks.complete) {
      callbacks.complete();
    }
  }

  void FinishError(HttpError error, bool cancel_task) noexcept {
    __strong NSURLSession* session = nil;
    __strong dispatch_source_t timeout = nil;
    HuxerUIMacHttpUpload* upload = nil;
    HttpTransportCallbacks callbacks;
    {
      std::scoped_lock lock(mutex_);
      if (finished_) {
        return;
      }
      finished_ = true;
      callbacks = std::move(callbacks_);
      paused_for_read_ = false;
      session = std::exchange(session_, nil);
      task_ = nil;
      delegate_ = nil;
      upload = std::exchange(upload_, nil);
      timeout = std::exchange(timeout_, nil);
    }
    [upload stop];
    if (timeout != nil) {
      dispatch_source_cancel(timeout);
    }
    if (cancel_task) {
      [session invalidateAndCancel];
    } else {
      [session finishTasksAndInvalidate];
    }
    if (callbacks.error) {
      callbacks.error(std::move(error));
    }
  }

  std::mutex mutex_;
  HttpRequest request_;
  HttpTransportCallbacks callbacks_;
  __strong HuxerUIMacHttpDelegate* delegate_ = nil;
  __strong NSURLSession* session_ = nil;
  HuxerUIMacHttpUpload* upload_ = nil;
  __strong NSURLSessionDataTask* task_ = nil;
  __strong dispatch_source_t timeout_ = nil;
  std::string current_url_;
  std::string current_method_;
  bool has_body_ = false;
  bool upload_opened_ = false;
  bool credentials_stripped_ = false;
  bool response_published_ = false;
  bool paused_for_read_ = false;
  bool finished_ = false;
};

namespace {

class MacHttpTransport final : public HttpTransport {
public:
  std::shared_ptr<HttpTransportOperation> Start(HttpRequest request, HttpTransportCallbacks callbacks) override {
    auto operation = std::make_shared<MacHttpRequest>(std::move(request), std::move(callbacks));
    operation->Start();
    return operation;
  }
};

} // namespace

std::shared_ptr<HttpTransport> CreateMacHttpTransport() {
  return std::make_shared<MacHttpTransport>();
}

} // namespace huxerui::detail

@implementation HuxerUIMacHttpUpload

- (instancetype)initWithReader:(huxerui::detail::HttpUploadRead)reader
                         error:(std::function<void(huxerui::IoError)>)error {
  self = [super init];
  if (self) {
    read_ = std::move(reader);
    fail_ = std::move(error);
  }
  return self;
}

- (NSInputStream*)openInput {
  CFReadStreamRef input = nullptr;
  CFWriteStreamRef output = nullptr;
  CFStreamCreateBoundPair(kCFAllocatorDefault, &input, &output, 64U * 1024U);
  NSInputStream* input_stream = CFBridgingRelease(input);
  NSOutputStream* output_stream = CFBridgingRelease(output);
  if (!input_stream || !output_stream) {
    return nil;
  }
  dispatch_async(dispatch_get_main_queue(), ^{
    if (!self->closed_) {
      self->output_ = output_stream;
      output_stream.delegate = self;
      [output_stream scheduleInRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
      [output_stream open];
    } else {
      [output_stream close];
    }
  });
  return input_stream;
}

- (void)closeOutput {
  closed_ = YES;
  output_.delegate = nil;
  [output_ removeFromRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
  [output_ close];
  output_ = nil;
  bytes_.clear();
}

- (void)stop {
  dispatch_async(dispatch_get_main_queue(), ^{
    [self closeOutput];
  });
}

- (void)finishRead:(huxerui::IoResult<huxerui::Bytes>)result {
  pending_ = NO;
  if (closed_) {
    return;
  }
  if (!result.Succeeded()) {
    [self closeOutput];
    fail_(std::move(result).Error());
  } else if (result->empty()) {
    [self closeOutput];
  } else {
    bytes_ = std::move(result).Value();
    offset_ = 0;
    [self writeAvailable];
  }
}

- (void)writeAvailable {
  if (closed_ || pending_ || !output_.hasSpaceAvailable) {
    return;
  }
  if (offset_ < bytes_.size()) {
    const NSInteger written = [output_ write:reinterpret_cast<const uint8_t*>(bytes_.data() + offset_)
                                     maxLength:bytes_.size() - offset_];
    if (written < 0) {
      [self closeOutput];
      fail_({huxerui::IoErrorCode::Io, "HuxerUI HTTP upload stream could not be written"});
    } else {
      offset_ += static_cast<std::size_t>(written);
    }
    if (closed_ || offset_ < bytes_.size() || !output_.hasSpaceAvailable) {
      return;
    }
  }
  pending_ = YES;
  __weak HuxerUIMacHttpUpload* weak = self;
  read_(64U * 1024U, [weak](huxerui::IoResult<huxerui::Bytes> result) {
    if (NSThread.isMainThread) {
      [weak finishRead:std::move(result)];
    } else {
      auto retained = std::make_shared<huxerui::IoResult<huxerui::Bytes>>(std::move(result));
      dispatch_async(dispatch_get_main_queue(), ^{
        [weak finishRead:std::move(*retained)];
      });
    }
  });
}

- (void)stream:(NSStream*)stream handleEvent:(NSStreamEvent)event {
  if (closed_ || stream != output_) {
    return;
  }
  if (event == NSStreamEventHasSpaceAvailable) {
    [self writeAvailable];
  } else if (event == NSStreamEventErrorOccurred) {
    [self closeOutput];
    fail_({huxerui::IoErrorCode::Io, "HuxerUI HTTP upload stream failed"});
  }
}

@end

@implementation HuxerUIMacHttpDelegate

- (instancetype)initWithRequest:(std::weak_ptr<huxerui::detail::MacHttpRequest>)request {
  self = [super init];
  if (self != nil) {
    request_ = std::move(request);
  }
  return self;
}

- (void)URLSession:(NSURLSession*)session
                  task:(NSURLSessionTask*)task
     needNewBodyStream:(void (^)(NSInputStream*))completionHandler {
  (void)session;
  (void)task;
  const auto request = request_.lock();
  completionHandler(request ? request->OpenUploadStream() : nil);
}

- (void)URLSession:(NSURLSession*)session
                          task:(NSURLSessionTask*)task
    willPerformHTTPRedirection:(NSHTTPURLResponse*)response
                    newRequest:(NSURLRequest*)request
             completionHandler:(void (^)(NSURLRequest*))completionHandler {
  (void)session;
  (void)task;
  if (auto operation = request_.lock()) {
    completionHandler(operation->HandleRedirect(response, request));
  } else {
    completionHandler(nil);
  }
}

- (void)URLSession:(NSURLSession*)session
                 dataTask:(NSURLSessionDataTask*)dataTask
    didReceiveResponse:(NSURLResponse*)response
      completionHandler:(void (^)(NSURLSessionResponseDisposition disposition))completionHandler {
  (void)session;
  if (auto request = request_.lock(); request && request->ReceiveResponse(dataTask, response)) {
    completionHandler(NSURLSessionResponseAllow);
  } else {
    completionHandler(NSURLSessionResponseCancel);
  }
}

- (void)URLSession:(NSURLSession*)session
          dataTask:(NSURLSessionDataTask*)dataTask
    didReceiveData:(NSData*)data {
  (void)session;
  if (auto request = request_.lock()) {
    request->ReceiveBody(dataTask, data);
  }
}

- (void)URLSession:(NSURLSession*)session
                  task:(NSURLSessionTask*)task
       didSendBodyData:(int64_t)bytesSent
        totalBytesSent:(int64_t)totalBytesSent
totalBytesExpectedToSend:(int64_t)totalBytesExpectedToSend {
  (void)session;
  (void)task;
  (void)bytesSent;
  (void)totalBytesExpectedToSend;
  if (auto request = request_.lock(); request && totalBytesSent >= 0) {
    request->Upload(static_cast<std::uint64_t>(totalBytesSent));
  }
}

- (void)URLSession:(NSURLSession*)session
                    task:(NSURLSessionTask*)task
    didCompleteWithError:(NSError*)error {
  (void)session;
  (void)task;
  if (auto request = request_.lock()) {
    request->Complete(error);
  }
}

@end
