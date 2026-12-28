#include "ohos_renderer.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <hilog/log.h>
#include <native_buffer/native_buffer.h>
#include <native_drawing/drawing_bitmap.h>
#include <native_drawing/drawing_brush.h>
#include <native_drawing/drawing_canvas.h>
#include <native_drawing/drawing_filter.h>
#include <native_drawing/drawing_gpu_context.h>
#include <native_drawing/drawing_image_filter.h>
#include <native_drawing/drawing_mask_filter.h>
#include <native_drawing/drawing_matrix.h>
#include <native_drawing/drawing_path.h>
#include <native_drawing/drawing_path_effect.h>
#include <native_drawing/drawing_pen.h>
#include <native_drawing/drawing_pixel_map.h>
#include <native_drawing/drawing_point.h>
#include <native_drawing/drawing_record_cmd.h>
#include <native_drawing/drawing_rect.h>
#include <native_drawing/drawing_round_rect.h>
#include <native_drawing/drawing_sampling_options.h>
#include <native_drawing/drawing_shader_effect.h>
#include <native_drawing/drawing_surface.h>
#include <native_image/native_image.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#include <huxerui/ohos/external_texture.h>

#include "graphics/bitmap_internal.h"
#include "graphics/geometry_internal.h"
#include "graphics/path_internal.h"
#include "graphics/shadow_internal.h"
#include "internal_access.h"
#include "text/text_internal.h"

#include "ohos_bitmap.h"
#include "ohos_text_layout.h"

namespace huxerui::detail {

std::uint32_t OhosDrawingColor(Color color) {
  const auto channel = [](float value) {
    return static_cast<std::uint32_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
  };
  return (channel(color.alpha) << 24U) | (channel(color.red) << 16U) | (channel(color.green) << 8U) |
         channel(color.blue);
}

OhosBackdropPlan::OhosBackdropPlan(const RenderScene& scene, std::size_t first, std::size_t count, float scale) {
  if (count && RenderSceneHasBackdrop(scene.root)) {
    batches = PlanBackdropBatches(*scene.root, first, count, 1.0F / scale, &replay);
  }
}

bool OhosBackdropPlan::HasShader() const {
  return std::ranges::any_of(batches, [](const auto& batch) {
    return BackdropAccess::Shader(batch.front().command->filter) != nullptr;
  });
}

namespace {

template <auto destroy, class T>
auto TryOwn(T* value) {
  return std::unique_ptr<T, decltype(destroy)>(value, destroy);
}

template <auto destroy, class T>
auto Own(T* value) {
  if (!value) {
    throw std::runtime_error("HuxerUI failed to allocate an OHOS drawing resource");
  }
  return TryOwn<destroy>(value);
}

auto MakeRect(Rect rect) {
  return Own<OH_Drawing_RectDestroy>(OH_Drawing_RectCreate(rect.x, rect.y, rect.x + rect.width, rect.y + rect.height));
}

auto MakeRoundRect(Rect rect, CornerRadii radii) {
  const auto bounds = MakeRect(rect);
  // Creating a uniform shape first can clamp a single large corner to half the shorter side.
  const bool uniform = radii.IsUniform();
  const float radius = uniform ? radii.top_left : 0.0F;
  auto shape = Own<OH_Drawing_RoundRectDestroy>(OH_Drawing_RoundRectCreate(bounds.get(), radius, radius));
  if (!uniform) {
    OH_Drawing_RoundRectSetCorner(shape.get(), CORNER_POS_TOP_LEFT, {radii.top_left, radii.top_left});
    OH_Drawing_RoundRectSetCorner(shape.get(), CORNER_POS_TOP_RIGHT, {radii.top_right, radii.top_right});
    OH_Drawing_RoundRectSetCorner(shape.get(), CORNER_POS_BOTTOM_RIGHT, {radii.bottom_right, radii.bottom_right});
    OH_Drawing_RoundRectSetCorner(shape.get(), CORNER_POS_BOTTOM_LEFT, {radii.bottom_left, radii.bottom_left});
  }
  return shape;
}

auto MakeMatrix(const Transform2D& transform) {
  auto matrix = Own<OH_Drawing_MatrixDestroy>(OH_Drawing_MatrixCreate());
  OH_Drawing_MatrixSetMatrix(matrix.get(), transform.m11, transform.m21, transform.translate_x,
                             transform.m12, transform.m22, transform.translate_y, 0.0F, 0.0F, 1.0F);
  return matrix;
}

auto MakePath(const Path& path, PathFillRule rule = PathFillRule::NonZero) {
  auto result = Own<OH_Drawing_PathDestroy>(OH_Drawing_PathCreate());
  auto* target = result.get();
  OH_Drawing_PathSetFillType(target, rule == PathFillRule::EvenOdd ? PATH_FILL_TYPE_EVEN_ODD : PATH_FILL_TYPE_WINDING);
  for (const auto& element : InternalAccess::Elements(path)) {
    const auto& points = element.points;
    switch (element.verb) {
    case PathVerb::MoveTo: OH_Drawing_PathMoveTo(target, points[0].x, points[0].y); break;
    case PathVerb::LineTo: OH_Drawing_PathLineTo(target, points[0].x, points[0].y); break;
    case PathVerb::QuadraticTo:
      OH_Drawing_PathQuadTo(target, points[0].x, points[0].y, points[1].x, points[1].y);
      break;
    case PathVerb::CubicTo:
      OH_Drawing_PathCubicTo(target, points[0].x, points[0].y, points[1].x, points[1].y, points[2].x, points[2].y);
      break;
    case PathVerb::Close: OH_Drawing_PathClose(target); break;
    }
  }
  return result;
}

struct PaintSource {
  std::uint32_t color;
  std::unique_ptr<OH_Drawing_ShaderEffect, decltype(&OH_Drawing_ShaderEffectDestroy)> shader{
      nullptr, &OH_Drawing_ShaderEffectDestroy};
};

PaintSource ResolvePaintSource(const Brush& brush, Rect bounds) {
  return std::visit([bounds](const auto& value) -> PaintSource {
    using Value = std::remove_cvref_t<decltype(value)>;
    if constexpr (std::is_same_v<Value, Color>) {
      return {OhosDrawingColor(value)};
    } else {
      if (bounds.IsEmpty()) {
        return {OhosDrawingColor(value.stops.back().color)};
      }
      std::vector<std::uint32_t> colors;
      std::vector<float> positions;
      colors.reserve(value.stops.size());
      positions.reserve(value.stops.size());
      for (const GradientStop& stop : value.stops) {
        colors.push_back(OhosDrawingColor(stop.color));
        positions.push_back(stop.offset);
      }

      const auto matrix = MakeMatrix(ResolveGradientTransform(bounds, value));
      const auto count = static_cast<std::uint32_t>(colors.size());
      OH_Drawing_ShaderEffect* shader;
      if constexpr (std::is_same_v<Value, LinearGradient>) {
        const OH_Drawing_Point2D start{value.start.x, value.start.y};
        const OH_Drawing_Point2D end{value.end.x, value.end.y};
        shader = OH_Drawing_ShaderEffectCreateLinearGradientWithLocalMatrix(
            &start, &end, colors.data(), positions.data(), count, CLAMP, matrix.get());
      } else {
        const OH_Drawing_Point2D center{value.center.x, value.center.y};
        shader = OH_Drawing_ShaderEffectCreateRadialGradientWithLocalMatrix(
            &center, value.radius.width, colors.data(), positions.data(), count, CLAMP, matrix.get());
      }
      return {OhosDrawingColor(Color::White()), Own<OH_Drawing_ShaderEffectDestroy>(shader)};
    }
  }, brush.Get());
}

class CanvasState {
public:
  explicit CanvasState(OH_Drawing_Canvas* canvas) : canvas_(canvas), depth_(OH_Drawing_CanvasGetSaveCount(canvas)) {
    OH_Drawing_CanvasSave(canvas_);
  }
  ~CanvasState() { OH_Drawing_CanvasRestoreToCount(canvas_, depth_); }

  CanvasState(const CanvasState&) = delete;
  CanvasState& operator=(const CanvasState&) = delete;

private:
  OH_Drawing_Canvas* canvas_;
  std::uint32_t depth_;
};

// Native Drawing and application extensions can both use EGL on the application thread.
struct RestoreContext {
  EGLDisplay display = eglGetCurrentDisplay();
  EGLContext context = eglGetCurrentContext();
  EGLSurface draw = eglGetCurrentSurface(EGL_DRAW);
  EGLSurface read = eglGetCurrentSurface(EGL_READ);

  ~RestoreContext() {
    if (display) {
      eglMakeCurrent(display, draw, read, context);
    } else if (auto current = eglGetCurrentDisplay()) {
      eglMakeCurrent(current, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    }
  }
};

struct Context {
  EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  EGLSurface surface = EGL_NO_SURFACE;
  EGLContext context = EGL_NO_CONTEXT;

  ~Context() {
    if (context) {
      if (eglGetCurrentContext() == context) eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
      eglDestroyContext(display, context);
    }
    if (surface) eglDestroySurface(display, surface);
    // The default display is shared with ArkUI. Its lifetime is not tied to this window.
  }

