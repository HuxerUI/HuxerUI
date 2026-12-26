#include <huxerui/app.h>

#include <android/input.h>
#include <android/asset_manager.h>
#include <android/asset_manager_jni.h>
#include <android/keycodes.h>
#include <android/log.h>
#include <fcntl.h>
#include <jni.h>
#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include <huxerui/android/jni.h>
#include <huxerui/android/platform_registry.h>

#include "internal_access.h"
#include "application/window_internal.h"
#include "runtime/gesture_internal.h"
#include "android_accessibility.h"
#include "android_application_internal.h"
#include "android_file_internal.h"
#include "android_http_internal.h"
#include "android_platform_view.h"
#include "android_renderer.h"
#include "android_text_layout.h"
#include "android_text_input_internal.h"
#include "application/platform_frame_internal.h"
#include "application/application_internal.h"
#include "graphics/paint_internal.h"
#include "resources/resource_internal.h"
#include "io/stream_internal.h"
#include "text/text_input_internal.h"
#include "text/text_internal.h"
#include "macros_internal.h"

namespace huxerui::detail {

namespace {

class AndroidAssetManager final {
public:
  AndroidAssetManager(JNIEnv* environment, jobject context) {
    if (environment->GetJavaVM(&vm_) != JNI_OK) {
      throw std::runtime_error("HuxerUI asset manager could not retain its Java VM");
    }
    android::LocalRef<jclass> type(environment, environment->GetObjectClass(context));
    const jmethodID get_assets =
        type ? environment->GetMethodID(type.Get(), "getAssets", "()Landroid/content/res/AssetManager;") : nullptr;
    if (!get_assets) {
      throw std::runtime_error("HuxerUI Android asset manager method is unavailable");
    }
    android::LocalRef<jobject> manager(environment, environment->CallObjectMethod(context, get_assets));
    if (environment->ExceptionCheck() || !manager) {
      throw std::runtime_error("HuxerUI Android asset manager is unavailable");
    }
    native_ = AAssetManager_fromJava(environment, manager.Get());
    if (!native_) {
      throw std::runtime_error("HuxerUI Android native asset manager is unavailable");
    }
    owner_ = environment->NewGlobalRef(manager.Get());
    if (!owner_) {
      throw std::runtime_error("HuxerUI Android asset manager could not be retained");
    }
  }

  ~AndroidAssetManager() {
    JNIEnv* environment = nullptr;
    bool attached = false;
    if (vm_->GetEnv(reinterpret_cast<void**>(&environment), JNI_VERSION_1_6) != JNI_OK) {
      if (vm_->AttachCurrentThread(&environment, nullptr) != JNI_OK) {
        return;
      }
      attached = true;
    }
    environment->DeleteGlobalRef(owner_);
    if (attached) {
      vm_->DetachCurrentThread();
    }
  }

  AAssetManager* Get() const noexcept { return native_; }

private:
  JavaVM* vm_ = nullptr;
  jobject owner_ = nullptr;
  AAssetManager* native_ = nullptr;
};

class AndroidAssetInputStreamBackend final : public InputStreamBackend {
public:
  AndroidAssetInputStreamBackend(std::shared_ptr<AndroidAssetManager> owner, std::string_view path)
      : owner_(std::move(owner)),
        asset_(AAssetManager_open(owner_->Get(), std::string(path).c_str(), AASSET_MODE_STREAMING)) {}
  ~AndroidAssetInputStreamBackend() override { Release(); }

  bool IsOpen() const noexcept { return asset_ != nullptr; }

  IoResult<std::size_t> Read(std::span<std::byte> buffer) override {
    const int count = AAsset_read(asset_, buffer.data(), std::min(buffer.size(), static_cast<std::size_t>(INT_MAX)));
    if (count < 0) {
      return IoResult<std::size_t>(IoError{IoErrorCode::Io, "HuxerUI Android package resource read failed"});
    }
    return IoResult<std::size_t>(static_cast<std::size_t>(count));
  }

  void Release() noexcept override {
    if (asset_) {
      AAsset_close(std::exchange(asset_, nullptr));
    }
  }

private:
  // The Java AssetManager must outlive all native assets, even after the ui_window is destroyed.
  std::shared_ptr<AndroidAssetManager> owner_;
  AAsset* asset_ = nullptr;
};

double TimevalSeconds(const timeval& value) noexcept {
  return static_cast<double>(value.tv_sec) + static_cast<double>(value.tv_usec) / 1'000'000.0;
}

enum class AndroidEditorAction : jint {
  Unspecified,
  None,
  Go,
  Search,
  Send,
  Next,
  Done,
  Previous,
};

std::optional<TextInputAction> ToTextInputAction(jint action) {
  switch (static_cast<AndroidEditorAction>(action)) {
  case AndroidEditorAction::Unspecified:
    return TextInputAction::Default;
  case AndroidEditorAction::None:
    return TextInputAction::Newline;
  case AndroidEditorAction::Go:
    return TextInputAction::Go;
  case AndroidEditorAction::Search:
    return TextInputAction::Search;
  case AndroidEditorAction::Send:
    return TextInputAction::Send;
  case AndroidEditorAction::Next:
    return TextInputAction::Next;
  case AndroidEditorAction::Done:
    return TextInputAction::Done;
  case AndroidEditorAction::Previous:
  default:
    return std::nullopt;
  }
}

enum class AndroidTextInputOperation : jint {
  CommitText,
  SetComposingText,
  FinishComposing,
  SetSelection,
  DeleteSurrounding,
  DeleteSurroundingCodePoints,
  SetComposingRegion,
};

std::optional<SemanticActionKind> ToSemanticAction(jint action) {
  switch (static_cast<AndroidSemanticAction>(action)) {
  case AndroidSemanticAction::Activate:
    return SemanticActionKind::Activate;
  case AndroidSemanticAction::Focus:
    return SemanticActionKind::Focus;
  case AndroidSemanticAction::SetText:
    return SemanticActionKind::SetText;
  case AndroidSemanticAction::SetSelection:
    return SemanticActionKind::SetSelection;
  case AndroidSemanticAction::SetValue:
    return SemanticActionKind::SetValue;
  case AndroidSemanticAction::Increment:
    return SemanticActionKind::Increment;
  case AndroidSemanticAction::Decrement:
    return SemanticActionKind::Decrement;
  case AndroidSemanticAction::Scroll:
    return SemanticActionKind::Scroll;
  case AndroidSemanticAction::ShowOnScreen:
    return SemanticActionKind::ShowOnScreen;
  case AndroidSemanticAction::Expand:
    return SemanticActionKind::Expand;
  case AndroidSemanticAction::Collapse:
    return SemanticActionKind::Collapse;
  case AndroidSemanticAction::Dismiss:
    return SemanticActionKind::Dismiss;
  case AndroidSemanticAction::Custom:
    return SemanticActionKind::Custom;
  case AndroidSemanticAction::SetSelected:
    return SemanticActionKind::SetSelected;
  }
  return std::nullopt;
}

jbyteArray ToByteArray(JNIEnv* environment, std::string_view text) {
  const std::span<const std::byte> bytes(reinterpret_cast<const std::byte*>(text.data()), text.size());
  return android::BytesToJavaByteArray(environment, bytes).Release();
}

jbyteArray ToByteArray(JNIEnv* environment, const std::vector<std::uint8_t>& bytes) {
  const std::span<const std::byte> values(reinterpret_cast<const std::byte*>(bytes.data()), bytes.size());
  return android::BytesToJavaByteArray(environment, values).Release();
}

std::string FromByteArray(JNIEnv* environment, jbyteArray bytes) {
  if (bytes == nullptr) {
    return {};
  }
  const std::vector<std::byte> values = android::JavaByteArrayToBytes(environment, bytes);
  if (values.empty()) {
    return {};
  }
  return {reinterpret_cast<const char*>(values.data()), values.size()};
}

Key TranslateKey(jint key_code) {
  if (key_code >= AKEYCODE_A && key_code <= AKEYCODE_Z) {
    return static_cast<Key>(static_cast<int>(Key::A) + key_code - AKEYCODE_A);
  }
  if (key_code >= AKEYCODE_0 && key_code <= AKEYCODE_9) {
    return static_cast<Key>(static_cast<int>(Key::Digit0) + key_code - AKEYCODE_0);
  }
  if (key_code >= AKEYCODE_F1 && key_code <= AKEYCODE_F12) {
    return static_cast<Key>(static_cast<int>(Key::F1) + key_code - AKEYCODE_F1);
  }
  if (key_code >= AKEYCODE_NUMPAD_0 && key_code <= AKEYCODE_NUMPAD_9) {
    return static_cast<Key>(static_cast<int>(Key::Numpad0) + key_code - AKEYCODE_NUMPAD_0);
  }
  switch (key_code) {
  case AKEYCODE_SHIFT_LEFT:
    return Key::ShiftLeft;
  case AKEYCODE_SHIFT_RIGHT:
    return Key::ShiftRight;
  case AKEYCODE_CTRL_LEFT:
    return Key::ControlLeft;
  case AKEYCODE_CTRL_RIGHT:
    return Key::ControlRight;
  case AKEYCODE_ALT_LEFT:
    return Key::AltLeft;
  case AKEYCODE_ALT_RIGHT:
    return Key::AltRight;
  case AKEYCODE_META_LEFT:
    return Key::MetaLeft;
  case AKEYCODE_META_RIGHT:
    return Key::MetaRight;
  case AKEYCODE_DEL:
    return Key::Backspace;
  case AKEYCODE_TAB:
    return Key::Tab;
  case AKEYCODE_ENTER:
    return Key::Enter;
  case AKEYCODE_NUMPAD_ENTER:
    return Key::NumpadEnter;
  case AKEYCODE_ESCAPE:
    return Key::Escape;
  case AKEYCODE_SPACE:
    return Key::Space;
  case AKEYCODE_INSERT:
    return Key::Insert;
  case AKEYCODE_FORWARD_DEL:
    return Key::Delete;
  case AKEYCODE_MOVE_HOME:
    return Key::Home;
  case AKEYCODE_MOVE_END:
    return Key::End;
  case AKEYCODE_PAGE_UP:
    return Key::PageUp;
  case AKEYCODE_PAGE_DOWN:
    return Key::PageDown;
  case AKEYCODE_DPAD_LEFT:
    return Key::ArrowLeft;
  case AKEYCODE_DPAD_RIGHT:
    return Key::ArrowRight;
  case AKEYCODE_DPAD_UP:
    return Key::ArrowUp;
  case AKEYCODE_DPAD_DOWN:
    return Key::ArrowDown;
  case AKEYCODE_GRAVE:
    return Key::Backquote;
  case AKEYCODE_MINUS:
    return Key::Minus;
  case AKEYCODE_EQUALS:
    return Key::Equal;
  case AKEYCODE_LEFT_BRACKET:
    return Key::BracketLeft;
  case AKEYCODE_RIGHT_BRACKET:
    return Key::BracketRight;
  case AKEYCODE_BACKSLASH:
    return Key::Backslash;
  case AKEYCODE_SEMICOLON:
    return Key::Semicolon;
  case AKEYCODE_APOSTROPHE:
    return Key::Quote;
  case AKEYCODE_COMMA:
    return Key::Comma;
  case AKEYCODE_PERIOD:
    return Key::Period;
  case AKEYCODE_SLASH:
    return Key::Slash;
  case AKEYCODE_RO:
    return Key::IntlRo;
  case AKEYCODE_YEN:
    return Key::IntlYen;
  case AKEYCODE_CAPS_LOCK:
    return Key::CapsLock;
  case AKEYCODE_NUM_LOCK:
    return Key::NumLock;
  case AKEYCODE_SCROLL_LOCK:
    return Key::ScrollLock;
  case AKEYCODE_SYSRQ:
    return Key::PrintScreen;
  case AKEYCODE_BREAK:
    return Key::Pause;
  case AKEYCODE_MENU:
    return Key::ContextMenu;
  case AKEYCODE_HELP:
    return Key::Help;
  case AKEYCODE_NUMPAD_DOT:
    return Key::NumpadDecimal;
  case AKEYCODE_NUMPAD_DIVIDE:
    return Key::NumpadDivide;
  case AKEYCODE_NUMPAD_MULTIPLY:
    return Key::NumpadMultiply;
  case AKEYCODE_NUMPAD_SUBTRACT:
    return Key::NumpadSubtract;
  case AKEYCODE_NUMPAD_ADD:
    return Key::NumpadAdd;
  case AKEYCODE_NUMPAD_EQUALS:
    return Key::NumpadEqual;
  case AKEYCODE_NUMPAD_COMMA:
    return Key::NumpadComma;
  case AKEYCODE_CLEAR:
    return Key::NumpadClear;
  default:
    return Key::Unknown;
  }
}

void ThrowJavaException(JNIEnv* environment, const char* message) noexcept {
  if (environment->ExceptionCheck()) {
    return;
  }
  jclass exception_class = environment->FindClass("java/lang/RuntimeException");
  if (exception_class != nullptr) {
    environment->ThrowNew(exception_class, message);
    environment->DeleteLocalRef(exception_class);
  }
}

/// Independently retained JNI dispatch queue shared by the Runtime and outstanding dispatch handles.
/// Worker threads may enqueue work; main-thread Drain invokes callbacks after releasing the queue mutex.
/// Shutdown closes the queue before releasing the Java application host, so stale dispatchers become inert.
class AndroidUiThreadDispatcher final {
public:
  ~AndroidUiThreadDispatcher() {
    bool attached = false;
    JNIEnv* environment = Environment(attached);
    Shutdown(environment);
    if (attached) {
      virtual_machine_->DetachCurrentThread();
    }
  }

  /// Prepares JNI wakeup facilities before shared application initialization.
  /// @param environment JNI environment on the Android main thread.
  /// @param view HuxerUIApplication host providing schedulePlatformTasks; retained through a global reference.
  void Initialize(JNIEnv* environment, jobject view) {
    if (environment->GetJavaVM(&virtual_machine_) != JNI_OK) {
      throw std::runtime_error("HuxerUI could not access the Android Java VM for UI dispatch");
    }
    view_ = environment->NewGlobalRef(view);
    jclass view_class = environment->GetObjectClass(view);
    if (view_ == nullptr || view_class == nullptr) {
      if (view_ != nullptr) {
        environment->DeleteGlobalRef(view_);
        view_ = nullptr;
      }
      throw std::runtime_error("HuxerUI could not initialize Android UI dispatch");
    }
    schedule_tasks_ = environment->GetMethodID(view_class, "schedulePlatformTasks", "()V");
    environment->DeleteLocalRef(view_class);
    if (schedule_tasks_ == nullptr) {
      environment->ExceptionClear();
      environment->DeleteGlobalRef(view_);
      view_ = nullptr;
      throw std::runtime_error("HuxerUI Android UI dispatcher method does not match the platform backend");
    }
  }

