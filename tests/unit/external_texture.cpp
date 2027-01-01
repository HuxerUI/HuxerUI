#include <catch2/catch_amalgamated.hpp>

#include <array>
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

#if defined(__OHOS__)
#include <EGL/egl.h>
#include <GLES3/gl3.h>

#include <huxerui/ohos/external_texture.h>
#endif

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

#if defined(__OHOS__)
TEST_CASE("OHOS GL frames retain their pixels after the producer reuses the texture") {
  struct Context {
    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLDisplay previous_display = eglGetCurrentDisplay();
    EGLContext previous = eglGetCurrentContext();
    EGLSurface draw = eglGetCurrentSurface(EGL_DRAW);
    EGLSurface read = eglGetCurrentSurface(EGL_READ);
    EGLContext context = EGL_NO_CONTEXT;
    EGLSurface surface = EGL_NO_SURFACE;

    ~Context() {
      eglMakeCurrent(previous_display ? previous_display : display, draw, read, previous);
      if (context) eglDestroyContext(display, context);
      if (surface) eglDestroySurface(display, surface);
    }
  } egl;
  REQUIRE(eglInitialize(egl.display, nullptr, nullptr));
  const EGLint attributes[]{EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE,
                            EGL_OPENGL_ES2_BIT | EGL_OPENGL_ES3_BIT, EGL_NONE};
  EGLConfig config{};
  EGLint count = 0;
  REQUIRE(eglChooseConfig(egl.display, attributes, &config, 1, &count));
  REQUIRE(count == 1);
  const EGLint size[]{EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
  const EGLint options[]{EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
  egl.surface = eglCreatePbufferSurface(egl.display, config, size);
  egl.context = eglCreateContext(egl.display, config, EGL_NO_CONTEXT, options);
  REQUIRE(egl.surface);
  REQUIRE(egl.context);
  REQUIRE(eglMakeCurrent(egl.display, egl.surface, egl.surface, egl.context));

  ohos::GlTexture texture({1, 1});
  REQUIRE(ohos::GlTexture::IsSupportedCurrent());
  GLuint source = 0;
  glGenTextures(1, &source);
  glBindTexture(GL_TEXTURE_2D, source);
  const std::array<GLubyte, 4> first{11, 32, 78, 255};
  const std::array<GLubyte, 4> second{14, 92, 18, 255};
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, first.data());
  REQUIRE(texture.PublishCurrent({source, 1, 1}));
  const auto frame = texture.AcquireFrame();
  REQUIRE(frame);
  glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, second.data());
  REQUIRE(texture.PublishCurrent({source, 1, 1}));
  glDeleteTextures(1, &source);

  const GLuint imported = frame->ImportCurrent();
  GLuint framebuffer = 0;
  glGenFramebuffers(1, &framebuffer);
  glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, imported, 0);
  REQUIRE(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
  std::array<GLubyte, 4> pixel{};
  glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
  glDeleteFramebuffers(1, &framebuffer);
  glDeleteTextures(1, &imported);
  REQUIRE(pixel == first);

  REQUIRE(eglMakeCurrent(egl.display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT));
  REQUIRE_THROWS_AS(frame->ImportCurrent(), std::logic_error);

  const EGLint es2_options[]{EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
  Context es2;
  es2.context = eglCreateContext(es2.display, config, EGL_NO_CONTEXT, es2_options);
  REQUIRE(es2.context);
  REQUIRE(eglMakeCurrent(es2.display, egl.surface, egl.surface, es2.context));
  REQUIRE_FALSE(ohos::GlTexture::IsSupportedCurrent());
  REQUIRE_THROWS_AS(frame->ImportCurrent(), std::runtime_error);
}
#endif

} // namespace
} // namespace huxerui::test