  bool Bind() {
    if (!context) {
      if (!eglInitialize(display, nullptr, nullptr)) return false;
      const EGLint attributes[]{EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
                                EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
      EGLConfig config;
      EGLint count = 0;
      if (!eglChooseConfig(display, attributes, &config, 1, &count) || !count) return false;
      const EGLint size[]{EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
      surface = eglCreatePbufferSurface(display, config, size);
      const EGLint options[]{EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
      context = eglCreateContext(display, config, EGL_NO_CONTEXT, options);
    }
    return surface && context && eglMakeCurrent(display, surface, surface, context);
  }
};

struct Fence {
  PFNEGLCREATESYNCKHRPROC create = reinterpret_cast<PFNEGLCREATESYNCKHRPROC>(eglGetProcAddress("eglCreateSyncKHR"));
  PFNEGLDESTROYSYNCKHRPROC destroy = reinterpret_cast<PFNEGLDESTROYSYNCKHRPROC>(eglGetProcAddress("eglDestroySyncKHR"));
  PFNEGLWAITSYNCKHRPROC wait = reinterpret_cast<PFNEGLWAITSYNCKHRPROC>(eglGetProcAddress("eglWaitSyncKHR"));
  PFNEGLDUPNATIVEFENCEFDANDROIDPROC export_fd =
      reinterpret_cast<PFNEGLDUPNATIVEFENCEFDANDROIDPROC>(eglGetProcAddress("eglDupNativeFenceFDANDROID"));

  bool Available() const {
    const auto* extensions = eglQueryString(eglGetCurrentDisplay(), EGL_EXTENSIONS);
    if (!extensions || !create || !destroy || !wait || !export_fd) return false;
    const std::string_view list(extensions);
    return list.find("EGL_ANDROID_native_fence_sync") != list.npos && list.find("EGL_KHR_wait_sync") != list.npos;
  }

  bool Wait(int fd) const {
    if (fd < 0) return true;
    const auto display = eglGetCurrentDisplay();
    // Import transfers the descriptor to EGL. Queue the dependency on the GPU, never poll it on the UI thread.
    const EGLint attributes[]{EGL_SYNC_NATIVE_FENCE_FD_ANDROID, fd, EGL_NONE};
    const auto sync = create(display, EGL_SYNC_NATIVE_FENCE_ANDROID, attributes);
    if (!sync) return false;
    const bool ok = wait(display, sync, 0) == EGL_TRUE;
    destroy(display, sync);
    return ok;
  }

  int Export() const {
    const auto display = eglGetCurrentDisplay();
    const EGLint attributes[]{EGL_NONE};
    const auto sync = create(display, EGL_SYNC_NATIVE_FENCE_ANDROID, attributes);
    if (!sync) return -1;
    glFlush();
    const int fd = export_fd(display, sync);
    destroy(display, sync);
    return fd;
  }
};

void ConfigureTexture(GLuint texture) {
  glBindTexture(GL_TEXTURE_2D, texture);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
}

GLuint Import(OHNativeWindowBuffer* buffer) {
  static const auto create = reinterpret_cast<PFNEGLCREATEIMAGEKHRPROC>(eglGetProcAddress("eglCreateImageKHR"));
  static const auto destroy = reinterpret_cast<PFNEGLDESTROYIMAGEKHRPROC>(eglGetProcAddress("eglDestroyImageKHR"));
  static const auto bind = reinterpret_cast<PFNGLEGLIMAGETARGETTEXTURE2DOESPROC>(
      eglGetProcAddress("glEGLImageTargetTexture2DOES"));
  if (!create || !destroy || !bind) return 0;
  const auto display = eglGetCurrentDisplay();
  const EGLint attributes[]{EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE};
  const auto image = create(display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_OHOS,
                            reinterpret_cast<EGLClientBuffer>(buffer), attributes);
  if (!image) return 0;
  GLuint texture = 0;
  glGenTextures(1, &texture);
  ConfigureTexture(texture);
  bind(GL_TEXTURE_2D, image);
  destroy(display, image);
  return texture;
}

struct Capture {
  OH_Drawing_GpuContext* context = nullptr;
  OH_NativeImage* queue = nullptr;
  OHNativeWindow* window = nullptr;
  OH_Drawing_Surface* surface = nullptr;
  Size size{};

  ~Capture() {
    if (surface) OH_Drawing_SurfaceDestroy(surface);
    if (queue) {
      OH_NativeImage_UnsetOnFrameAvailableListener(queue);
      OH_NativeImage_Destroy(&queue);
    }
    if (context) OH_Drawing_GpuContextDestroy(context);
  }

  OH_Drawing_Canvas* Begin(int width, int height) {
    if (!context) {
      context = OH_Drawing_GpuContextCreate();
      queue = OH_ConsumerSurface_Create();
      if (!context || !queue) return nullptr;
      const uint64_t usage = NATIVEBUFFER_USAGE_HW_TEXTURE | NATIVEBUFFER_USAGE_HW_RENDER | NATIVEBUFFER_USAGE_MEM_DMA;
      if (OH_NativeImage_SetOnFrameAvailableListener(queue, {nullptr, [](void*) {}}) ||
          OH_ConsumerSurface_SetDefaultUsage(queue, usage)) return nullptr;
      window = OH_NativeImage_AcquireNativeWindow(queue);
      if (!window || OH_NativeWindow_NativeWindowHandleOpt(window, SET_TIMEOUT, 0)) return nullptr;
    }
    // A drawing surface wraps a single dequeued buffer. The producer and consumer survive successive flushes.
    if (surface) {
      OH_Drawing_SurfaceDestroy(surface);
      surface = nullptr;
    }
    if (size.width != width || size.height != height) {
      if (OH_ConsumerSurface_SetDefaultSize(queue, width, height) ||
          OH_NativeWindow_NativeWindowHandleOpt(window, SET_BUFFER_GEOMETRY, width, height)) return nullptr;
      size = {static_cast<float>(width), static_cast<float>(height)};
    }
    surface = OH_Drawing_SurfaceCreateOnScreen(context, {width, height, COLOR_FORMAT_RGBA_8888, ALPHA_FORMAT_PREMUL},
                                               window);
    return surface ? OH_Drawing_SurfaceGetCanvas(surface) : nullptr;
  }
};

// A successful submission transfers both buffers with separate descriptors for the same completion fence.
struct Transfer {
  OH_NativeImage* queue = nullptr;
  OHNativeWindow* window = nullptr;
  OHNativeWindowBuffer* input = nullptr;
  OHNativeWindowBuffer* output = nullptr;
  GLuint source = 0;
  GLuint target = 0;
  bool referenced = false;

  ~Transfer() {
    // Only failure paths reach here with unsubmitted GPU work. AbortBuffer has no fence argument.
    if ((input && source) || (output && target)) glFinish();
    if (source) glDeleteTextures(1, &source);
    if (target) glDeleteTextures(1, &target);
    if (input) Release(-1);
    if (output) OH_NativeWindow_NativeWindowAbortBuffer(window, output);
  }

  bool Acquire(OH_NativeImage* image, const Fence& fence) {
    queue = image;
    int fd = -1;
    if (OH_NativeImage_AcquireNativeWindowBuffer(queue, &input, &fd) || !input) return false;
    referenced = OH_NativeWindow_NativeObjectReference(input) == 0;
    const int copy = fd < 0 ? -1 : dup(fd);
    if (!referenced || (fd >= 0 && copy < 0) || !fence.Wait(copy)) {
      if (!referenced && copy >= 0) close(copy);
      Release(fd);
      return false;
    }
    if (fd >= 0) close(fd);
    source = Import(input);
    return source != 0;
  }

  bool Request(OHNativeWindow* destination, const Fence& fence) {
    window = destination;
    int fd = -1;
    if (OH_NativeWindow_NativeWindowRequestBuffer(window, &output, &fd) || !output) return false;
    if (!fence.Wait(fd)) return false;
    target = Import(output);
    return target != 0;
  }

  bool Release(int fd) {
    if (referenced) OH_NativeWindow_NativeObjectUnreference(input);
    return OH_NativeImage_ReleaseNativeWindowBuffer(queue, std::exchange(input, nullptr), fd) == 0;
  }

  bool Submit(const Fence& fence) {
    const int fd = fence.Export();
    if (fd < 0) return false;
    if (input) {
      const int release = dup(fd);
      if (release < 0 || !Release(release)) {
        close(fd);
        return false;
      }
    }
    Region region{};
    if (OH_NativeWindow_NativeWindowFlushBuffer(window, output, fd, region)) return false;
    output = nullptr;
    return true;
  }
};

struct Texture {
  GLuint id = 0;
  int width = 0;
  int height = 0;

  void Allocate(int w, int h, const void* data = nullptr) {
    if (!id) {
      glGenTextures(1, &id);
      ConfigureTexture(id);
    }
    glBindTexture(GL_TEXTURE_2D, id);
    if (width != w || height != h || data) {
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
      width = w;
      height = h;
    }
  }

  void Copy(Rect area) {
    Allocate(area.width, area.height);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, area.x, area.y, width, height);
  }
};

GLuint Compile(const std::string& fragment, bool legacy = false) {
  const char* vertex = legacy ? "#version 100\nattribute vec2 point;void main(){gl_Position=vec4(point,0.,1.);}"
                              : "#version 300 es\nin vec2 point;void main(){gl_Position=vec4(point,0.,1.);}";
  GLuint program = glCreateProgram();
  const auto attach = [&](GLenum type, const char* source) {
    const GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    glAttachShader(program, shader);
    glDeleteShader(shader);
  };
  attach(GL_VERTEX_SHADER, vertex);
  attach(GL_FRAGMENT_SHADER, fragment.c_str());
  glBindAttribLocation(program, 0, "point");
  glLinkProgram(program);
  GLint linked = 0;
  glGetProgramiv(program, GL_LINK_STATUS, &linked);
  if (linked) return program;
  char message[512]{};
  glGetProgramInfoLog(program, sizeof(message), nullptr, message);
  OH_LOG_Print(LOG_APP, LOG_WARN, 0xCAFE, "HuxerUI", "Backdrop shader failed to link: %{public}s", message);
  glDeleteProgram(program);
  return 0;
}

GLuint CompileEffect(std::string_view body, std::size_t count, bool legacy) {
  std::string code = legacy
      ? "#version 100\nprecision highp float;\n#define hui_sample texture2D\n"
      : "#version 300 es\nprecision highp float;\nout vec4 hui_result;\n#define hui_sample texture\n";
  code += "uniform float hui_parameters[" + std::to_string(std::max<std::size_t>(1, count)) + "];\n";
  code += R"(
#define huxerui_parameter(data, index) hui_parameters[index]
struct HuxerUIBackdropInput { vec2 position; vec2 size; vec4 corner_radii; };
uniform sampler2D hui_sharp, hui_blurred, hui_mask;
uniform vec2 hui_origin, hui_size;
uniform vec4 hui_capture, hui_coverage, hui_bounds, hui_radii;
uniform mat2 hui_forward, hui_backward;
vec2 hui_uv(vec2 position) {
  vec2 local = clamp(position, hui_bounds.xy, hui_bounds.zw);
  return (hui_origin + hui_forward * local - hui_capture.xy) / hui_capture.zw;
}
vec4 huxerui_sample_backdrop(HuxerUIBackdropInput data, vec2 position) {
  return hui_sample(hui_sharp, hui_uv(position));
}
vec4 huxerui_sample_blurred_backdrop(HuxerUIBackdropInput data, vec2 position) {
  return hui_sample(hui_blurred, hui_uv(position));
}
)";
  code.append(body);
  code += R"(
void main() {
  vec2 p = gl_FragCoord.xy;
  float coverage = hui_sample(hui_mask, (p + hui_coverage.xy) / hui_coverage.zw).a;
  if (coverage == 0.0) discard;
  vec4 before = hui_sample(hui_sharp, (p - hui_capture.xy) / hui_capture.zw);
  HuxerUIBackdropInput data = HuxerUIBackdropInput(hui_backward * (p - hui_origin), hui_size, hui_radii);
  vec4 result = mix(before, huxerui_backdrop(data), coverage);
)";
  code += legacy ? "gl_FragColor = result; }" : "hui_result = result; }";
  return Compile(code, legacy);
}

constexpr auto copy_source = R"(#version 300 es
precision highp float;
uniform sampler2D source;
uniform vec4 mapping;
out vec4 result;
void main() { result = texture(source, (gl_FragCoord.xy + mapping.xy) / mapping.zw); }
)";

constexpr auto blur_source = R"(#version 300 es
precision highp float;
uniform sampler2D source;
uniform vec2 size, axis;
uniform float sigma;
out vec4 result;
void main() {
  vec2 uv = gl_FragCoord.xy / size;
  if (sigma == 0.0) {
    vec2 v = vec2(axis.x, -axis.y);
    result = 0.25 * (texture(source, uv + axis) + texture(source, uv - axis) +
                     texture(source, uv + v) + texture(source, uv - v));
    return;
  }
  vec4 sum = texture(source, uv);
  float total = 1.0;
  for (int i = 1; i <= 12; i += 2) {
    vec2 d = vec2(float(i), float(i + 1)) / sigma;
    vec2 weights = exp(-0.5 * d * d) * step(d, vec2(3.5));
    float weight = weights.x + weights.y;
    if (weight == 0.0) break;
    vec2 offset = axis * (float(i) + weights.y / weight);
    sum += weight * (texture(source, uv - offset) + texture(source, uv + offset));
    total += 2.0 * weight;
  }
  result = sum / total;
}
)";

struct Tile {
  Texture texture;
  int x = 0;
  int y = 0;
  bool promote = false;
};

} // namespace

class OhosRenderer::ScenePainter {
public:
  struct Part {
    std::size_t first = 0;
    std::size_t end = 0;
    Rect bounds;
    const BackdropDraw* effect = nullptr;
    // Effects in one batch read the prefix ending at input_end. A group contains [index + 1, group_end).
    std::size_t input_end = 0;
    std::size_t group_end = 0;
    float opacity = 1.0F;
    std::unique_ptr<OH_Drawing_RecordCmd, decltype(&OH_Drawing_RecordCmdDestroy)> record{
        nullptr, OH_Drawing_RecordCmdDestroy};