  /// Enqueues a callback from any thread and coalesces Java main-Handler wakeups.
  /// @param task Callback retained until drain or shutdown; ignored once this queue is closed.
  void Dispatch(std::function<void()> task) {
    bool schedule = false;
    {
      std::lock_guard lock(mutex_);
      if (closed_) {
        return;
      }
      tasks_.push_back(std::move(task));
      if (!scheduled_) {
        scheduled_ = true;
        schedule = true;
      }
    }
    if (!schedule) {
      return;
    }
    bool attached = false;
    JNIEnv* environment = Environment(attached);
    if (environment == nullptr) {
      std::lock_guard lock(mutex_);
      scheduled_ = false;
      return;
    }
    {
      std::lock_guard lock(mutex_);
      if (!closed_ && view_ != nullptr) {
        environment->CallVoidMethod(view_, schedule_tasks_);
        if (environment->ExceptionCheck()) {
          environment->ExceptionClear();
          scheduled_ = false;
        }
      } else {
        scheduled_ = false;
      }
    }
    if (attached) {
      virtual_machine_->DetachCurrentThread();
    }
  }

  /// Invokes the queued batch on the Android main thread without holding the queue mutex.
  void Drain() {
    std::vector<std::function<void()>> tasks;
    {
      std::lock_guard lock(mutex_);
      if (closed_) {
        return;
      }
      scheduled_ = false;
      tasks.swap(tasks_);
    }
    for (auto& task : tasks) {
      try {
        task();
      } catch (...) {
      }
    }
  }

  /// Closes dispatch and releases pending captures outside the mutex.
  /// @param environment Valid JNI environment for releasing the host reference, or null if VM access failed.
  void Shutdown(JNIEnv* environment) {
    std::vector<std::function<void()>> retired;
    jobject host = nullptr;
    {
      std::lock_guard lock(mutex_);
      closed_ = true;
      scheduled_ = false;
      retired.swap(tasks_);
      host = std::exchange(view_, nullptr);
    }
    if (environment != nullptr && host != nullptr) environment->DeleteGlobalRef(host);
  }
private:
  /// Obtains JNI access for a dispatcher call originating on any thread.
  /// @param attached Set to true only when this call attached the thread; the caller must then detach it.
  /// @return The thread-local JNI environment, or null if the VM is unavailable or attachment fails.
  JNIEnv* Environment(bool& attached) const {
    attached = false;
    if (virtual_machine_ == nullptr) {
      return nullptr;
    }
    JNIEnv* environment = nullptr;
    const jint result = virtual_machine_->GetEnv(reinterpret_cast<void**>(&environment), JNI_VERSION_1_6);
    if (result == JNI_OK) {
      return environment;
    }
    if (result == JNI_EDETACHED && virtual_machine_->AttachCurrentThread(&environment, nullptr) == JNI_OK) {
      attached = true;
      return environment;
    }
    return nullptr;
  }

  JavaVM* virtual_machine_ = nullptr;
  jobject view_ = nullptr;
  jmethodID schedule_tasks_ = nullptr;
  std::mutex mutex_;
  std::vector<std::function<void()>> tasks_;
  bool scheduled_ = false;
  bool closed_ = false;
};

/// Creates a dispatch handle that does not extend the Java host's execution lifetime.
/// @param dispatcher Original queue retained by the Runtime.
/// @return An any-thread enqueue callback using a weak reference; expired queues silently drop work.
UiThreadDispatcher MakeUiThreadDispatcher(const std::shared_ptr<AndroidUiThreadDispatcher>& dispatcher) {
  const std::weak_ptr<AndroidUiThreadDispatcher> weak_dispatcher = dispatcher;
  return [weak_dispatcher](std::function<void()> task) mutable {
    if (const std::shared_ptr locked_dispatcher = weak_dispatcher.lock()) {
      locked_dispatcher->Dispatch(std::move(task));
    }
  };
}

} // namespace

template <class Publish>
bool PublishAndroidItem(JNIEnv* environment, const TransferItem& item, Publish publish) {
  android::LocalRef<jbyteArray> text(environment, item.text ? ToByteArray(environment, *item.text) : nullptr);
  if (item.text && !text) return false;
  android::LocalRef<jbyteArray> html(environment, item.html ? ToByteArray(environment, *item.html) : nullptr);
  if (item.html && !html) return false;
  android::LocalRef<jclass> strings(environment, environment->FindClass("java/lang/String"));
  if (!strings) return false;
  android::LocalRef<jclass> byte_arrays(environment, environment->FindClass("[B"));
  if (!byte_arrays) return false;
  const auto count = static_cast<jsize>(item.custom_formats.size() + (item.image ? 1 : 0) + (item.uri ? 1 : 0));
  android::LocalRef<jobjectArray> types(environment, environment->NewObjectArray(count, strings.Get(), nullptr));
  if (!types) return false;
  android::LocalRef<jobjectArray> payloads(
      environment, environment->NewObjectArray(count, byte_arrays.Get(), nullptr));
  if (!payloads) return false;
  jsize index = 0;
  const auto append = [&](const char* mime, std::span<const std::byte> bytes) {
    android::LocalRef<jstring> type(environment, environment->NewStringUTF(mime));
    if (!type) return false;
    const auto data = android::BytesToJavaByteArray(environment, bytes);
    if (!data || environment->ExceptionCheck()) return false;
    environment->SetObjectArrayElement(types.Get(), index, type.Get());
    if (environment->ExceptionCheck()) return false;
    environment->SetObjectArrayElement(payloads.Get(), index++, data.Get());
    return !environment->ExceptionCheck();
  };
  if (item.image && !append(item.image->Format() == ImageFormat::Png ? "image/png" : "image/jpeg",
                           item.image->EncodedBytes())) return false;
  if (item.uri && !append("text/uri-list", std::as_bytes(std::span(item.uri->ToString())))) return false;
  for (const auto& [mime, bytes] : item.custom_formats) {
    if (!append(mime.c_str(), bytes)) return false;
  }
  return publish(text.Get(), html.Get(), types.Get(), payloads.Get()) && !environment->ExceptionCheck();
}

std::vector<std::string> AndroidTransferTypes(TransferFormats options) {
  std::vector<std::string> types;
  if (options.text) types.emplace_back("text/plain");
  if (options.html) types.emplace_back("text/html");
  if (options.uri) types.emplace_back("text/uri-list");
  if (options.image) {
    types.emplace_back("image/png");
    types.emplace_back("image/jpeg");
  }
  for (auto& mime : options.custom_mime_types) types.push_back(std::move(mime));
  return types;
}

android::LocalRef<jobjectArray> AndroidTypeArray(JNIEnv* environment, const std::vector<std::string>& types) {
  android::LocalRef<jclass> string_class(environment, environment->FindClass("java/lang/String"));
  if (!string_class) return {};
  android::LocalRef<jobjectArray> requested(environment, environment->NewObjectArray(
      static_cast<jsize>(types.size()), string_class.Get(), nullptr));
  if (!requested) return {};
  for (std::size_t index = 0; index < types.size(); ++index) {
    android::LocalRef<jstring> mime(environment, environment->NewStringUTF(types[index].c_str()));
    if (!mime) return {};
    environment->SetObjectArrayElement(requested.Get(), static_cast<jsize>(index), mime.Get());
    if (environment->ExceptionCheck()) return {};
  }
  return requested;
}

/// Owns Java application services, global references, and the dispatcher independently of attached Android Views.
/// Native facilities are prepared before shared startup and remain alive until Runtime::Retire completes.
class AndroidRuntime final : public Runtime, public PlatformClipboard, public PlatformResources {
  friend android::PlatformEnv android::GetPlatformEnv(Runtime& runtime);

public:
  AndroidRuntime(JNIEnv* environment, jobject host, std::shared_ptr<AndroidUiThreadDispatcher> dispatcher)
      : Runtime(MakeUiThreadDispatcher(dispatcher)), dispatcher_(std::move(dispatcher)) {
    dispatcher_->Initialize(environment, host);
    if (environment->GetJavaVM(&virtual_machine_) != JNI_OK) {
      throw std::runtime_error("HuxerUI could not access the Android Java VM");
    }
    try {
      host_ = environment->NewGlobalRef(host);
      android::LocalRef<jclass> type(environment, environment->GetObjectClass(host));
      if (!host_ || !type) throw std::runtime_error("HuxerUI Android application host is unavailable");
      const jmethodID get_context = environment->GetMethodID(type.Get(), "getContext", "()Landroid/content/Context;");
      read_clipboard_text_ = environment->GetMethodID(type.Get(), "readClipboardText", "()[B");
      write_clipboard_text_ = environment->GetMethodID(type.Get(), "writeClipboardText", "([B)Z");
      write_clipboard_item_ = environment->GetMethodID(
          type.Get(), "writeClipboardItem", "([B[B[Ljava/lang/String;[[B)Z");
      write_clipboard_files_ = environment->GetMethodID(
          type.Get(), "writeClipboardFiles", "([Ljava/lang/String;[Ljava/lang/String;)Z");
      may_have_clipboard_text_ = environment->GetMethodID(type.Get(), "mayHaveClipboardText", "()Z");
      capture_clipboard_item_ = environment->GetMethodID(
          type.Get(), "captureClipboardItem",
          "([Ljava/lang/String;III)Lorg/huxerui/HuxerUIApplication$TransferItemRead;");
      capture_clipboard_files_ = environment->GetMethodID(
          type.Get(), "captureClipboardFiles", "(I)Lorg/huxerui/HuxerUIApplication$ClipboardFilesRead;");
      resource_locale_ = environment->GetMethodID(type.Get(), "resourceLocale", "()[B");
      resource_scale_ = environment->GetMethodID(type.Get(), "resourceScale", "()F");
      const jmethodID development_root = environment->GetMethodID(type.Get(), "developmentResourceRoot", "()[B");
      process_pss_bytes_ = environment->GetMethodID(type.Get(), "processPssBytes", "()J");
      stopped_ = environment->GetMethodID(type.Get(), "onRuntimeStopped", "()V");
      if (!get_context || !read_clipboard_text_ || !write_clipboard_text_ || !write_clipboard_item_ ||
          !write_clipboard_files_ || !may_have_clipboard_text_ || !capture_clipboard_item_ ||
          !capture_clipboard_files_ || !resource_locale_ || !resource_scale_ || !process_pss_bytes_ ||
          !development_root || !stopped_ || environment->ExceptionCheck()) {
        throw std::runtime_error("HuxerUI Android application methods do not match the platform backend");
      }
      android::LocalRef<jobject> context(environment, environment->CallObjectMethod(host, get_context));
      if (!context || environment->ExceptionCheck()) {
        throw std::runtime_error("HuxerUI Android application Context is unavailable");
      }
      context_ = environment->NewGlobalRef(context.Get());
      if (!context_) throw std::runtime_error("HuxerUI could not retain its Android application Context");
      android::LocalRef<jbyteArray> root(environment, static_cast<jbyteArray>(
          environment->CallObjectMethod(host, development_root)));
      if (environment->ExceptionCheck()) throw std::runtime_error("HuxerUI could not read the development resource root");
      if (root) development_resource_root_ = FromByteArray(environment, root.Get());
      asset_manager_ = std::make_shared<AndroidAssetManager>(environment, context_);
    } catch (...) {
      Release(environment);
      throw;
    }
  }

  ~AndroidRuntime() override {
    Retire();
    dispatcher_->Shutdown(Environment());
    Release(Environment());
  }

  /// Borrows the queue shared by native attachments under this Runtime.
  /// @return Retained dispatcher whose gate is closed before native application references are released.
  const std::shared_ptr<AndroidUiThreadDispatcher>& Dispatcher() const { return dispatcher_; }

  /// Borrows the process application Context on the application thread.
  /// @return JNI global reference owned by this Runtime; callers must not delete it.
  jobject Context() const noexcept { return context_; }

  /// Returns the VM used to acquire thread-local JNI environments.
  /// @return Process VM pointer; no JNI attachment or reference ownership is transferred.
  JavaVM* VirtualMachine() const noexcept { return virtual_machine_; }

  bool ReceiveSystemTaskEvent(const PlatformPayload& event) {
    if (!system_task_event_)
      return false;
    system_task_event_(event);
    return true;
  }

  std::function<void()> on_stopped;
  std::uint64_t identity = 0;
  /// Initializes shared services after Java application facilities and dispatch are ready.
  /// @param environment JNI environment on the application thread.
  /// @param foreground Whether to deliver startup activation; false starts services without a launch event.
  /// @param lifecycle Initial aggregate Activity state exposed during application hooks.
  /// @param input Borrowed activation envelope; missing foreground data becomes LaunchActivation.
  void Start(JNIEnv* environment, bool foreground, ApplicationLifecycleState lifecycle,
      const AndroidApplicationActivationInput& input) {
    InitializeApplication(CurrentApplication(), foreground
        ? std::optional<ApplicationActivation>(DecodeAndroidApplicationActivation(
              virtual_machine_, environment, context_, input).value_or(LaunchActivation{}))
        : std::nullopt, lifecycle);
  }

  PlatformClipboard* Clipboard() noexcept override {
    return this;
  }

  PlatformResources* Resources() noexcept override {
    return this;
  }

  std::optional<ProcessMetrics> QueryProcessMetrics() noexcept override {
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0) {
      return std::nullopt;
    }
    JNIEnv* environment = Environment();
    if (environment == nullptr || host_ == nullptr) {
      return std::nullopt;
    }
    const jlong pss_bytes = environment->CallLongMethod(host_, process_pss_bytes_);
    if (environment->ExceptionCheck() || pss_bytes < 0) {
      return std::nullopt;
    }
    const long processor_count = sysconf(_SC_NPROCESSORS_ONLN);
    return ProcessMetrics{
        .cpu_time_seconds = TimevalSeconds(usage.ru_utime) + TimevalSeconds(usage.ru_stime),
        .memory_usage_bytes = static_cast<std::uint64_t>(pss_bytes),
        .processor_count = static_cast<std::uint32_t>(std::max(1L, processor_count)),
    };
  }

