#include <jni.h>

extern "C" {

JNIEXPORT void JNICALL Java_org_huxerui_HuxerUIHttpRequest_nativeUpload(
    JNIEnv* env, jclass, jlong handle, jlong transferred_bytes
) {
  jclass test = env->FindClass("org/huxerui/HuxerUIHttpRequestTest");
  if (test == nullptr) return;
  jmethodID callback = env->GetStaticMethodID(test, "onUpload", "(JJ)V");
  if (callback != nullptr) env->CallStaticVoidMethod(test, callback, handle, transferred_bytes);
  env->DeleteLocalRef(test);
}

JNIEXPORT void JNICALL Java_org_huxerui_HuxerUIHttpRequest_nativeResponse(
    JNIEnv* env,
    jclass,
    jlong handle,
    jstring url,
    jint status_code,
    jobjectArray header_names,
    jobjectArray header_values,
    jlong body_size
) {
  jclass test = env->FindClass("org/huxerui/HuxerUIHttpRequestTest");
  if (test == nullptr) return;
  jmethodID callback = env->GetStaticMethodID(
      test, "onResponse", "(JLjava/lang/String;I[Ljava/lang/String;[Ljava/lang/String;J)V"
  );
  if (callback != nullptr) {
    env->CallStaticVoidMethod(test, callback, handle, url, status_code, header_names, header_values, body_size);
  }
  env->DeleteLocalRef(test);
}

JNIEXPORT void JNICALL Java_org_huxerui_HuxerUIHttpRequest_nativeBody(
    JNIEnv* env, jclass, jlong handle, jbyteArray bytes
) {
  jclass test = env->FindClass("org/huxerui/HuxerUIHttpRequestTest");
  if (test == nullptr) return;
  jmethodID callback = env->GetStaticMethodID(test, "onBody", "(J[B)V");
  if (callback != nullptr) env->CallStaticVoidMethod(test, callback, handle, bytes);
  env->DeleteLocalRef(test);
}

JNIEXPORT void JNICALL Java_org_huxerui_HuxerUIHttpRequest_nativeTerminal(
    JNIEnv* env, jclass, jlong handle, jint result, jstring message
) {
  jclass test = env->FindClass("org/huxerui/HuxerUIHttpRequestTest");
  if (test == nullptr) return;
  jmethodID callback = env->GetStaticMethodID(test, "onTerminal", "(JILjava/lang/String;)V");
  if (callback != nullptr) env->CallStaticVoidMethod(test, callback, handle, result, message);
  env->DeleteLocalRef(test);
}

}