    // A standalone translated drawing can be rasterized once in local space.
    const Drawing* local = nullptr;
    Point translation{};
    std::vector<std::uint64_t> dependencies{};
  };

  struct Backdrops {
    OhosRenderer& renderer;
    const RenderNode& root;
    float scale;
    Rect viewport;
    // ArkUI reuses recorded commands. A bitmap can read the current pixels directly, including earlier filters.
    bool recording;
    std::unordered_set<const RenderNode*> groups;
    std::vector<Part> parts;
    bool capture = false;
    std::map<const ExternalTexture*, std::shared_ptr<const ohos::GlFrame>> buffers{};
    std::map<const ExternalTexture*, std::optional<Bitmap>> bitmaps{};

    Rect PixelBounds(Rect rect) const;
    void Plan(std::size_t first, const std::vector<BackdropBatch>& batches, const BackdropReplayBounds& replay);
    void Replay(OH_Drawing_Canvas* canvas, Rect area, std::size_t first, std::size_t end, bool filters = true);
    void Record(std::size_t index);
    auto ReadBackdrop(OH_Drawing_Canvas* canvas, Rect area) const;
    void PaintPart(OH_Drawing_Canvas* canvas, std::size_t index, bool filters);
    void Filter(OH_Drawing_Canvas* canvas, const Part& part);
  };

  ScenePainter(OhosRenderer& renderer, OH_Drawing_Canvas* canvas, std::size_t first, std::size_t end,
               Backdrops* backdrops = nullptr, const Part* part = nullptr)
      : renderer_(renderer), canvas_(canvas), first_(first), end_(end), backdrops_(backdrops), part_(part),
        brush_(Own<OH_Drawing_BrushDestroy>(OH_Drawing_BrushCreate())),
        pen_(Own<OH_Drawing_PenDestroy>(OH_Drawing_PenCreate())) {
    OH_Drawing_BrushSetAntiAlias(brush_.get(), true);
  }

  ~ScenePainter() {
    OH_Drawing_CanvasDetachBrush(canvas_);
    OH_Drawing_CanvasDetachPen(canvas_);
  }

  static void Paint(OhosRenderer& renderer, OH_Drawing_Canvas* canvas, const RenderScene& scene, float scale,
                    std::size_t first, std::size_t count, bool recording, const OhosBackdropPlan& plan);

private:
  void Draw(const RenderNode& node) {
    if (!node.visible || node.opacity <= 0.0F || next_command_ >= end_) {
      return;
    }
    const CanvasState state(canvas_);
    OH_Drawing_CanvasTranslate(canvas_, node.offset.x, node.offset.y);
    Transform(node.transform);
    if (node.opacity < 1.0F && !(backdrops_ && backdrops_->groups.contains(&node))) {
      auto layer = Own<OH_Drawing_BrushDestroy>(OH_Drawing_BrushCreate());
      OH_Drawing_BrushSetAlpha(layer.get(), static_cast<std::uint8_t>(std::lround(node.opacity * 255.0F)));
      // An unbounded layer can allocate a full canvas even for a small fading subtree.
      const auto bounds = MakeRect(OpacityGroupBounds(node));
      OH_Drawing_CanvasSaveLayer(canvas_, bounds.get(), layer.get());
    }
    Draw(node.content);
    if (!node.children.empty()) {
      const CanvasState children(canvas_);
      for (const auto& clip : node.child_clips) {
        std::visit([this](const auto& command) { Clip(command); }, clip);
      }
      Transform(node.children_transform);
      for (const auto* child : node.children) {
        Draw(*child);
      }
    }
    Draw(node.foreground);
  }

  void Draw(const Drawing& drawing) {
    for (const auto& command : drawing.Commands()) {
      if (std::holds_alternative<PlacePlatformViewCommand>(command)) {
        continue;
      }
      const auto index = next_command_++;
      std::visit([&](const auto& value) {
        using Command = std::remove_cvref_t<decltype(value)>;
        if constexpr (std::is_same_v<Command, PushClipCommand> || std::is_same_v<Command, PushPathClipCommand> ||
                      std::is_same_v<Command, PopClipCommand> || std::is_same_v<Command, PushTransformCommand> ||
                      std::is_same_v<Command, PopTransformCommand>) {
          // A slice can begin inside a clip or transform established by an earlier command.
          Draw(value);
        } else if (index < first_ || index >= end_) {
          return;
        } else if constexpr (std::is_same_v<Command, DrawTextCommand>) {
          PaintOhosText(canvas_, value, InternalAccess::TextLayoutForPaint(drawing, command));
        } else {
          Draw(value);
        }
      }, command);
    }
  }

  void Transform(const Transform2D& transform) {
    if (transform.IsIdentity()) {
      return;
    }
    const auto matrix = MakeMatrix(transform);
    OH_Drawing_CanvasConcatMatrix(canvas_, matrix.get());
  }

  void Clip(const PushClipCommand& command) {
    if (command.corner_radii == CornerRadii{}) {
      OH_Drawing_CanvasClipRect(canvas_, MakeRect(command.rect).get(), INTERSECT, true);
    } else {
      const auto clip = MakeRoundRect(command.rect, command.corner_radii);
      OH_Drawing_CanvasClipRoundRect(canvas_, clip.get(), INTERSECT, true);
    }
  }

  void Clip(const PushPathClipCommand& command) {
    OH_Drawing_CanvasClipPath(canvas_, MakePath(command.path, command.fill_rule).get(), INTERSECT, true);
  }

  template <typename Command>
  void PushClip(const Command& command) {
    OH_Drawing_CanvasSave(canvas_);
    Clip(command);
  }

  template <typename DrawShape>
  void Fill(const PaintSource& source, DrawShape draw, OH_Drawing_Filter* filter = nullptr) {
    OH_Drawing_BrushSetColor(brush_.get(), source.color);
    if (source.shader) {
      OH_Drawing_BrushSetShaderEffect(brush_.get(), source.shader.get());
    }
    if (filter) {
      OH_Drawing_BrushSetFilter(brush_.get(), filter);
    }
    OH_Drawing_CanvasAttachBrush(canvas_, brush_.get());
    draw();
    OH_Drawing_CanvasDetachBrush(canvas_);
    if (source.shader || filter) {
      OH_Drawing_BrushReset(brush_.get());
      OH_Drawing_BrushSetAntiAlias(brush_.get(), true);
    }
  }

  template <typename DrawShape>
  void FillShadow(Color color, float sigma, DrawShape draw) {
    const PaintSource source{OhosDrawingColor(color)};
    if (sigma <= 0.0F) {
      Fill(source, draw);
      return;
    }
    const auto blur = Own<OH_Drawing_MaskFilterDestroy>(OH_Drawing_MaskFilterCreateBlur(NORMAL, sigma, true));
    const auto filter = Own<OH_Drawing_FilterDestroy>(OH_Drawing_FilterCreate());
    OH_Drawing_FilterSetMaskFilter(filter.get(), blur.get());
    Fill(source, draw, filter.get());
  }