  ResourceConfiguration Configuration() const override {
    JNIEnv* environment = Environment();
    if (environment == nullptr || host_ == nullptr) {
      return {};
    }
    auto* locale_bytes = static_cast<jbyteArray>(environment->CallObjectMethod(host_, resource_locale_));
    if (environment->ExceptionCheck()) {
      throw std::runtime_error("HuxerUI Android resource locale could not be read");
    }
    const std::string language_tag =
        locale_bytes == nullptr ? std::string{"en"} : FromByteArray(environment, locale_bytes);
    if (locale_bytes != nullptr) {
      environment->DeleteLocalRef(locale_bytes);
    }
    const float scale = environment->CallFloatMethod(host_, resource_scale_);
    if (environment->ExceptionCheck()) {
      throw std::runtime_error("HuxerUI Android resource scale could not be read");
    }
    return {Locale::FromLanguageTag(language_tag), scale};
  }

  std::optional<InputStream> OpenRead(std::string_view package_path) override {
    if (!IsValidResourcePackagePath(package_path)) {
      throw std::logic_error("HuxerUI Android resource path is invalid");
    }
    if (!development_resource_root_.empty()) {
      return OpenPackageFile(development_resource_root_ / package_path);
    }
    auto backend = std::make_shared<AndroidAssetInputStreamBackend>(asset_manager_, package_path);
    if (!backend->IsOpen()) {
      return std::nullopt;
    }
    return StreamAccess::MakeInputStream(std::move(backend));
  }

  std::optional<std::string> ReadText() override {
    JNIEnv* environment = Environment();
    if (environment == nullptr || host_ == nullptr) {
      return std::nullopt;
    }
    auto* bytes = static_cast<jbyteArray>(environment->CallObjectMethod(host_, read_clipboard_text_));
    if (bytes == nullptr || environment->ExceptionCheck()) {
      return std::nullopt;
    }
    std::string text = FromByteArray(environment, bytes);
    environment->DeleteLocalRef(bytes);
    return text;
  }

  bool WriteText(std::string_view text) override {
    JNIEnv* environment = Environment();
    if (environment == nullptr || host_ == nullptr) {
      return false;
    }
    jbyteArray bytes = ToByteArray(environment, text);
    if (bytes == nullptr) {
      return false;
    }
    const bool result = environment->CallBooleanMethod(host_, write_clipboard_text_, bytes) == JNI_TRUE;
    environment->DeleteLocalRef(bytes);
    if (!result || environment->ExceptionCheck()) return false;
    clipboard_references_.clear();
    return true;
  }

private:
  bool WriteItem(TransferItem item) override {
    JNIEnv* environment = Environment();
    if (!environment || !host_ || environment->ExceptionCheck()) return false;
    const bool accepted = PublishAndroidItem(environment, item, [&](auto... values) {
      return environment->CallBooleanMethod(host_, write_clipboard_item_, values...) == JNI_TRUE;
    });
    if (!accepted || environment->ExceptionCheck()) return false;
    clipboard_references_.clear();
    return true;
  }

  bool WriteFiles(ClipboardFiles files) override {
    JNIEnv* environment = Environment();
    if (!environment || !host_ || environment->ExceptionCheck() || !WriteClipboardFiles(environment, files)) {
      return false;
    }
    clipboard_references_.clear();
    if (auto* references = std::get_if<std::vector<FileReference>>(&files)) {
      clipboard_references_ = std::move(*references);
    }
    return true;
  }

  bool WriteClipboardFiles(JNIEnv* environment, const ClipboardFiles& content) {
    const auto* local = std::get_if<std::vector<File>>(&content);
    const auto* references = std::get_if<std::vector<FileReference>>(&content);
    const auto count = static_cast<jsize>(local ? local->size() : references->size());
    android::LocalRef<jclass> string_class(environment, environment->FindClass("java/lang/String"));
    if (!string_class) return false;
    android::LocalRef<jobjectArray> paths(environment, environment->NewObjectArray(count, string_class.Get(), nullptr));
    if (!paths) return false;
    android::LocalRef<jobjectArray> uris(environment, environment->NewObjectArray(count, string_class.Get(), nullptr));
    if (!uris) return false;
    for (jsize index = 0; index < count; ++index) {
      const auto offset = static_cast<std::size_t>(index);
      if (references && (*references)[offset].Type() != FileType::File) return false;
      auto path = local ? std::optional<File>((*local)[offset]) : (*references)[offset].AsFile();
      std::string value;
      try {
        value = path ? path->Path() : ProjectAndroidFileReference((*references)[offset]).uri;
      } catch (const std::invalid_argument&) {
        return false;
      }
      const auto encoded = android::Utf8ToJavaString(environment, value);
      if (!encoded) return false;
      environment->SetObjectArrayElement(path ? paths.Get() : uris.Get(), index, encoded.Get());
      if (environment->ExceptionCheck()) return false;
    }
    return environment->CallBooleanMethod(host_, write_clipboard_files_, paths.Get(), uris.Get()) == JNI_TRUE;
  }

  Task<IoResult<TransferItem>> ReadItemAsync(TransferFormats options) override {
    JNIEnv* environment = Environment();
    if (!environment || !host_) return TransferResult(TransferFailure(IoErrorCode::Unsupported));
    if (environment->ExceptionCheck()) return TransferResult(TransferFailure(IoErrorCode::Io));
    auto types = AndroidTransferTypes(std::move(options));
    auto requested = AndroidTypeArray(environment, types);
    if (!requested) return TransferResult(TransferFailure(IoErrorCode::Io));
    android::LocalRef<jobject> capture(environment, environment->CallObjectMethod(
        host_, capture_clipboard_item_, requested.Get(), static_cast<jint>(transfer_max_text_bytes),
        static_cast<jint>(transfer_max_image_bytes), static_cast<jint>(transfer_max_custom_bytes)));
    if (!capture || environment->ExceptionCheck()) return TransferResult(TransferFailure(IoErrorCode::Io));
    return ReadAndroidTransferItem(virtual_machine_, environment, capture.Get(), std::move(types));
  }

  Task<IoResult<std::vector<FileReference>>> ReadFilesAsync() override {
    using Files = std::vector<FileReference>;
    JNIEnv* environment = Environment();
    if (!environment || !host_) return TransferResult(TransferFailure<Files>(IoErrorCode::Unsupported));
    if (environment->ExceptionCheck()) return TransferResult(TransferFailure<Files>(IoErrorCode::Io));
    android::LocalRef<jobject> capture(environment, environment->CallObjectMethod(
        host_, capture_clipboard_files_, static_cast<jint>(clipboard_max_files)));
    if (!capture || environment->ExceptionCheck()) return TransferResult(TransferFailure<Files>(IoErrorCode::Io));
    return ReadAndroidClipboardFiles(virtual_machine_, environment, context_, capture.Get());
  }

  bool MayHaveText() const noexcept override {
    JNIEnv* environment = Environment();
    return environment && host_ && !environment->ExceptionCheck() &&
        environment->CallBooleanMethod(host_, may_have_clipboard_text_) == JNI_TRUE && !environment->ExceptionCheck();
  }

  std::optional<AppDirectories> CreateAppDirectories() override {
    return CreateAndroidAppDirectories(Environment(), context_);
  }

  std::shared_ptr<FileAccessStore> CreateFileAccessStore(const AppDirectories&) override {
    return CreateAndroidFileAccessStore(virtual_machine_, context_);
  }

  std::shared_ptr<HttpTransport> CreateHttpTransport() override {
    return CreateAndroidHttpTransport(virtual_machine_, Environment());
  }

  std::shared_ptr<LocalNotificationTransport> CreateLocalNotificationTransport() override {
    return CreateAndroidLocalNotificationTransport(virtual_machine_, Environment(), host_);
  }

  std::shared_ptr<ExternalOpenTransport> CreateExternalOpenTransport() override {
    return CreateAndroidExternalOpenTransport(virtual_machine_, Environment(), host_);
  }

  std::shared_ptr<PermissionTransport> CreatePermissionTransport() override {
    return CreateAndroidPermissionTransport(virtual_machine_, Environment(), host_);
  }

  std::shared_ptr<SystemTaskTransport> CreateSystemTaskTransport() override {
    return CreateAndroidSystemTaskTransport(virtual_machine_, Environment(), host_, system_task_event_);
  }

  /// Borrows JNI access from an already attached calling thread without attaching a worker.
  /// @return Thread-local JNI environment, or null when this thread cannot access the VM.
  JNIEnv* Environment() const noexcept {
    JNIEnv* environment = nullptr;
    if (virtual_machine_) virtual_machine_->GetEnv(reinterpret_cast<void**>(&environment), JNI_VERSION_1_6);
    return environment;
  }

  void OnRuntimeStopped() override {
    JNIEnv* environment = Environment();
    if (environment && host_) environment->CallVoidMethod(host_, stopped_);
    if (on_stopped) on_stopped();
  }

  /// Releases application-owned Java global references after shared retirement or failed native preparation.
  /// @param environment JNI environment on the current attached thread; null leaves reference release unavailable.
  void Release(JNIEnv* environment) noexcept {
    if (!environment) return;
    if (context_) environment->DeleteGlobalRef(context_);
    if (host_) environment->DeleteGlobalRef(host_);
    context_ = nullptr;
    host_ = nullptr;
  }

  std::shared_ptr<AndroidUiThreadDispatcher> dispatcher_;
  JavaVM* virtual_machine_ = nullptr;
  jobject host_ = nullptr;
  jobject context_ = nullptr;
  std::shared_ptr<AndroidAssetManager> asset_manager_;
  std::filesystem::path development_resource_root_;
  std::function<void(const PlatformPayload&)> system_task_event_;
  jmethodID read_clipboard_text_ = nullptr;
  jmethodID write_clipboard_text_ = nullptr;
  jmethodID write_clipboard_item_ = nullptr;
  jmethodID write_clipboard_files_ = nullptr;
  jmethodID may_have_clipboard_text_ = nullptr;
  jmethodID capture_clipboard_item_ = nullptr;
  jmethodID capture_clipboard_files_ = nullptr;
  std::vector<FileReference> clipboard_references_;
  jmethodID resource_locale_ = nullptr;
  jmethodID resource_scale_ = nullptr;
  jmethodID process_pss_bytes_ = nullptr;
  jmethodID stopped_ = nullptr;
};

std::shared_ptr<AndroidRuntime> active_application;
std::uint64_t next_application_identity = 1;

/// Resolves a JNI application handle without accepting a stale generation after Runtime replacement.
/// @param identity Original nonzero Runtime identity supplied to Java.
/// @return A retained matching Runtime, or null; called on the Android application thread.
std::shared_ptr<AndroidRuntime> ApplicationHost(jlong identity) {
  return active_application && active_application->identity == static_cast<std::uint64_t>(identity)
      ? active_application : nullptr;
}

// A receiver may open its URI on a Binder thread after the source View has gone away.
using AndroidFilePromises = std::vector<std::shared_ptr<FilePromiseWriter>>;
static std::mutex file_promise_mutex;
static std::unordered_map<jlong, AndroidFilePromises> file_promises;
static jlong next_external_drag = 1;

static void ReleaseFilePromises(jlong identity) {
  // Declare retired before the lock so writer destruction and staging cleanup run after unlocking.
  AndroidFilePromises retired;
  std::lock_guard lock(file_promise_mutex);
  if (auto entry = file_promises.extract(identity)) retired = std::move(entry.mapped());
}

