#include "android_renderer.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include <huxerui/android/jni.h>

#include "android_text_layout.h"
#include "internal_access.h"
#include "text/font_internal.h"
#include "graphics/geometry_internal.h"
#include "graphics/path_internal.h"
#include "graphics/paint_internal.h"
#include "resources/resource_internal.h"
#include "graphics/shadow_internal.h"
#include "text/text_internal.h"
#include "macros_internal.h"

namespace huxerui::detail {

namespace {
std::mutex font_sources_mutex;
std::unordered_map<std::uint64_t, std::weak_ptr<const FontFaceData>> font_sources;
}

std::string AndroidFontName(const Font& font) {
  const auto face = ResolveFontFace(font);
  if (!face) return std::string(font.FamilyName());
  std::scoped_lock lock(font_sources_mutex);
  std::erase_if(font_sources, [](const auto& entry) { return entry.second.expired(); });
  font_sources.insert_or_assign(face->identity, face);
  return std::to_string(face->identity);
}

std::shared_ptr<const FontFaceData> AndroidFontSource(std::uint64_t identity) {
  std::scoped_lock lock(font_sources_mutex);
  const auto found = font_sources.find(identity);
  return found == font_sources.end() ? nullptr : found->second.lock();
}

namespace {

constexpr float kRadiansToDegrees = 57.2957795130823208768F;

jint PackColor(Color color) {
  const auto channel = [](float value) {
    return static_cast<std::uint32_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 255.0F));
  };
  return static_cast<jint>(
      channel(color.alpha) << 24U | channel(color.red) << 16U | channel(color.green) << 8U | channel(color.blue)
  );
}

std::span<const std::byte> ByteSpan(std::string_view value) {
  return {reinterpret_cast<const std::byte*>(value.data()), value.size()};
}

std::span<const std::byte> ByteSpan(const std::vector<jbyte>& value) {
  return {reinterpret_cast<const std::byte*>(value.data()), value.size()};
}

jintArray ToIntArray(JNIEnv* environment, const std::vector<jint>& values) {
  jintArray result = environment->NewIntArray(static_cast<jsize>(values.size()));
  if (result != nullptr && !values.empty()) {
    environment->SetIntArrayRegion(result, 0, static_cast<jsize>(values.size()), values.data());
  }
  return result;
}

jfloatArray ToFloatArray(JNIEnv* environment, const std::vector<jfloat>& values) {
  jfloatArray result = environment->NewFloatArray(static_cast<jsize>(values.size()));
  if (result != nullptr && !values.empty()) {
    environment->SetFloatArrayRegion(result, 0, static_cast<jsize>(values.size()), values.data());
  }
  return result;
}

jfloatArray ToPathArray(JNIEnv* environment, const Path& path) {
  std::vector<jfloat> data;
  const std::span<const PathElement> elements = InternalAccess::Elements(path);
  data.reserve(elements.size() * 7);
  for (const PathElement& element : elements) {
    data.push_back(static_cast<jfloat>(element.verb));
    const auto append = [&data](Point point) {
      data.push_back(point.x);
      data.push_back(point.y);
    };
    switch (element.verb) {
    case PathVerb::MoveTo:
    case PathVerb::LineTo:
      append(element.points[0]);
      break;
    case PathVerb::QuadraticTo:
      append(element.points[0]);
      append(element.points[1]);
      break;
    case PathVerb::CubicTo:
      append(element.points[0]);
      append(element.points[1]);
      append(element.points[2]);
      break;
    case PathVerb::Close:
      break;
    }
  }

  jfloatArray result = environment->NewFloatArray(static_cast<jsize>(data.size()));
  if (result != nullptr && !data.empty()) {
    environment->SetFloatArrayRegion(result, 0, static_cast<jsize>(data.size()), data.data());
  }
  return result;
}

struct JavaBrush final {
  jint kind = 0;
  jint color = 0;
  android::LocalRef<jfloatArray> geometry;
  android::LocalRef<jfloatArray> stops;
  android::LocalRef<jintArray> colors;

  bool IsValid() const noexcept {
    return kind == 1 || (geometry && stops && colors);
  }
};

JavaBrush ToJavaBrush(JNIEnv* environment, Rect bounds, const Brush& brush) {
  JavaBrush result;
  std::visit(
      [&](const auto& value) {
        using Value = std::decay_t<decltype(value)>;
        if constexpr (std::same_as<Value, Color>) {
          result.kind = 1;
          result.color = PackColor(value);
        } else {
          result.kind = std::same_as<Value, LinearGradient> ? 2 : 3;
          const Transform2D transform = ResolveGradientTransform(bounds, value);
          std::vector<jfloat> geometry;
          if constexpr (std::same_as<Value, LinearGradient>) {
            geometry = {value.start.x, value.start.y, value.end.x, value.end.y};
          } else {
            geometry = {value.center.x, value.center.y, value.radius.width, value.radius.height};
          }
          geometry.insert(geometry.end(),
                          {transform.m11, transform.m12, transform.m21, transform.m22, transform.translate_x,
                           transform.translate_y});
          std::vector<jfloat> offsets;
          std::vector<jint> colors;
          offsets.reserve(value.stops.size());
          colors.reserve(value.stops.size());
          for (const GradientStop& stop : value.stops) {
            offsets.push_back(stop.offset);
            colors.push_back(PackColor(stop.color));
          }
          result.geometry = {environment, ToFloatArray(environment, geometry)};
          result.stops = {environment, ToFloatArray(environment, offsets)};
          result.colors = {environment, ToIntArray(environment, colors)};
        }
      },
      brush.Get()
  );
  return result;
}

struct PixelBounds {
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;

  bool Empty() const noexcept { return width <= 0 || height <= 0; }
};

Rect Union(Rect a, Rect b) {
  if (a.IsEmpty()) return b;
  if (b.IsEmpty()) return a;
  const float left = std::min(a.x, b.x);
  const float top = std::min(a.y, b.y);
  const float right = std::max(a.x + a.width, b.x + b.width);
  const float bottom = std::max(a.y + a.height, b.y + b.height);
  return {left, top, right - left, bottom - top};
}

PixelBounds ToPixels(Rect rect, int width, int height, int padding = 0) {
  if (width <= 0 || height <= 0 || rect.IsEmpty() || !std::isfinite(rect.x) || !std::isfinite(rect.y) ||
      !std::isfinite(rect.width) || !std::isfinite(rect.height)) return {};
  const auto clamp = [](float value, int limit) {
    return static_cast<int>(std::clamp(value, 0.0F, static_cast<float>(limit)));
  };
  const int x = clamp(std::floor(rect.x) - padding, width);
  const int y = clamp(std::floor(rect.y) - padding, height);
  const int right = clamp(std::ceil(rect.x + rect.width) + padding, width);
  const int bottom = clamp(std::ceil(rect.y + rect.height) + padding, height);
  return {x, y, right - x, bottom - y};
}

PixelBounds BackdropSampleBounds(const BackdropBatch& batch, Transform2D to_pixels, int width, int height) {
  Rect sample;
  for (const auto& draw : batch) {
    const auto read = TransformBounds(ComposeTransform(to_pixels, draw.transform),
                                      BackdropAccess::SampleBounds(*draw.command));
    sample = Union(sample, read);
  }
  return ToPixels(sample, width, height, 1);
}

// The owner supplies a current GL context and a premultiplied sRGB texture. Row zero is the top of the capture.
class GlBackdrop final {
public:
  explicit GlBackdrop(BackdropShader::Language language) : language_(language) {}
  GlBackdrop(const GlBackdrop&) = delete;
  GlBackdrop& operator=(const GlBackdrop&) = delete;
  ~GlBackdrop() {
    if (abandoned_) return;
    for (const auto& item : programs_) glDeleteProgram(item.compiled.name);
    glDeleteProgram(blur_program_.name);
    glDeleteProgram(resample_program_.name);
    glDeleteFramebuffers(1, &framebuffer_);
    glDeleteTextures(3, textures_.data());
    for (const auto& entry : pyramid_) {
      if (entry.texture) glDeleteTextures(1, &entry.texture);
    }
    if (pyramid_scratch_.texture) glDeleteTextures(1, &pyramid_scratch_.texture);
    glDeleteBuffers(1, &vertices_);
  }

  void AbandonContext() noexcept {
    abandoned_ = true;
  }