  template <typename DrawShape>
  void Stroke(const PaintSource& source, const StrokeStyle& style, DrawShape draw) {
    if (style.width <= 0.0F) {
      return;
    }
    OH_Drawing_PenReset(pen_.get());
    OH_Drawing_PenSetAntiAlias(pen_.get(), true);
    OH_Drawing_PenSetColor(pen_.get(), source.color);
    if (source.shader) {
      OH_Drawing_PenSetShaderEffect(pen_.get(), source.shader.get());
    }
    OH_Drawing_PenSetWidth(pen_.get(), style.width);
    OH_Drawing_PenSetCap(pen_.get(), style.cap == StrokeCap::Round ? LINE_ROUND_CAP :
                         style.cap == StrokeCap::Square ? LINE_SQUARE_CAP : LINE_FLAT_CAP);
    OH_Drawing_PenSetJoin(pen_.get(), style.join == StrokeJoin::Round ? LINE_ROUND_JOIN :
                          style.join == StrokeJoin::Bevel ? LINE_BEVEL_JOIN : LINE_MITER_JOIN);
    OH_Drawing_PenSetMiterLimit(pen_.get(), style.miter_limit);
    std::unique_ptr<OH_Drawing_PathEffect, decltype(&OH_Drawing_PathEffectDestroy)> dash(nullptr,
                                                                                       &OH_Drawing_PathEffectDestroy);
    if (!style.dash_pattern.empty()) {
      auto intervals = style.dash_pattern;
      dash = Own<OH_Drawing_PathEffectDestroy>(
          OH_Drawing_CreateDashPathEffect(intervals.data(), static_cast<int>(intervals.size()), style.dash_offset));
      OH_Drawing_PenSetPathEffect(pen_.get(), dash.get());
    }
    OH_Drawing_CanvasAttachPen(canvas_, pen_.get());
    draw();
    OH_Drawing_CanvasDetachPen(canvas_);
  }

  void DrawRoundedRect(Rect rect, CornerRadii radii) {
    if (radii == CornerRadii{}) {
      OH_Drawing_CanvasDrawRect(canvas_, MakeRect(rect).get());
    } else {
      OH_Drawing_CanvasDrawRoundRect(canvas_, MakeRoundRect(rect, radii).get());
    }
  }

  template <class Command>
  void DrawPixelmap(OH_PixelmapNative* pixelmap, const Command& command, float scale_x, float scale_y) {
    if (!pixelmap) {
      return;
    }
    const auto& source = command.source;
    const auto src = MakeRect({source.x * scale_x, source.y * scale_y,
                               source.width * scale_x, source.height * scale_y});
    const auto dst = MakeRect(command.destination);
    const auto filter = command.sampling == ImageSampling::Nearest ? FILTER_MODE_NEAREST : FILTER_MODE_LINEAR;
    const auto sampling = Own<OH_Drawing_SamplingOptionsDestroy>(
        OH_Drawing_SamplingOptionsCreate(filter, MIPMAP_MODE_NONE));
    const auto map = Own<OH_Drawing_PixelMapDissolve>(OH_Drawing_PixelMapGetFromOhPixelMapNative(pixelmap));
    Fill({OhosDrawingColor(Color::Rgb(255, 255, 255, command.opacity))}, [&] {
      if (OH_Drawing_CanvasDrawPixelMapRectConstraint(canvas_, map.get(), src.get(), dst.get(), sampling.get(),
                                                    STRICT_SRC_RECT_CONSTRAINT) != OH_DRAWING_SUCCESS) {
        throw std::runtime_error("HuxerUI could not draw the OHOS pixel map");
      }
    });
  }

  void Draw(const DrawRectCommand& command) {
    Fill(ResolvePaintSource(command.brush, command.rect), [&] { DrawRoundedRect(command.rect, command.corner_radii); });
  }

  void Draw(const DrawTextRunsCommand& command) { PaintOhosTextRuns(canvas_, command); }

  void Draw(const DrawImageCommand& command) {
    const float scale = RasterImageScale(command.image);
    DrawPixelmap(renderer_.PixelmapFor(command.image), command, scale, scale);
  }

  void Draw(const DrawCircleCommand& command) {
    auto point = Own<OH_Drawing_PointDestroy>(OH_Drawing_PointCreate(command.center.x, command.center.y));
    Fill({OhosDrawingColor(command.color)}, [&] { OH_Drawing_CanvasDrawCircle(canvas_, point.get(), command.radius); });
  }
  void Draw(const DrawLineCommand& command) {
    Stroke({OhosDrawingColor(command.color)}, command.style, [&] {
      OH_Drawing_CanvasDrawLine(canvas_, command.start.x, command.start.y, command.end.x, command.end.y);
    });
  }
  void Draw(const DrawArcCommand& command) {
    const float radius = command.radius;
    const auto bounds = MakeRect({command.center.x - radius, command.center.y - radius, 2.0F * radius, 2.0F * radius});
    constexpr float degrees = 180.0F / std::numbers::pi_v<float>;
    Stroke({OhosDrawingColor(command.color)}, command.style, [&] {
      OH_Drawing_CanvasDrawArc(canvas_, bounds.get(), command.start_angle * degrees, command.sweep_angle * degrees);
    });
  }
  void Draw(const DrawBorderCommand& command) {
    const auto path = CreateBorderStrokePath(command.rect, command.corner_radii, command.style.width);
    Draw(StrokePathCommand{path, command.color, command.rect, command.style});
  }

  void Draw(const DrawShadowCommand& command) {
    const auto shadow = ResolveShadow(command);
    if (shadow.IsEmpty() || command.color.alpha <= 0.0F) {
      return;
    }
    const CanvasState state(canvas_);
    const auto excluded = MakeRoundRect(command.rect, command.corner_radii);
    OH_Drawing_CanvasClipRoundRect(canvas_, excluded.get(), DIFFERENCE, true);
    FillShadow(command.color, shadow.standard_deviation, [&] { DrawRoundedRect(shadow.caster, shadow.corner_radii); });
  }

  void Draw(const DrawBackdropCommand& command) {
    if (!part_ || !part_->effect) return;
    const CanvasState state(canvas_);
    Clip(PushClipCommand{command.rect, command.corner_radii});
    if (backdrops_->capture) {
      // Let Native Drawing rasterize the exact coverage, including every enclosing path clip.
      OH_Drawing_CanvasDrawColor(canvas_, 0xFFFFFFFF, BLEND_MODE_SRC);
      return;
    }
    // The clip stays in device space. Recorded inputs already include the window scale and scene transforms.
    OH_Drawing_CanvasResetMatrix(canvas_);
    backdrops_->Filter(canvas_, *part_);
  }

  void Draw(const FillPathCommand& command) {
    const auto path = MakePath(command.path, command.fill_rule);
    const auto source = ResolvePaintSource(command.brush, command.brush_bounds);
    const Rect bounds = command.path.Bounds();
    // RenderService can retain a separate mask for every animated outline. Keep icon-sized paths
    // on the direct drawing path and use an antialiased clip for larger fills.
    constexpr float direct_fill_area = 64.0F * 64.0F;
    if (bounds.width * bounds.height <= direct_fill_area) {
      Fill(source, [&] { OH_Drawing_CanvasDrawPath(canvas_, path.get()); });
      return;
    }
    const CanvasState state(canvas_);
    OH_Drawing_CanvasClipPath(canvas_, path.get(), INTERSECT, true);
    Fill(source, [&] { OH_Drawing_CanvasDrawBackground(canvas_, brush_.get()); });
  }

  void Draw(const StrokePathCommand& command) {
    const auto path = MakePath(command.path);
    Stroke(ResolvePaintSource(command.brush, command.brush_bounds), command.style, [&] {
      OH_Drawing_CanvasDrawPath(canvas_, path.get());
    });
  }

  void Draw(const DrawPathShadowCommand& command) {
    if (command.path.IsEmpty() || command.color.alpha <= 0.0F) {
      return;
    }
    const auto path = MakePath(command.path, command.fill_rule);
    const CanvasState state(canvas_);
    // The exclusion stays in the original coordinates even when the shadow caster moves.
    if (command.excluded_path) {
      const auto excluded = MakePath(*command.excluded_path, command.fill_rule);
      OH_Drawing_CanvasClipPath(canvas_, excluded.get(), DIFFERENCE, true);
    } else {
      OH_Drawing_CanvasClipPath(canvas_, path.get(), DIFFERENCE, true);
    }
    OH_Drawing_CanvasTranslate(canvas_, command.offset.x, command.offset.y);
    FillShadow(command.color, command.blur_radius / 3.0F, [&] { OH_Drawing_CanvasDrawPath(canvas_, path.get()); });
  }

  void Draw(const PushClipCommand& command) { PushClip(command); }
  void Draw(const PushPathClipCommand& command) { PushClip(command); }
  void Draw(const PopClipCommand&) { OH_Drawing_CanvasRestore(canvas_); }
  void Draw(const PushTransformCommand& command) {
    OH_Drawing_CanvasSave(canvas_);
    Transform(command.transform);
  }
  void Draw(const PopTransformCommand&) { OH_Drawing_CanvasRestore(canvas_); }

  void Draw(const DrawExternalTextureCommand& command) {
    const auto draw_frame = [&](const auto& frame, OH_PixelmapNative* pixelmap) {
      const auto intrinsic = command.texture->IntrinsicSize();
      DrawPixelmap(pixelmap, command, static_cast<float>(frame.PixelWidth()) / intrinsic.width,
                   static_cast<float>(frame.PixelHeight()) / intrinsic.height);
    };
    const auto* buffer_texture = dynamic_cast<const ohos::NativeBufferTexture*>(command.texture.get());
    const auto* gl_texture = dynamic_cast<const ohos::GlTexture*>(command.texture.get());
    if (buffer_texture || gl_texture) {
      const auto acquire = [&] { return buffer_texture ? buffer_texture->AcquireFrame() : gl_texture->AcquireFrame(); };
      const auto frame = [&] {
        if (!backdrops_) return acquire();
        auto [entry, inserted] = backdrops_->buffers.try_emplace(command.texture.get());
        if (inserted) entry->second = acquire();
        return entry->second;
      }();
      if (frame) {
        draw_frame(*frame, frame->pixelmap_.get());
      }
      return;
    }
    const auto* texture = dynamic_cast<const ohos::PixelTexture*>(command.texture.get());
    if (!texture) {
      throw std::logic_error("HuxerUI expected a HarmonyOS external texture");
    }
    const auto frame = [&] {
      if (!backdrops_) return texture->AcquireFrame();
      auto [entry, inserted] = backdrops_->bitmaps.try_emplace(texture);
      if (inserted) entry->second = texture->AcquireFrame();
      return entry->second;
    }();
    if (frame) {
      draw_frame(*frame, renderer_.PixelmapFor(*frame));
    }
  }