/// Owns one HuxerUIView attachment and its native input/rendering state under the application Runtime.
class AndroidUiWindow final : public UiWindow, public PlatformTextInput {
public:
  AndroidUiWindow(JNIEnv* environment, jobject view, AndroidRuntime& application, WindowLifecycleState lifecycle,
                  ScrollPhysics scroll_defaults, bool attached = true) : scroll_defaults_(scroll_defaults) {
    if (environment->GetJavaVM(&virtual_machine_) != JNI_OK) {
      throw std::runtime_error("HuxerUI could not access the Android Java VM");
    }
    view_ = environment->NewGlobalRef(view);
    if (view_ == nullptr) {
      throw std::runtime_error("HuxerUI could not retain its Android view");
    }

    jclass view_class = environment->GetObjectClass(view);
    if (view_class == nullptr) {
      environment->DeleteGlobalRef(view_);
      view_ = nullptr;
      throw std::runtime_error("HuxerUI could not inspect its Android view");
    }

    const jmethodID get_context = environment->GetMethodID(view_class, "getContext", "()Landroid/content/Context;");
    schedule_frame_ = environment->GetMethodID(view_class, "scheduleFrame", "(J)V");
    invalidate_full_frame_ = environment->GetMethodID(view_class, "invalidateFullFrame", "()V");
    font_metrics_ = environment->GetMethodID(view_class, "fontMetrics", "(FI[BII)[F");
    measure_text_ = environment->GetMethodID(view_class, "measureText", "([BFFI[BIIIII[B[B)[F");
    measure_text_run_ = environment->GetMethodID(view_class, "measureTextRun", "([BFI[BIIII[B)[F");
    create_text_layout_ =
        environment->GetMethodID(view_class, "createTextLayout", "([BFFI[BIIIIII[B[B)Ljava/lang/Object;");
    start_text_input_ = environment->GetMethodID(view_class, "startTextInput", "(JIIIZZZJJJIJJIFFFF)V");
    update_text_input_ = environment->GetMethodID(view_class, "updateTextInput", "(JJJJIJJIFFFF)V");
    restart_text_input_ = environment->GetMethodID(view_class, "restartTextInput", "(JIIIZZZJJJIJJIFFFF)V");
    stop_text_input_ = environment->GetMethodID(view_class, "stopTextInput", "(J)V");
    request_text_input_keyboard_ = environment->GetMethodID(view_class, "requestTextInputKeyboard", "(JZ)V");
    resource_locale_ = environment->GetMethodID(view_class, "resourceLocale", "()[B");
    resource_scale_ = environment->GetMethodID(view_class, "resourceScale", "()F");
    system_dark_theme_ = environment->GetMethodID(view_class, "systemDarkTheme", "()Z");
    set_system_bars_content_brightness_ =
        environment->GetMethodID(view_class, "setSystemBarsContentBrightness", "(II)V");
    set_pointer_cursor_ = environment->GetMethodID(view_class, "setHuxerUIPointerCursor", "(I)V");
    begin_content_drag_ = environment->GetMethodID(view_class, "beginContentDrag", "(J[B[B[Ljava/lang/String;[[B)Z");
    begin_file_drag_ = environment->GetMethodID(view_class, "beginFileDrag", "(J[Ljava/lang/String;)Z");
    cancel_external_drag_ = environment->GetMethodID(view_class, "cancelExternalDrag", "()V");

    if (get_context == nullptr || schedule_frame_ == nullptr || invalidate_full_frame_ == nullptr ||
        font_metrics_ == nullptr || measure_text_ == nullptr || measure_text_run_ == nullptr ||
        create_text_layout_ == nullptr || start_text_input_ == nullptr || update_text_input_ == nullptr ||
        restart_text_input_ == nullptr || stop_text_input_ == nullptr || request_text_input_keyboard_ == nullptr ||
        resource_locale_ == nullptr || resource_scale_ == nullptr || system_dark_theme_ == nullptr ||
        set_system_bars_content_brightness_ == nullptr || set_pointer_cursor_ == nullptr ||
        !begin_content_drag_ || !begin_file_drag_ || !cancel_external_drag_) {
      if (environment->ExceptionCheck()) {
        environment->ExceptionClear();
      }
      environment->DeleteLocalRef(view_class);
      environment->DeleteGlobalRef(view_);
      view_ = nullptr;
      throw std::runtime_error("HuxerUI Android view methods do not match the platform backend");
    }

    try {
      renderer_.Initialize(environment, view_class);
    } catch (...) {
      environment->DeleteLocalRef(view_class);
      environment->DeleteGlobalRef(view_);
      view_ = nullptr;
      throw;
    }
    environment->DeleteLocalRef(view_class);

    jobject local_context = environment->CallObjectMethod(view, get_context);
    if (environment->ExceptionCheck() || local_context == nullptr) {
      if (environment->ExceptionCheck()) {
        environment->ExceptionClear();
      }
      environment->DeleteGlobalRef(view_);
      view_ = nullptr;
      throw std::runtime_error("HuxerUI Android view could not provide its Context");
    }
    context_ = environment->NewGlobalRef(local_context);
    environment->DeleteLocalRef(local_context);
    if (context_ == nullptr) {
      if (environment->ExceptionCheck()) {
        environment->ExceptionClear();
      }
      environment->DeleteGlobalRef(view_);
      view_ = nullptr;
      throw std::runtime_error("HuxerUI could not retain the Android platform Context");
    }
    try {
      if (attached) {
        platform_views_ = std::make_unique<AndroidPlatformViews>(
            environment, view_, context_, renderer_, InternalAccess::ApplicationRegistry(application), *this);
        InitializeWindow(application, CurrentApplication().root_factory, CurrentApplication().options.window,
                         Configuration(), lifecycle);
      }
    } catch (...) {
      Retire();
      if (platform_views_) platform_views_->Shutdown(environment);
      platform_views_.reset();
      environment->DeleteGlobalRef(context_);
      environment->DeleteGlobalRef(view_);
      context_ = nullptr;
      view_ = nullptr;
      throw;
    }
  }

public:
  ~AndroidUiWindow() override {
    Retire();
    ShutdownPlatformViews();
    JNIEnv* environment = Environment();
    if (environment != nullptr && context_ != nullptr) {
      environment->DeleteGlobalRef(context_);
    }
    if (environment != nullptr && view_ != nullptr) {
      environment->DeleteGlobalRef(view_);
    }
  }

  Bitmap Rasterize(const RenderFrame& frame, Rect bounds, float scale) {
    auto* environment = Environment();
    if (!environment) return {};
    const Size pixels = BitmapDimensions(bounds, scale);
    const auto width = static_cast<jint>(pixels.width);
    const auto height = static_cast<jint>(pixels.height);
    const android::LocalRef<jclass> view_class(environment, environment->GetObjectClass(view_));
    const auto prepare = environment->GetMethodID(view_class.Get(), "prepareOffscreenBitmap",
                                                 "(IIF)Landroid/graphics/Bitmap;");
    if (!prepare) return {};
    const android::LocalRef<jobject> bitmap(environment,
        environment->CallObjectMethod(view_, prepare, width, height, scale));
    if (!bitmap || environment->ExceptionCheck()) return {};
    const android::LocalRef<jclass> canvas_type(environment, environment->FindClass("android/graphics/Canvas"));
    if (!canvas_type) return {};
    const auto create = environment->GetMethodID(canvas_type.Get(), "<init>", "(Landroid/graphics/Bitmap;)V");
    const auto scale_canvas = environment->GetMethodID(canvas_type.Get(), "scale", "(FF)V");
    if (!create || !scale_canvas) return {};
    const android::LocalRef<jobject> canvas(environment,
        environment->NewObject(canvas_type.Get(), create, bitmap.Get()));
    if (!canvas || environment->ExceptionCheck()) return {};
    environment->CallVoidMethod(canvas.Get(), scale_canvas, scale, scale);
    renderer_.BeginDraw();
    renderer_.DrawSlice(environment, view_, canvas.Get(), frame, 0, std::numeric_limits<std::size_t>::max());
    if (environment->ExceptionCheck()) return {};
    return ReadAndroidPixels(environment, bitmap.Get(), width, height, scale);
  }

  Result<Bitmap, SnapshotError> CaptureClientFrame(const RenderFrame& frame, Size viewport, float scale) override {
    if (RenderSceneHasBackdrop(frame.scene.root)) {
      return Result<Bitmap, SnapshotError>::Failure(SnapshotError::UnsupportedContent);
    }
    JNIEnv* environment = Environment();
    if (!environment || !view_) return Result<Bitmap, SnapshotError>::Failure(SnapshotError::Unavailable);
    return OffscreenRenderer::Create()->RenderBitmap(frame, {0, 0, viewport.width, viewport.height}, scale,
                                                    renderer_.WindowClearColor(environment, view_));
  }

  bool Resize(float width, float height, EdgeInsets safe_area, float resize_ime_inset, float keyboard_overlap,
              float overlay_safe_bottom) {
    const bool overlay = CurrentApplication().options.window.keyboard_avoidance == KeyboardAvoidance::Overlay;
    const float keyboard_top = std::max(0.0F, height - keyboard_overlap);
    if (overlay) {
      safe_area.bottom = overlay_safe_bottom;
    } else if (resize_ime_inset > 0.0F) {
      safe_area.bottom = 0.0F;
    }
    UiWindow::SetWindowMetrics({
        .viewport = {std::max(0.0F, width), std::max(0.0F, overlay ? height : height - resize_ime_inset)},
        .safe_area = safe_area,
        .keyboard_bounds = width > 0.0F && keyboard_top < height
                               ? std::optional{Rect{0.0F, keyboard_top, width, height - keyboard_top}}
                               : std::nullopt,
    });
    return !overlay;
  }

  void UpdateResourceConfiguration(std::string language_tag, float display_scale) {
    UiWindow::UpdateResourceConfiguration({Locale::FromLanguageTag(language_tag), display_scale});
  }

  ThemeBrightness QuerySystemThemeBrightness() const override {
    JNIEnv* environment = Environment();
    if (environment == nullptr || view_ == nullptr) return ThemeBrightness::Light;
    const bool dark = environment->CallBooleanMethod(view_, system_dark_theme_) == JNI_TRUE;
    if (environment->ExceptionCheck()) {
      throw std::runtime_error("HuxerUI Android system theme could not be read");
    }
    return dark ? ThemeBrightness::Dark : ThemeBrightness::Light;
  }

  void UpdateSystemTheme(bool dark) {
    if (IsInitialized()) UpdateSystemThemeBrightness(dark ? ThemeBrightness::Dark : ThemeBrightness::Light);
  }

  std::optional<std::vector<std::uint8_t>> CommitFrame() {
    if (!IsInitialized()) {
      return std::nullopt;
    }
    std::optional<std::vector<std::uint8_t>> semantics;
    frame_coordinator_.Commit([&] {
      const FrameCommit& commit = BuildFrameOrErrorPage([](const char* message) noexcept {
        __android_log_write(ANDROID_LOG_ERROR, "HuxerUI", message);
      });
      if (platform_views_ == nullptr) {
        throw std::logic_error("HuxerUI Android PlatformView host is not attached to UiWindow");
      }
      platform_views_->Commit(Environment(), commit.render_frame);
      InvalidateDamage(commit.render_frame.damage, frame_coordinator_.PaintInterrupted());
      if (commit.next_frame_deadline.has_value()) {
        RequestFrameAt(*commit.next_frame_deadline);
      }
      if (commit.semantic_frame && last_semantic_revision_ != commit.semantic_frame->revision) {
        semantics = EncodeAndroidSemanticFrame(*commit.semantic_frame);
        last_semantic_revision_ = commit.semantic_frame->revision;
      }
    });
    FlushDeferredFrame();
    return semantics;
  }

  void Pointer(PointerEventType type, PointerDeviceKind device_kind, std::int64_t pointer_id, float x, float y,
      PointerButton changed_button, PointerButton pressed_buttons, KeyModifiers modifiers) {
    // Android cancels touch delivery when the OS takes over the sequence.
    if (outgoing_drag_ && outgoing_drag_->PointerId() == pointer_id && type == PointerEventType::Cancel) return;
    UiWindow::HandlePointerEvent({
        type,
        pointer_id,
        {x, y},
        device_kind,
        changed_button,
        pressed_buttons,
        modifiers,
    });
  }

  bool Scroll(int action, ScrollInputEvent event) {
    if (action != AMOTION_EVENT_ACTION_SCROLL) {
      event.kind = ScrollInputKind::Gesture;
      switch (action) {
      case AMOTION_EVENT_ACTION_DOWN:
        event.phase = ScrollPhase::Begin;
        break;
      case AMOTION_EVENT_ACTION_MOVE:
        break;
      case AMOTION_EVENT_ACTION_UP:
        event.phase = ScrollPhase::End;
        break;
      case AMOTION_EVENT_ACTION_CANCEL:
        event.phase = ScrollPhase::Cancel;
        break;
      default:
        return false;
      }
    }
    const Point consumed = UiWindow::HandleScrollInput(event);
    return consumed.x != 0.0F || consumed.y != 0.0F;
  }

  bool BeginApplicationDrag(std::shared_ptr<WindowDrag> drag) override {
    auto* env = Environment();
    if (!env || outgoing_drag_ || !drag->Offer()) return false;
    const auto& offer = *drag->Offer();
    outgoing_id_ = next_external_drag++;
    if (const auto* content = offer.Content()) {
      if (!PublishAndroidItem(env, *content, [&](auto... values) {
            return env->CallBooleanMethod(view_, begin_content_drag_, outgoing_id_, values...) == JNI_TRUE;
          })) return false;
    } else if (!BeginFileDrag(env, offer)) {
      return false;
    }
    drag->SetPlatformCancel([this] {
      outgoing_drag_.reset();
      if (auto* env = Environment(); env && !env->ExceptionCheck()) env->CallVoidMethod(view_, cancel_external_drag_);
    });
    outgoing_drag_ = std::move(drag);
    return true;
  }

  bool BeginFileDrag(JNIEnv* env, const DragOffer& offer) {
    const auto count = std::visit([](const auto& items) -> std::size_t {
      if constexpr (requires { items.size(); }) return items.size();
      else return 0;
    }, offer.entries);
    if (count > INT_MAX / 3) return false;
    android::LocalRef<jclass> strings(env, env->FindClass("java/lang/String"));
    if (!strings) return false;
    // Per entry: local path or document URI, suggested promise name or directory marker, MIME type.
    android::LocalRef<jobjectArray> values(env,
        env->NewObjectArray(static_cast<jsize>(count * 3), strings.Get(), nullptr));
    if (!values) return false;
    auto put = [&](std::size_t index, const std::string& text) {
      const auto value = android::Utf8ToJavaString(env, text);
      if (!value) return false;
      env->SetObjectArrayElement(values.Get(), static_cast<jsize>(index), value.Get());
      return !env->ExceptionCheck();
    };
    AndroidFilePromises writers;
    if (const auto* promises = offer.Promises()) {
      for (std::size_t i = 0; i < count; ++i) {
        const auto& promise = (*promises)[i];
        if (!put(3 * i + 1, promise.name) || !put(3 * i + 2, promise.mime_type)) return false;
        writers.push_back(std::make_shared<FilePromiseWriter>(promise));
      }
    } else if (auto* paths = std::get_if<std::vector<File>>(&offer.entries)) {
      for (std::size_t i = 0; i < count; ++i) {
        if (!put(3 * i, (*paths)[i].Path())) return false;
      }
    } else {
      const auto& references = std::get<std::vector<FileReference>>(offer.entries);
      for (std::size_t i = 0; i < count; ++i) {
        const auto& reference = references[i];
        if (reference.Type() == FileType::Other) return false;
        try {
          auto file = reference.AsFile();
          if (!put(3 * i, file ? file->Path() : ProjectAndroidFileReference(reference).uri)) return false;
          if (reference.Type() == FileType::Directory && !put(3 * i + 1, "directory")) return false;
        } catch (const std::invalid_argument&) {
          return false;
        }
      }
    }
    if (!writers.empty()) {
      std::lock_guard lock(file_promise_mutex);
      file_promises.emplace(outgoing_id_, std::move(writers));
    }
    if (env->CallBooleanMethod(view_, begin_file_drag_, outgoing_id_, values.Get()) != JNI_TRUE ||
        env->ExceptionCheck()) {
      ReleaseFilePromises(outgoing_id_);
      return false;
    }
    return true;
  }

  bool LocalDrag(jlong identity, int action, Point position, bool copied) {
    auto drag = outgoing_drag_;
    if (!drag || identity != outgoing_id_) return false;
    switch (action) {
    case 2: // DragEvent.ACTION_DRAG_LOCATION
      return drag->Move(*this, position);
    case 3: // DragEvent.ACTION_DROP
      return drag->Drop(*this, position);
    case 4: // DragEvent.ACTION_DRAG_ENDED
      outgoing_drag_.reset();
      if (copied) drag->FinishCopy();
      else drag->Finish(false);
      break;
    case 6: // DragEvent.ACTION_DRAG_EXITED
      drag->Leave(*this);
      break;
    }
    return true;
  }