  GLuint Filter(GLuint source, int width, int height, Point capture_origin, Transform2D to_pixels,
                const BackdropBatch& batch, std::array<GLuint, 3>* scratch = nullptr) {
    if (width <= 0 || height <= 0 || batch.empty() || !Prepare(width, height, scratch == nullptr)) return 0;
    auto& textures = scratch ? *scratch : textures_;
    const auto& filter = batch.front().command->filter;
    const auto* shader = BackdropAccess::Shader(filter);
    const CompiledProgram* custom = shader ? ProgramFor(*shader, BackdropAccess::Parameters(filter).size()) : nullptr;
    const bool direct_shader_sample = (shader != nullptr && custom != nullptr && custom->name != 0);
    const auto& sampling = BackdropAccess::Sampling(filter);
    GLuint blurred = source;
    if (sampling.blur_sigma > 0.0F) {
      if (!blur_program_.name) blur_program_ = CompileProgram(BlurShader(), 0, language_);
      const auto scale = [](float x, float y) { return std::hypot(x, y); };
      const auto transform = ComposeTransform(to_pixels, batch.front().transform);
      const float sigma_x = sampling.blur_sigma * scale(transform.m11, transform.m21);
      const float sigma_y = sampling.blur_sigma * scale(transform.m12, transform.m22);
      if (blur_program_.name) {
        const BackdropBlurPlan plan = PlanBackdropBlur(width, height, sigma_x, sigma_y);
        if (plan.downsample.empty()) {
          if (scratch && (!PrepareScratch(textures[0], width, height) || !PrepareScratch(textures[1], width, height))) {
            return 0;
          }
          if (DrawBlur(source, textures[0], width, height, 1.0F, 0.0F, plan.blur_sigma_x) &&
              DrawBlur(textures[0], textures[1], width, height, 0.0F, 1.0F, plan.blur_sigma_y)) {
            blurred = textures[1];
          }
        } else if (direct_shader_sample) {
          // Custom shaders sample normalized capture UVs with linear filtering, so upsampling into a full-size
          // intermediate target is redundant.
          if (const GLuint low_res = RunPyramidBlurLowRes(source, plan)) {
            blurred = low_res;
          }
        } else {
          if (scratch && !PrepareScratch(textures[1], width, height)) {
            return 0;
          }
          if (RunPyramidBlur(source, textures[1], width, height, plan)) {
            blurred = textures[1];
          }
        }
      }
    }

    if (shader == nullptr || custom == nullptr || !custom->name) return blurred;
    if (scratch && !PrepareScratch(textures[2], width, height)) return 0;
    if (!Target(textures[2], width, height)) return blurred;
    Use(custom->name);
    Bind(custom->sharp, source, 0);
    Bind(custom->blurred, blurred, 1);
    glUniform2f(custom->capture_size, width, height);

    glEnable(GL_SCISSOR_TEST);
    for (const auto& draw : batch) {
      const Transform2D matrix = ComposeTransform(to_pixels, draw.transform);
      const auto inverse = InverseTransform(matrix);
      if (!inverse.has_value()) continue;
      const auto& command = *draw.command;
      const Rect output = TransformBounds(matrix, command.rect);
      const auto pixel = [](float value, int limit) { return static_cast<int>(std::clamp(value, 0.0F, float(limit))); };
      const int left = pixel(std::floor(output.x - capture_origin.x), width);
      const int top = pixel(std::floor(output.y - capture_origin.y), height);
      const int right = pixel(std::ceil(output.x + output.width - capture_origin.x), width);
      const int bottom = pixel(std::ceil(output.y + output.height - capture_origin.y), height);
      if (left >= right || top >= bottom) continue;
      glScissor(left, top, right - left, bottom - top);

      const auto origin = matrix.Apply({command.rect.x, command.rect.y});
      const auto& radii = command.corner_radii;
      const auto& outsets = BackdropAccess::Sampling(command.filter).outsets;
      glUniform2f(custom->origin, origin.x - capture_origin.x, origin.y - capture_origin.y);
      glUniform2f(custom->size, command.rect.width, command.rect.height);
      glUniform4f(custom->radii, radii.top_left, radii.top_right, radii.bottom_right, radii.bottom_left);
      glUniform4f(custom->bounds, -outsets.left, -outsets.top, command.rect.width + outsets.right,
                  command.rect.height + outsets.bottom);
      const float forward[]{matrix.m11, matrix.m12, matrix.m21, matrix.m22};
      const float backward[]{inverse->m11, inverse->m12, inverse->m21, inverse->m22};
      glUniformMatrix2fv(custom->forward, 1, GL_FALSE, forward);
      glUniformMatrix2fv(custom->backward, 1, GL_FALSE, backward);
      const auto parameters = BackdropAccess::Parameters(command.filter);
      if (!parameters.empty()) {
        glUniform1fv(custom->parameters, parameters.size(), parameters.data());
      }
      glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    glDisable(GL_SCISSOR_TEST);
    return glGetError() == GL_NO_ERROR ? textures[2] : blurred;
  }

  bool Read(GLuint texture, int width, int height, void* rgba) {
    if (!Target(texture, width, height)) return false;
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    return glGetError() == GL_NO_ERROR;
  }

  void DetachTarget() const {
    if (!framebuffer_) return;
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
  }

  static bool PrepareScratch(GLuint& texture, int width, int height) {
    if (texture) return true;
    glGenTextures(1, &texture);
    if (texture && Upload(texture, width, height, nullptr)) return true;
    glDeleteTextures(1, &texture);
    texture = 0;
    return false;
  }

  static bool Upload(GLuint texture, int width, int height, const void* rgba) {
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    return glGetError() == GL_NO_ERROR;
  }

private:
  struct CompiledProgram {
    GLuint name = 0;
    GLint sharp = -1;
    GLint blurred = -1;
    GLint capture_size = -1;
    GLint origin = -1;
    GLint size = -1;
    GLint radii = -1;
    GLint bounds = -1;
    GLint forward = -1;
    GLint backward = -1;
    GLint parameters = -1;
    GLint axis = -1;
    GLint sigma = -1;
    GLint offset = -1;
  };

  struct Program {
    BackdropShader shader;
    CompiledProgram compiled;
  };

  struct PyramidTexture {
    GLuint texture = 0;
    int width = 0;
    int height = 0;
  };

  const CompiledProgram* ProgramFor(const BackdropShader& shader, std::size_t parameter_count) {
    for (const auto& item : programs_) {
      if (item.shader == shader) return &item.compiled;
    }
    const auto source = BackdropAccess::Source(shader, language_);
    CompiledProgram compiled = source.empty() ? CompiledProgram{} : CompileProgram(source, parameter_count, language_);
    if (!compiled.name && language_ == BackdropShader::Language::GlslEs300) {
      constexpr auto legacy = BackdropShader::Language::GlslEs100;
      const auto fallback = BackdropAccess::Source(shader, legacy);
      if (!fallback.empty()) compiled = CompileProgram(fallback, parameter_count, legacy);
    }
    if (programs_.size() == 32) {
      glDeleteProgram(programs_.front().compiled.name);
      programs_.erase(programs_.begin());
    }
    programs_.push_back({shader, compiled});
    return &programs_.back().compiled;
  }

  bool Prepare(int width, int height, bool use_owned_textures) {
    if (!framebuffer_) {
      glGenFramebuffers(1, &framebuffer_);
      glGenBuffers(1, &vertices_);
      glBindBuffer(GL_ARRAY_BUFFER, vertices_);
      const float strip[]{-1, -1, 1, -1, -1, 1, 1, 1};
      glBufferData(GL_ARRAY_BUFFER, sizeof(strip), strip, GL_STATIC_DRAW);
    }
    if (use_owned_textures && (width != width_ || height != height_)) {
      if (!textures_.front()) glGenTextures(textures_.size(), textures_.data());
      width_ = height_ = 0;
      for (GLuint texture : textures_) {
        if (!Upload(texture, width, height, nullptr)) return false;
      }
      width_ = width;
      height_ = height;
    }
    return true;
  }

  bool EnsurePyramidTexture(PyramidTexture& slot, int width, int height) {
    if (!slot.texture) {
      glGenTextures(1, &slot.texture);
      if (!slot.texture) return false;
    }
    if (slot.width != width || slot.height != height) {
      slot.width = slot.height = 0;
      glActiveTexture(GL_TEXTURE0);
      if (!Upload(slot.texture, width, height, nullptr)) return false;
      slot.width = width;
      slot.height = height;
    }
    return true;
  }

  bool Target(GLuint texture, int width, int height) const {
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    glViewport(0, 0, width, height);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
  }

  void Use(GLuint program) const {
    glDisable(GL_BLEND);
    glDisable(GL_DITHER);
    glUseProgram(program);
    glBindBuffer(GL_ARRAY_BUFFER, vertices_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
  }

  static void Bind(GLint location, GLuint texture, GLint unit) {
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, texture);
    glUniform1i(location, unit);
  }

  void DrawTexture(const CompiledProgram& program, GLuint source, int width, int height) const {
    Use(program.name);
    Bind(program.sharp, source, 0);
    glUniform2f(program.capture_size, width, height);
    glUniform2f(program.size, width, height);
    glUniform4f(program.bounds, 0, 0, width, height);
    constexpr float identity[]{1, 0, 0, 1};
    glUniformMatrix2fv(program.forward, 1, GL_FALSE, identity);
    glUniformMatrix2fv(program.backward, 1, GL_FALSE, identity);
    glUniform2f(program.origin, 0, 0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  }

  bool DrawResample(GLuint source, GLuint target, int dst_width, int dst_height, float offset_u, float offset_v) {
    if (!Target(target, dst_width, dst_height)) return false;
    glUseProgram(resample_program_.name);
    glUniform2f(resample_program_.offset, offset_u, offset_v);
    DrawTexture(resample_program_, source, dst_width, dst_height);
    return glGetError() == GL_NO_ERROR;
  }

  bool DrawBlur(GLuint source, GLuint target, int width, int height, float x, float y, float sigma) {
    if (!Target(target, width, height)) return false;
    glUseProgram(blur_program_.name);
    glUniform2f(blur_program_.axis, x, y);
    glUniform1f(blur_program_.sigma, sigma);
    DrawTexture(blur_program_, source, width, height);
    return glGetError() == GL_NO_ERROR;
  }

  GLuint RunPyramidBlurLowRes(GLuint source, const BackdropBlurPlan& plan) {
    if (!resample_program_.name) resample_program_ = CompileProgram(ResampleShader(), 0, language_);
    if (!resample_program_.name) return 0;
    if (pyramid_.size() < plan.downsample.size()) pyramid_.resize(plan.downsample.size());
    GLuint current = source;
    for (std::size_t i = 0; i < plan.downsample.size(); ++i) {
      const auto& step = plan.downsample[i];
      if (!EnsurePyramidTexture(pyramid_[i], step.width, step.height) ||
          !DrawResample(current, pyramid_[i].texture, step.width, step.height, step.offset_u, step.offset_v)) {
        return 0;
      }
      current = pyramid_[i].texture;
    }
    if (!EnsurePyramidTexture(pyramid_scratch_, plan.blur_width, plan.blur_height)) return 0;
    if (DrawBlur(current, pyramid_scratch_.texture, plan.blur_width, plan.blur_height, 1.0F, 0.0F,
                 plan.blur_sigma_x) &&
        DrawBlur(pyramid_scratch_.texture, current, plan.blur_width, plan.blur_height, 0.0F, 1.0F,
                 plan.blur_sigma_y)) {
      return current;
    }
    return 0;
  }

  bool RunPyramidBlur(GLuint source, GLuint target, int width, int height, const BackdropBlurPlan& plan) {
    const GLuint current = RunPyramidBlurLowRes(source, plan);
    return current != 0 && DrawResample(current, target, width, height, 0.0F, 0.0F);
  }

  static std::string_view BlurShader() {
    return R"(
uniform vec2 hui_axis;
uniform float hui_sigma;

vec4 huxerui_backdrop(HuxerUIBackdropInput data) {
  float sigma = max(hui_sigma, 0.01);
  vec4 color = huxerui_sample_backdrop(data, data.position);
  float total = 1.0;
  for (int pair = 1; pair <= 6; ++pair) {
    float i0 = float(2 * pair - 1);
    float i1 = float(2 * pair);
    float r0 = i0 / sigma;
    float r1 = i1 / sigma;
    float w0 = r0 <= 3.5 ? exp(-0.5 * r0 * r0) : 0.0;
    float w1 = r1 <= 3.5 ? exp(-0.5 * r1 * r1) : 0.0;
    float weight = w0 + w1;
    float offset = i0 + (weight > 0.0 ? w1 / weight : 0.0);
    color += weight * huxerui_sample_backdrop(data, data.position + hui_axis * offset);
    color += weight * huxerui_sample_backdrop(data, data.position - hui_axis * offset);
    total += 2.0 * weight;
  }
  return color / total;
}
)";
  }

  static std::string_view ResampleShader() {
    return R"(
uniform vec2 hui_offset;

vec4 huxerui_backdrop(HuxerUIBackdropInput data) {
  vec2 uv = data.position / hui_capture_size;
  if (hui_offset.x == 0.0 && hui_offset.y == 0.0) {
    return hui_sample(hui_sharp, uv);
  }
  vec4 color = hui_sample(hui_sharp, uv + vec2(-hui_offset.x, -hui_offset.y));
  color += hui_sample(hui_sharp, uv + vec2(hui_offset.x, -hui_offset.y));
  color += hui_sample(hui_sharp, uv + vec2(-hui_offset.x, hui_offset.y));
  color += hui_sample(hui_sharp, uv + vec2(hui_offset.x, hui_offset.y));
  return color * 0.25;
}
)";
  }

  GLuint Compile(std::string_view body, std::size_t parameter_count, BackdropShader::Language language) const {
    const bool legacy = language == BackdropShader::Language::GlslEs100;
    const std::string version = legacy ? "#version 100\n" : "#version 300 es\n";
    const std::string vertex = version + (legacy ? "attribute" : "in") +
        " vec2 point; void main() { gl_Position = vec4(point, 0., 1.); }";
    std::string fragment = version;
    fragment += "precision highp float;\n";
    if (!legacy) fragment += "out vec4 hui_result;\n";
    fragment += R"(
struct HuxerUIBackdropInput { vec2 position; vec2 size; vec4 corner_radii; };
uniform sampler2D hui_sharp, hui_blurred;
uniform vec2 hui_capture_size, hui_origin, hui_size;
uniform vec4 hui_radii, hui_bounds;
uniform mat2 hui_forward, hui_backward;
)";
    fragment += "uniform float hui_parameters[" + std::to_string(std::max<std::size_t>(1, parameter_count)) + "];\n";
    fragment += "#define huxerui_parameter(data, index) hui_parameters[index]\n";
    fragment += legacy ? "#define hui_sample texture2D\n" : "#define hui_sample texture\n";
    fragment += R"(
vec2 hui_uv(vec2 position) {
  vec2 point = clamp(position, hui_bounds.xy, hui_bounds.zw);
  return (hui_forward * point + hui_origin) / hui_capture_size;
}
vec4 huxerui_sample_backdrop(HuxerUIBackdropInput data, vec2 position) {
  return hui_sample(hui_sharp, hui_uv(position));
}
vec4 huxerui_sample_blurred_backdrop(HuxerUIBackdropInput data, vec2 position) {
  return hui_sample(hui_blurred, hui_uv(position));
}
)";
    fragment.append(body);
    fragment += R"(
void main() {
  vec2 position = hui_backward * (gl_FragCoord.xy - hui_origin);
  HuxerUIBackdropInput data = HuxerUIBackdropInput(position, hui_size, hui_radii);
)";
    fragment += legacy ? "gl_FragColor = huxerui_backdrop(data); }" : "hui_result = huxerui_backdrop(data); }";
    auto compile_stage = [](GLenum kind, const std::string& source) {
      GLuint shader = glCreateShader(kind);
      const char* ptr = source.c_str();
      glShaderSource(shader, 1, &ptr, nullptr);
      glCompileShader(shader);
      GLint compiled = 0;
      glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
      if (compiled == GL_TRUE) return shader;
      char error[1024]{};
      glGetShaderInfoLog(shader, sizeof(error), nullptr, error);
      std::fprintf(stderr, "HuxerUI could not compile a GL backdrop shader: %s\n", error);
      glDeleteShader(shader);
      return GLuint{0};
    };
    GLuint vs = compile_stage(GL_VERTEX_SHADER, vertex);
    GLuint fs = compile_stage(GL_FRAGMENT_SHADER, fragment);
    GLuint program = 0;
    if (vs && fs) {
      program = glCreateProgram();
      glAttachShader(program, vs);
      glAttachShader(program, fs);
      glBindAttribLocation(program, 0, "point");
      glLinkProgram(program);
      GLint linked = 0;
      glGetProgramiv(program, GL_LINK_STATUS, &linked);
      if (linked != GL_TRUE) {
        char error[1024]{};
        glGetProgramInfoLog(program, sizeof(error), nullptr, error);
        std::fprintf(stderr, "HuxerUI could not link a GL backdrop shader: %s\n", error);
        glDeleteProgram(program);
        program = 0;
      }
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return program;
  }

  CompiledProgram CompileProgram(std::string_view body, std::size_t parameter_count,
                                 BackdropShader::Language language) const {
    CompiledProgram compiled;
    compiled.name = Compile(body, parameter_count, language);
    if (!compiled.name) return compiled;
    compiled.sharp = glGetUniformLocation(compiled.name, "hui_sharp");
    compiled.blurred = glGetUniformLocation(compiled.name, "hui_blurred");
    compiled.capture_size = glGetUniformLocation(compiled.name, "hui_capture_size");
    compiled.origin = glGetUniformLocation(compiled.name, "hui_origin");
    compiled.size = glGetUniformLocation(compiled.name, "hui_size");
    compiled.radii = glGetUniformLocation(compiled.name, "hui_radii");
    compiled.bounds = glGetUniformLocation(compiled.name, "hui_bounds");
    compiled.forward = glGetUniformLocation(compiled.name, "hui_forward");
    compiled.backward = glGetUniformLocation(compiled.name, "hui_backward");
    compiled.parameters = glGetUniformLocation(compiled.name, "hui_parameters[0]");
    compiled.axis = glGetUniformLocation(compiled.name, "hui_axis");
    compiled.sigma = glGetUniformLocation(compiled.name, "hui_sigma");
    compiled.offset = glGetUniformLocation(compiled.name, "hui_offset");
    return compiled;
  }

  BackdropShader::Language language_;
  GLuint framebuffer_ = 0;
  GLuint vertices_ = 0;
  std::array<GLuint, 3> textures_{};
  std::vector<PyramidTexture> pyramid_;
  PyramidTexture pyramid_scratch_{};
  CompiledProgram blur_program_{};
  CompiledProgram resample_program_{};
  int width_ = 0;
  int height_ = 0;
  std::vector<Program> programs_;
  bool abandoned_ = false;
};

} // namespace

struct AndroidRenderer::BackdropRenderer {
  struct Binding {
    EGLDisplay previous_display = eglGetCurrentDisplay();
    EGLSurface previous_draw = eglGetCurrentSurface(EGL_DRAW);
    EGLSurface previous_read = eglGetCurrentSurface(EGL_READ);
    EGLContext previous_context = eglGetCurrentContext();
    EGLDisplay display;

    ~Binding() {
      if (previous_context != EGL_NO_CONTEXT) {
        eglMakeCurrent(previous_display, previous_draw, previous_read, previous_context);
      } else {
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
      }
    }
  };

  ~BackdropRenderer() {
    if (context == EGL_NO_CONTEXT) return;
    {
      Binding restore{.display = display};
      if (eglMakeCurrent(display, surface, surface, context) == EGL_TRUE) {
        filter.reset();
        glDeleteTextures(1, &input);
      } else {
        // A lost context reclaims its objects without making GL calls on the previous context.
        if (filter) filter->AbandonContext();
      }
    }
    eglDestroyContext(display, context);
    eglDestroySurface(display, surface);
    eglTerminate(display);
  }