  void Draw(const PlacePlatformViewCommand&) {}

  OhosRenderer& renderer_;
  OH_Drawing_Canvas* canvas_;
  std::size_t first_;
  std::size_t end_;
  Backdrops* backdrops_;
  const Part* part_;
  std::size_t next_command_ = 0;
  std::unique_ptr<OH_Drawing_Brush, decltype(&OH_Drawing_BrushDestroy)> brush_;
  std::unique_ptr<OH_Drawing_Pen, decltype(&OH_Drawing_PenDestroy)> pen_;
};

void OhosRenderer::ScenePainter::Paint(OhosRenderer& renderer, OH_Drawing_Canvas* canvas, const RenderScene& scene,
                                       float scale, std::size_t first, std::size_t count, bool recording,
                                       const OhosBackdropPlan& plan) {
  if (!scene.root || count == 0) return;
  if (!plan.batches.empty()) {
    const Rect viewport{0, 0, static_cast<float>(OH_Drawing_CanvasGetWidth(canvas)),
                        static_cast<float>(OH_Drawing_CanvasGetHeight(canvas))};
    Backdrops backdrops{renderer, *scene.root, scale, viewport, recording, {}, {}};
    backdrops.Plan(first, plan.batches, plan.replay);
    backdrops.Replay(canvas, viewport, 0, backdrops.parts.size());
    return;
  }
  const CanvasState state(canvas);
  OH_Drawing_CanvasScale(canvas, scale, scale);
  ScenePainter(renderer, canvas, first, first + count).Draw(*scene.root);
}

Rect OhosRenderer::ScenePainter::Backdrops::PixelBounds(Rect rect) const {
  if (rect.IsEmpty()) return {};
  const float x = std::floor(rect.x * scale);
  const float y = std::floor(rect.y * scale);
  const float right = std::ceil((rect.x + rect.width) * scale);
  const float bottom = std::ceil((rect.y + rect.height) * scale);
  return Rect{x, y, right - x, bottom - y}.Intersection(viewport);
}

void OhosRenderer::ScenePainter::Backdrops::Plan(
    std::size_t first, const std::vector<BackdropBatch>& batches, const BackdropReplayBounds& replay) {
  for (const auto& batch : batches) {
    for (const auto* group : batch.front().opacity_groups) groups.insert(group);
  }

  // Parts use device coordinates. An ordinary range is replayable on its own because ScenePainter restores
  // the enclosing clips and transforms even when its first command lies inside a drawing.
  const auto include = [&](Rect& bounds, Rect rect) {
    const Rect visible = PixelBounds(rect);
    if (visible.IsEmpty()) return;
    if (bounds.IsEmpty()) {
      bounds = visible;
      return;
    }
    const float left = std::min(bounds.x, visible.x);
    const float top = std::min(bounds.y, visible.y);
    bounds = {left, top, std::max(bounds.x + bounds.width, visible.x + visible.width) - left,
              std::max(bounds.y + bounds.height, visible.y + visible.height) - top};
  };
  std::size_t cursor = 0;
  std::size_t batch = 0;
  std::size_t draw = 0;
  std::size_t input_end = 0;
  std::size_t start = first;
  std::vector<std::uint64_t> ancestry;
  std::vector<std::uint64_t> dependencies;
  bool live = false;
  const auto flush = [&] {
    // The tree walk includes other slices. The last ordinary command in this slice is the replay limit.
    const auto end = std::min(cursor, first + replay.ordinary.size());
    Rect bounds;
    for (auto i = start; i < end; ++i) {
      include(bounds, replay.ordinary[i - first].bounds);
    }
    if (!bounds.IsEmpty()) {
      auto& part = parts.emplace_back(Part{start, end, bounds});
      if (capture && !live) {
        dependencies.insert(dependencies.end(), {start, end});
        part.dependencies.swap(dependencies);
      }
    }
    live = false;
    dependencies.clear();
    start = std::max(first, cursor);
  };
  const auto visit = [&](const Drawing& drawing, bool foreground) {
    bool entered = false;
    for (const auto& command : drawing.Commands()) {
      if (std::holds_alternative<PlacePlatformViewCommand>(command)) continue;
      if (batch < batches.size() && cursor == batches[batch][draw].command_index) {
        flush();
        // A batch shares the first draw's input. The planner splits it if intervening paint affects a later sample.
        if (draw == 0) input_end = parts.size();
        const auto& effect = batches[batch][draw];
        Rect output = TransformBounds(effect.transform, effect.command->rect);
        if (effect.clip) output = output.Intersection(*effect.clip);
        Rect bounds;
        include(bounds, output);
        parts.push_back({cursor, cursor + 1, bounds, &effect, input_end});
        if (capture) {
          parts.back().dependencies = ancestry;
          parts.back().dependencies.insert(parts.back().dependencies.end(), {drawing.Revision(), foreground, cursor});
          entered = false;
        }
        start = cursor + 1;
        if (++draw == batches[batch].size()) {
          ++batch;
          draw = 0;
        }
      } else if (capture && !entered && cursor >= first && cursor - first < replay.ordinary.size()) {
        // Include ancestors: the same drawing can move under a new transform, clip or opacity without rerecording.
        dependencies.insert(dependencies.end(), {ancestry.size(), drawing.Revision(), foreground});
        dependencies.insert(dependencies.end(), ancestry.begin(), ancestry.end());
        live |= drawing.HasExternalTextureCommands();
        entered = true;
      }
      ++cursor;
    }
  };
  const auto node = [&](auto&& self, const RenderNode& current, Transform2D parent, bool independent) -> void {
    if (!current.visible || current.opacity <= 0.0F) return;
    const auto local = ComposeTransform(TranslationTransform(current.offset), current.transform);
    const auto transform = ComposeTransform(parent, local);
    const bool isolated = current.opacity < 1.0F && groups.contains(&current);
    std::size_t index = 0;
    if (isolated) {
      flush();
      index = parts.size();
      auto& group = parts.emplace_back();
      group.opacity = current.opacity;
      include(group.bounds, TransformBounds(transform, OpacityGroupBounds(current)));
    }
    if (capture) ancestry.insert(ancestry.end(), {current.id, current.revision});
    independent &= current.opacity == 1.0F;
    const auto& content = current.content;
    const auto bounds = content.Bounds();
    const auto length = content.Commands().size();
    // Only detach an unclipped, oversized background. Ordinary full-window fills should stay in one range.
    // A texel of overscan also keeps fractional translations from sampling a neighbouring atlas tile.
    const float left = (bounds.x + transform.translate_x) * scale;
    const float top = (bounds.y + transform.translate_y) * scale;
    if (capture && independent && current.id && cursor >= first && length && batch == 0 &&
        cursor + length <= batches.front().front().command_index && transform.m11 == 1 && transform.m22 == 1 &&
        transform.m12 == 0 && transform.m21 == 0 && !content.HasExternalTextureCommands() &&
        left <= -1 && top <= -1 && left + bounds.width * scale >= viewport.width + 1 &&
        top + bounds.height * scale >= viewport.height + 1 &&
        bounds.width * scale <= viewport.width * 2 && bounds.height * scale <= viewport.height * 2 &&
        std::ranges::none_of(content.Commands(), [](const auto& command) {
          return std::holds_alternative<PlacePlatformViewCommand>(command) ||
                 std::holds_alternative<DrawBackdropCommand>(command) ||
                 std::holds_alternative<DrawTextCommand>(command) ||
                 std::holds_alternative<DrawTextRunsCommand>(command);
        })) {
      flush();
      const float x = std::floor(bounds.x * scale);
      const float y = std::floor(bounds.y * scale);
      const Rect area{x, y, std::ceil((bounds.x + bounds.width) * scale) - x,
                      std::ceil((bounds.y + bounds.height) * scale) - y};
      auto& part = parts.emplace_back(Part{cursor, cursor + length, area});
      part.local = &content;
      part.translation = {transform.translate_x * scale, transform.translate_y * scale};
      part.dependencies = {current.id, content.Revision()};
      cursor += length;
      start = cursor;
    } else {
      visit(content, false);
    }
    const auto children = ComposeTransform(transform, current.children_transform);
    for (const auto* child : current.children) self(self, *child, children, independent && current.child_clips.empty());
    visit(current.foreground, true);
    if (capture) ancestry.resize(ancestry.size() - 2);
    if (isolated) {
      flush();
      parts[index].group_end = parts.size();
    }
  };
  node(node, root, {}, true);
  flush();
}

void OhosRenderer::ScenePainter::Backdrops::Replay(OH_Drawing_Canvas* canvas, Rect area, std::size_t first,
                                                   std::size_t end, bool filters) {
  for (auto i = first; i < end; ++i) {
    auto& part = parts[i];
    // Sampling inside an open group sees its earlier draws at full strength. Only a completed group fades.
    if (part.group_end > end) continue;
    const auto index = i;
    if (part.group_end) i = part.group_end - 1;
    if (!area.Intersects(part.bounds)) continue;
    if (recording && filters) {
      if (!part.record) Record(index);
      if (part.record && OH_Drawing_CanvasDrawRecordCmdNesting(canvas, part.record.get()) == OH_DRAWING_SUCCESS) {
        continue;
      }
    }
    // A failed recording must not erase the background or drop subsequent paint. Draw this part unfiltered.
    PaintPart(canvas, index, filters && !recording);
  }
}

void OhosRenderer::ScenePainter::Backdrops::Record(std::size_t index) {
  const auto utils = TryOwn<OH_Drawing_RecordCmdUtilsDestroy>(OH_Drawing_RecordCmdUtilsCreate());
  if (!utils) return;
  OH_Drawing_Canvas* target = nullptr;
  const auto begin = OH_Drawing_RecordCmdUtilsBeginRecording(utils.get(), viewport.width, viewport.height, &target);
  if (begin != OH_DRAWING_SUCCESS) return;

  bool valid = target != nullptr;
  try {
    if (valid) PaintPart(target, index, true);
  } catch (const std::runtime_error&) {
    // Finish every successful begin, but never submit a partially recorded layer.
    valid = false;
  }
  OH_Drawing_RecordCmd* record = nullptr;
  const auto status = OH_Drawing_RecordCmdUtilsFinishRecording(utils.get(), &record);
  if (valid && status == OH_DRAWING_SUCCESS) {
    parts[index].record.reset(record);
  } else if (record) {
    OH_Drawing_RecordCmdDestroy(record);
  }
}

auto OhosRenderer::ScenePainter::Backdrops::ReadBackdrop(OH_Drawing_Canvas* canvas, Rect area) const {
  auto bitmap = TryOwn<OH_Drawing_BitmapDestroy>(recording ? nullptr : OH_Drawing_BitmapCreate());
  if (!bitmap) return bitmap;
  const OH_Drawing_BitmapFormat format{COLOR_FORMAT_RGBA_8888, ALPHA_FORMAT_PREMUL};
  OH_Drawing_BitmapBuild(bitmap.get(), area.width, area.height, &format);
  if (!OH_Drawing_BitmapGetPixels(bitmap.get()) ||
      !OH_Drawing_CanvasReadPixelsToBitmap(canvas, bitmap.get(), area.x, area.y)) {
    bitmap.reset();
  }
  return bitmap;
}

void OhosRenderer::ScenePainter::Backdrops::PaintPart(OH_Drawing_Canvas* canvas, std::size_t index, bool filters) {
  const auto& part = parts[index];
  if (part.effect && !filters) return;
  const CanvasState state(canvas);
  if (!part.group_end) {
    OH_Drawing_CanvasScale(canvas, scale, scale);
    if (part.local) {
      ScenePainter(renderer, canvas, 0, part.end - part.first).Draw(*part.local);
    } else {
      ScenePainter(renderer, canvas, part.first, part.end, this, &part).Draw(root);
    }
    return;
  }

  const auto rect = MakeRect(part.bounds);
  const auto brush = Own<OH_Drawing_BrushDestroy>(OH_Drawing_BrushCreate());
  auto alpha = static_cast<std::uint8_t>(std::lround(255.0F * part.opacity));
  OH_Drawing_CanvasClipRect(canvas, rect.get(), INTERSECT, false);
  const auto original = ReadBackdrop(canvas, part.bounds);
  if (!filters || (!recording && !original)) {
    OH_Drawing_BrushSetAlpha(brush.get(), alpha);
    OH_Drawing_CanvasSaveLayer(canvas, rect.get(), brush.get());
    Replay(canvas, part.bounds, index + 1, part.group_end, false);
    return;
  }

  // Bitmap reads must see earlier paint inside the group. Draw in place, then mix the saved background back in.
  // Recording canvases instead build the completed group over a replay of its background.
  if (original) {
    Replay(canvas, part.bounds, index + 1, part.group_end);
    alpha = 255 - alpha;
  }
  // Interpolate premultiplied color and alpha without counting the background twice.
  OH_Drawing_CanvasDrawColor(canvas, static_cast<std::uint32_t>(alpha) << 24U, BLEND_MODE_DST_OUT);
  OH_Drawing_BrushSetAlpha(brush.get(), alpha);
  OH_Drawing_BrushSetBlendMode(brush.get(), BLEND_MODE_PLUS);
  OH_Drawing_CanvasSaveLayer(canvas, rect.get(), brush.get());
  if (original) {
    OH_Drawing_CanvasDrawBitmap(canvas, original.get(), part.bounds.x, part.bounds.y);
  } else {
    Replay(canvas, part.bounds, 0, index);
    Replay(canvas, part.bounds, index + 1, part.group_end);
  }
}

void OhosRenderer::ScenePainter::Backdrops::Filter(OH_Drawing_Canvas* canvas, const Part& part) {
  const auto& draw = *part.effect;
  const auto& transform = draw.transform;
  const float sigma = BackdropAccess::Sampling(draw.command->filter).blur_sigma * scale;
  if (sigma <= 0.0F) return;
  const auto sample = PixelBounds(TransformBounds(transform, BackdropAccess::SampleBounds(*draw.command)));
  if (sample.IsEmpty()) return;
  const auto pixels = ReadBackdrop(canvas, sample);
  if (!recording && !pixels) return;
  const auto blur = TryOwn<OH_Drawing_ImageFilterDestroy>(OH_Drawing_ImageFilterCreateBlur(
      sigma * std::hypot(transform.m11, transform.m21), sigma * std::hypot(transform.m12, transform.m22),
      CLAMP, nullptr));
  const auto filter = TryOwn<OH_Drawing_FilterDestroy>(OH_Drawing_FilterCreate());
  const auto brush = TryOwn<OH_Drawing_BrushDestroy>(OH_Drawing_BrushCreate());
  if (!blur || !filter || !brush) return;
  OH_Drawing_FilterSetImageFilter(filter.get(), blur.get());
  OH_Drawing_BrushSetFilter(brush.get(), filter.get());
  OH_Drawing_BrushSetBlendMode(brush.get(), BLEND_MODE_SRC);
  const auto bounds = MakeRect(sample);
  OH_Drawing_CanvasSaveLayer(canvas, bounds.get(), brush.get());
  if (pixels) {
    OH_Drawing_CanvasDrawBitmap(canvas, pixels.get(), sample.x, sample.y);
  } else {
    Replay(canvas, sample, 0, part.input_end);
  }
  OH_Drawing_CanvasRestore(canvas);
}

struct OhosRenderer::BackdropGpu {
  using Part = ScenePainter::Part;

