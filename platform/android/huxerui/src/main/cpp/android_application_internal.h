#pragma once

#include <jni.h>

#include <functional>
#include <memory>
#include <optional>

#include <huxerui/app.h>
#include <huxerui/transfer.h>

namespace huxerui::detail {

class ExternalOpenTransport;
class LocalNotificationTransport;
class PermissionTransport;

/// Selects the originating window's Java presentation source for permissions and authorization.
/// @return A borrowed HuxerUIView for this application-thread call, or null for the explicit application endpoint.
/// An expired captured window is rejected instead of silently routing the request to another Activity.
jobject CurrentAndroidPresentationView();

/// Borrows the explicit original Android window's Java View for a synchronous factory call on its UI thread.
jobject AndroidWindowView(UiWindow& ui_window);

/// Borrowed JNI activation envelope decoded synchronously before the native call returns.
/// kind selects the payload: absent (0), URI (1), file (2), or local notification (3).
/// value carries the URI or notification identifier; data contains notification action data when present.
struct AndroidApplicationActivationInput {
  jint kind = 0;
  jstring value = nullptr;
  jstring file_name = nullptr;
  jlong file_size = -1;
  jstring content_type = nullptr;
  jboolean writable = JNI_FALSE;
  jbyteArray data = nullptr;
};

/// Converts a Java activation envelope and retains any native resource required by its C++ value.
/// @param virtual_machine Owning VM used for retained file access.
/// @param environment JNI environment for the current application-thread invocation.
/// @param context Borrowed Android Context used to resolve file content.
/// @param input Borrowed strings and byte array; file_size is -1 when unknown.
/// @return A decoded activation, or nullopt when the envelope cannot identify a supported activation.
std::optional<ApplicationActivation> DecodeAndroidApplicationActivation(
    JavaVM* virtual_machine,
    JNIEnv* environment,
    jobject context,
    const AndroidApplicationActivationInput& input
);

/// Resolves a captured clipboard or drop item on a worker, retaining any temporary grant through the read.
Task<IoResult<TransferItem>> ReadAndroidTransferItem(JavaVM* vm, JNIEnv* environment, jobject capture,
                                                     std::vector<std::string> types, std::shared_ptr<void> grant = {});

/// Retains a shared temporary grant until all worker reads have finished, including canceled reads.
std::shared_ptr<void> RetainAndroidDragAccess(JavaVM* vm, JNIEnv* environment, jobject access);

/// Retains the captured file list and resolves its read grants on a worker.
Task<IoResult<std::vector<FileReference>>> ReadAndroidClipboardFiles(JavaVM* vm, JNIEnv* environment, jobject context,
                                                                     jobject capture);

/// Creates the application's permission bridge; presentation is selected separately for each request.
/// @param virtual_machine VM used by the retained Java bridge.
/// @param environment JNI environment used to acquire the host's global reference and method IDs.
/// @param view Java HuxerUIApplication service host providing permission methods.
/// @return A transport retaining the Java application host until it is released.
std::shared_ptr<ExternalOpenTransport>
CreateAndroidExternalOpenTransport(JavaVM* virtual_machine, JNIEnv* environment, jobject view);

std::shared_ptr<PermissionTransport>
CreateAndroidPermissionTransport(JavaVM* virtual_machine, JNIEnv* environment, jobject view);

/// Creates the notification bridge independently of any attached HuxerUIView.
/// @param virtual_machine VM used by the retained Java bridge.
/// @param environment Current application-thread JNI environment used during initialization.
/// @param view Java HuxerUIApplication service host whose methods implement notification operations.
/// @return A transport retaining a global host reference until it is released.
std::shared_ptr<LocalNotificationTransport>
CreateAndroidLocalNotificationTransport(JavaVM* virtual_machine, JNIEnv* environment, jobject view);

/// Creates the task transport and binds its event receiver to this exact Android Runtime.
std::shared_ptr<SystemTaskTransport> CreateAndroidSystemTaskTransport(
    JavaVM* machine, JNIEnv* environment, jobject host, std::function<void(const PlatformPayload&)>& receiver);

} // namespace huxerui::detail