  bool ExternalDrag(std::uint64_t session, int phase, Point position, ExternalDropOffer offer, jobject incoming) {
    if (phase == 2) {
      UiWindow::HandleExternalDragExited(session);
      return false;
    }
    DropFormats formats;
    formats.content = [types = offer.content_types](const TransferFormats& requested) {
      return std::ranges::any_of(types, [&](const auto& mime) { return MatchesTransferFormat(requested, mime); });
    };
    if (phase == 0) return HandleExternalDragEntered(session, std::move(offer), position, std::move(formats));
    if (phase == 1) return HandleExternalDragMoved(session, std::move(offer), position, std::move(formats));
    if (!incoming || phase != 3) return false;
    JNIEnv* env = Environment();
    android::LocalRef<jclass> type(env, env->GetObjectClass(incoming));
    if (!type) return false;
    auto files = env->GetFieldID(type.Get(), "files", "Z");
    auto types = env->GetFieldID(type.Get(), "formats", "[[Ljava/lang/String;");
    if (!files || !types) return false;
    formats.files = env->GetBooleanField(incoming, files);
    android::LocalRef<jobjectArray> items(env, static_cast<jobjectArray>(env->GetObjectField(incoming, types)));
    if (!items) return false;
    const auto count = env->GetArrayLength(items.Get());
    offer.item_count = count;
    std::vector<std::vector<std::string>> entries(count);
    for (jsize i = 0; i < count; ++i) {
      android::LocalRef<jobjectArray> row(env, static_cast<jobjectArray>(env->GetObjectArrayElement(items.Get(), i)));
      if (!row) return false;
      for (jsize j = 0; j < env->GetArrayLength(row.Get()); ++j) {
        android::LocalRef<jstring> mime(env, static_cast<jstring>(env->GetObjectArrayElement(row.Get(), j)));
        if (!mime) return false;
        entries[i].push_back(android::JavaStringToUtf8(env, mime.Get()));
      }
    }
    // ClipDescription covers the whole clip. Only ACTION_DROP reveals which item owns each representation.
    formats.content = [entries = std::move(entries)](const TransferFormats& requested) {
      return std::ranges::all_of(entries, [&](const auto& types) {
        return std::ranges::any_of(types, [&](const auto& mime) { return MatchesTransferFormat(requested, mime); });
      });
    };
    return HandleExternalDrop(session, std::move(offer), position, [&](FileDropCompletion done) {
      const auto capture =
          env->GetMethodID(type.Get(), "captureFiles", "()Lorg/huxerui/HuxerUIExternalDrop$Operation;");
      android::LocalRef<jobject> operation(env, capture ? env->CallObjectMethod(incoming, capture) : nullptr);
      if (!operation) {
        done(TransferFailure<std::vector<FileReference>>(IoErrorCode::PermissionDenied));
        return std::function<void()>{};
      }
      return CaptureAndroidFileDrop(env, operation.Get())(std::move(done));
    }, [&](TransferFormats options) {
      return CaptureContent(env, type.Get(), incoming, std::move(options));
    }, std::move(formats));
  }

  Task<IoResult<std::vector<TransferItem>>> CaptureContent(JNIEnv* env, jclass type, jobject incoming,
                                                           TransferFormats formats) {
    auto types = AndroidTransferTypes(std::move(formats));
    auto requested = AndroidTypeArray(env, types);
    auto capture = env->GetMethodID(type, "captureContent", "([Ljava/lang/String;III)[Ljava/lang/Object;");
    auto access = env->GetFieldID(type, "access", "Lorg/huxerui/HuxerUIExternalDrop$Access;");
    if (!requested || !capture || !access) throw std::runtime_error("HuxerUI Android content bridge unavailable");
    android::LocalRef<jobjectArray> rows(env, static_cast<jobjectArray>(env->CallObjectMethod(incoming, capture,
        requested.Get(), static_cast<jint>(transfer_max_text_bytes), static_cast<jint>(transfer_max_image_bytes),
        static_cast<jint>(transfer_max_custom_bytes))));
    if (!rows || env->ExceptionCheck()) throw std::runtime_error("HuxerUI Android content capture failed");
    android::LocalRef<jobject> access_object(env, env->GetObjectField(incoming, access));
    auto grant = access_object ? RetainAndroidDragAccess(virtual_machine_, env, access_object.Get()) : nullptr;
    std::vector<Task<IoResult<TransferItem>>> reads;
    for (jsize i = 0; i < env->GetArrayLength(rows.Get()); ++i) {
      android::LocalRef<jobject> row(env, env->GetObjectArrayElement(rows.Get(), i));
      if (!row) throw std::runtime_error("HuxerUI Android content item unavailable");
      reads.push_back(ReadAndroidTransferItem(virtual_machine_, env, row.Get(), types, grant));
    }
    return CollectTransferItems(std::move(reads));
  }

  bool KeyEvent(KeyEventType type, jint key_code, std::string text, KeyModifiers modifiers, bool repeat) {
    return UiWindow::HandleKeyEvent({
        type,
        TranslateKey(key_code),
        std::move(text),
        modifiers,
        repeat,
    });
  }

  bool HandleBack(BackPhase phase, float progress) {
    return UiWindow::HandleBack({phase, progress});
  }

  /// Converts the Java window lifecycle value at the native boundary.
  /// @param state Active (0), inactive (1), or background (2); other values throw std::invalid_argument.
  void UpdateWindowLifecycleState(jint state) {
    switch (state) {
    case 0:
      UiWindow::UpdateWindowLifecycleState(WindowLifecycleState::Active);
      return;
    case 1:
      UiWindow::UpdateWindowLifecycleState(WindowLifecycleState::Inactive);
      return;
    case 2:
      UiWindow::UpdateWindowLifecycleState(WindowLifecycleState::Background);
      return;
    default:
      throw std::invalid_argument("HuxerUI Android application lifecycle state is invalid");
    }
  }

  bool ApplyTextInputCommand(
      TextInputSessionId session_id,
      AndroidTextInputOperation operation,
      std::string text,
      TextOffset argument0,
      TextOffset argument1,
      TextOffset
  ) {
    TextInputCommandBatch batch;
    batch.session_id = session_id;

    switch (operation) {
    case AndroidTextInputOperation::CommitText:
    case AndroidTextInputOperation::SetComposingText: {
      const TextInputContext context = UiWindow::QueryTextInputContext(session_id, 0, 0);
      const std::optional<TextOffset> inserted_length = Utf16Length(text);
      if (context.result_code != TextInputResultCode::Ok || !inserted_length.has_value()) {
        return false;
      }
      const TextRange target = context.composition.value_or(context.selection.Range());
      const std::optional<TextSelection> selection =
          AndroidCursorSelection(context, target, *inserted_length, argument0);
      if (!selection.has_value()) {
        return false;
      }
      TextInputCommand command;
      command.kind = operation == AndroidTextInputOperation::CommitText ? TextInputCommandKind::CommitText
                                                                        : TextInputCommandKind::UpdateComposition;
      command.selection_after = selection;
      command.text = std::move(text);
      batch.commands.push_back(std::move(command));
      break;
    }
    case AndroidTextInputOperation::FinishComposing: {
      TextInputCommand command;
      command.kind = TextInputCommandKind::FinishComposition;
      batch.commands.push_back(command);
      break;
    }
    case AndroidTextInputOperation::SetSelection: {
      TextInputCommand command;
      command.kind = TextInputCommandKind::SetSelection;
      command.selection_after = TextSelection{argument0, argument1};
      batch.commands.push_back(command);
      break;
    }
    case AndroidTextInputOperation::DeleteSurrounding:
    case AndroidTextInputOperation::DeleteSurroundingCodePoints: {
      TextInputCommand command;
      command.kind = TextInputCommandKind::DeleteSurrounding;
      command.delete_before = argument0;
      command.delete_after = argument1;
      command.delete_unit = operation == AndroidTextInputOperation::DeleteSurrounding ? TextInputUnit::Utf16CodeUnit
                                                                                      : TextInputUnit::UnicodeCodePoint;
      batch.commands.push_back(command);
      break;
    }
    case AndroidTextInputOperation::SetComposingRegion: {
      const TextInputContext context = UiWindow::QueryTextInputContext(session_id, 0, 0);
      if (context.result_code != TextInputResultCode::Ok) {
        return false;
      }
      const TextRange target{std::min(argument0, argument1), std::max(argument0, argument1)};
      if (context.composition == target) {
        return true;
      }
      if (context.composition.has_value()) {
        TextInputCommand finish;
        finish.kind = TextInputCommandKind::FinishComposition;
        batch.commands.push_back(finish);
      }
      TextInputCommand begin;
      begin.kind = TextInputCommandKind::BeginComposition;
      begin.target = target;
      batch.commands.push_back(begin);
      break;
    }
    }

    const TextInputApplyResult result = UiWindow::HandleTextInputCommands(batch);
    return result.result_code == TextInputResultCode::Ok;
  }

  bool PerformTextEditingAction(TextInputSessionId session_id, TextEditingAction action) {
    return (session_id == 0 ||
            UiWindow::QueryTextInputContext(session_id, 0, 0).result_code == TextInputResultCode::Ok) &&
           UiWindow::PerformTextEditingAction(action);
  }

  bool PerformSemanticAction(jint node_id, jint action_kind, std::string text, jlong argument0, jlong argument1,
                             jdouble number, jfloat x, jfloat y, jlong custom_id) {
    const std::optional<SemanticActionKind> semantic_action = ToSemanticAction(action_kind);
    if (node_id <= 0 || !semantic_action.has_value()) {
      return false;
    }
    SemanticAction action;
    action.kind = *semantic_action;
    switch (action.kind) {
    case SemanticActionKind::SetText:
      action.value = std::move(text);
      break;
    case SemanticActionKind::SetSelection:
      action.value = TextRange{static_cast<TextOffset>(argument0), static_cast<TextOffset>(argument1)};
      break;
    case SemanticActionKind::SetSelected:
      if (argument0 != 0 && argument0 != 1) {
        return false;
      }
      action.value = argument0 != 0;
      break;
    case SemanticActionKind::SetValue:
      action.value = static_cast<double>(number);
      break;
    case SemanticActionKind::Scroll:
      action.value = Point{x, y};
      break;
    case SemanticActionKind::Custom:
      action.value = static_cast<std::uint64_t>(custom_id);
      break;
    case SemanticActionKind::Activate:
    case SemanticActionKind::Focus:
    case SemanticActionKind::Increment:
    case SemanticActionKind::Decrement:
    case SemanticActionKind::ShowOnScreen:
    case SemanticActionKind::Expand:
    case SemanticActionKind::Collapse:
    case SemanticActionKind::Dismiss:
      action.value = std::monostate{};
      break;
    }
    return UiWindow::PerformSemanticAction(static_cast<SemanticNodeId>(node_id), action);
  }

  /// Borrows the original Java View for a presentation request on the application thread.
  /// @return UiWindow-owned JNI reference, valid only while this window attachment remains live.
  jobject NativeView() const noexcept { return view_; }

  android::LocalRef<jobject> LocalWindowView() const {
    auto* environment = Environment();
    return environment ? android::LocalRef<jobject>{environment, environment->NewLocalRef(view_)}
                       : android::LocalRef<jobject>{};
  }

  void RequestFrameAt(double deadline) override {
    if (const std::optional<double> scheduled = frame_coordinator_.Request(deadline, Now(), view_ != nullptr)) {
      ScheduleFrame(*scheduled);
    }
  }

  void BeginDraw() {
    if (frame_coordinator_.DeferPaintIfCommitting()) return;
    frame_coordinator_.BeginPaint();
    renderer_.BeginDraw();
  }

  void DrawBase(JNIEnv* environment, jobject canvas) {
    if (!frame_coordinator_.DeferPaintIfCommitting() && platform_views_ != nullptr) {
      platform_views_->DrawBase(environment, canvas);
    }
  }

  void DrawSlice(JNIEnv* environment, jobject canvas, std::size_t first_command, std::size_t command_count) {
    if (!frame_coordinator_.DeferPaintIfCommitting() && platform_views_ != nullptr) {
      platform_views_->DrawSlice(environment, canvas, first_command, command_count);
    }
  }

  bool CompleteBackdropCapture(JNIEnv* environment, jlong revision, jint generation, jint texture,
                               jfloatArray transform) {
    return renderer_.CompleteBackdropCapture(environment, revision, generation, texture, transform);
  }

  void SetTextureLayerSurface(
      JNIEnv* environment, std::uint64_t identity, jobject surface, int pixel_width, int pixel_height
  ) {
    if (platform_views_ != nullptr) {
      platform_views_->SetTextureLayerSurface(environment, identity, surface, pixel_width, pixel_height);
    }
  }

  void ClearTextureLayerSurface(std::uint64_t identity) noexcept {
    if (platform_views_ != nullptr) {
      platform_views_->ClearTextureLayerSurface(identity);
    }
  }

  void EndDraw() {
    if (frame_coordinator_.DeferPaintIfCommitting()) return;
    if (const std::optional<double> deadline = frame_coordinator_.EndPaint(view_ != nullptr)) {
      ScheduleFrame(*deadline);
    }
  }

  void ShutdownPlatformViews() {
    if (platform_views_ != nullptr) {
      platform_views_->Shutdown(Environment());
      platform_views_.reset();
    }
  }

  std::optional<std::uint64_t> HitTestPlatformView(Point point) const {
    return platform_views_ == nullptr ? std::nullopt : platform_views_->HitTest(point);
  }

  void SynchronizePlatformViewFocus(std::optional<std::uint64_t> identity, bool focus_visible) {
    if (platform_views_ != nullptr) {
      platform_views_->SynchronizeFocus(identity, focus_visible);
    }
  }

  bool MoveFocusFromPlatformView(std::uint64_t identity, bool reverse) {
    return platform_views_ != nullptr && platform_views_->MoveFocus(identity, reverse);
  }

  double Now() const noexcept override {
    using Clock = std::chrono::steady_clock;
    return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
  }

  ScrollPhysics ScrollDefaults() const noexcept override {
    return scroll_defaults_;
  }

  void SetSystemBarsContentBrightness(
      SystemBarContentBrightness status_bar, SystemBarContentBrightness navigation_bar
  ) override {
    JNIEnv* environment = Environment();
    if (environment == nullptr || view_ == nullptr) {
      return;
    }
    environment->CallVoidMethod(view_, set_system_bars_content_brightness_, static_cast<jint>(status_bar),
                                static_cast<jint>(navigation_bar));
  }

  void SetPointerCursor(PointerCursorKind kind) override {
    JNIEnv* environment = Environment();
    if (environment != nullptr && view_ != nullptr) {
      environment->CallVoidMethod(view_, set_pointer_cursor_, static_cast<jint>(kind));
    }
  }

private:
  friend android::PlatformEnv android::GetPlatformEnv(UiWindow& ui_window);