  struct Cached {
    Rect bounds;
    std::vector<std::uint64_t> dependencies;
    Texture texture;
    unsigned age = 0;
  };

  // All GL names belong to this private, unshared context. Destroying it retires the whole working set,
  // including names that can no longer be deleted individually after a context loss.
  Context context;
  Capture capture;
  Fence fence;
  GLint limit = 0;
  GLuint framebuffer = 0;
  GLuint copy = 0;
  GLuint blur = 0;
  GLuint gaussian = 0;
  Texture bitmap;
  Texture upload;
  Texture sharp;
  std::array<Texture, 2> scratch{};
  std::vector<Texture> saved;
  std::vector<std::pair<BackdropShader, GLuint>> programs;
  Size viewport{};
  float scale = 0;
  std::vector<Cached> cache;

  bool Prepare();
  GLuint Program(const BackdropFilter& filter);
  static Size Pack(std::span<const Part> parts, std::vector<Tile>& tiles, int limit);
  static Rect SampleBounds(std::span<const Part> parts, std::size_t start, Rect viewport, float scale);
  void Target(GLuint texture, Rect area) const;
  void Copy(const Tile& tile, Rect area) const;
  GLuint Blur(float sigma_x, float sigma_y);
  void Filter(const BackdropDraw& draw, const Tile& mask, Rect area, Rect sample, GLuint blurred);
  bool Compose(std::span<const Part> parts, const std::vector<Tile>& tiles, GLuint target);
  void PlanCache(std::span<const Part> parts, std::vector<Tile>& tiles);
  void Store(std::span<const Part> parts, std::vector<Tile>& tiles, Texture atlas);
  bool Render(ScenePainter::Backdrops& backdrops, OHNativeWindow* window, std::span<std::byte> readback);
};

bool OhosRenderer::BackdropGpu::Prepare() {
  if (!context.Bind()) return false;
  if (framebuffer) return true;
  glGetIntegerv(GL_MAX_TEXTURE_SIZE, &limit);
  glGenFramebuffers(1, &framebuffer);
  glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
  glDisable(GL_DITHER);
  GLuint vertices = 0;
  glGenBuffers(1, &vertices);
  glBindBuffer(GL_ARRAY_BUFFER, vertices);
  const float strip[]{-1, -1, 1, -1, -1, 1, 1, 1};
  glBufferData(GL_ARRAY_BUFFER, sizeof(strip), strip, GL_STATIC_DRAW);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
  copy = Compile(copy_source);
  return copy && glGetError() == GL_NO_ERROR;
}

GLuint OhosRenderer::BackdropGpu::Program(const BackdropFilter& filter) {
  const auto* shader = BackdropAccess::Shader(filter);
  if (shader) {
    for (const auto& entry : programs) {
      if (entry.first == *shader) return entry.second;
    }
    if (programs.size() == 32) {
      const auto old = programs.front().second;
      if (old != gaussian) glDeleteProgram(old);
      programs.erase(programs.begin());
    }
    for (const auto language : {BackdropShader::Language::GlslEs300, BackdropShader::Language::GlslEs100}) {
      const auto source = BackdropAccess::Source(*shader, language);
      if (source.empty()) continue;
      const auto name = CompileEffect(source, BackdropAccess::Parameters(filter).size(),
                                      language == BackdropShader::Language::GlslEs100);
      if (name) {
        programs.emplace_back(*shader, name);
        return name;
      }
    }
  }
  if (!gaussian) {
    gaussian = CompileEffect("vec4 huxerui_backdrop(HuxerUIBackdropInput d) {"
                             "return huxerui_sample_blurred_backdrop(d, d.position); }", 0, false);
  }
  if (shader) programs.emplace_back(*shader, gaussian);
  return gaussian;
}

// A single atlas holds just the ordinary ranges and masks missing from this frame's cache.
Size OhosRenderer::BackdropGpu::Pack(std::span<const Part> parts, std::vector<Tile>& tiles, int limit) {
  std::vector<std::size_t> pending;
  double area = 0;
  int width = 0;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    const auto& part = parts[i];
    if (part.group_end || part.bounds.IsEmpty() || tiles[i].texture.id) continue;
    if (part.bounds.width > limit || part.bounds.height > limit) return {-1, -1};
    width = std::max(width, static_cast<int>(part.bounds.width));
    area += part.bounds.width * part.bounds.height;
    pending.push_back(i);
  }
  std::ranges::sort(pending, [&](auto a, auto b) { return parts[a].bounds.height > parts[b].bounds.height; });
  width = std::clamp(static_cast<int>(std::ceil(std::sqrt(area))), width, limit);
  int x = 0, y = 0, h = 0, w = 0;
  for (auto i : pending) {
    const auto& bounds = parts[i].bounds;
    if (x + bounds.width > width) {
      x = 0;
      y = h;
    }
    tiles[i].x = x;
    tiles[i].y = y;
    x += bounds.width;
    w = std::max(w, x);
    h = std::max(h, y + static_cast<int>(bounds.height));
    if (h > limit) return {-1, -1};
  }
  return {static_cast<float>(w), static_cast<float>(h)};
}

