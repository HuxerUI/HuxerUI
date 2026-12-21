#include "smoke.h"

#include <chrono>
#include <cstdint>
#include <cstring>
#include <exception>
#include <memory>
#include <semaphore>

#include <android/native_window_jni.h>
#include <jni.h>

#include <huxerui/android/external_texture.h>

extern "C" JNIEXPORT jstring JNICALL Java_org_huxerui_HuxerUIUiTestingTest_verifySurfaceStream(
    JNIEnv* environment, jclass) {
  using namespace huxerui;
  try {
    auto texture = android::SurfaceStreamTexture::Create(environment, {16, 16}, 16, 16);
    auto surface = texture->Surface(environment);
    std::unique_ptr<ANativeWindow, decltype(&ANativeWindow_release)> window(
        ANativeWindow_fromSurface(environment, surface.Get()), ANativeWindow_release);
    if (!window || ANativeWindow_setBuffersGeometry(window.get(), 16, 16, WINDOW_FORMAT_RGBA_8888) != 0) {
      return environment->NewStringUTF("Cannot configure the test Surface");
    }
    if (texture->IsActive() || texture->Revision() != 0 || texture->AcquireFrame()) {
      return environment->NewStringUTF("An unmounted Surface stream must start empty and inactive");
    }

    // No window or frame pump participates. Only the SurfaceTexture callback can signal publication.
    auto published = std::make_shared<std::binary_semaphore>(0);
    auto subscription = texture->SubscribeFrameAvailable([texture, published] {
      const auto frame = texture->AcquireFrame();
      if (!texture->IsActive() && frame && frame->PixelWidth() == 16 && frame->PixelHeight() == 16) {
        published->release();
      }
    });
    // Wait between posts so SurfaceTexture cannot coalesce the two buffers.
    for (std::uint64_t revision = 1; revision <= 2; ++revision) {
      ANativeWindow_Buffer buffer{};
      if (ANativeWindow_lock(window.get(), &buffer, nullptr) != 0) {
        return environment->NewStringUTF("Cannot lock the test Surface");
      }
      std::memset(buffer.bits, revision == 1 ? 0xff : 0, buffer.stride * buffer.height * 4);
      if (ANativeWindow_unlockAndPost(window.get()) != 0) {
        return environment->NewStringUTF("Cannot publish to the test Surface");
      }
      if (!published->try_acquire_for(std::chrono::seconds(5)) || texture->Revision() != revision) {
        return environment->NewStringUTF("An unmounted Surface stream did not notify with a usable frame");
      }
    }
    return environment->NewStringUTF("");
  } catch (const std::exception& error) {
    return android::Utf8ToJavaString(environment, error.what()).Release();
  }
}

extern "C" JNIEXPORT jstring JNICALL Java_org_huxerui_HuxerUIUiTestingTest_runNative(
    JNIEnv* environment, jclass, jstring package_root) {
  if (!package_root) return environment->NewStringUTF("HuxerUI testing requires packagePath");
  const char* path = environment->GetStringUTFChars(package_root, nullptr);
  if (!path) return nullptr;
  auto release = [environment, package_root](const char* value) {
    environment->ReleaseStringUTFChars(package_root, value);
  };
  std::unique_ptr<const char, decltype(release)> retained(path, release);
  try {
    auto error = RunUiTestingSmoke(path);
    // Keep failure transport ASCII-safe rather than passing arbitrary UTF-8 as JNI modified UTF-8.
    for (char& byte : error) if (static_cast<unsigned char>(byte) >= 128) byte = '?';
    return environment->NewStringUTF(error.c_str());
  } catch (...) {
    return environment->NewStringUTF("HuxerUI testing carrier failed");
  }
}