  bool Prepare() {
    if (context != EGL_NO_CONTEXT) return eglMakeCurrent(display, surface, surface, context) == EGL_TRUE;
    EGLConfig config = nullptr;
    EGLint count = 0;
    if (eglInitialize(display, nullptr, nullptr) != EGL_TRUE) return false;
    const EGLint pbuffer[]{EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    for (const EGLint version : {3, 2}) {
      const EGLint options[]{EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE,
                             version == 3 ? EGL_OPENGL_ES3_BIT_KHR : EGL_OPENGL_ES2_BIT,
                             EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
      if (eglChooseConfig(display, options, &config, 1, &count) != EGL_TRUE || count == 0) continue;
      surface = eglCreatePbufferSurface(display, config, pbuffer);
      if (surface == EGL_NO_SURFACE) continue;
      const EGLint attributes[]{EGL_CONTEXT_CLIENT_VERSION, version, EGL_NONE};
      context = eglCreateContext(display, config, EGL_NO_CONTEXT, attributes);
      if (context != EGL_NO_CONTEXT && eglMakeCurrent(display, surface, surface, context) == EGL_TRUE) {
        filter.emplace(version == 3 ? BackdropShader::Language::GlslEs300 : BackdropShader::Language::GlslEs100);
        glGenTextures(1, &input);
        return true;
      }
      if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
      eglDestroySurface(display, surface);
      context = EGL_NO_CONTEXT;
      surface = EGL_NO_SURFACE;
    }
    eglTerminate(display);
    return false;
  }

  bool FilterCrop(std::span<const std::byte> crop_pixels, const PixelBounds& crop, Transform2D to_pixels,
                  const BackdropBatch& batch, Rect& result) {
    const std::size_t byte_count = static_cast<std::size_t>(crop.width) * crop.height * 4;
    if (crop.Empty() || crop_pixels.size() < byte_count) return false;
    Binding restore{.display = display};
    if (!Prepare() || !filter) return false;
    if (!GlBackdrop::Upload(input, crop.width, crop.height, crop_pixels.data())) return false;
    const Point origin{static_cast<float>(crop.x), static_cast<float>(crop.y)};
    const GLuint output = filter->Filter(input, crop.width, crop.height, origin, to_pixels, batch);
    pixels.resize(byte_count);
    if (!output || output == input || !filter->Read(output, crop.width, crop.height, pixels.data())) return false;
    result = {origin.x, origin.y, static_cast<float>(crop.width), static_cast<float>(crop.height)};
    return true;
  }

  EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  EGLContext context = EGL_NO_CONTEXT;
  EGLSurface surface = EGL_NO_SURFACE;
  std::optional<GlBackdrop> filter;
  GLuint input = 0;
  std::vector<std::byte> pixels;
};

struct AndroidRenderer::CommandRange {
  // Entries follow node preorder. The count includes the node itself.
  struct Subtree {
    std::size_t command_end;
    std::size_t node_count;
  };

  struct Recordings {
    struct Boundary {
      std::size_t index;
      const RenderNode* group;
    };

    std::vector<std::uint64_t> keys;
    std::unordered_map<const RenderNode*, Rect> groups;
    std::vector<Boundary> boundaries;

    static std::uint64_t Mix(std::uint64_t key, std::uint64_t value) {
      return (key ^ (value + 0x9e3779b97f4a7c15ULL + (key << 6) + (key >> 2))) * 1099511628211ULL;
    }
  };

  // Both atlas tiles and hardware display lists replay balanced ranges of the same scene.
  static std::size_t IndexSubtrees(const RenderNode& node, std::size_t cursor, std::vector<Subtree>& subtrees,
                                   Recordings* records = nullptr, std::uint64_t parent = 1) {
    if (!node.visible || node.opacity <= 0.0F) return cursor;
    const bool group = records && records->groups.contains(&node);
    if (group) records->boundaries.push_back({cursor, &node});
    // A display list includes ancestor transforms and clips. A split opacity group applies its alpha outside it.
    std::uint64_t key = 0;
    if (records && parent && node.id) {
      key = Recordings::Mix(Recordings::Mix(parent, node.id), node.revision);
      if (group) key = Recordings::Mix(key, 1);
    }
    const auto visit = [&](const Drawing& drawing, bool foreground) {
      const auto stamp = records ? Recordings::Mix(Recordings::Mix(key, drawing.Revision()), foreground) : 0;
      std::size_t ordinal = 0;
      for (const auto& command : drawing.Commands()) {
        if (std::holds_alternative<PlacePlatformViewCommand>(command)) continue;
        if (records) {
          // A mailbox can publish without changing the Drawing. Never pin its bitmap in a cached display list.
          const bool reusable = key && !std::holds_alternative<DrawExternalTextureCommand>(command);
          records->keys.push_back(reusable ? Recordings::Mix(stamp, ordinal) : 0);
          ++ordinal;
        }
        ++cursor;
      }
    };
    const auto index = subtrees.size();
    subtrees.emplace_back();
    visit(node.content, false);
    for (const auto* child : node.children) {
      if (child) cursor = IndexSubtrees(*child, cursor, subtrees, records, key);
    }
    visit(node.foreground, true);
    if (group) records->boundaries.push_back({cursor, nullptr});
    subtrees[index] = {cursor, subtrees.size() - index};
    return cursor;
  }

  std::size_t OrdinaryPartEnd(std::size_t begin, std::size_t limit, const BackdropReplayBounds& replay,
                              Rect sample) const {
    if (sample.IsEmpty()) return limit;
    // Split substantial runs outside the batch's sample so HWUI can skip them during capture.
    // Never split an ordinary opacity group, which must be blended as a unit.
    std::size_t visible = 0;
    bool sampled = false;
    bool isolated = false;
    for (auto i = begin; i < limit && i - first < replay.ordinary.size(); ++i) {
      const auto& item = replay.ordinary[i - first];
      if (item.bounds.IsEmpty()) continue;
      const bool intersects = item.bounds.Intersects(sample);
      if (visible >= 4 && sampled != intersects && !isolated && !item.isolated) return i;
      ++visible;
      sampled = intersects;
      isolated = item.isolated;
    }
    return limit;
  }

  std::size_t first = 0;
  std::size_t end = 0;
  std::size_t cursor = 0;
  std::vector<BackdropBatch> batches{};
  std::size_t batch_index = 0;
  std::size_t draw_index = 0;

  // The bitmap path retains the filtered result and its device-pixel bounds until the batch's last draw.
  android::LocalRef<jobject> filtered{};
  Rect filtered_bounds{};
  int width = 0;
  int height = 0;
  float scale = 1.0F;
  bool replay_stacks = false;
  std::span<const Subtree> subtrees{};
  const Recordings* recordings = nullptr;
  const BackdropDraw* blur = nullptr;
};

struct AndroidRenderer::GpuBackdropRenderer {
  static constexpr int maximum_size = 4096;

  struct Tile {
    std::size_t first;
    std::size_t end;
    PixelBounds bounds;
    int atlas_x = 0;
    int atlas_y = 0;
    std::optional<std::size_t> batch = std::nullopt;
  };

  struct Fill {
    PixelBounds bounds;
    Color color;
  };

  struct Atlas {
    Atlas() = default;
    Atlas(Atlas&&) = default;
    Atlas& operator=(Atlas&&) = default;

    jlong revision = 0;
    jint generation = 0;
    int width = 0;
    int height = 0;
    int view_width = 0;
    int view_height = 0;
    float scale = 1.0F;
    Color clear_color;
    std::vector<Tile> tiles;
    std::vector<Fill> fills;
    std::vector<DrawBackdropCommand> commands;
    std::vector<BackdropBatch> batches;

    void RetainBatches(std::vector<BackdropBatch> source) {
      // The RenderFrame can change before the SurfaceTexture callback. Retain only the effects needed to
      // composite this atlas, and keep the addresses used by the GL filter stable until it is consumed.
      std::size_t count = 0;
      for (const auto& batch : source) count += batch.size();
      commands.reserve(count);
      for (auto& batch : source) {
        for (auto& draw : batch) {
          draw.command = &commands.emplace_back(*draw.command);
          draw.opacity_groups.clear();
        }
      }
      batches = std::move(source);
    }
  };

  struct ReplaceUniforms {
    GLint sharp = -1;
    GLint filtered = -1;
    GLint capture = -1;
    GLint clip = -1;
    GLint rect = -1;
    GLint radii = -1;
    GLint rclip0 = -1;
    GLint rclip1 = -1;
    GLint rclip_radii = -1;
    GLint alpha = -1;
  };

  struct AtlasUniforms {
    GLint image = -1;
    GLint transform = -1;
    GLint size = -1;
    GLint offset = -1;
  };

  struct BlitUniforms {
    GLint image = -1;
    GLint size = -1;
  };

  ~GpuBackdropRenderer() {
    if (filter) filter->AbandonContext();
  }

  Atlas BuildAtlas(const CommandRange& range, const BackdropReplayBounds& replay, int limit) {
    Atlas atlas;
    atlas.view_width = range.width;
    atlas.view_height = range.height;
    atlas.scale = range.scale;
    std::size_t first = range.first;
    const Transform2D to_pixels{range.scale, 0, 0, range.scale, 0, 0};
    for (const auto& fill : replay.leading_fills) {
      const Rect rect = TransformBounds(to_pixels, fill.bounds);
      const auto aligned = [](float value) { return std::abs(value - std::round(value)) < 0.001F; };
      if (!(aligned(rect.x) && aligned(rect.y) &&
            aligned(rect.x + rect.width) && aligned(rect.y + rect.height))) {
        break;
      }
      // Drawing these aligned opaque fills directly avoids reserving their potentially window-sized atlas tiles.
      const auto bounds = ToPixels({std::round(rect.x), std::round(rect.y),
                                   std::round(rect.x + rect.width) - std::round(rect.x),
                                   std::round(rect.y + rect.height) - std::round(rect.y)},
                                  range.width, range.height);
      if (!bounds.Empty()) {
        atlas.fills.push_back({bounds, Color::Argb32(static_cast<std::uint32_t>(PackColor(fill.color)))});
      }
      first = fill.command_index + 1;
    }

    const auto& ordinary = replay.ordinary;
    const auto choose_pixels = [&](Rect bounds) {
      return ToPixels(TransformBounds(to_pixels, bounds), range.width, range.height, 2);
    };
    std::vector<Rect> suffix;
    const auto add_tiles = [&](std::size_t end, std::optional<std::size_t> batch) {
      const auto begin_slot = std::min(first - range.first, ordinary.size());
      const auto end_slot = std::min(end - range.first, ordinary.size());
      suffix.resize(end_slot - begin_slot + 1);
      suffix.back() = {};
      for (auto slot = end_slot; slot > begin_slot;) {
        --slot;
        suffix[slot - begin_slot] = Union(ordinary[slot].bounds, suffix[slot - begin_slot + 1]);
      }

      auto bounds = choose_pixels(suffix.front());
      if (end_slot > begin_slot + 1 && !bounds.Empty()) {
        const auto area = [](PixelBounds rect) { return rect.width * rect.height; };
        int best_saving = std::max(65536, area(bounds) / 8);
        std::size_t split = 0;
        Rect prefix;
        bool previous_isolated = false;
        PixelBounds prefix_pixels;
        PixelBounds suffix_pixels;
        for (auto slot = begin_slot; slot < end_slot; ++slot) {
          const auto& entry = ordinary[slot];
          if (entry.bounds.IsEmpty()) continue;
          // Compositing the two tiles separately must not cut through a retained opacity group.
          if (!prefix.IsEmpty() && (!entry.isolated || !previous_isolated)) {
            const auto left = choose_pixels(prefix);
            const auto right = choose_pixels(suffix[slot - begin_slot]);
            const int saving = area(bounds) - area(left) - area(right);
            if (!left.Empty() && !right.Empty() && saving > best_saving) {
              best_saving = saving;
              split = slot + range.first;
              prefix_pixels = left;
              suffix_pixels = right;
            }
          }
          previous_isolated = entry.isolated;
          prefix = Union(prefix, entry.bounds);
        }
        if (split != 0) {
          atlas.tiles.push_back({first, split, prefix_pixels});
          first = split;
          bounds = suffix_pixels;
        }
      }
      atlas.tiles.push_back({first, end, bounds, 0, 0, batch});
      first = end;
      if (batch) ++first;
    };
    for (std::size_t i = 0; i < range.batches.size(); ++i) add_tiles(range.batches[i].front().command_index, i);
    add_tiles(range.end, std::nullopt);

    const auto [width, height] = PackTiles(atlas.tiles, range.width, range.height, limit);
    atlas.width = width;
    atlas.height = height;
    return atlas;
  }

  void ForgetAtlasSize() {
    packed_width = packed_height = 0;
  }

  bool Draw(const Atlas& atlas, jint texture, const std::array<float, 16>& transform) {
    const int width = atlas.view_width;
    const int height = atlas.view_height;
    if (!Prepare(width, height, atlas.generation)) return false;
    Target(width, height);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, composite, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glClearColor(atlas.clear_color.red, atlas.clear_color.green, atlas.clear_color.blue, 1.0F);
    glClear(GL_COLOR_BUFFER_BIT);
    if (!atlas.fills.empty()) {
      glEnable(GL_SCISSOR_TEST);
      for (const auto& [bounds, color] : atlas.fills) {
        glScissor(bounds.x, bounds.y, bounds.width, bounds.height);
        glClearColor(color.red, color.green, color.blue, 1.0F);
        glClear(GL_COLOR_BUFFER_BIT);
      }
      glDisable(GL_SCISSOR_TEST);
    }
    const Transform2D to_pixels{atlas.scale, 0, 0, atlas.scale, 0, 0};

    // Atlas positions are independent of paint order. Replay each draw range before its following backdrop batch.
    for (const auto& tile : atlas.tiles) {
      const auto& bounds = tile.bounds;
      if (!bounds.Empty()) {
        Use(atlas_program);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glEnable(GL_SCISSOR_TEST);
        glScissor(bounds.x, bounds.y, bounds.width, bounds.height);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, texture);
        glUniform1i(atlas_uniforms.image, 0);
        glUniformMatrix4fv(atlas_uniforms.transform, 1, GL_FALSE, transform.data());
        glUniform2f(atlas_uniforms.size, atlas.width, atlas.height);
        glUniform2f(atlas_uniforms.offset, tile.atlas_x - bounds.x, tile.atlas_y - bounds.y);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glDisable(GL_BLEND);
        glDisable(GL_SCISSOR_TEST);
      }
      if (tile.batch && !DrawBatch(width, height, to_pixels, atlas.batches[*tile.batch])) {
        ClearScratch();
        return false;
      }
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width, height);
    Use(blit_program);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, composite);
    glUniform1i(blit_uniforms.image, 0);
    glUniform2f(blit_uniforms.size, width, height);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    return glGetError() == GL_NO_ERROR;
  }