Rect OhosRenderer::BackdropGpu::SampleBounds(std::span<const Part> parts, std::size_t start, Rect viewport,
                                             float scale) {
  float left = viewport.width, top = viewport.height, right = 0, bottom = 0;
  for (auto i = start; i < parts.size(); ++i) {
    const auto& part = parts[i];
    if (!part.effect) continue;
    if (part.input_end != start) break;
    const auto& draw = *part.effect;
    const auto r = TransformBounds(draw.transform, BackdropAccess::SampleBounds(*draw.command));
    left = std::min(left, std::floor(r.x * scale));
    top = std::min(top, std::floor(r.y * scale));
    right = std::max(right, std::ceil((r.x + r.width) * scale));
    bottom = std::max(bottom, std::ceil((r.y + r.height) * scale));
  }
  return viewport.Intersection({left, top, right - left, bottom - top});
}

void OhosRenderer::BackdropGpu::Target(GLuint texture, Rect area) const {
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
  glViewport(area.x, area.y, area.width, area.height);
}

void OhosRenderer::BackdropGpu::Copy(const Tile& tile, Rect area) const {
  glViewport(std::floor(area.x), std::floor(area.y), std::ceil(area.x + area.width) - std::floor(area.x),
             std::ceil(area.y + area.height) - std::floor(area.y));
  glUseProgram(copy);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_2D, tile.texture.id);
  glUniform4f(glGetUniformLocation(copy, "mapping"), tile.x - area.x, tile.y - area.y,
              tile.texture.width, tile.texture.height);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

GLuint OhosRenderer::BackdropGpu::Blur(float sigma_x, float sigma_y) {
  if (sigma_x <= 0 && sigma_y <= 0) return sharp.id;
  if (!blur) blur = Compile(blur_source);
  if (!blur) return sharp.id;
  glUseProgram(blur);
  glActiveTexture(GL_TEXTURE0);
  const auto plan = PlanBackdropBlur(sharp.width, sharp.height, sigma_x, sigma_y);
  GLuint current = sharp.id;
  std::size_t next = 0;
  const auto pass = [&](int width, int height, float x, float y, float sigma) {
    auto& texture = scratch[next];
    next ^= 1;
    texture.Allocate(width, height);
    Target(texture.id, {0, 0, static_cast<float>(width), static_cast<float>(height)});
    glBindTexture(GL_TEXTURE_2D, current);
    glUniform2f(glGetUniformLocation(blur, "size"), width, height);
    glUniform2f(glGetUniformLocation(blur, "axis"), x, y);
    glUniform1f(glGetUniformLocation(blur, "sigma"), sigma);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    current = texture.id;
  };
  for (const auto& step : plan.downsample) pass(step.width, step.height, step.offset_u, step.offset_v, 0);
  if (plan.blur_sigma_x > 0) pass(plan.blur_width, plan.blur_height, 1.0F / plan.blur_width, 0, plan.blur_sigma_x);
  if (plan.blur_sigma_y > 0) pass(plan.blur_width, plan.blur_height, 0, 1.0F / plan.blur_height, plan.blur_sigma_y);
  return current;
}

void OhosRenderer::BackdropGpu::Filter(const BackdropDraw& draw, const Tile& mask, Rect area, Rect sample,
                                       GLuint blurred) {
  const auto& command = *draw.command;
  const auto& filter = command.filter;
  const auto shader = Program(filter);
  if (!shader) return;
  const Transform2D matrix = ComposeTransform({scale, 0, 0, scale}, draw.transform);
  const auto inverse = InverseTransform(matrix);
  if (!inverse) return;
  const auto origin = matrix.Apply({command.rect.x, command.rect.y});
  const auto& radii = command.corner_radii;
  const auto& outsets = BackdropAccess::Sampling(filter).outsets;
  glUseProgram(shader);
  glViewport(area.x, area.y, area.width, area.height);
  const auto uniform = [&](const char* name) { return glGetUniformLocation(shader, name); };
  const auto bind = [&](const char* name, int unit, GLuint texture) {
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, texture);
    glUniform1i(uniform(name), unit);
  };
  bind("hui_sharp", 0, sharp.id);
  bind("hui_blurred", 1, blurred);
  bind("hui_mask", 2, mask.texture.id);
  glUniform4f(uniform("hui_coverage"), mask.x - area.x, mask.y - area.y, mask.texture.width, mask.texture.height);
  glUniform4f(uniform("hui_capture"), sample.x, sample.y, sample.width, sample.height);
  glUniform2f(uniform("hui_origin"), origin.x, origin.y);
  glUniform2f(uniform("hui_size"), command.rect.width, command.rect.height);
  glUniform4f(uniform("hui_radii"), radii.top_left, radii.top_right, radii.bottom_right, radii.bottom_left);
  glUniform4f(uniform("hui_bounds"), -outsets.left, -outsets.top, command.rect.width + outsets.right,
              command.rect.height + outsets.bottom);
  const float forward[]{matrix.m11, matrix.m12, matrix.m21, matrix.m22};
  const float backward[]{inverse->m11, inverse->m12, inverse->m21, inverse->m22};
  glUniformMatrix2fv(uniform("hui_forward"), 1, GL_FALSE, forward);
  glUniformMatrix2fv(uniform("hui_backward"), 1, GL_FALSE, backward);
  const auto parameters = BackdropAccess::Parameters(filter);
  if (!parameters.empty()) glUniform1fv(uniform("hui_parameters"), parameters.size(), parameters.data());
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

bool OhosRenderer::BackdropGpu::Compose(std::span<const Part> parts, const std::vector<Tile>& tiles,
                                        GLuint target) {
  const Rect full{0, 0, viewport.width, viewport.height};
  Target(target, full);
  if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
  glClearColor(0, 0, 0, 0);
  glClear(GL_COLOR_BUFFER_BIT);
  std::vector<std::size_t> groups;
  Rect sample;
  GLuint blurred = 0;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    const auto& part = parts[i];
    auto area = part.bounds;
    if (part.group_end) {
      if (area.IsEmpty()) {
        i = part.group_end - 1;
      } else {
        if (groups.size() == saved.size()) saved.emplace_back();
        saved[groups.size()].Copy(area);
        groups.push_back(i);
      }
    } else if (part.effect) {
      // Copy only the batch's expanded sample rectangle. All intervening draws are already in the target.
      if (i == part.input_end) {
        sample = SampleBounds(parts, i, full, scale);
        if (!sample.IsEmpty()) {
          sharp.Copy(sample);
          const auto& transform = part.effect->transform;
          const float sigma = BackdropAccess::Sampling(part.effect->command->filter).blur_sigma * scale;
          blurred = Blur(sigma * std::hypot(transform.m11, transform.m21),
                         sigma * std::hypot(transform.m12, transform.m22));
          Target(target, full);
        }
      }
      if (!sample.IsEmpty() && !area.IsEmpty()) Filter(*part.effect, tiles[i], area, sample, blurred);
    } else if (!area.IsEmpty()) {
      area.x += part.translation.x;
      area.y += part.translation.y;
      glEnable(GL_BLEND);
      glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
      Copy(tiles[i], area);
      glDisable(GL_BLEND);
    }
    // A filter in an open group sees its real background. Restore the saved fraction exactly once on exit.
    while (!groups.empty() && parts[groups.back()].group_end == i + 1) {
      const auto& group = parts[groups.back()];
      groups.pop_back();
      glEnable(GL_BLEND);
      glBlendColor(0, 0, 0, group.opacity);
      glBlendFunc(GL_ONE_MINUS_CONSTANT_ALPHA, GL_CONSTANT_ALPHA);
      Copy(Tile{saved[groups.size()]}, group.bounds);
      glDisable(GL_BLEND);
    }
  }
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
  return glGetError() == GL_NO_ERROR;
}

void OhosRenderer::BackdropGpu::PlanCache(std::span<const Part> parts, std::vector<Tile>& tiles) {
  // Cache only ordinary pixels and coverage, never a shader result or an imported buffer.
  // Bound RGBA storage even on large displays. Account for overlapping background, foreground and mask tiles.
  constexpr std::size_t max_cached_pixels = 48 * 1024 * 1024 / 4;
  auto budget = std::min<std::size_t>(max_cached_pixels, 5 * viewport.width * viewport.height);
  while (cache.size() > parts.size()) {
    glDeleteTextures(1, &cache.back().texture.id);
    cache.pop_back();
  }
  cache.resize(parts.size());
  for (std::size_t i = 0; i < parts.size(); ++i) {
    const auto& part = parts[i];
    auto& entry = cache[i];
    const auto area = static_cast<std::size_t>(part.bounds.width * part.bounds.height);
    const bool eligible = area && area <= budget && !part.dependencies.empty();
    if (!eligible || entry.bounds != part.bounds || entry.dependencies != part.dependencies) {
      glDeleteTextures(1, &entry.texture.id);
      entry = {};
      if (!eligible) continue;
      entry.bounds = part.bounds;
      entry.dependencies = part.dependencies;
    }
    if (entry.texture.id) {
      tiles[i].texture = entry.texture;
      budget -= area;
    } else if (++entry.age >= 3) {
      tiles[i].promote = true;
      budget -= area;
    }
  }
}

