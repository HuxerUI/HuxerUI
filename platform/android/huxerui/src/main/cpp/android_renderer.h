#pragma once

#include <jni.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <huxerui/android/jni.h>
#include <huxerui/render_scene.h>
#include <huxerui/text.h>

#include "android_external_texture_internal.h"
#include "android_render_cache_internal.h"

namespace huxerui::detail {

std::string AndroidFontName(const Font& font);

android::LocalRef<jbyteArray>
AndroidTextAttributes(JNIEnv* environment, const AttributedText& text, const TextStyle& base);

class AndroidTextureLayers;
struct BackdropReplayBounds;

class AndroidRenderer final {
public:
  AndroidRenderer();
  ~AndroidRenderer();

  void Initialize(JNIEnv* environment, jclass view_class);

  void SetTextureLayers(AndroidTextureLayers* texture_layers) noexcept;

  void BeginDraw();

  void DrawSlice(
      JNIEnv* environment,
      jobject view,
      jobject canvas,
      const RenderFrame& frame,
      std::size_t first_command,
      std::size_t command_count,
      bool draw_background = false
  );

  // A null transform cancels the matching capture.
  bool CompleteBackdropCapture(JNIEnv* environment, jlong revision, jint generation,
                               jint texture, jfloatArray transform);

private:
  struct CommandRange;
  struct BackdropRenderer;
  struct GpuBackdropRenderer;
  struct CachedExternalTexture {
    std::weak_ptr<ExternalTexture> texture;
    std::shared_ptr<const AndroidBitmapFrame> bitmap_frame;
    std::shared_ptr<const android::GlFrame> gpu_frame;
    std::uint64_t draw_epoch = 0;
  };

  bool ReplayDrawing(JNIEnv* environment, jobject view, jobject canvas, const Drawing& drawing,
    std::uint64_t node_identity, bool foreground, CommandRange* range);

  bool ReplayDrawingDirect(JNIEnv* environment, jobject view, jobject canvas, const Drawing& drawing,
    std::uint64_t node_identity, bool foreground, CommandRange* range);

  bool RenderSceneNode(JNIEnv* environment, jobject view, jobject canvas, const RenderNode& node, CommandRange* range,
                       bool apply_opacity = true, std::size_t plan_index = 0);

  bool RenderSceneNodeInner(JNIEnv* environment, jobject view, jobject canvas, const RenderNode& node,
                            CommandRange* range, std::size_t plan_index);

  jbyteArray EmptyByteArray(JNIEnv* environment, CommandRange* range, android::LocalRef<jbyteArray>& fallback_owner);

  void FlushRenderNodeEvictions(JNIEnv* environment, jobject view);

  const AndroidBitmapFrame* BitmapFrameFor(const std::shared_ptr<ExternalTexture>& texture);

  std::shared_ptr<const android::GlFrame> GpuFrameFor(const std::shared_ptr<ExternalTexture>& texture);

  void RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const DrawRectCommand& command);

  void RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const DrawTextCommand& command,
                     const TextLayoutBackend* prepared, CommandRange* range);

  void RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const DrawTextRunsCommand& command);

  void RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const DrawImageCommand& command);

  void RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const DrawExternalTextureCommand& command, const AndroidTextureLayerKey& key);

  void RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const DrawCircleCommand& command);

  void RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const DrawLineCommand& command);

  void RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const DrawArcCommand& command);

  void RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const DrawBorderCommand& command);

  void RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const DrawShadowCommand& command);

  void RenderBackdrop(JNIEnv* environment, jobject view, jobject canvas, const DrawBackdropCommand& command,
                      CommandRange& range);

  void RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const FillPathCommand& command);

  void RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const StrokePathCommand& command);

  void RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const DrawPathShadowCommand& command);

  void RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const PushClipCommand& command);

  void RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const PushPathClipCommand& command);

  void RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const PopClipCommand& command);

  void RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const PushTransformCommand& command);

  void RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const PopTransformCommand& command);

  void RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const PlacePlatformViewCommand& command);

  bool CaptureGpuBackdrop(JNIEnv* environment, jobject view, jobject canvas, const RenderFrame& frame,
                          const CommandRange& range, const BackdropReplayBounds& replay);

  // Bitmap-backed Canvas capture, pixel access, and replacement.
  jmethodID begin_backdrop_ = nullptr;
  jmethodID finish_backdrop_ = nullptr;
  jmethodID backdrop_pixels_ = nullptr;
  jmethodID make_backdrop_bitmap_ = nullptr;
  jmethodID draw_backdrop_ = nullptr;

  // The bitmap fallback owns its EGL context independently of the TextureView.
  std::unique_ptr<BackdropRenderer> backdrop_;

  // Both capture paths use the View's size and density to compute device-pixel bounds.
  jmethodID get_width_ = nullptr;
  jmethodID get_height_ = nullptr;
  jmethodID backdrop_density_ = nullptr;

  // Atlas capture and presentation through the Java TextureView.
  jmethodID reuse_gpu_backdrop_ = nullptr;
  jmethodID prepare_gpu_backdrop_ = nullptr;
  jmethodID use_gpu_backdrop_ = nullptr;
  jmethodID begin_gpu_backdrop_ = nullptr;
  jmethodID push_gpu_backdrop_tile_ = nullptr;
  jmethodID end_gpu_backdrop_ = nullptr;
  std::unique_ptr<GpuBackdropRenderer> gpu_backdrop_;

  // API 29+ RenderNode display-list caching on hardware-accelerated Canvas.
  jmethodID render_node_cache_generation_ = nullptr;
  jmethodID draw_cached_render_node_ = nullptr;
  jmethodID begin_cached_render_node_ = nullptr;
  jmethodID end_cached_render_node_ = nullptr;
  jmethodID evict_cached_render_node_ = nullptr;

  jmethodID draw_brush_rect_ = nullptr;
  jmethodID draw_text_ = nullptr;
  jmethodID draw_prepared_text_ = nullptr;
  jmethodID draw_text_runs_ = nullptr;
  jmethodID draw_image_ = nullptr;
  jmethodID draw_external_texture_ = nullptr;
  jmethodID draw_circle_ = nullptr;
  jmethodID draw_line_ = nullptr;
  jmethodID draw_arc_ = nullptr;
  jmethodID draw_border_ = nullptr;
  jmethodID draw_shadow_ = nullptr;
  jmethodID fill_brush_path_ = nullptr;
  jmethodID stroke_brush_path_ = nullptr;
  jmethodID draw_path_shadow_ = nullptr;
  jmethodID push_clip_ = nullptr;
  jmethodID push_path_clip_ = nullptr;
  jmethodID pop_clip_ = nullptr;
  jmethodID push_opacity_ = nullptr;
  jmethodID pop_opacity_ = nullptr;
  jmethodID push_translate_ = nullptr;
  jmethodID push_transform_ = nullptr;
  jmethodID pop_transform_ = nullptr;
  std::vector<CachedExternalTexture> external_textures_;
  AndroidTextureLayers* texture_layers_ = nullptr;
  std::uint64_t draw_epoch_ = 0;
  AndroidRenderCacheIndex render_cache_;
  std::vector<AndroidRenderSubtreePlan> subtree_plans_;
  std::vector<std::int64_t> evicted_handles_;
};

} // namespace huxerui::detail