  void ScheduleFrame(double deadline) {
    JNIEnv* environment = Environment();
    if (environment == nullptr || view_ == nullptr) {
      return;
    }
    const double delay_seconds = std::max(0.0, deadline - Now());
    double delay_milliseconds = std::ceil(delay_seconds * 1000.0);
    if (!std::isfinite(delay_milliseconds) || delay_milliseconds <= 0.0) {
      delay_milliseconds = 0.0;
    }
    const double bounded = std::min(delay_milliseconds, static_cast<double>(std::numeric_limits<jlong>::max()));
    environment->CallVoidMethod(view_, schedule_frame_, static_cast<jlong>(bounded));
  }

  void FlushDeferredFrame() {
    if (const std::optional<double> deadline = frame_coordinator_.TakeDeferred(view_ != nullptr)) {
      ScheduleFrame(*deadline);
    }
  }

  void InvalidateDamage(const DamageRegion& damage, bool repaint) {
    JNIEnv* environment = Environment();
    if (environment == nullptr || view_ == nullptr || (!repaint && !damage.full && damage.rects.empty())) {
      return;
    }
    environment->CallVoidMethod(view_, invalidate_full_frame_);
    if (!environment->ExceptionCheck()) {
      frame_coordinator_.MarkPaintPending();
    }
  }

public:
  FontMetrics Metrics(const Font& font) override {
    JNIEnv* environment = Environment();
    if (environment == nullptr || view_ == nullptr) {
      return {};
    }
    jbyteArray family = ToByteArray(environment, AndroidFontName(font));
    if (family == nullptr) {
      return {};
    }
    auto* result = static_cast<jfloatArray>(environment->CallObjectMethod(
        view_,
        font_metrics_,
        font.Size(),
        static_cast<jint>(font.FamilyKind()),
        family,
        static_cast<jint>(font.Weight()),
        static_cast<jint>(font.Slant())
    ));
    environment->DeleteLocalRef(family);
    if (environment->ExceptionCheck()) {
      if (result != nullptr) {
        environment->DeleteLocalRef(result);
      }
      return {};
    }
    if (result == nullptr || environment->GetArrayLength(result) < 7) {
      if (result != nullptr) {
        environment->DeleteLocalRef(result);
      }
      return {};
    }
    jfloat values[7]{};
    environment->GetFloatArrayRegion(result, 0, 7, values);
    environment->DeleteLocalRef(result);
    if (environment->ExceptionCheck()) {
      return {};
    }
    return {values[0], values[1], values[2], values[3], values[4], values[5], values[6]};
  }

  TextRunMetrics
  MeasureRun(std::string_view text, const TextStyle& style, const TextShapingOptions& options = {}) override {
    if (text.find_first_of("\r\n") != std::string_view::npos) {
      throw std::invalid_argument("HuxerUI text runs must not contain line breaks");
    }
    JNIEnv* environment = Environment();
    if (environment == nullptr || view_ == nullptr) {
      return {};
    }
    jbyteArray bytes = ToByteArray(environment, text);
    jbyteArray family = ToByteArray(environment, AndroidFontName(style.font));
    jbyteArray locale = ToByteArray(environment, options.locale);
    if (bytes == nullptr || family == nullptr || locale == nullptr) {
      if (bytes != nullptr) {
        environment->DeleteLocalRef(bytes);
      }
      if (family != nullptr) {
        environment->DeleteLocalRef(family);
      }
      if (locale != nullptr) {
        environment->DeleteLocalRef(locale);
      }
      return {};
    }
    auto* result = static_cast<jfloatArray>(environment->CallObjectMethod(
        view_,
        measure_text_run_,
        bytes,
        style.font.Size(),
        static_cast<jint>(style.font.FamilyKind()),
        family,
        static_cast<jint>(style.font.Weight()),
        static_cast<jint>(style.font.Slant()),
        static_cast<jint>(style.decoration),
        static_cast<jint>(options.direction),
        locale
    ));
    environment->DeleteLocalRef(locale);
    environment->DeleteLocalRef(family);
    environment->DeleteLocalRef(bytes);
    if (environment->ExceptionCheck()) {
      if (result != nullptr) {
        environment->DeleteLocalRef(result);
      }
      return {};
    }
    if (result == nullptr || environment->GetArrayLength(result) < 12) {
      if (result != nullptr) {
        environment->DeleteLocalRef(result);
      }
      return {};
    }
    jfloat values[12]{};
    environment->GetFloatArrayRegion(result, 0, 12, values);
    environment->DeleteLocalRef(result);
    if (environment->ExceptionCheck()) {
      return {};
    }
    const FontMetrics metrics{
        values[5],
        values[6],
        values[7],
        values[8],
        values[9],
        values[10],
        values[11],
    };
    return {values[0], {values[1], values[2], values[3], values[4]}, metrics};
  }

  TextLayoutMetrics MeasureText(const AttributedText& text, const TextStyle& style, float max_width,
      const TextLayoutOptions& options = {}) override {
    JNIEnv* environment = Environment();
    if (environment == nullptr || view_ == nullptr) {
      return {};
    }
    auto attributes = AndroidTextAttributes(environment, text, style);
    if (!attributes) {
      return {};
    }
    jbyteArray bytes = ToByteArray(environment, text.PlainText());
    jbyteArray family = ToByteArray(environment, AndroidFontName(style.font));
    jbyteArray locale = ToByteArray(environment, options.shaping.locale);
    if (bytes == nullptr || family == nullptr || locale == nullptr) {
      if (bytes != nullptr) {
        environment->DeleteLocalRef(bytes);
      }
      if (family != nullptr) {
        environment->DeleteLocalRef(family);
      }
      if (locale != nullptr) {
        environment->DeleteLocalRef(locale);
      }
      return {};
    }
    auto* result = static_cast<jfloatArray>(environment->CallObjectMethod(view_, measure_text_, bytes,
        style.font.Size(), max_width, static_cast<jint>(style.font.FamilyKind()), family,
        static_cast<jint>(style.font.Weight()), static_cast<jint>(style.font.Slant()),
        static_cast<jint>(options.align), static_cast<jint>(options.wrap), static_cast<jint>(options.shaping.direction),
        locale, attributes.Get()));
    environment->DeleteLocalRef(locale);
    environment->DeleteLocalRef(family);
    environment->DeleteLocalRef(bytes);
    if (environment->ExceptionCheck()) {
      if (result != nullptr) {
        environment->DeleteLocalRef(result);
      }
      return {};
    }
    if (result == nullptr || environment->GetArrayLength(result) < 5) {
      if (result != nullptr) {
        environment->DeleteLocalRef(result);
      }
      return {};
    }
    jfloat values[5]{};
    environment->GetFloatArrayRegion(result, 0, 5, values);
    environment->DeleteLocalRef(result);
    if (environment->ExceptionCheck()) {
      return {};
    }
    return {
        {values[0], values[1]},
        values[2],
        values[3],
        static_cast<std::size_t>(std::max(0.0F, values[4])),
    };
  }

  std::unique_ptr<TextLayoutBackend> CreatePlatformTextLayout(
      const AttributedText& text, const TextStyle& style,
      float max_width, const TextLayoutOptions& options = {}) override {
    JNIEnv* environment = Environment();
    if (environment == nullptr || view_ == nullptr) {
      return {};
    }
    auto attributes = AndroidTextAttributes(environment, text, style);
    if (!attributes) {
      return {};
    }
    jbyteArray bytes = ToByteArray(environment, text.PlainText());
    jbyteArray family = ToByteArray(environment, AndroidFontName(style.font));
    jbyteArray locale = ToByteArray(environment, options.shaping.locale);
    if (bytes == nullptr || family == nullptr || locale == nullptr) {
      if (bytes != nullptr) {
        environment->DeleteLocalRef(bytes);
      }
      if (family != nullptr) {
        environment->DeleteLocalRef(family);
      }
      if (locale != nullptr) {
        environment->DeleteLocalRef(locale);
      }
      return {};
    }
    jobject layout = environment->CallObjectMethod(view_, create_text_layout_, bytes, style.font.Size(), max_width,
        static_cast<jint>(style.font.FamilyKind()), family, static_cast<jint>(style.font.Weight()),
        static_cast<jint>(style.font.Slant()), static_cast<jint>(style.decoration), static_cast<jint>(options.align),
        static_cast<jint>(options.wrap), static_cast<jint>(options.shaping.direction), locale, attributes.Get());
    environment->DeleteLocalRef(locale);
    environment->DeleteLocalRef(family);
    environment->DeleteLocalRef(bytes);
    if (environment->ExceptionCheck()) {
      if (layout != nullptr) {
        environment->DeleteLocalRef(layout);
      }
      return {};
    }
    if (layout == nullptr) {
      return {};
    }
    std::unique_ptr<TextLayoutBackend> result = CreateAndroidTextLayout(virtual_machine_, environment, layout);
    environment->DeleteLocalRef(layout);
    return result;
  }

  PlatformTextInput* TextInput() noexcept override {
    return this;
  }

  ResourceConfiguration Configuration() const {
    JNIEnv* environment = Environment();
    if (environment == nullptr || view_ == nullptr) {
      return {};
    }
    auto* locale_bytes = static_cast<jbyteArray>(environment->CallObjectMethod(view_, resource_locale_));
    if (environment->ExceptionCheck()) {
      throw std::runtime_error("HuxerUI Android resource locale could not be read");
    }
    const std::string language_tag =
        locale_bytes == nullptr ? std::string{"en"} : FromByteArray(environment, locale_bytes);
    if (locale_bytes != nullptr) {
      environment->DeleteLocalRef(locale_bytes);
    }
    const float scale = environment->CallFloatMethod(view_, resource_scale_);
    if (environment->ExceptionCheck()) {
      throw std::runtime_error("HuxerUI Android resource scale could not be read");
    }
    return {Locale::FromLanguageTag(language_tag), scale};
  }

  void Start(
      TextInputSessionId session_id,
      const TextInputConfiguration& configuration,
      const TextInputState& state,
      const TextInputGeometry& geometry
  ) override {
    CallTextInput(start_text_input_, session_id, configuration, state, geometry);
  }

  void Update(TextInputSessionId session_id, const TextInputState& state, const TextInputGeometry& geometry) override {
    JNIEnv* environment = Environment();
    if (environment == nullptr || view_ == nullptr) {
      return;
    }
    const TextRange composition = state.composition.value_or(TextRange{-1, -1});
    environment->CallVoidMethod(
        view_,
        update_text_input_,
        static_cast<jlong>(session_id),
        static_cast<jlong>(state.revision),
        static_cast<jlong>(state.selection.anchor),
        static_cast<jlong>(state.selection.active),
        static_cast<jint>(state.selection.affinity),
        static_cast<jlong>(composition.start),
        static_cast<jlong>(composition.end),
        static_cast<jint>(geometry.result_code),
        geometry.caret.x,
        geometry.caret.y,
        geometry.caret.width,
        geometry.caret.height
    );
  }

  void Restart(
      TextInputSessionId session_id,
      const TextInputConfiguration& configuration,
      const TextInputState& state,
      const TextInputGeometry& geometry
  ) override {
    CallTextInput(restart_text_input_, session_id, configuration, state, geometry);
  }

  void Stop(TextInputSessionId session_id) override {
    JNIEnv* environment = Environment();
    if (environment != nullptr && view_ != nullptr) {
      environment->CallVoidMethod(view_, stop_text_input_, static_cast<jlong>(session_id));
    }
  }

  void RequestShowKeyboard(TextInputSessionId session_id) override {
    RequestKeyboard(session_id, JNI_TRUE);
  }

  void RequestHideKeyboard(TextInputSessionId session_id) override {
    RequestKeyboard(session_id, JNI_FALSE);
  }

private:
  void RequestKeyboard(TextInputSessionId session_id, jboolean show) {
    JNIEnv* environment = Environment();
    if (environment != nullptr && view_ != nullptr) {
      environment->CallVoidMethod(view_, request_text_input_keyboard_, static_cast<jlong>(session_id), show);
    }
  }

  std::shared_ptr<FilePickerTransport> CreateFilePickerTransport() override {
    return CreateAndroidFilePickerTransport(virtual_machine_, Environment(), view_, context_);
  }

  void CallTextInput(
      jmethodID method,
      TextInputSessionId session_id,
      const TextInputConfiguration& configuration,
      const TextInputState& state,
      const TextInputGeometry& geometry
  ) {
    JNIEnv* environment = Environment();
    if (environment == nullptr || view_ == nullptr) {
      return;
    }
    const TextRange composition = state.composition.value_or(TextRange{-1, -1});
    environment->CallVoidMethod(
        view_,
        method,
        static_cast<jlong>(session_id),
        static_cast<jint>(configuration.type),
        static_cast<jint>(configuration.capitalization),
        static_cast<jint>(configuration.action),
        configuration.multiline ? JNI_TRUE : JNI_FALSE,
        configuration.secure ? JNI_TRUE : JNI_FALSE,
        configuration.autocorrect ? JNI_TRUE : JNI_FALSE,
        static_cast<jlong>(state.revision),
        static_cast<jlong>(state.selection.anchor),
        static_cast<jlong>(state.selection.active),
        static_cast<jint>(state.selection.affinity),
        static_cast<jlong>(composition.start),
        static_cast<jlong>(composition.end),
        static_cast<jint>(geometry.result_code),
        geometry.caret.x,
        geometry.caret.y,
        geometry.caret.width,
        geometry.caret.height
    );
  }

  JNIEnv* Environment() const noexcept {
    if (virtual_machine_ == nullptr) {
      return nullptr;
    }
    JNIEnv* environment = nullptr;
    if (virtual_machine_->GetEnv(reinterpret_cast<void**>(&environment), JNI_VERSION_1_6) != JNI_OK) {
      return nullptr;
    }
    return environment;
  }