  // The replay stays alive until Java delivers or cancels the matching capture.
  std::optional<Atlas> pending;

private:
  struct Scratch {
    int width;
    int height;
    GLuint snapshot = 0;
    std::array<GLuint, 3> targets{};

    std::size_t ReservedBytes() const {
      return std::size_t(width) * height * 4 * (1 + targets.size());
    }

    void DeleteTextures() const {
      glDeleteTextures(1, &snapshot);
      glDeleteTextures(targets.size(), targets.data());
    }
  };

  std::pair<int, int> PackTiles(std::vector<Tile>& tiles, int view_width, int view_height, int limit) {
    constexpr int alignment = 64;
    limit -= limit % alignment;
    if (limit < alignment) return {};
    const auto align = [](int value) { return (value + alignment - 1) / alignment * alignment; };
    std::vector<Tile*> order;
    for (auto& tile : tiles) {
      if (!tile.bounds.Empty()) order.push_back(&tile);
    }
    if (order.empty()) return {alignment, alignment};
    std::ranges::stable_sort(order, std::greater{}, [](const auto* tile) {
      return std::pair{tile->bounds.height, tile->bounds.width};
    });
    int widest = 0;
    for (const auto* tile : order) widest = std::max(widest, tile->bounds.width);

    std::vector<std::pair<int, int>> positions(order.size());
    const auto pack = [&](int width, int max_height) {
      std::array<int, maximum_size / alignment> skyline{};
      int height = 0;
      const int columns = width / alignment;
      for (std::size_t i = 0; i < order.size(); ++i) {
        const auto& bounds = order[i]->bounds;
        const int tile_columns = align(bounds.width) / alignment;
        int best_x = 0;
        int best_y = max_height + 1;
        for (int x = 0; x + tile_columns <= columns; ++x) {
          const int y = *std::max_element(skyline.begin() + x, skyline.begin() + x + tile_columns);
          if (y < best_y) {
            best_x = x;
            best_y = y;
          }
        }
        const int bottom = best_y + bounds.height;
        if (bottom > max_height) return 0;
        std::fill_n(skyline.begin() + best_x, tile_columns, bottom);
        positions[i] = {best_x * alignment, best_y};
        height = std::max(height, bottom);
      }
      return align(height);
    };
    const auto place = [&] {
      for (std::size_t i = 0; i < order.size(); ++i) {
        order[i]->atlas_x = positions[i].first;
        order[i]->atlas_y = positions[i].second;
      }
    };

    // Keep the producer size while the tiles fit. Changing it discards a capture and reallocates gralloc buffers.
    const bool same_view = packed_view_width == view_width && packed_view_height == view_height;
    const bool has_capacity = same_view && packed_width > 0 && packed_height > 0;
    if (has_capacity && packed_width >= widest && packed_width <= limit && packed_height <= limit &&
        pack(packed_width, packed_height)) {
      place();
      return {packed_width, packed_height};
    }

    int best_width = 0;
    int best_height = 0;
    for (int width = align(widest); width <= limit; width += alignment) {
      const int height = pack(width, limit);
      if (height && (!best_width || width * height < best_width * best_height)) {
        place();
        best_width = width;
        best_height = height;
      }
    }
    if (has_capacity && best_width) {
      // During growth, reserve at most 4 MiB per RGBA buffer. The compact packing already fits this larger surface.
      constexpr int maximum_extra_pixels = 1024 * 1024;
      const int area = best_width * best_height;
      const int extra = std::min(area / 4, maximum_extra_pixels);
      const int capacity = area + extra;
      best_height = std::min(limit, best_height + extra / (2 * best_width) / alignment * alignment);
      best_width = std::min(limit, capacity / best_height / alignment * alignment);
      best_height = std::min(limit, capacity / best_width / alignment * alignment);
    }
    packed_view_width = view_width;
    packed_view_height = view_height;
    packed_width = best_width;
    packed_height = best_height;
    return {best_width, best_height};
  }

  void Target(int width, int height) {
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glViewport(0, 0, width, height);
  }

  Scratch& AcquireScratch(int width, int height) {
    constexpr std::size_t maximum_cached_bytes = 32 * 1024 * 1024;
    constexpr std::size_t maximum_cached_sizes = 32;
    const auto hit = std::ranges::find_if(scratch, [=](const Scratch& entry) {
      return entry.width == width && entry.height == height;
    });
    if (hit != scratch.end()) {
      std::rotate(hit, hit + 1, scratch.end());
      return scratch.back();
    }

    const Scratch entry{width, height};
    const auto required = entry.ReservedBytes();
    // A large crop can use the same storage path by itself. Count all potential targets against the cache budget.
    const auto available = std::max(maximum_cached_bytes, required) - required;
    if (scratch.size() >= maximum_cached_sizes || scratch_bytes > available) {
      // The filter FBO can still hold an evicted texture alive after deletion from the composite FBO.
      filter->DetachTarget();
      glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
      do {
        scratch_bytes -= scratch.front().ReservedBytes();
        scratch.front().DeleteTextures();
        scratch.erase(scratch.begin());
      } while (scratch_bytes > available);
    }
    scratch_bytes += required;
    return scratch.emplace_back(entry);
  }

  void ClearScratch() {
    filter->DetachTarget();
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    for (const auto& entry : scratch) entry.DeleteTextures();
    scratch.clear();
    scratch_bytes = 0;
  }

  bool DrawBatch(int width, int height, Transform2D to_pixels, const BackdropBatch& batch) {
    const auto crop = BackdropSampleBounds(batch, to_pixels, width, height);
    if (crop.Empty()) return true;

    auto& storage = AcquireScratch(crop.width, crop.height);
    glActiveTexture(GL_TEXTURE0);
    if (!GlBackdrop::PrepareScratch(storage.snapshot, crop.width, crop.height)) return false;
    glBindTexture(GL_TEXTURE_2D, storage.snapshot);
    // Give each batch an immutable copy of the preceding composite, including all earlier backdrop output.
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, crop.x, crop.y, crop.width, crop.height);
    if (glGetError() != GL_NO_ERROR) return false;
    const Point origin{static_cast<float>(crop.x), static_cast<float>(crop.y)};
    const GLuint filtered =
        filter->Filter(storage.snapshot, crop.width, crop.height, origin, to_pixels, batch, &storage.targets);
    Target(width, height);
    if (!filtered || filtered == storage.snapshot) return false;

    Use(replace_program);
    glUniform4f(replace_uniforms.capture, crop.x, crop.y, crop.width, crop.height);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, storage.snapshot);
    glUniform1i(replace_uniforms.sharp, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, filtered);
    glUniform1i(replace_uniforms.filtered, 1);
    glEnable(GL_SCISSOR_TEST);
    for (const auto& draw : batch) {
      const Rect bounds = TransformBounds(ComposeTransform(to_pixels, draw.transform), draw.command->rect);
      const Rect clip = draw.clip ? TransformBounds(to_pixels, *draw.clip)
                                  : Rect{0, 0, static_cast<float>(width), static_cast<float>(height)};
      const PixelBounds output = ToPixels(bounds.Intersection(clip), width, height);
      if (output.Empty()) continue;
      glScissor(output.x, output.y, output.width, output.height);
      glUniform4f(replace_uniforms.clip, clip.x, clip.y, clip.x + clip.width, clip.y + clip.height);
      glUniform4f(replace_uniforms.rect, bounds.x, bounds.y, bounds.width, bounds.height);
      float rounded_r0 = -1.0F;
      float rounded_r1 = -1.0F;
      if (draw.rounded_clip_count > 0) {
        const Rect rc0 = TransformBounds(to_pixels, draw.rounded_clips[0].rect);
        rounded_r0 = draw.rounded_clips[0].corner_radius * to_pixels.m11;
        glUniform4f(replace_uniforms.rclip0, rc0.x, rc0.y, rc0.width, rc0.height);
      }
      if (draw.rounded_clip_count > 1) {
        const Rect rc1 = TransformBounds(to_pixels, draw.rounded_clips[1].rect);
        rounded_r1 = draw.rounded_clips[1].corner_radius * to_pixels.m11;
        glUniform4f(replace_uniforms.rclip1, rc1.x, rc1.y, rc1.width, rc1.height);
      }
      glUniform2f(replace_uniforms.rclip_radii, rounded_r0, rounded_r1);
      glUniform1f(replace_uniforms.alpha, draw.opacity);
      const auto& radii = draw.command->corner_radii;
      const float density = to_pixels.m11 * draw.transform.m11;
      glUniform4f(replace_uniforms.radii, radii.top_left * density, radii.top_right * density,
                  radii.bottom_right * density, radii.bottom_left * density);
      glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    glDisable(GL_SCISSOR_TEST);
    return glGetError() == GL_NO_ERROR;
  }

  bool Prepare(int width, int height, jint generation) {
    const auto current = eglGetCurrentContext();
    if (current == EGL_NO_CONTEXT) return false;
    if (current != context || generation != context_generation) {
      if (filter) filter->AbandonContext();
      filter.reset();
      filter.emplace(BackdropShader::Language::GlslEs100);
      context = current;
      context_generation = generation;
      replace_program = Program(R"(
precision highp float;
uniform sampler2D sharp, filtered;
uniform vec4 rect, radii, capture, clip, rclip0, rclip1;
uniform vec2 rclip_radii;
uniform float alpha;
float rbox_sdf(vec2 p, vec4 b, float r) {
  vec2 h = b.zw * 0.5;
  vec2 e = abs(p - b.xy - h) - h + r;
  return length(max(e, vec2(0.0))) + min(max(e.x, e.y), 0.0) - r;
}
void main() {
  vec2 p = gl_FragCoord.xy;
  if (any(lessThan(p, clip.xy)) || any(greaterThanEqual(p, clip.zw))) discard;
  vec2 offset = p - rect.xy - rect.zw * 0.5;
  float radius = offset.y < 0.0 ? (offset.x < 0.0 ? radii.x : radii.y)
                                : (offset.x < 0.0 ? radii.w : radii.z);
  vec2 edge = abs(offset) - rect.zw * 0.5 + radius;
  float distance = length(max(edge, vec2(0.0))) + min(max(edge.x, edge.y), 0.0) - radius;
  if (rclip_radii.x >= 0.0) distance = max(distance, rbox_sdf(p, rclip0, rclip_radii.x));
  if (rclip_radii.y >= 0.0) distance = max(distance, rbox_sdf(p, rclip1, rclip_radii.y));
  float coverage = clamp(0.5 - distance, 0.0, 1.0) * clamp(alpha, 0.0, 1.0);
  vec2 uv = (p - capture.xy) / capture.zw;
  gl_FragColor = mix(texture2D(sharp, uv), texture2D(filtered, uv), coverage);
}
)");
      atlas_program = Program(R"(
#extension GL_OES_EGL_image_external : require
precision highp float;
uniform samplerExternalOES image;
uniform mat4 transform;
uniform vec2 size, offset;
void main() {
  vec2 p = (gl_FragCoord.xy + offset) / size;
  gl_FragColor = texture2D(image, (transform * vec4(p.x, 1.0 - p.y, 0, 1)).xy);
}
)");
      blit_program = Program(R"(
precision highp float;
uniform sampler2D image;
uniform vec2 size;
void main() {
  gl_FragColor = texture2D(image, vec2(gl_FragCoord.x, size.y - gl_FragCoord.y) / size);
}
)");
      replace_uniforms = {
          glGetUniformLocation(replace_program, "sharp"),
          glGetUniformLocation(replace_program, "filtered"),
          glGetUniformLocation(replace_program, "capture"),
          glGetUniformLocation(replace_program, "clip"),
          glGetUniformLocation(replace_program, "rect"),
          glGetUniformLocation(replace_program, "radii"),
          glGetUniformLocation(replace_program, "rclip0"),
          glGetUniformLocation(replace_program, "rclip1"),
          glGetUniformLocation(replace_program, "rclip_radii"),
          glGetUniformLocation(replace_program, "alpha"),
      };
      atlas_uniforms = {
          glGetUniformLocation(atlas_program, "image"),
          glGetUniformLocation(atlas_program, "transform"),
          glGetUniformLocation(atlas_program, "size"),
          glGetUniformLocation(atlas_program, "offset"),
      };
      blit_uniforms = {
          glGetUniformLocation(blit_program, "image"),
          glGetUniformLocation(blit_program, "size"),
      };
      glGenFramebuffers(1, &framebuffer);
      glGenTextures(1, &composite);
      scratch.clear();
      scratch_bytes = 0;
      glGenBuffers(1, &quad);
      glBindBuffer(GL_ARRAY_BUFFER, quad);
      const float vertices[]{-1, -1, 1, -1, -1, 1, 1, 1};
      glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
      frame_width = frame_height = 0;
    }
    if (!atlas_program || !blit_program || !replace_program) return false;
    if (width != frame_width || height != frame_height) {
      if (!GlBackdrop::Upload(composite, width, height, nullptr)) return false;
      frame_width = width;
      frame_height = height;
    }
    return true;
  }

  static GLuint Program(const char* fragment) {
    const auto compile = [](GLenum stage, const char* source) {
      GLuint shader = glCreateShader(stage);
      glShaderSource(shader, 1, &source, nullptr);
      glCompileShader(shader);
      GLint valid = 0;
      glGetShaderiv(shader, GL_COMPILE_STATUS, &valid);
      if (valid) return shader;
      glDeleteShader(shader);
      return GLuint{0};
    };
    const GLuint vertex = compile(GL_VERTEX_SHADER,
        "attribute vec2 point;void main(){gl_Position=vec4(point,0.,1.);}");
    const GLuint pixel = compile(GL_FRAGMENT_SHADER, fragment);
    GLuint program = 0;
    if (vertex && pixel) {
      program = glCreateProgram();
      glAttachShader(program, vertex);
      glAttachShader(program, pixel);
      glBindAttribLocation(program, 0, "point");
      glLinkProgram(program);
      GLint linked = 0;
      glGetProgramiv(program, GL_LINK_STATUS, &linked);
      if (!linked) {
        glDeleteProgram(program);
        program = 0;
      }
    }
    glDeleteShader(vertex);
    glDeleteShader(pixel);
    return program;
  }

  void Use(GLuint program) {
    glUseProgram(program);
    glBindBuffer(GL_ARRAY_BUFFER, quad);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);
  }

  // GL objects belong to the Java layer's EGL context. The generation detects reuse of its handle.
  EGLContext context = EGL_NO_CONTEXT;
  jint context_generation = 0;
  GLuint replace_program = 0;
  GLuint atlas_program = 0;
  GLuint blit_program = 0;
  ReplaceUniforms replace_uniforms{};
  AtlasUniforms atlas_uniforms{};
  BlitUniforms blit_uniforms{};
  GLuint framebuffer = 0;
  GLuint composite = 0;
  GLuint quad = 0;
  int frame_width = 0;
  int frame_height = 0;
  std::optional<GlBackdrop> filter;

  // In least-recently-used order. The EGL context owns the GL names.
  std::vector<Scratch> scratch;
  std::size_t scratch_bytes = 0;

  // Keep the producer's atlas allocation while tiles still fit for this viewport.
  int packed_view_width = 0;
  int packed_view_height = 0;
  int packed_width = 0;
  int packed_height = 0;
};