void OhosRenderer::BackdropGpu::Store(std::span<const Part> parts, std::vector<Tile>& tiles,
                                      Texture atlas) {
  Target(atlas.id, {0, 0, static_cast<float>(atlas.width), static_cast<float>(atlas.height)});
  for (std::size_t i = 0; i < parts.size(); ++i) {
    auto& tile = tiles[i];
    if (tile.texture.id || parts[i].group_end || parts[i].bounds.IsEmpty()) continue;
    tile.texture = atlas;
    if (tile.promote) {
      const auto& area = parts[i].bounds;
      cache[i].texture.Copy({static_cast<float>(tile.x), static_cast<float>(tile.y), area.width, area.height});
    }
  }
}

bool OhosRenderer::BackdropGpu::Render(ScenePainter::Backdrops& backdrops, OHNativeWindow* window,
                                       std::span<std::byte> readback) {
  const auto& parts = backdrops.parts;
  if (!Prepare() || viewport.width > limit || viewport.height > limit || (window && !fence.Available())) return false;
  Transfer transfer;
  std::vector<Tile> tiles(parts.size());
  if (window) PlanCache(parts, tiles);
  const auto size = Pack(parts, tiles, limit);
  if (size.width < 0) return false;
  if (size.width > 0) {
    const int width = size.width, height = size.height;
    const auto draw = [&](OH_Drawing_Canvas* canvas) {
      OH_Drawing_CanvasClear(canvas, 0);
      for (std::size_t i = 0; i < parts.size(); ++i) {
        const auto& part = parts[i];
        const auto& tile = tiles[i];
        if (part.group_end || part.bounds.IsEmpty() || tile.texture.id) continue;
        const auto& area = part.bounds;
        auto* clip = OH_Drawing_RectCreate(tile.x, tile.y, tile.x + area.width, tile.y + area.height);
        if (!clip) return false;
        OH_Drawing_CanvasSave(canvas);
        OH_Drawing_CanvasClipRect(canvas, clip, INTERSECT, false);
        OH_Drawing_RectDestroy(clip);
        OH_Drawing_CanvasTranslate(canvas, tile.x - area.x, tile.y - area.y);
        backdrops.PaintPart(canvas, i, true);
        OH_Drawing_CanvasRestore(canvas);
      }
      return true;
    };
    if (window) {
      auto* canvas = capture.Begin(width, height);
      if (!canvas || !draw(canvas) || OH_Drawing_SurfaceFlush(capture.surface) != OH_DRAWING_SUCCESS ||
          !context.Bind() || !transfer.Acquire(capture.queue, fence)) return false;
      Store(parts, tiles, {transfer.source, width, height});
    } else {
      // Bitmap export has no window or consumer queue. Feed the same compositor a CPU-backed drawing atlas.
      std::unique_ptr<OH_Drawing_Bitmap, decltype(&OH_Drawing_BitmapDestroy)> bitmap_source(
          OH_Drawing_BitmapCreate(), &OH_Drawing_BitmapDestroy);
      std::unique_ptr<OH_Drawing_Canvas, decltype(&OH_Drawing_CanvasDestroy)> canvas(
          OH_Drawing_CanvasCreate(), &OH_Drawing_CanvasDestroy);
      if (!bitmap_source || !canvas) return false;
      const OH_Drawing_BitmapFormat format{COLOR_FORMAT_RGBA_8888, ALPHA_FORMAT_PREMUL};
      OH_Drawing_BitmapBuild(bitmap_source.get(), width, height, &format);
      const auto* pixels = OH_Drawing_BitmapGetPixels(bitmap_source.get());
      if (!pixels) return false;
      OH_Drawing_CanvasBind(canvas.get(), bitmap_source.get());
      if (!draw(canvas.get())) return false;
      upload.Allocate(width, height, pixels);
      Store(parts, tiles, upload);
    }
  }
  if (window) {
    return transfer.Request(window, fence) && Compose(parts, tiles, transfer.target) && transfer.Submit(fence);
  }
  if (readback.size() != static_cast<std::size_t>(viewport.width) * static_cast<std::size_t>(viewport.height) * 4) {
    return false;
  }
  bitmap.Allocate(viewport.width, viewport.height);
  if (!Compose(parts, tiles, bitmap.id)) return false;
  Target(bitmap.id, {0, 0, viewport.width, viewport.height});
  glReadPixels(0, 0, viewport.width, viewport.height, GL_RGBA, GL_UNSIGNED_BYTE, readback.data());
  return glGetError() == GL_NO_ERROR;
}

OhosRenderer::OhosRenderer() = default;
OhosRenderer::~OhosRenderer() = default;

OH_PixelmapNative* OhosRenderer::PixelmapFor(const RasterImage& source) {
  const auto identity = RasterImageIdentity(source);
  const auto cached = std::ranges::find(images_, identity, &CachedImage::identity);
  if (cached != images_.end()) {
    std::rotate(cached, cached + 1, images_.end());
    return images_.back().pixelmap.get();
  }

  // ArkUI can retain a PixelMap across draws. A bitmap-backed drawing image serializes its pixels on every replay.
  OhosPixelmap pixelmap(nullptr, &OH_PixelmapNative_Release);
  std::size_t byte_size = 0;
  try {
    const auto* asset = std::get_if<ImageAsset>(&source);
    pixelmap = asset ? DecodeOhosPixelmap(*asset) : CreateOhosPixelmap(std::get<Bitmap>(source));
    std::uint32_t allocation = 0;
    if (OH_PixelmapNative_GetAllocationByteCount(pixelmap.get(), &allocation) == IMAGE_SUCCESS && allocation != 0) {
      byte_size = allocation;
    } else {
      const auto [width, height] = OhosPixelmapDimensions(pixelmap.get());
      byte_size = BitmapByteSize(width, height);
    }
  } catch (const std::runtime_error&) {
    // Keep a failed decode in the cache so an invalid asset does not interrupt every frame.
    pixelmap.reset();
  }

  constexpr std::size_t image_cache_capacity = 64;
  constexpr std::size_t image_cache_budget = 64U * 1024U * 1024U;
  const auto remaining = image_cache_budget - std::min(byte_size, image_cache_budget);
  while (!images_.empty() && (images_.size() >= image_cache_capacity || image_bytes_ > remaining)) {
    image_bytes_ -= images_.front().byte_size;
    images_.erase(images_.begin());
  }
  images_.push_back({identity, byte_size, std::move(pixelmap)});
  image_bytes_ += byte_size;
  return images_.back().pixelmap.get();
}

void OhosRenderer::PaintSlice(OH_Drawing_Canvas* canvas, const RenderScene& scene, float scale, std::size_t first,
                              std::size_t count, const OhosBackdropPlan& plan) {
  ScenePainter::Paint(*this, canvas, scene, scale, first, count, true, plan);
}

bool OhosRenderer::RenderBackdrop(const RenderScene& scene, Size pixels, float scale, std::size_t first,
                                  const OhosBackdropPlan& plan, OHNativeWindow* window, std::span<std::byte> readback) {
  const Rect viewport{0, 0, pixels.width, pixels.height};
  ScenePainter::Backdrops backdrops{*this, *scene.root, scale, viewport, false, {}, {}, true};
  backdrops.Plan(first, plan.batches, plan.replay);

  RestoreContext restore;
  if (backdrop_gpu_ && (backdrop_gpu_->viewport != pixels || backdrop_gpu_->scale != scale)) ReleaseBackdrops();
  if (!backdrop_gpu_) backdrop_gpu_ = std::make_unique<BackdropGpu>();
  backdrop_gpu_->viewport = pixels;
  backdrop_gpu_->scale = scale;
  if (backdrop_gpu_->Render(backdrops, window, readback)) return true;
  // Discard any unconsumed input, including a late buffer after a failed acquisition.
  ReleaseBackdrops();
  return false;
}

void OhosRenderer::ReleaseBackdrops() noexcept {
  backdrop_gpu_.reset();
}

Bitmap OhosRenderer::Rasterize(const RenderFrame& frame, Rect bounds, float scale) {
  const auto size = BitmapDimensions(bounds, scale);
  const auto width = static_cast<std::int32_t>(size.width);
  const auto height = static_cast<std::int32_t>(size.height);
  const auto bitmap = Own<OH_Drawing_BitmapDestroy>(OH_Drawing_BitmapCreate());
  const OH_Drawing_BitmapFormat format{COLOR_FORMAT_RGBA_8888, ALPHA_FORMAT_PREMUL};
  OH_Drawing_BitmapBuild(bitmap.get(), width, height, &format);
  if (!OH_Drawing_BitmapGetPixels(bitmap.get())) {
    throw std::runtime_error("HuxerUI could not allocate the OHOS bitmap target");
  }
  const auto canvas = Own<OH_Drawing_CanvasDestroy>(OH_Drawing_CanvasCreate());
  OH_Drawing_CanvasBind(canvas.get(), bitmap.get());
  constexpr auto all = std::numeric_limits<std::size_t>::max();
  OhosBackdropPlan plan(frame.scene, 0, all, scale);
  const Size pixels_size{static_cast<float>(width), static_cast<float>(height)};
  std::span target(static_cast<std::byte*>(OH_Drawing_BitmapGetPixels(bitmap.get())), BitmapByteSize(width, height));
  if (!plan.HasShader() || !RenderBackdrop(frame.scene, pixels_size, scale, 0, plan, nullptr, target)) {
    // Bitmap canvases cannot play nested RecordCmds. Use the same plan with immediate drawing instead.
    OH_Drawing_CanvasClear(canvas.get(), 0);
    ScenePainter::Paint(*this, canvas.get(), frame.scene, scale, 0, all, false, plan);
  }

  const OH_Drawing_Image_Info info{width, height, COLOR_FORMAT_RGBA_8888, ALPHA_FORMAT_UNPREMUL};
  Bytes pixels(BitmapByteSize(width, height));
  if (!OH_Drawing_BitmapReadPixels(bitmap.get(), &info, pixels.data(), width * 4, 0, 0)) {
    throw std::runtime_error("HuxerUI could not read OHOS drawing pixels");
  }
  return Bitmap::FromRgba8(width, height, std::move(pixels), scale);
}

std::unique_ptr<OffscreenRenderer> OffscreenRenderer::Create() {
  return std::make_unique<OffscreenRendererImpl<OhosRenderer>>();
}

} // namespace huxerui::detail