  ScrollPhysics scroll_defaults_;
  AndroidRenderer renderer_;
  std::unique_ptr<AndroidPlatformViews> platform_views_;
  JavaVM* virtual_machine_ = nullptr;
  jobject view_ = nullptr;
  jobject context_ = nullptr;
  jmethodID schedule_frame_ = nullptr;
  jmethodID invalidate_full_frame_ = nullptr;
  jmethodID font_metrics_ = nullptr;
  jmethodID measure_text_ = nullptr;
  jmethodID measure_text_run_ = nullptr;
  jmethodID create_text_layout_ = nullptr;
  jmethodID start_text_input_ = nullptr;
  jmethodID update_text_input_ = nullptr;
  jmethodID restart_text_input_ = nullptr;
  jmethodID stop_text_input_ = nullptr;
  jmethodID request_text_input_keyboard_ = nullptr;
  jmethodID resource_locale_ = nullptr;
  jmethodID resource_scale_ = nullptr;
  jmethodID system_dark_theme_ = nullptr;
  jmethodID set_system_bars_content_brightness_ = nullptr;
  jmethodID set_pointer_cursor_ = nullptr;
  jmethodID begin_content_drag_ = nullptr;
  jmethodID begin_file_drag_ = nullptr;
  jmethodID cancel_external_drag_ = nullptr;
  std::shared_ptr<WindowDrag> outgoing_drag_;
  jlong outgoing_id_ = 0;
  FrameCoordinator frame_coordinator_;
  std::optional<std::uint64_t> last_semantic_revision_;
};


jobject AndroidWindowView(UiWindow& ui_window) {
  HUXERUI_DISCARD(android::GetPlatformEnv(ui_window));
  return static_cast<AndroidUiWindow&>(ui_window).NativeView();
}

jobject CurrentAndroidPresentationView() {
  const auto source = CurrentExecutionContext();
  if (!source || !source->requires_ui) return nullptr;
  const auto ui = source->ui.lock();
  auto* ui_window = ui ? dynamic_cast<AndroidUiWindow*>(ui->ui_window) : nullptr;
  if (!ui_window) throw std::logic_error("HuxerUI Android presentation source is no longer attached");
  return ui_window->NativeView();
}

AndroidUiWindow* Session(jlong handle) {
  return reinterpret_cast<AndroidUiWindow*>(static_cast<std::uintptr_t>(handle));
}

std::unique_ptr<OffscreenRenderer> OffscreenRenderer::Create() {
  auto& runtime = *CurrentApplicationRuntime()->owner;
  const auto platform = android::GetPlatformEnv(runtime);
  auto* environment = platform.jni;
  const android::LocalRef<jclass> view_type(environment, environment->FindClass("org/huxerui/HuxerUIView"));
  if (!view_type) throw std::runtime_error("HuxerUI could not find its Android drawing host");
  const auto constructor = environment->GetMethodID(view_type.Get(), "<init>", "(Landroid/content/Context;)V");
  if (!constructor) throw std::runtime_error("HuxerUI could not find the Android drawing host constructor");
  const android::LocalRef<jobject> view(environment,
      environment->NewObject(view_type.Get(), constructor, platform.context));
  if (!view || environment->ExceptionCheck()) {
    throw std::runtime_error("HuxerUI could not create its Android drawing host");
  }
  return std::make_unique<OffscreenRendererImpl<AndroidUiWindow>>(
      environment, view.Get(), static_cast<AndroidRuntime&>(runtime), WindowLifecycleState::Background,
      ScrollPhysics{.decay = ScrollDecay::Spline()}, false);
}

} // namespace huxerui::detail

namespace huxerui::android {

PlatformEnv GetPlatformEnv(Runtime& runtime) {
  const auto application = huxerui::detail::CurrentApplicationRuntime();
  auto* platform = dynamic_cast<huxerui::detail::AndroidRuntime*>(&runtime);
  if (!platform || application->owner != platform) {
    throw std::logic_error("HuxerUI Android platform factory requires its original application host");
  }
  JNIEnv* environment = platform->Environment();
  if (!environment || !platform->Context()) {
    throw std::logic_error("HuxerUI Android application host is unavailable");
  }
  return {environment, platform->Context()};
}

PlatformEnv GetPlatformEnv(UiWindow& ui_window) {
  HUXERUI_DISCARD(huxerui::detail::CurrentApplicationRuntime());
  auto* platform = dynamic_cast<huxerui::detail::AndroidUiWindow*>(&ui_window);
  if (platform == nullptr) {
    throw std::logic_error("HuxerUI Android platform factory requires an Android host");
  }
  JNIEnv* environment = platform->Environment();
  if (environment == nullptr || platform->context_ == nullptr) {
    throw std::logic_error("HuxerUI Android platform host is unavailable");
  }
  return {environment, platform->context_};
}

LocalRef<jobject> GetWindowView(const WindowHandle& window) {
  auto* attachment = dynamic_cast<huxerui::detail::AndroidUiWindow*>(
      huxerui::detail::WindowService::AttachedWindow(window));
  return attachment ? attachment->LocalWindowView() : LocalRef<jobject>{};
}

} // namespace huxerui::android

extern "C" JNIEXPORT jlong JNICALL Java_org_huxerui_HuxerUIApplication_nativeInitialize(
    JNIEnv* environment, jclass, jobject host, jboolean foreground, jint lifecycle,
    jint kind, jstring value, jstring name, jlong size, jstring content_type, jboolean writable, jbyteArray data) {
  try {
    if (huxerui::detail::active_application) throw std::logic_error("HuxerUI Android application is already running");
    if (lifecycle < 0 || lifecycle > 2) throw std::invalid_argument("HuxerUI Android application lifecycle is invalid");
    const huxerui::detail::AndroidApplicationActivationInput input{
        .kind = kind, .value = value, .file_name = name, .file_size = size,
        .content_type = content_type, .writable = writable, .data = data,
    };
    auto application = std::make_shared<huxerui::detail::AndroidRuntime>(
        environment, host, std::make_shared<huxerui::detail::AndroidUiThreadDispatcher>());
    application->Start(environment, foreground == JNI_TRUE,
        static_cast<huxerui::ApplicationLifecycleState>(lifecycle), input);
    application->identity = huxerui::detail::next_application_identity++;
    const auto identity = application->identity;
    application->on_stopped = [identity] {
      if (huxerui::detail::active_application && huxerui::detail::active_application->identity == identity) {
        huxerui::detail::active_application.reset();
      }
    };
    huxerui::detail::active_application = std::move(application);
    return static_cast<jlong>(identity);
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
    return 0;
  }
}