AndroidRenderer::AndroidRenderer() = default;
AndroidRenderer::~AndroidRenderer() = default;

void AndroidRenderer::Initialize(JNIEnv* environment, jclass view_class) {
  draw_brush_rect_ =
      environment->GetMethodID(view_class, "drawBrushRect", "(Landroid/graphics/Canvas;FFFFII[F[F[IFFFF)V");
  draw_text_ =
      environment->GetMethodID(view_class, "drawText", "(Landroid/graphics/Canvas;[BFFFFFFIFI[BIIIIIII[B[B)V");
  draw_prepared_text_ = environment->GetMethodID(
      view_class, "drawPreparedText", "(Landroid/graphics/Canvas;Ljava/lang/Object;FFFFFFI)V");
  draw_text_runs_ =
      environment->GetMethodID(view_class, "drawTextRuns", "(Landroid/graphics/Canvas;[B[I[F[I[F[I[B[I)V");
  draw_image_ = environment->GetMethodID(
      view_class, "drawImage", "(Landroid/graphics/Canvas;J[BLandroid/graphics/Bitmap;FFFFFFFFFI)Z");
  draw_external_texture_ = environment->GetMethodID(
      view_class,
      "drawExternalTexture",
      "(Landroid/graphics/Canvas;Landroid/graphics/Bitmap;FFFFFFFFFII)V"
  );
  draw_circle_ = environment->GetMethodID(view_class, "drawCircle", "(Landroid/graphics/Canvas;FFFI)V");
  draw_line_ = environment->GetMethodID(view_class, "drawLine", "(Landroid/graphics/Canvas;FFFFIFIIF[FF)V");
  draw_arc_ = environment->GetMethodID(view_class, "drawArc", "(Landroid/graphics/Canvas;FFFFFIFIIF[FF)V");
  draw_border_ = environment->GetMethodID(view_class, "drawBorder", "(Landroid/graphics/Canvas;FFFFIFFFFF)V");
  draw_shadow_ =
      environment->GetMethodID(view_class, "drawShadow", "(Landroid/graphics/Canvas;FFFFIFFFFFFFFFFFF)V");
  fill_brush_path_ =
      environment->GetMethodID(view_class, "fillBrushPath", "(Landroid/graphics/Canvas;[FIII[F[F[I)V");
  stroke_brush_path_ =
      environment->GetMethodID(view_class, "strokeBrushPath", "(Landroid/graphics/Canvas;[FII[F[F[IFIIF[FF)V");
  draw_path_shadow_ =
      environment->GetMethodID(view_class, "drawPathShadow", "(Landroid/graphics/Canvas;[F[FFFFFIFFFI)V");
  push_clip_ = environment->GetMethodID(view_class, "pushClip", "(Landroid/graphics/Canvas;FFFFFFFF)V");
  push_path_clip_ = environment->GetMethodID(view_class, "pushPathClip", "(Landroid/graphics/Canvas;[FI)V");
  pop_clip_ = environment->GetMethodID(view_class, "popClip", "(Landroid/graphics/Canvas;)V");
  push_opacity_ = environment->GetMethodID(view_class, "pushOpacity", "(Landroid/graphics/Canvas;F)V");
  pop_opacity_ = environment->GetMethodID(view_class, "popOpacity", "(Landroid/graphics/Canvas;)V");
  push_translate_ = environment->GetMethodID(view_class, "pushTranslate", "(Landroid/graphics/Canvas;FF)V");
  push_transform_ = environment->GetMethodID(view_class, "pushTransform", "(Landroid/graphics/Canvas;FFFFFF)V");
  pop_transform_ = environment->GetMethodID(view_class, "popTransform", "(Landroid/graphics/Canvas;)V");

  get_width_ = environment->GetMethodID(view_class, "getWidth", "()I");
  get_height_ = environment->GetMethodID(view_class, "getHeight", "()I");
  window_clear_color_ = environment->GetFieldID(view_class, "windowClearColor", "I");
  backdrop_density_ = environment->GetMethodID(view_class, "backdropDensity", "()F");

  begin_hardware_backdrop_ = environment->GetMethodID(
      view_class, "beginHardwareBackdrop", "(Landroid/graphics/Canvas;Z)Z");
  begin_backdrop_part_ = environment->GetMethodID(view_class, "beginBackdropPart", "(JIIII)Landroid/graphics/Canvas;");
  prepare_backdrop_blur_ = environment->GetMethodID(view_class, "prepareBackdropBlur", "(IIIIF)V");
  draw_backdrop_blur_ = environment->GetMethodID(view_class, "drawBackdropBlur", "(Landroid/graphics/Canvas;)V");
  push_backdrop_group_ = environment->GetMethodID(view_class, "pushBackdropGroup", "(IIIIF)V");
  pop_backdrop_group_ = environment->GetMethodID(view_class, "popBackdropGroup", "()V");
  finish_hardware_backdrop_ = environment->GetMethodID(
      view_class, "finishHardwareBackdrop", "(Landroid/graphics/Canvas;)V");
  if (!begin_hardware_backdrop_ || !begin_backdrop_part_ || !prepare_backdrop_blur_ || !draw_backdrop_blur_ ||
      !push_backdrop_group_ || !pop_backdrop_group_ || !finish_hardware_backdrop_) {
    throw std::runtime_error("HuxerUI Android hardware backdrop methods do not match the platform backend");
  }

  reuse_gpu_backdrop_ = environment->GetMethodID(view_class, "reuseGpuBackdrop", "(Landroid/graphics/Canvas;J)Z");
  prepare_gpu_backdrop_ = environment->GetMethodID(view_class, "prepareGpuBackdrop", "(Landroid/graphics/Canvas;)I");
  use_gpu_backdrop_ = environment->GetMethodID(view_class, "useGpuBackdrop", "(J)I");
  begin_gpu_backdrop_ = environment->GetMethodID(view_class, "beginGpuBackdrop", "(II)Landroid/graphics/Canvas;");
  push_gpu_backdrop_tile_ =
      environment->GetMethodID(view_class, "pushGpuBackdropTile", "(Landroid/graphics/Canvas;IIIIII)V");
  end_gpu_backdrop_ = environment->GetMethodID(view_class, "endGpuBackdrop", "(Landroid/graphics/Canvas;JZ)I");
  if (!reuse_gpu_backdrop_ || !prepare_gpu_backdrop_ || !use_gpu_backdrop_ || !begin_gpu_backdrop_ ||
      !push_gpu_backdrop_tile_ || !end_gpu_backdrop_) {
    throw std::runtime_error("HuxerUI Android GPU backdrop methods do not match the platform backend");
  }

  begin_backdrop_ = environment->GetMethodID(
      view_class, "beginBackdropCanvas", "(Landroid/graphics/Canvas;IIIII)Landroid/graphics/Canvas;");
  finish_backdrop_ = environment->GetMethodID(
      view_class, "finishBackdropCanvas", "(Landroid/graphics/Canvas;Landroid/graphics/Canvas;F)V");
  backdrop_crop_pixels_ = environment->GetMethodID(
      view_class, "backdropCropPixels", "(Landroid/graphics/Canvas;IIII)Ljava/nio/ByteBuffer;");
  make_backdrop_bitmap_ = environment->GetMethodID(
      view_class, "makeBackdropBitmap", "(IILjava/nio/ByteBuffer;)Landroid/graphics/Bitmap;");
  draw_backdrop_ = environment->GetMethodID(
      view_class, "drawBackdropBitmap", "(Landroid/graphics/Canvas;Landroid/graphics/Bitmap;FF)V");
  if (!begin_backdrop_ || !finish_backdrop_ || !backdrop_crop_pixels_ || !make_backdrop_bitmap_ ||
      !draw_backdrop_ || !get_width_ || !get_height_ || !window_clear_color_ || !backdrop_density_) {
    throw std::runtime_error("HuxerUI Android backdrop methods do not match the platform backend");
  }
  if (draw_brush_rect_ == nullptr || draw_text_ == nullptr || draw_prepared_text_ == nullptr ||
      draw_text_runs_ == nullptr || draw_image_ == nullptr ||
      draw_external_texture_ == nullptr || draw_circle_ == nullptr || draw_line_ == nullptr || draw_arc_ == nullptr ||
      draw_border_ == nullptr || draw_shadow_ == nullptr || fill_brush_path_ == nullptr ||
      stroke_brush_path_ == nullptr || draw_path_shadow_ == nullptr || push_clip_ == nullptr ||
      push_path_clip_ == nullptr || pop_clip_ == nullptr ||
      push_opacity_ == nullptr || pop_opacity_ == nullptr || push_translate_ == nullptr ||
      push_transform_ == nullptr || pop_transform_ == nullptr) {
    throw std::runtime_error("HuxerUI Android renderer methods do not match the platform backend");
  }
}

Color AndroidRenderer::WindowClearColor(JNIEnv* environment, jobject view) const {
  return Color::Argb32(static_cast<std::uint32_t>(environment->GetIntField(view, window_clear_color_)));
}

void AndroidRenderer::SetTextureLayers(AndroidTextureLayers* texture_layers) noexcept {
  texture_layers_ = texture_layers;
}

void AndroidRenderer::BeginDraw() {
  if (draw_epoch_ == std::numeric_limits<std::uint64_t>::max()) {
    draw_epoch_ = 0;
    for (CachedExternalTexture& cached : external_textures_) {
      cached.draw_epoch = std::numeric_limits<std::uint64_t>::max();
    }
  }
  ++draw_epoch_;
  std::erase_if(external_textures_, [](const CachedExternalTexture& cached) {
    const std::shared_ptr<ExternalTexture> texture = cached.texture.lock();
    return !texture || !texture->IsActive();
  });
}

bool AndroidRenderer::ReplayDrawing(
    JNIEnv* environment, jobject view, jobject canvas, const Drawing& drawing, std::uint64_t node_identity,
    bool foreground, CommandRange* range
) {
  std::size_t texture_ordinal = 0;
  for (const PaintCommand& command : drawing.Commands()) {
    if (std::holds_alternative<PlacePlatformViewCommand>(command)) {
      continue;
    }
    const auto* texture = std::get_if<DrawExternalTextureCommand>(&command);
    const std::size_t current_texture_ordinal = texture_ordinal;
    if (texture != nullptr) {
      ++texture_ordinal;
    }
    const bool selected = range == nullptr || (range->cursor >= range->first && range->cursor < range->end);
    if (range != nullptr) {
      ++range->cursor;
    }
    if (!selected) {
      if (range == nullptr || !range->replay_stacks ||
          !(std::holds_alternative<PushClipCommand>(command) ||
            std::holds_alternative<PushPathClipCommand>(command) || std::holds_alternative<PopClipCommand>(command) ||
            std::holds_alternative<PushTransformCommand>(command) ||
            std::holds_alternative<PopTransformCommand>(command))) {
        continue;
      }
    }
    if (texture != nullptr) {
      RenderCommand(
          environment, view, canvas, *texture,
          AndroidTextureLayerKey{
              .node_identity = node_identity,
              .texture_ordinal = current_texture_ordinal,
              .foreground = foreground,
          }
      );
    } else {
      std::visit(
          [this, environment, view, canvas, &drawing, &command, range](const auto& value) {
            using Command = std::remove_cvref_t<decltype(value)>;
            if constexpr (std::same_as<Command, DrawTextCommand>) {
              const auto* prepared = InternalAccess::TextLayoutForPaint(drawing, command);
              RenderCommand(environment, view, canvas, value, prepared);
            } else if constexpr (std::same_as<Command, DrawBackdropCommand>) {
              if (range != nullptr) RenderBackdrop(environment, view, canvas, value, *range);
            } else if constexpr (!std::same_as<Command, DrawExternalTextureCommand>) {
              RenderCommand(environment, view, canvas, value);
            }
          },
          command
      );
    }
    if (environment->ExceptionCheck()) {
      return false;
    }
  }
  return true;
}