extern "C" JNIEXPORT void JNICALL Java_org_huxerui_HuxerUIApplication_nativeRequestShutdown(
    JNIEnv* environment, jclass, jlong identity) {
  try {
    if (auto application = huxerui::detail::ApplicationHost(identity)) application->RequestShutdown();
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
}

extern "C" JNIEXPORT jboolean JNICALL Java_org_huxerui_HuxerUIApplication_nativeSystemTaskEvent(
    JNIEnv* environment, jclass, jlong identity, jobject event) {
  try {
    if (auto application = huxerui::detail::ApplicationHost(identity)) {
      return application->ReceiveSystemTaskEvent(huxerui::android::JavaPlatformPayloadToCpp(environment, event))
                 ? JNI_TRUE
                 : JNI_FALSE;
    }
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
  return JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL Java_org_huxerui_HuxerUIApplication_nativeDrainTasks(
    JNIEnv* environment, jclass, jlong identity) {
  try {
    if (auto application = huxerui::detail::ApplicationHost(identity)) application->Dispatcher()->Drain();
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
}

extern "C" JNIEXPORT void JNICALL Java_org_huxerui_HuxerUIApplication_nativeUpdateLifecycleState(
    JNIEnv* environment, jclass, jlong identity, jint state) {
  try {
    if (state < 0 || state > 2) throw std::invalid_argument("HuxerUI Android application lifecycle is invalid");
    if (auto application = huxerui::detail::ApplicationHost(identity)) {
      application->UpdateApplicationLifecycleState(static_cast<huxerui::ApplicationLifecycleState>(state));
    }
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
}

extern "C" JNIEXPORT void JNICALL Java_org_huxerui_HuxerUIApplication_nativeUpdateResources(
    JNIEnv* environment, jclass, jlong identity) {
  try {
    if (auto application = huxerui::detail::ApplicationHost(identity)) {
      application->UpdateResourceConfiguration(application->Configuration());
    }
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
}

extern "C" JNIEXPORT void JNICALL Java_org_huxerui_HuxerUIApplication_nativeHandleActivation(
    JNIEnv* environment, jclass, jlong identity, jint kind, jstring value, jstring name, jlong size,
    jstring content_type, jboolean writable, jbyteArray data) {
  try {
    if (auto application = huxerui::detail::ApplicationHost(identity)) {
      const huxerui::detail::AndroidApplicationActivationInput input{
          .kind = kind, .value = value, .file_name = name, .file_size = size,
          .content_type = content_type, .writable = writable, .data = data,
      };
      if (auto activation = huxerui::detail::DecodeAndroidApplicationActivation(
              application->VirtualMachine(), environment, application->Context(), input)) {
        application->HandleApplicationActivation(std::move(*activation));
      }
    }
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
}

extern "C" JNIEXPORT jlong JNICALL Java_org_huxerui_HuxerUIView_nativeCreate(
    JNIEnv* environment, jclass, jobject view, jint lifecycle, jfloat friction, jfloat minimum_velocity,
    jfloat maximum_velocity) {
  try {
    auto application = huxerui::detail::active_application;
    if (!application) throw std::logic_error("HuxerUI Android application has not been initialized");
    auto session = std::make_unique<huxerui::detail::AndroidUiWindow>(
        environment, view, *application, static_cast<huxerui::WindowLifecycleState>(lifecycle),
        huxerui::ScrollPhysics{.decay = huxerui::ScrollDecay::Spline(friction),
                               .minimum_fling_velocity = minimum_velocity,
                               .maximum_fling_velocity = maximum_velocity});
    return static_cast<jlong>(reinterpret_cast<std::uintptr_t>(session.release()));
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
    return 0;
  }
}

extern "C" JNIEXPORT void JNICALL Java_org_huxerui_HuxerUIView_nativeUpdateWindowLifecycleState(
    JNIEnv* environment, jclass, jlong handle, jint lifecycle_state
) {
  try {
    if (auto* session = huxerui::detail::Session(handle)) {
      session->UpdateWindowLifecycleState(lifecycle_state);
    }
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
}

extern "C" JNIEXPORT void JNICALL Java_org_huxerui_HuxerUIView_nativeDestroy(JNIEnv*, jclass, jlong handle) {
  delete huxerui::detail::Session(handle);
}

extern "C" JNIEXPORT jboolean JNICALL Java_org_huxerui_HuxerUIView_nativeResize(
    JNIEnv* environment, jclass, jlong handle, jfloat width, jfloat height, jfloat safe_left, jfloat safe_top,
    jfloat safe_right, jfloat safe_bottom, jfloat resize_ime_inset, jfloat keyboard_overlap, jfloat overlay_safe_bottom
) {
  try {
    if (auto* session = huxerui::detail::Session(handle)) {
      return session->Resize(width, height, {safe_top, safe_right, safe_bottom, safe_left}, resize_ime_inset,
                             keyboard_overlap, overlay_safe_bottom);
    }
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
  return JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL Java_org_huxerui_HuxerUIView_nativeUpdateResourceConfiguration(
    JNIEnv* environment, jclass, jlong handle, jbyteArray language_tag, jfloat display_scale
) {
  try {
    if (auto* session = huxerui::detail::Session(handle)) {
      session->UpdateResourceConfiguration(huxerui::detail::FromByteArray(environment, language_tag), display_scale);
    }
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
}

extern "C" JNIEXPORT void JNICALL Java_org_huxerui_HuxerUIView_nativeUpdateSystemTheme(
    JNIEnv* environment, jclass, jlong handle, jboolean dark
) {
  try {
    if (auto* session = huxerui::detail::Session(handle)) session->UpdateSystemTheme(dark == JNI_TRUE);
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
}

extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_huxerui_HuxerUIView_nativeCommitFrame(JNIEnv* environment, jclass, jlong handle) {
  try {
    if (auto* session = huxerui::detail::Session(handle)) {
      const std::optional<std::vector<std::uint8_t>> semantics = session->CommitFrame();
      return semantics.has_value() ? huxerui::detail::ToByteArray(environment, *semantics) : nullptr;
    }
    return nullptr;
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
    return nullptr;
  }
}

extern "C" JNIEXPORT jboolean JNICALL Java_org_huxerui_HuxerUIView_nativePerformSemanticAction(
    JNIEnv* environment, jclass, jlong handle, jint node_id, jint action_kind, jbyteArray text, jlong argument0,
    jlong argument1, jdouble number, jfloat x, jfloat y, jlong custom_id
) {
  try {
    auto* session = huxerui::detail::Session(handle);
    if (session == nullptr) {
      return JNI_FALSE;
    }
    const bool handled = session->PerformSemanticAction(
        node_id, action_kind, huxerui::detail::FromByteArray(environment, text), argument0, argument1, number, x, y,
        custom_id
    );
    return handled ? JNI_TRUE : JNI_FALSE;
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
    return JNI_FALSE;
  }
}

extern "C" JNIEXPORT void JNICALL
Java_org_huxerui_HuxerUIView_nativeBeginDraw(JNIEnv* environment, jclass, jlong handle) {
  try {
    if (auto* session = huxerui::detail::Session(handle)) {
      session->BeginDraw();
    }
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
}

extern "C" JNIEXPORT void JNICALL
Java_org_huxerui_HuxerUIView_nativeDrawBase(JNIEnv* environment, jclass, jlong handle, jobject canvas) {
  try {
    if (auto* session = huxerui::detail::Session(handle)) {
      session->DrawBase(environment, canvas);
    }
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
}

extern "C" JNIEXPORT void JNICALL Java_org_huxerui_HuxerUIView_nativeDrawSlice(
    JNIEnv* environment, jclass, jlong handle, jobject canvas, jlong first_command, jlong command_count
) {
  try {
    if (first_command < 0 || command_count < 0) {
      throw std::invalid_argument("HuxerUI Android RenderComposition slice indices must not be negative");
    }
    if (auto* session = huxerui::detail::Session(handle)) {
      session->DrawSlice(
          environment,
          canvas,
          static_cast<std::size_t>(first_command),
          static_cast<std::size_t>(command_count)
      );
    }
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
}

extern "C" JNIEXPORT jboolean JNICALL Java_org_huxerui_HuxerUIView_nativeCompleteBackdropCapture(
    JNIEnv* environment, jclass, jlong handle, jlong revision, jint generation, jint texture, jfloatArray transform
) {
  try {
    auto* session = huxerui::detail::Session(handle);
    return session && session->CompleteBackdropCapture(environment, revision, generation, texture, transform)
        ? JNI_TRUE : JNI_FALSE;
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
    return JNI_FALSE;
  }
}

extern "C" JNIEXPORT void JNICALL Java_org_huxerui_HuxerUIView_nativeSetTextureLayerSurface(
    JNIEnv* environment, jclass, jlong handle, jlong identity, jobject surface, jint pixel_width, jint pixel_height
) {
  try {
    if (identity <= 0 || surface == nullptr || pixel_width <= 0 || pixel_height <= 0) {
      throw std::invalid_argument("HuxerUI Android texture layer Surface arguments must be valid");
    }
    if (auto* session = huxerui::detail::Session(handle)) {
      session->SetTextureLayerSurface(
          environment, static_cast<std::uint64_t>(identity), surface, static_cast<int>(pixel_width),
          static_cast<int>(pixel_height)
      );
    }
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
}

extern "C" JNIEXPORT void JNICALL
Java_org_huxerui_HuxerUIView_nativeClearTextureLayerSurface(JNIEnv*, jclass, jlong handle, jlong identity) {
  if (identity > 0) {
    if (auto* session = huxerui::detail::Session(handle)) {
      session->ClearTextureLayerSurface(static_cast<std::uint64_t>(identity));
    }
  }
}

extern "C" JNIEXPORT void JNICALL
Java_org_huxerui_HuxerUIView_nativeEndDraw(JNIEnv* environment, jclass, jlong handle) {
  try {
    if (auto* session = huxerui::detail::Session(handle)) {
      session->EndDraw();
    }
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
}

extern "C" JNIEXPORT jlong JNICALL
Java_org_huxerui_HuxerUIView_nativeHitTestPlatformView(JNIEnv* environment, jclass, jlong handle, jfloat x, jfloat y) {
  try {
    auto* session = huxerui::detail::Session(handle);
    if (session == nullptr) {
      return 0;
    }
    const std::optional<std::uint64_t> identity = session->HitTestPlatformView({x, y});
    if (!identity.has_value()) {
      return 0;
    }
    if (*identity > static_cast<std::uint64_t>(std::numeric_limits<jlong>::max())) {
      throw std::overflow_error("HuxerUI Android PlatformView identity exceeds the JNI range");
    }
    return static_cast<jlong>(*identity);
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
    return 0;
  }
}

extern "C" JNIEXPORT void JNICALL Java_org_huxerui_HuxerUIView_nativeSynchronizePlatformViewFocus(
    JNIEnv* environment, jclass, jlong handle, jlong identity, jboolean focus_visible
) {
  try {
    if (identity < 0) {
      throw std::invalid_argument("HuxerUI Android PlatformView focus identity must not be negative");
    }
    if (auto* session = huxerui::detail::Session(handle)) {
      const std::optional<std::uint64_t> focused =
          identity == 0 ? std::nullopt : std::optional{static_cast<std::uint64_t>(identity)};
      session->SynchronizePlatformViewFocus(focused, focus_visible == JNI_TRUE);
    }
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
}

extern "C" JNIEXPORT jboolean JNICALL Java_org_huxerui_HuxerUIView_nativeMoveFocusFromPlatformView(
    JNIEnv* environment, jclass, jlong handle, jlong identity, jboolean reverse
) {
  try {
    if (identity <= 0) {
      return JNI_FALSE;
    }
    auto* session = huxerui::detail::Session(handle);
    return session != nullptr &&
                   session->MoveFocusFromPlatformView(static_cast<std::uint64_t>(identity), reverse == JNI_TRUE)
               ? JNI_TRUE
               : JNI_FALSE;
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
    return JNI_FALSE;
  }
}

extern "C" JNIEXPORT void JNICALL Java_org_huxerui_HuxerUIView_nativePointer(JNIEnv* environment, jclass, jlong handle,
    jint type, jint device_kind, jlong pointer_id, jfloat x, jfloat y, jint changed_button, jint pressed_buttons,
    jboolean shift, jboolean control, jboolean alt, jboolean meta) {
  try {
    if (auto* session = huxerui::detail::Session(handle)) {
      const auto event_type = static_cast<huxerui::PointerEventType>(type);
      const auto device = static_cast<huxerui::PointerDeviceKind>(device_kind);
      const auto changed = static_cast<huxerui::PointerButton>(changed_button & 31);
      const auto pressed = static_cast<huxerui::PointerButton>(pressed_buttons & 31);
      session->Pointer(event_type, device, pointer_id, x, y, changed, pressed,
          {shift != JNI_FALSE, control != JNI_FALSE, alt != JNI_FALSE, meta != JNI_FALSE});
    }
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
}

extern "C" JNIEXPORT jint JNICALL Java_org_huxerui_HuxerUIExternalDrop_nativeOpenPromise(
    JNIEnv*, jclass, jlong identity, jint index) {
  using namespace huxerui::detail;
  try {
    std::shared_ptr<FilePromiseWriter> writer;
    {
      std::lock_guard lock(file_promise_mutex);
      auto entry = file_promises.find(identity);
      if (entry == file_promises.end() || index < 0 || static_cast<std::size_t>(index) >= entry->second.size()) {
        return -1;
      }
      writer = entry->second[index];
    }
    auto result = std::make_shared<std::promise<std::optional<huxerui::File>>>();
    auto ready = result->get_future();
    writer->Request([result](auto file) { result->set_value(std::move(file)); });
    if (ready.wait_for(std::chrono::minutes(5)) != std::future_status::ready) return -1;
    if (auto file = ready.get()) return open(file->Path().c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
  } catch (...) {}
  return -1;
}

extern "C" JNIEXPORT void JNICALL Java_org_huxerui_HuxerUIExternalDrop_nativeReleasePromises(
    JNIEnv*, jclass, jlong identity) {
  huxerui::detail::ReleaseFilePromises(identity);
}

extern "C" JNIEXPORT jboolean JNICALL Java_org_huxerui_HuxerUIView_nativeLocalDrag(
    JNIEnv* environment, jclass, jlong handle, jlong identity, jint action, jfloat x, jfloat y, jboolean copied) {
  try {
    auto* window = huxerui::detail::Session(handle);
    return window && window->LocalDrag(identity, action, {x, y}, copied == JNI_TRUE);
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
    return JNI_FALSE;
  }
}

extern "C" JNIEXPORT jboolean JNICALL Java_org_huxerui_HuxerUIView_nativeExternalDrag(
    JNIEnv* environment, jclass, jlong handle, jlong drag, jint phase, jfloat x, jfloat y,
    jobjectArray content_types, jobject operation) {
  try {
    if (auto* session = huxerui::detail::Session(handle); session && drag > 0) {
      huxerui::ExternalDropOffer offer;
      const jsize count = content_types ? environment->GetArrayLength(content_types) : 0;
      for (jsize index = 0; index < count; ++index) {
        huxerui::android::LocalRef<jstring> type(
            environment, static_cast<jstring>(environment->GetObjectArrayElement(content_types, index))
        );
        if (type) {
          offer.content_types.push_back(huxerui::android::JavaStringToUtf8(environment, type.Get()));
        }
      }
      return session->ExternalDrag(static_cast<std::uint64_t>(drag), phase, {x, y}, std::move(offer), operation)
                 ? JNI_TRUE : JNI_FALSE;
    }
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
  return JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL Java_org_huxerui_HuxerUIView_nativeScroll(
    JNIEnv* environment, jclass, jlong handle, jint action, jfloat x, jfloat y, jfloat delta_x, jfloat delta_y,
    jfloat velocity_x, jfloat velocity_y, jboolean shift, jboolean control, jboolean alt, jboolean meta) {
  try {
    if (auto* session = huxerui::detail::Session(handle)) {
      huxerui::ScrollInputEvent event{{x, y}, delta_x, delta_y,
                                     {shift != JNI_FALSE, control != JNI_FALSE, alt != JNI_FALSE, meta != JNI_FALSE}};
      event.release_velocity = {velocity_x, velocity_y};
      return session->Scroll(action, event);
    }
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
  return JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL Java_org_huxerui_HuxerUIView_nativeKey(
    JNIEnv* environment,
    jclass,
    jlong handle,
    jboolean down,
    jint key_code,
    jbyteArray text,
    jboolean shift,
    jboolean control,
    jboolean alt,
    jboolean meta,
    jboolean repeat
) {
  try {
    if (auto* session = huxerui::detail::Session(handle)) {
      return session->KeyEvent(
          down ? huxerui::KeyEventType::Down : huxerui::KeyEventType::Up,
          key_code,
          huxerui::detail::FromByteArray(environment, text),
          {
              static_cast<bool>(shift),
              static_cast<bool>(control),
              static_cast<bool>(alt),
              static_cast<bool>(meta),
          },
          static_cast<bool>(repeat)
      );
    }
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
  }
  return false;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_huxerui_HuxerUIView_nativeHandleBack(JNIEnv* environment, jclass, jlong handle, jint phase, jfloat progress) {
  try {
    if (auto* session = huxerui::detail::Session(handle)) {
      huxerui::BackPhase back_phase;
      switch (phase) {
      case 0:
        back_phase = huxerui::BackPhase::Begin;
        break;
      case 1:
        back_phase = huxerui::BackPhase::Update;
        break;
      case 2:
        back_phase = huxerui::BackPhase::Cancel;
        break;
      case 3:
        back_phase = huxerui::BackPhase::Commit;
        break;
      default:
        throw std::invalid_argument("HuxerUI Android back phase is invalid");
      }
      return session->HandleBack(back_phase, progress) ? JNI_TRUE : JNI_FALSE;
    }
    return JNI_FALSE;
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
    return JNI_FALSE;
  }
}

extern "C" JNIEXPORT jboolean JNICALL Java_org_huxerui_HuxerUIInputConnection_nativeApplyTextInputCommand(
    JNIEnv* environment,
    jclass,
    jlong handle,
    jlong session_id,
    jint operation,
    jbyteArray text,
    jlong argument0,
    jlong argument1,
    jlong argument2
) {
  try {
    auto* session = huxerui::detail::Session(handle);
    if (session == nullptr) {
      return JNI_FALSE;
    }
    return session->ApplyTextInputCommand(
               static_cast<huxerui::TextInputSessionId>(session_id),
               static_cast<huxerui::detail::AndroidTextInputOperation>(operation),
               huxerui::detail::FromByteArray(environment, text),
               static_cast<huxerui::TextOffset>(argument0),
               static_cast<huxerui::TextOffset>(argument1),
               static_cast<huxerui::TextOffset>(argument2)
           )
               ? JNI_TRUE
               : JNI_FALSE;
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
    return JNI_FALSE;
  }
}

extern "C" JNIEXPORT jbyteArray JNICALL Java_org_huxerui_HuxerUIInputConnection_nativeQueryTextInputContext(
    JNIEnv* environment, jclass, jlong handle, jlong session_id, jlong start, jlong length, jlongArray metadata
) {
  try {
    auto* session = huxerui::detail::Session(handle);
    if (session == nullptr || metadata == nullptr || environment->GetArrayLength(metadata) < 8) {
      return nullptr;
    }
    const huxerui::TextInputContext context = session->QueryTextInputContext(
        static_cast<huxerui::TextInputSessionId>(session_id),
        static_cast<huxerui::TextOffset>(start),
        static_cast<huxerui::TextOffset>(length)
    );
    const huxerui::TextRange composition = context.composition.value_or(huxerui::TextRange{-1, -1});
    const jlong values[] = {
        static_cast<jlong>(context.result_code),
        static_cast<jlong>(context.slice_start),
        static_cast<jlong>(context.total_length),
        static_cast<jlong>(context.selection.anchor),
        static_cast<jlong>(context.selection.active),
        static_cast<jlong>(context.selection.affinity),
        static_cast<jlong>(composition.start),
        static_cast<jlong>(composition.end),
    };
    environment->SetLongArrayRegion(metadata, 0, static_cast<jsize>(std::size(values)), values);
    return huxerui::detail::ToByteArray(environment, context.text);
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
    return nullptr;
  }
}

extern "C" JNIEXPORT jboolean JNICALL Java_org_huxerui_HuxerUIInputConnection_nativeQueryTextInputGeometry(
    JNIEnv* environment, jclass, jlong handle, jlong session_id, jlong start, jlong end, jfloatArray geometry
) {
  try {
    auto* session = huxerui::detail::Session(handle);
    if (session == nullptr || geometry == nullptr || environment->GetArrayLength(geometry) < 4) {
      return JNI_FALSE;
    }
    const huxerui::TextInputGeometry result = session->QueryTextInputGeometry(
        static_cast<huxerui::TextInputSessionId>(session_id),
        {
            static_cast<huxerui::TextOffset>(start),
            static_cast<huxerui::TextOffset>(end),
        }
    );
    if (result.result_code != huxerui::TextInputResultCode::Ok) {
      return JNI_FALSE;
    }
    const jfloat values[] = {
        result.caret.x,
        result.caret.y,
        result.caret.width,
        result.caret.height,
    };
    environment->SetFloatArrayRegion(geometry, 0, static_cast<jsize>(std::size(values)), values);
    return JNI_TRUE;
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
    return JNI_FALSE;
  }
}

extern "C" JNIEXPORT jboolean JNICALL Java_org_huxerui_HuxerUIInputConnection_nativePerformTextInputAction(
    JNIEnv* environment, jclass, jlong handle, jlong session_id, jint editor_action
) {
  try {
    auto* session = huxerui::detail::Session(handle);
    const std::optional<huxerui::TextInputAction> action = huxerui::detail::ToTextInputAction(editor_action);
    return session != nullptr && action.has_value() &&
                   session->PerformTextInputAction(static_cast<huxerui::TextInputSessionId>(session_id), *action)
               ? JNI_TRUE
               : JNI_FALSE;
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
    return JNI_FALSE;
  }
}

extern "C" JNIEXPORT jboolean JNICALL Java_org_huxerui_HuxerUIInputConnection_nativePerformTextEditingAction(
    JNIEnv* environment, jclass, jlong handle, jlong session_id, jint action
) {
  try {
    auto* session = huxerui::detail::Session(handle);
    return session != nullptr && session->PerformTextEditingAction(
                                     static_cast<huxerui::TextInputSessionId>(session_id),
                                     static_cast<huxerui::TextEditingAction>(action)
                                 )
               ? JNI_TRUE
               : JNI_FALSE;
  } catch (const std::exception& exception) {
    huxerui::detail::ThrowJavaException(environment, exception.what());
    return JNI_FALSE;
  }
}