bool AndroidRenderer::RenderSceneNode(
    JNIEnv* environment, jobject view, jobject canvas, const RenderNode& node, CommandRange* range, bool apply_opacity
) {
  const float opacity = std::clamp(node.opacity, 0.0F, 1.0F);
  if (!node.visible || opacity <= 0.0F || environment->ExceptionCheck()) {
    return !environment->ExceptionCheck();
  }

  if (range && !range->subtrees.empty()) {
    const auto subtree = range->subtrees.front();
    // A complete subtree leaves the Canvas stack balanced. Skip it without replaying its clips and transforms.
    if (subtree.command_end <= range->first || range->cursor >= range->end) {
      range->cursor = subtree.command_end;
      range->subtrees = range->subtrees.subspan(subtree.node_count);
      return true;
    }
    range->subtrees = range->subtrees.subspan(1);
  }

  Rect sample;
  if (apply_opacity && opacity < 1.0F && range != nullptr && !range->batches.empty()) {
    const auto remaining = std::span{range->batches}.subspan(range->batch_index);
    sample = BackdropGroupBounds(node, remaining, range->scale).Intersection(
        {0, 0, static_cast<float>(range->width), static_cast<float>(range->height)});
  }
  if (!sample.IsEmpty()) {
    auto readable = android::LocalRef<jobject>(environment, environment->CallObjectMethod(
        view, begin_backdrop_, canvas, 0, static_cast<jint>(sample.x), static_cast<jint>(sample.y),
        static_cast<jint>(sample.width), static_cast<jint>(sample.height)));
    if (environment->ExceptionCheck()) return false;
    if (readable) {
      if (!RenderSceneNode(environment, view, readable.Get(), node, range, false)) return false;
      environment->CallVoidMethod(view, finish_backdrop_, canvas, readable.Get(), opacity);
      return !environment->ExceptionCheck();
    }
  }

  Transform2D transform = node.transform;
  transform.translate_x += node.offset.x;
  transform.translate_y += node.offset.y;
  const bool transformed = !transform.IsIdentity();
  if (transformed) {
    RenderCommand(environment, view, canvas, PushTransformCommand{transform});
    if (environment->ExceptionCheck()) {
      return false;
    }
  }

  // A group spanning multiple recordings applies opacity once when its last part is complete.
  const bool translucent = apply_opacity && opacity < 1.0F &&
                           !(range && range->recordings && range->recordings->groups.contains(&node));
  if (translucent) {
    environment->CallVoidMethod(view, push_opacity_, canvas, opacity);
    if (environment->ExceptionCheck()) {
      return false;
    }
  }

  if (!ReplayDrawing(environment, view, canvas, node.content, node.id, false, range)) {
    return false;
  }
  for (const RenderClip& clip : node.child_clips) {
    std::visit([&](const auto& command) { RenderCommand(environment, view, canvas, command); }, clip);
    if (environment->ExceptionCheck()) {
      return false;
    }
  }
  const bool children_transformed = !node.children_transform.IsIdentity();
  if (children_transformed) {
    RenderCommand(environment, view, canvas, PushTransformCommand{node.children_transform});
    if (environment->ExceptionCheck()) {
      return false;
    }
  }
  for (const RenderNode* child : node.children) {
    if (child != nullptr && !RenderSceneNode(environment, view, canvas, *child, range)) {
      return false;
    }
  }
  if (children_transformed) {
    RenderCommand(environment, view, canvas, PopTransformCommand{});
    if (environment->ExceptionCheck()) {
      return false;
    }
  }
  for (std::size_t index = 0; index < node.child_clips.size(); ++index) {
    RenderCommand(environment, view, canvas, PopClipCommand{});
    if (environment->ExceptionCheck()) {
      return false;
    }
  }
  if (!ReplayDrawing(environment, view, canvas, node.foreground, node.id, true, range)) {
    return false;
  }
  if (translucent) {
    environment->CallVoidMethod(view, pop_opacity_, canvas);
    if (environment->ExceptionCheck()) {
      return false;
    }
  }
  if (transformed) {
    RenderCommand(environment, view, canvas, PopTransformCommand{});
    if (environment->ExceptionCheck()) {
      return false;
    }
  }
  return true;
}

void AndroidRenderer::RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const DrawRectCommand& command) {
  JavaBrush brush = ToJavaBrush(environment, command.rect, command.brush);
  if (!brush.IsValid()) {
    return;
  }
  environment->CallVoidMethod(
      view,
      draw_brush_rect_,
      canvas,
      command.rect.x,
      command.rect.y,
      command.rect.width,
      command.rect.height,
      brush.kind,
      brush.color,
      brush.geometry.Get(),
      brush.stops.Get(),
      brush.colors.Get(),
      command.corner_radii.top_left, command.corner_radii.top_right,
      command.corner_radii.bottom_right, command.corner_radii.bottom_left
  );
}

void AndroidRenderer::RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const DrawTextCommand& command,
    const TextLayoutBackend* prepared) {
  if (jobject layout = prepared ? AndroidTextLayoutObject(*prepared) : nullptr) {
    environment->CallVoidMethod(view, draw_prepared_text_, canvas, layout, command.rect.x, command.rect.y,
        command.rect.width, command.rect.height, command.paragraph_offset.x, command.paragraph_offset.y,
        PackColor(command.style.foreground));
    return;
  }
  auto attributes = AndroidTextAttributes(environment, command.text, command.style);
  if (!attributes) {
    return;
  }
  auto bytes = android::BytesToJavaByteArray(environment, ByteSpan(command.text.PlainText()));
  auto family = android::BytesToJavaByteArray(environment, ByteSpan(AndroidFontName(command.style.font)));
  auto locale = android::BytesToJavaByteArray(environment, ByteSpan(command.options.shaping.locale));
  if (!bytes || !family || !locale) {
    return;
  }
  environment->CallVoidMethod(view, draw_text_, canvas, bytes.Get(),
      command.rect.x, command.rect.y, command.rect.width, command.rect.height,
      command.paragraph_offset.x, command.paragraph_offset.y, PackColor(command.style.foreground),
      command.style.font.Size(), static_cast<jint>(command.style.font.FamilyKind()), family.Get(),
      static_cast<jint>(command.style.font.Weight()), static_cast<jint>(command.style.font.Slant()),
      static_cast<jint>(command.style.decoration), static_cast<jint>(command.options.align),
      static_cast<jint>(command.options.vertical_align), static_cast<jint>(command.options.wrap),
      static_cast<jint>(command.options.shaping.direction), locale.Get(), attributes.Get());
}

void AndroidRenderer::RenderCommand(
    JNIEnv* environment, jobject view, jobject canvas, const DrawTextRunsCommand& command
) {
  std::vector<jbyte> text_data;
  std::vector<jint> text_ranges;
  std::vector<jfloat> baselines;
  std::vector<jint> colors;
  std::vector<jfloat> font_sizes;
  std::vector<jint> styles;
  std::vector<jbyte> metadata;
  std::vector<jint> metadata_ranges;
  text_ranges.reserve(command.runs.size() * 2);
  baselines.reserve(command.runs.size() * 2);
  colors.reserve(command.runs.size());
  font_sizes.reserve(command.runs.size());
  styles.reserve(command.runs.size() * 5);
  metadata_ranges.reserve(command.runs.size() * 4);

  const auto append = [](std::vector<jbyte>& destination, std::string_view value) {
    const jint offset = static_cast<jint>(destination.size());
    destination.insert(destination.end(), value.begin(), value.end());
    return std::pair{offset, static_cast<jint>(value.size())};
  };
  for (const TextRun& run : command.runs) {
    const auto text_range = append(text_data, run.text);
    const auto family_range = append(metadata, AndroidFontName(run.style.font));
    const auto locale_range = append(metadata, run.shaping.locale);
    text_ranges.insert(text_ranges.end(), {text_range.first, text_range.second});
    baselines.insert(baselines.end(), {run.baseline_origin.x, run.baseline_origin.y});
    colors.push_back(PackColor(run.style.foreground));
    font_sizes.push_back(run.style.font.Size());
    styles.insert(
        styles.end(),
        {
            static_cast<jint>(run.style.font.FamilyKind()),
            static_cast<jint>(run.style.font.Weight()),
            static_cast<jint>(run.style.font.Slant()),
            static_cast<jint>(run.style.decoration),
            static_cast<jint>(run.shaping.direction),
        }
    );
    metadata_ranges.insert(
        metadata_ranges.end(),
        {family_range.first, family_range.second, locale_range.first, locale_range.second}
    );
  }

  auto text_array = android::BytesToJavaByteArray(environment, ByteSpan(text_data));
  jintArray text_range_array = ToIntArray(environment, text_ranges);
  jfloatArray baseline_array = ToFloatArray(environment, baselines);
  jintArray color_array = ToIntArray(environment, colors);
  jfloatArray font_size_array = ToFloatArray(environment, font_sizes);
  jintArray style_array = ToIntArray(environment, styles);
  auto metadata_array = android::BytesToJavaByteArray(environment, ByteSpan(metadata));
  jintArray metadata_range_array = ToIntArray(environment, metadata_ranges);
  if (text_array && text_range_array != nullptr && baseline_array != nullptr && color_array != nullptr &&
      font_size_array != nullptr && style_array != nullptr && metadata_array && metadata_range_array != nullptr) {
    environment->CallVoidMethod(
        view,
        draw_text_runs_,
        canvas,
        text_array.Get(),
        text_range_array,
        baseline_array,
        color_array,
        font_size_array,
        style_array,
        metadata_array.Get(),
        metadata_range_array
    );
  }
  const jobject references[] = {
      text_range_array,
      baseline_array,
      color_array,
      font_size_array,
      style_array,
      metadata_range_array,
  };
  for (jobject reference : references) {
    if (reference != nullptr) {
      environment->DeleteLocalRef(reference);
    }
  }
}

void AndroidRenderer::RenderCommand(
    JNIEnv* environment, jobject view, jobject canvas, const DrawImageCommand& command
) {
  const std::uint64_t identity = RasterImageIdentity(command.image);
  const float scale = RasterImageScale(command.image);
  const auto draw = [&](jbyteArray encoded, jobject bitmap) {
    return environment->CallBooleanMethod(
               view,
               draw_image_,
               canvas,
               static_cast<jlong>(identity),
               encoded,
               bitmap,
               command.source.x * scale,
               command.source.y * scale,
               command.source.width * scale,
               command.source.height * scale,
               command.destination.x,
               command.destination.y,
               command.destination.width,
               command.destination.height,
               command.opacity,
               static_cast<jint>(command.sampling)
           ) == JNI_TRUE;
  };
  // Probe the Java Bitmap cache without allocating or copying encoded bytes; transfer the payload only on a miss.
  if (draw(nullptr, nullptr) || environment->ExceptionCheck()) {
    return;
  }
  if (const auto* bitmap = std::get_if<Bitmap>(&command.image)) {
    const auto native = CreateAndroidBitmap(environment, *bitmap);
    HUXERUI_DISCARD(draw(nullptr, native.Get()));
  } else {
    const auto encoded = android::BytesToJavaByteArray(environment, std::get<ImageAsset>(command.image).EncodedBytes());
    if (encoded) HUXERUI_DISCARD(draw(encoded.Get(), nullptr));
  }
}

void AndroidRenderer::RenderCommand(
    JNIEnv* environment, jobject view, jobject canvas, const DrawExternalTextureCommand& command,
    const AndroidTextureLayerKey& key
) {
  if (std::dynamic_pointer_cast<android::BitmapTexture>(command.texture)) {
    const AndroidBitmapFrame* frame = BitmapFrameFor(command.texture);
    if (frame == nullptr) {
      return;
    }
    const Size intrinsic_size = command.texture->IntrinsicSize();
    const float scale_x = static_cast<float>(frame->PixelWidth()) / intrinsic_size.width;
    const float scale_y = static_cast<float>(frame->PixelHeight()) / intrinsic_size.height;
    environment->CallVoidMethod(
        view, draw_external_texture_, canvas, frame->Bitmap(), command.source.x * scale_x, command.source.y * scale_y,
        command.source.width * scale_x, command.source.height * scale_y, command.destination.x, command.destination.y,
        command.destination.width, command.destination.height, command.opacity, frame->Generation(),
        static_cast<jint>(command.sampling)
    );
    return;
  }
  std::shared_ptr<const android::GlFrame> frame = GpuFrameFor(command.texture);
  if (texture_layers_ == nullptr) {
    throw std::logic_error("HuxerUI Android GPU texture layer host is unavailable");
  }
  texture_layers_->Draw(environment, canvas, key, command, frame);
}

const AndroidBitmapFrame* AndroidRenderer::BitmapFrameFor(const std::shared_ptr<ExternalTexture>& texture) {
  const std::shared_ptr<android::BitmapTexture> bitmap_texture =
      std::dynamic_pointer_cast<android::BitmapTexture>(texture);
  if (!bitmap_texture) {
    throw std::logic_error("HuxerUI external texture is incompatible with the Android Canvas renderer");
  }
  auto cached = std::ranges::find_if(external_textures_, [&bitmap_texture](const CachedExternalTexture& entry) {
    return entry.texture.lock() == bitmap_texture;
  });
  if (cached == external_textures_.end()) {
    external_textures_.push_back(
        CachedExternalTexture{bitmap_texture, {}, {}, std::numeric_limits<std::uint64_t>::max()}
    );
    cached = external_textures_.end() - 1;
  }
  if (cached->draw_epoch != draw_epoch_) {
    const std::shared_ptr<const AndroidBitmapFrame> frame = bitmap_texture->AcquireFrame();
    if (frame) {
      cached->bitmap_frame = frame;
    }
    cached->draw_epoch = draw_epoch_;
  }
  return cached->bitmap_frame.get();
}

std::shared_ptr<const android::GlFrame> AndroidRenderer::GpuFrameFor(const std::shared_ptr<ExternalTexture>& texture) {
  auto cached = std::ranges::find_if(external_textures_, [&texture](const CachedExternalTexture& entry) {
    return entry.texture.lock() == texture;
  });
  if (cached == external_textures_.end()) {
    external_textures_.push_back(CachedExternalTexture{texture, {}, {}, std::numeric_limits<std::uint64_t>::max()});
    cached = external_textures_.end() - 1;
  }
  if (cached->draw_epoch != draw_epoch_) {
    std::shared_ptr<const android::GlFrame> frame;
    if (const auto gl_texture = std::dynamic_pointer_cast<android::GlTexture>(texture)) {
      frame = gl_texture->AcquireFrame();
    } else if (const auto stream_texture = std::dynamic_pointer_cast<android::SurfaceStreamTexture>(texture)) {
      frame = stream_texture->AcquireFrame();
    } else {
      throw std::logic_error("HuxerUI external texture is incompatible with the Android renderer");
    }
    if (frame) {
      cached->gpu_frame = std::move(frame);
    }
    cached->draw_epoch = draw_epoch_;
  }
  return cached->gpu_frame;
}

void AndroidRenderer::RenderCommand(
    JNIEnv* environment, jobject view, jobject canvas, const DrawCircleCommand& command
) {
  environment->CallVoidMethod(
      view,
      draw_circle_,
      canvas,
      command.center.x,
      command.center.y,
      command.radius,
      PackColor(command.color)
  );
}

void AndroidRenderer::RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const DrawLineCommand& command) {
  jfloatArray dashes =
      command.style.dash_pattern.empty() ? nullptr : ToFloatArray(environment, command.style.dash_pattern);
  if (!command.style.dash_pattern.empty() && dashes == nullptr) {
    return;
  }
  environment->CallVoidMethod(
      view,
      draw_line_,
      canvas,
      command.start.x,
      command.start.y,
      command.end.x,
      command.end.y,
      PackColor(command.color),
      command.style.width,
      static_cast<jint>(command.style.cap),
      static_cast<jint>(command.style.join),
      command.style.miter_limit,
      dashes,
      command.style.dash_offset
  );
  if (dashes != nullptr) {
    environment->DeleteLocalRef(dashes);
  }
}

void AndroidRenderer::RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const DrawArcCommand& command) {
  jfloatArray dashes =
      command.style.dash_pattern.empty() ? nullptr : ToFloatArray(environment, command.style.dash_pattern);
  if (!command.style.dash_pattern.empty() && dashes == nullptr) {
    return;
  }
  environment->CallVoidMethod(
      view,
      draw_arc_,
      canvas,
      command.center.x,
      command.center.y,
      command.radius,
      command.start_angle * kRadiansToDegrees,
      command.sweep_angle * kRadiansToDegrees,
      PackColor(command.color),
      command.style.width,
      static_cast<jint>(command.style.cap),
      static_cast<jint>(command.style.join),
      command.style.miter_limit,
      dashes,
      command.style.dash_offset
  );
  if (dashes != nullptr) {
    environment->DeleteLocalRef(dashes);
  }
}

void AndroidRenderer::RenderCommand(
    JNIEnv* environment, jobject view, jobject canvas, const DrawBorderCommand& command
) {
  if (!command.style.dash_pattern.empty() || command.style.join != StrokeJoin::Miter ||
      command.style.miter_limit != 4.0F) {
    RenderCommand(environment, view, canvas,
                  StrokePathCommand{
                      CreateBorderStrokePath(command.rect, command.corner_radii, command.style.width),
                      command.color,
                      command.rect,
                      command.style,
                  });
    return;
  }
  environment->CallVoidMethod(
      view,
      draw_border_,
      canvas,
      command.rect.x,
      command.rect.y,
      command.rect.width,
      command.rect.height,
      PackColor(command.color),
      command.style.width,
      command.corner_radii.top_left, command.corner_radii.top_right,
      command.corner_radii.bottom_right, command.corner_radii.bottom_left
  );
}

void AndroidRenderer::RenderCommand(
    JNIEnv* environment, jobject view, jobject canvas, const DrawShadowCommand& command
) {
  const ResolvedShadow resolved = ResolveShadow(command);
  if (resolved.IsEmpty() || command.color.alpha <= 0.0F) {
    return;
  }
  environment->CallVoidMethod(
      view, draw_shadow_, canvas, resolved.caster.x, resolved.caster.y, resolved.caster.width, resolved.caster.height,
      PackColor(command.color), command.blur_radius, command.offset.x, command.offset.y, command.spread,
      resolved.corner_radii.top_left, resolved.corner_radii.top_right,
      resolved.corner_radii.bottom_right, resolved.corner_radii.bottom_left,
      command.corner_radii.top_left, command.corner_radii.top_right,
      command.corner_radii.bottom_right, command.corner_radii.bottom_left
  );
}

void AndroidRenderer::RenderBackdrop(JNIEnv* environment, jobject view, jobject canvas,
                                     const DrawBackdropCommand& command, CommandRange& range) {
  if (range.blur) {
    const auto& transform = range.blur->transform;
    const auto inverse = InverseTransform(transform);
    if (!inverse) return;
    // Keep the actual Canvas clip stack for replacement. Only the sample uses window coordinates.
    RenderCommand(environment, view, canvas, PushClipCommand{command.rect, command.corner_radii});
    if (environment->ExceptionCheck()) return;
    RenderCommand(environment, view, canvas, PushTransformCommand{*inverse});
    if (environment->ExceptionCheck()) return;
    environment->CallVoidMethod(view, draw_backdrop_blur_, canvas);
    if (environment->ExceptionCheck()) return;
    RenderCommand(environment, view, canvas, PopTransformCommand{});
    if (!environment->ExceptionCheck()) RenderCommand(environment, view, canvas, PopClipCommand{});
    return;
  }
  if (range.batch_index >= range.batches.size()) return;
  const auto& batch = range.batches[range.batch_index];
  if (batch[range.draw_index].command_index != range.cursor - 1) return;
  if (range.draw_index == 0) {
    const Transform2D to_pixels{range.scale, 0, 0, range.scale, 0, 0};
    const auto crop = BackdropSampleBounds(batch, to_pixels, range.width, range.height);
    if (!crop.Empty()) {
      auto pixels = android::LocalRef<jobject>(
          environment,
          environment->CallObjectMethod(
              view, backdrop_crop_pixels_, canvas, crop.x, crop.y, crop.width, crop.height));
      if (pixels && !environment->ExceptionCheck()) {
        auto* buffer = static_cast<const std::byte*>(environment->GetDirectBufferAddress(pixels.Get()));
        const auto size = environment->GetDirectBufferCapacity(pixels.Get());
        if (buffer && size > 0 && !environment->ExceptionCheck()) {
          if (!backdrop_) backdrop_ = std::make_unique<BackdropRenderer>();
          if (backdrop_->FilterCrop({buffer, static_cast<std::size_t>(size)}, crop, to_pixels, batch,
                                    range.filtered_bounds)) {
            // This buffer borrows the filter's storage. makeBackdropBitmap copies the pixels before returning.
            auto output = android::LocalRef<jobject>(
                environment, environment->NewDirectByteBuffer(backdrop_->pixels.data(), backdrop_->pixels.size()));
            if (output && !environment->ExceptionCheck()) {
              range.filtered = android::LocalRef<jobject>(
                  environment,
                  environment->CallObjectMethod(
                      view, make_backdrop_bitmap_, static_cast<jint>(range.filtered_bounds.width),
                      static_cast<jint>(range.filtered_bounds.height), output.Get()));
            }
          }
        }
      }
    }
  }
  if (range.filtered && !environment->ExceptionCheck()) {
    RenderCommand(environment, view, canvas,
                  PushPathClipCommand{Path::RoundedRect(command.rect, command.corner_radii)});
    if (environment->ExceptionCheck()) return;
    environment->CallVoidMethod(view, draw_backdrop_, canvas, range.filtered.Get(), range.filtered_bounds.x,
                                range.filtered_bounds.y);
    if (environment->ExceptionCheck()) return;
    RenderCommand(environment, view, canvas, PopClipCommand{});
  }
  if (++range.draw_index == batch.size()) {
    range.filtered = {};
    range.draw_index = 0;
    ++range.batch_index;
  }
}

void AndroidRenderer::RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const FillPathCommand& command) {
  android::LocalRef<jfloatArray> path(environment, ToPathArray(environment, command.path));
  JavaBrush brush = ToJavaBrush(environment, command.brush_bounds, command.brush);
  if (!path || !brush.IsValid()) {
    return;
  }
  environment->CallVoidMethod(
      view, fill_brush_path_, canvas, path.Get(), static_cast<jint>(command.fill_rule), brush.kind, brush.color,
      brush.geometry.Get(), brush.stops.Get(), brush.colors.Get()
  );
}

void AndroidRenderer::RenderCommand(
    JNIEnv* environment, jobject view, jobject canvas, const StrokePathCommand& command
) {
  android::LocalRef<jfloatArray> path(environment, ToPathArray(environment, command.path));
  JavaBrush brush = ToJavaBrush(environment, command.brush_bounds, command.brush);
  android::LocalRef<jfloatArray> dashes(
      environment,
      command.style.dash_pattern.empty() ? nullptr : ToFloatArray(environment, command.style.dash_pattern)
  );
  if (!path || !brush.IsValid() || (!command.style.dash_pattern.empty() && !dashes)) {
    return;
  }
  environment->CallVoidMethod(
      view, stroke_brush_path_, canvas, path.Get(), brush.kind, brush.color, brush.geometry.Get(), brush.stops.Get(),
      brush.colors.Get(), command.style.width,
      static_cast<jint>(command.style.cap), static_cast<jint>(command.style.join), command.style.miter_limit,
      dashes.Get(), command.style.dash_offset
  );
}

void AndroidRenderer::RenderCommand(
    JNIEnv* environment, jobject view, jobject canvas, const DrawPathShadowCommand& command
) {
  android::LocalRef<jfloatArray> path(environment, ToPathArray(environment, command.path));
  if (!path) {
    return;
  }
  android::LocalRef<jfloatArray> excluded_path(
      environment, command.excluded_path ? ToPathArray(environment, *command.excluded_path) : nullptr
  );
  if (command.excluded_path && !excluded_path) {
    return;
  }
  const Rect bounds = command.path.Bounds();
  environment->CallVoidMethod(
      view, draw_path_shadow_, canvas, path.Get(), excluded_path.Get(), bounds.x, bounds.y, bounds.width, bounds.height,
      PackColor(command.color), command.offset.x, command.offset.y, command.blur_radius,
      static_cast<jint>(command.fill_rule)
  );
}

void AndroidRenderer::RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const PushClipCommand& command) {
  environment->CallVoidMethod(
      view,
      push_clip_,
      canvas,
      command.rect.x,
      command.rect.y,
      command.rect.width,
      command.rect.height,
      command.corner_radii.top_left, command.corner_radii.top_right,
      command.corner_radii.bottom_right, command.corner_radii.bottom_left
  );
}

void AndroidRenderer::RenderCommand(
    JNIEnv* environment, jobject view, jobject canvas, const PushPathClipCommand& command
) {
  jfloatArray path = ToPathArray(environment, command.path);
  if (path == nullptr) {
    return;
  }
  environment->CallVoidMethod(view, push_path_clip_, canvas, path, static_cast<jint>(command.fill_rule));
  environment->DeleteLocalRef(path);
}

void AndroidRenderer::RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const PopClipCommand&) {
  environment->CallVoidMethod(view, pop_clip_, canvas);
}

void AndroidRenderer::RenderCommand(JNIEnv* environment, jobject view, jobject canvas,
                                    const PushTransformCommand& command) {
  const auto& transform = command.transform;
  if (transform.m11 == 1.0F && transform.m12 == 0.0F && transform.m21 == 0.0F && transform.m22 == 1.0F) {
    environment->CallVoidMethod(view, push_translate_, canvas, transform.translate_x, transform.translate_y);
    return;
  }
  environment->CallVoidMethod(
      view, push_transform_, canvas, transform.m11, transform.m12, transform.m21, transform.m22,
      transform.translate_x, transform.translate_y);
}

void AndroidRenderer::RenderCommand(JNIEnv* environment, jobject view, jobject canvas, const PopTransformCommand&) {
  environment->CallVoidMethod(view, pop_transform_, canvas);
}

void AndroidRenderer::RenderCommand(
    JNIEnv*, jobject, jobject, const PlacePlatformViewCommand&
) {}

bool AndroidRenderer::DrawHardwareBackdrop(
    JNIEnv* environment, jobject view, jobject canvas, const RenderNode& root, const CommandRange& range,
    const BackdropReplayBounds& replay, bool background
) {
  // Choose the backend before recording anything. A later shader may read all earlier filter output in this slice.
  for (const auto& batch : range.batches) {
    for (const auto& draw : batch) {
      const auto& transform = draw.transform;
      if (BackdropAccess::Shader(draw.command->filter) || transform.m11 <= 0.0F || transform.m11 != transform.m22 ||
          transform.m12 != 0.0F || transform.m21 != 0.0F) {
        return false;
      }
    }
  }
  if (!environment->CallBooleanMethod(view, begin_hardware_backdrop_, canvas, static_cast<jboolean>(background))) {
    return false;
  }

  CommandRange::Recordings records;
  const std::span<const BackdropBatch> batches = range.batches;
  for (std::size_t i = 0; i < batches.size(); ++i) {
    for (const auto* group : batches[i].front().opacity_groups) {
      if (!records.groups.contains(group)) {
        records.groups.emplace(group, BackdropGroupBounds(*group, batches.subspan(i), range.scale));
      }
    }
  }
  std::vector<CommandRange::Subtree> subtrees;
  const auto end = std::min(range.end, CommandRange::IndexSubtrees(root, 0, subtrees, &records));
  const Transform2D to_pixels{range.scale, 0, 0, range.scale, 0, 0};
  const auto record = [&](std::size_t first, std::size_t last, const BackdropDraw* blur) {
    if (first >= last || environment->ExceptionCheck()) return;
    Rect bounds{};
    auto key = CommandRange::Recordings::Mix(first, last);
    if (blur) {
      bounds = TransformBounds(blur->transform, blur->command->rect);
      key = 0;
    } else {
      for (auto i = first; i < last; ++i) {
        const auto slot = i - range.first;
        if (slot < replay.ordinary.size()) {
          bounds = Union(bounds, replay.ordinary[slot].bounds);
        }
        key = key && records.keys[i] ? CommandRange::Recordings::Mix(key, records.keys[i]) : 0;
      }
    }
    const auto area = ToPixels(TransformBounds(to_pixels, bounds), range.width, range.height, 2);
    if (area.Empty()) return;
    android::LocalRef<jobject> target(environment, environment->CallObjectMethod(
        view, begin_backdrop_part_, static_cast<jlong>(key), area.x, area.y, area.width, area.height));
    if (!target || environment->ExceptionCheck()) return;
    CommandRange pass{first, last, 0};
    pass.width = range.width;
    pass.height = range.height;
    pass.scale = range.scale;
    pass.replay_stacks = true;
    pass.subtrees = subtrees;
    pass.recordings = &records;
    pass.blur = blur;
    HUXERUI_DISCARD(RenderSceneNode(environment, view, target.Get(), root, &pass));
  };

  std::size_t first = range.first;
  auto boundary = records.boundaries.begin();
  const auto record_until = [&](std::size_t last, Rect sample = {}) {
    while (first < last || boundary != records.boundaries.end()) {
      const bool at_group = boundary != records.boundaries.end() && std::min(boundary->index, end) <= last;
      const auto stop = at_group ? std::clamp(boundary->index, range.first, end) : last;
      while (first < stop) {
        const auto next = range.OrdinaryPartEnd(first, stop, replay, sample);
        record(first, next, nullptr);
        if (environment->ExceptionCheck()) return;
        first = next;
      }
      if (!at_group) return;
      if (const auto* group = boundary->group) {
        const auto area = ToPixels(records.groups.at(group), range.width, range.height);
        environment->CallVoidMethod(view, push_backdrop_group_, area.x, area.y, area.width, area.height,
                                    group->opacity);
      } else {
        environment->CallVoidMethod(view, pop_backdrop_group_);
      }
      if (environment->ExceptionCheck()) return;
      ++boundary;
    }
  };

  for (const auto& batch : batches) {
    const auto crop = BackdropSampleBounds(batch, to_pixels, range.width, range.height);
    const Rect sample{crop.x / range.scale, crop.y / range.scale, crop.width / range.scale, crop.height / range.scale};
    for (std::size_t i = 0; i < batch.size(); ++i) {
      const auto& effect = batch[i];
      record_until(effect.command_index, i == 0 ? sample : Rect{});
      if (environment->ExceptionCheck()) return true;
      if (i == 0 && !crop.Empty()) {
        const auto sigma = BackdropAccess::Sampling(effect.command->filter).blur_sigma;
        environment->CallVoidMethod(view, prepare_backdrop_blur_, crop.x, crop.y, crop.width, crop.height,
                                    sigma * range.scale * effect.transform.m11);
      }
      if (!crop.Empty()) record(effect.command_index, effect.command_index + 1, &effect);
      if (environment->ExceptionCheck()) return true;
      first = effect.command_index + 1;
    }
  }
  record_until(end);
  if (!environment->ExceptionCheck()) environment->CallVoidMethod(view, finish_hardware_backdrop_, canvas);
  return true;
}

bool AndroidRenderer::CaptureGpuBackdrop(JNIEnv* environment, jobject view, jobject canvas, const RenderFrame& frame,
                                         const CommandRange& range, const BackdropReplayBounds& replay) {
  for (const auto& batch : range.batches) {
    const auto* shader = BackdropAccess::Shader(batch.front().command->filter);
    if (shader && BackdropAccess::Source(*shader, BackdropShader::Language::GlslEs100).empty()) return false;
    for (const auto& draw : batch) {
      const auto& transform = draw.transform;
      if (draw.complex_clip_or_isolated || transform.m11 <= 0.0F || transform.m11 != transform.m22 ||
          transform.m12 != 0.0F || transform.m21 != 0.0F) {
        return false;
      }
    }
  }

  const auto limit = std::min(GpuBackdropRenderer::maximum_size,
                              environment->CallIntMethod(view, prepare_gpu_backdrop_, canvas));
  if (range.width > limit || range.height > limit || environment->ExceptionCheck()) return false;
  // These values match the capture actions returned by HuxerUIBackdropLayer.
  enum class CaptureAction : jint { Unavailable = 0, Reuse = 1, Record = 2 };
  const auto revision = static_cast<jlong>(frame.revision);
  const auto action = static_cast<CaptureAction>(
      environment->CallIntMethod(view, use_gpu_backdrop_, revision));
  if (environment->ExceptionCheck()) return false;
  if (action != CaptureAction::Record) return action == CaptureAction::Reuse;

  if (!gpu_backdrop_) gpu_backdrop_ = std::make_unique<GpuBackdropRenderer>();
  auto atlas = gpu_backdrop_->BuildAtlas(range, replay, limit);
  if (atlas.width == 0 || atlas.height == 0) return false;
  atlas.revision = revision;
  atlas.clear_color = WindowClearColor(environment, view);
  std::vector<CommandRange::Subtree> subtrees;
  const auto& root = *frame.scene.root;
  CommandRange::IndexSubtrees(root, 0, subtrees);
  atlas.RetainBatches(range.batches);

  auto capture = android::LocalRef<jobject>(environment, environment->CallObjectMethod(
      view, begin_gpu_backdrop_, atlas.width, atlas.height));
  if (!capture || environment->ExceptionCheck()) {
    // The existing retry can request the compact size if the producer could not allocate the reserved capacity.
    gpu_backdrop_->ForgetAtlasSize();
    return false;
  }
  const auto finish_capture = [&](bool complete) {
    const auto exception = android::LocalRef<jthrowable>(environment, environment->ExceptionOccurred());
    if (exception) environment->ExceptionClear();
    const auto generation = environment->CallIntMethod(
        view, end_gpu_backdrop_, capture.Get(), revision, static_cast<jboolean>(complete && !exception));
    if (exception) {
      environment->ExceptionClear();
      environment->Throw(exception.Get());
    }
    return environment->ExceptionCheck() ? 0 : generation;
  };
  bool rendered = true;
  try {
    for (const auto& tile : atlas.tiles) {
      const auto& bounds = tile.bounds;
      if (bounds.Empty()) continue;
      environment->CallVoidMethod(view, push_gpu_backdrop_tile_, capture.Get(), bounds.x, bounds.y, bounds.width,
                                  bounds.height, tile.atlas_x, tile.atlas_y);
      CommandRange pass{tile.first, tile.end, 0};
      pass.replay_stacks = true;
      pass.subtrees = subtrees;
      if (!RenderSceneNode(environment, view, capture.Get(), root, &pass)) {
        rendered = false;
        break;
      }
      environment->CallVoidMethod(view, pop_clip_, capture.Get());
      if (environment->ExceptionCheck()) break;
    }
  } catch (...) {
    finish_capture(false);
    throw;
  }
  atlas.generation = finish_capture(rendered);
  if (atlas.generation == 0) {
    gpu_backdrop_->ForgetAtlasSize();
    return false;
  }
  // The listener runs on the View thread after this call returns, so the posted atlas and snapshot stay paired.
  gpu_backdrop_->pending.emplace(std::move(atlas));
  return true;
}

void AndroidRenderer::DrawSlice(
    JNIEnv* environment,
    jobject view,
    jobject canvas,
    const RenderFrame& frame,
    std::size_t first_command,
    std::size_t command_count,
    bool draw_background
) {
  const auto* root = frame.scene.root;
  if (root == nullptr || command_count == 0) return;
  const std::size_t end = first_command + std::min(command_count,
      std::numeric_limits<std::size_t>::max() - first_command);
  if (!RenderSceneHasBackdrop(root)) {
    CommandRange range{first_command, end, 0};
    HUXERUI_DISCARD(RenderSceneNode(environment, view, canvas, *root, &range));
    return;
  }
  const int width = environment->CallIntMethod(view, get_width_);
  const int height = environment->CallIntMethod(view, get_height_);
  const float scale = environment->CallFloatMethod(view, backdrop_density_);
  if (environment->ExceptionCheck()) return;

  const auto draw = [&](std::size_t first, std::size_t last, bool background, bool filter) {
    if (first == last || environment->ExceptionCheck()) return;
    CommandRange range{first, last, 0};
    range.width = width;
    range.height = height;
    range.scale = scale;
    range.replay_stacks = first != first_command || last != end;
    const bool entire_base = background && first == first_command && last == end;
    if (filter && entire_base && environment->CallBooleanMethod(
        view, reuse_gpu_backdrop_, canvas, static_cast<jlong>(frame.revision)) == JNI_TRUE) {
      return;
    }
    if (environment->ExceptionCheck()) return;
    BackdropReplayBounds replay;
    if (filter && width > 0 && height > 0 && width <= GpuBackdropRenderer::maximum_size &&
        height <= GpuBackdropRenderer::maximum_size && std::isfinite(scale) && scale > 0.0F) {
      range.batches = PlanBackdropBatches(*root, first, last - first, 1.0F / scale, &replay);
    }
    if (!range.batches.empty()) {
      if (DrawHardwareBackdrop(environment, view, canvas, *root, range, replay, background)) return;
      if (environment->ExceptionCheck()) return;
      if (entire_base && CaptureGpuBackdrop(environment, view, canvas, frame, range, replay)) {
        return;
      }
      if (environment->ExceptionCheck()) return;
      auto readable = android::LocalRef<jobject>(environment, environment->CallObjectMethod(
          view, begin_backdrop_, canvas, background ? 1 : 2, 0, 0, 0, 0));
      if (environment->ExceptionCheck()) return;
      if (readable) {
        range.replay_stacks = true;
        if (RenderSceneNode(environment, view, readable.Get(), *root, &range)) {
          environment->CallVoidMethod(view, finish_backdrop_, canvas, readable.Get(), 1.0F);
        }
        return;
      }
      range.batches.clear();
    }
    HUXERUI_DISCARD(RenderSceneNode(environment, view, canvas, *root, &range));
  };

  // A TextureView and its enclosing opacity group must be composited together on the window Canvas.
  std::vector<std::pair<std::size_t, std::size_t>> texture_ranges;
  std::size_t cursor = 0;
  const auto visit = [&](auto&& self, const RenderNode& node, bool* group_has_texture) -> void {
    if (!node.visible || node.opacity <= 0.0F || cursor >= end) return;
    const auto first = std::max(cursor, first_command);
    bool contains_texture = false;
    if (!group_has_texture && node.opacity < 1.0F) group_has_texture = &contains_texture;
    const auto visit_drawing = [&](const Drawing& paint) {
      for (const auto& command : paint.Commands()) {
        if (std::holds_alternative<PlacePlatformViewCommand>(command)) continue;
        const auto index = cursor++;
        if (index < first_command || index >= end) continue;
        const auto* texture = std::get_if<DrawExternalTextureCommand>(&command);
        if (texture != nullptr && !std::dynamic_pointer_cast<android::BitmapTexture>(texture->texture)) {
          if (group_has_texture) *group_has_texture = true;
          else texture_ranges.emplace_back(index, index + 1);
        }
      }
    };
    visit_drawing(node.content);
    for (const auto* child : node.children) {
      if (child != nullptr) self(self, *child, group_has_texture);
    }
    visit_drawing(node.foreground);
    if (contains_texture) texture_ranges.emplace_back(first, std::min(cursor, end));
  };
  if (texture_layers_ != nullptr) visit(visit, *root, nullptr);
  std::size_t first = first_command;
  for (const auto& [texture_first, texture_end] : texture_ranges) {
    draw(first, texture_first, draw_background, true);
    draw(texture_first, texture_end, false, false);
    draw_background = false;
    first = texture_end;
  }
  draw(first, end, draw_background, true);
}

bool AndroidRenderer::CompleteBackdropCapture(
    JNIEnv* environment, jlong revision, jint generation, jint texture, jfloatArray matrix
) {
  if (!gpu_backdrop_ || !gpu_backdrop_->pending || gpu_backdrop_->pending->revision != revision ||
      gpu_backdrop_->pending->generation != generation) {
    return false;
  }
  auto atlas = std::exchange(gpu_backdrop_->pending, std::nullopt);
  if (!matrix) {
    gpu_backdrop_->ForgetAtlasSize();
    return false;
  }
  std::array<float, 16> transform{};
  environment->GetFloatArrayRegion(matrix, 0, transform.size(), transform.data());
  return !environment->ExceptionCheck() && gpu_backdrop_->Draw(*atlas, texture, transform);
}

// Nonempty attributes start with the resolved minimum line height, inline object count, and inline object records.
// Each style record then contains seventeen little-endian 32-bit fields followed by UTF-8 font-family bytes.
// Text offsets use UTF-16 units, matching Java String indices.
android::LocalRef<jbyteArray>
AndroidTextAttributes(JNIEnv* environment, const AttributedText& text, const TextStyle& base) {
  if (text.Length() > std::numeric_limits<jint>::max()) {
    throw std::invalid_argument("HuxerUI Android paragraph exceeds the supported length");
  }
  std::vector<std::byte> bytes;
  const auto append = [&](std::uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8) {
      bytes.push_back(static_cast<std::byte>((value >> shift) & 0xFFU));
    }
  };
  const float min_line_height = base.line_height.TargetHeight(base.font.Size());
  if (min_line_height > 0.0F || !text.StyleRanges().empty() || !text.InlineObjects().empty()) {
    append(std::bit_cast<std::uint32_t>(min_line_height));
    append(static_cast<std::uint32_t>(text.InlineObjects().size()));
    for (const auto& object : text.InlineObjects()) {
      const double height = std::ceil(static_cast<double>(object.ascent)) +
          std::ceil(static_cast<double>(object.descent));
      if (std::max(std::ceil(static_cast<double>(object.width)), height) > std::numeric_limits<jint>::max()) {
        throw std::invalid_argument("HuxerUI inline object exceeds the Android coordinate range");
      }
      append(static_cast<std::uint32_t>(object.offset));
      append(std::bit_cast<std::uint32_t>(object.width));
      append(std::bit_cast<std::uint32_t>(object.ascent));
      append(std::bit_cast<std::uint32_t>(object.descent));
    }
  }
  if (!text.StyleRanges().empty()) {
    for (const auto& run : ResolveTextRuns(text, base)) {
      const auto& font = run.style.font;
      append(static_cast<std::uint32_t>(run.range.start));
      append(static_cast<std::uint32_t>(run.range.end));
      append(std::bit_cast<std::uint32_t>(font.Size()));
      append(static_cast<std::uint32_t>(font.FamilyKind()));
      append(static_cast<std::uint32_t>(font.Weight()));
      append(static_cast<std::uint32_t>(font.Slant()));
      append(static_cast<std::uint32_t>(PackColor(run.style.foreground)));
      append(static_cast<std::uint32_t>(run.style.decoration));
      append(static_cast<std::uint32_t>(PackColor(run.background.color)));
      append(static_cast<std::uint32_t>(PackColor(run.background.border_color)));
      append(std::bit_cast<std::uint32_t>(run.background.border_width));
      append(std::bit_cast<std::uint32_t>(run.background.corner_radius));
      append(std::bit_cast<std::uint32_t>(run.background.outset.left));
      append(std::bit_cast<std::uint32_t>(run.background.outset.top));
      append(std::bit_cast<std::uint32_t>(run.background.outset.right));
      append(std::bit_cast<std::uint32_t>(run.background.outset.bottom));
      const auto family = AndroidFontName(font);
      if (family.size() > static_cast<std::size_t>(std::numeric_limits<jint>::max())) {
        throw std::invalid_argument("HuxerUI Android font family exceeds the supported length");
      }
      append(static_cast<std::uint32_t>(family.size()));
      for (const char byte : family) {
        bytes.push_back(static_cast<std::byte>(static_cast<unsigned char>(byte)));
      }
    }
  }
  return android::BytesToJavaByteArray(environment, bytes);
}

} // namespace huxerui::detail

extern "C" JNIEXPORT jbyteArray JNICALL
Java_org_huxerui_HuxerUIView_nativeFontBytes(JNIEnv* environment, jclass, jlong identity) {
  if (identity <= 0) return nullptr;
  try {
    const auto face = huxerui::detail::AndroidFontSource(static_cast<std::uint64_t>(identity));
    if (!face) return nullptr;
    return huxerui::android::BytesToJavaByteArray(environment, face->bytes).Release();
  } catch (const std::exception&) {
    return nullptr;
  }
}
