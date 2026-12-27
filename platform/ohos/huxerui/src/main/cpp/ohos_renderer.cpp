#include "ohos_renderer.h"

#include <native_drawing/drawing_bitmap.h>
#include <native_drawing/drawing_brush.h>
#include <native_drawing/drawing_canvas.h>
#include <native_drawing/drawing_filter.h>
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

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <numbers>
#include <stdexcept>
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

} // namespace

class OhosRenderer::ScenePainter {
  struct Part {
    // Ordinary and filter parts use command indices. Filter inputs and isolated groups refer to earlier
    // parts and enclosed parts respectively, with exclusive end indices.
    std::size_t first = 0;
    std::size_t end = 0;
    Rect bounds;
    const BackdropDraw* effect = nullptr;
    std::size_t input_end = 0;
    std::size_t group_end = 0;
    float opacity = 1.0F;
    std::unique_ptr<OH_Drawing_RecordCmd, decltype(&OH_Drawing_RecordCmdDestroy)> record{
        nullptr, OH_Drawing_RecordCmdDestroy};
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

    Rect PixelBounds(Rect rect) const;
    void Plan(std::size_t first, const std::vector<BackdropBatch>& batches, const BackdropReplayBounds& replay);
    void Replay(OH_Drawing_Canvas* canvas, Rect area, std::size_t first, std::size_t end, bool filters = true);
    void Record(std::size_t index);
    auto ReadBackdrop(OH_Drawing_Canvas* canvas, Rect area) const;
    void PaintPart(OH_Drawing_Canvas* canvas, std::size_t index, bool filters);
    void Filter(OH_Drawing_Canvas* canvas, const Part& part);
  };

public:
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
                    std::size_t first, std::size_t count, bool recording);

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
      const auto frame = buffer_texture ? buffer_texture->AcquireFrame() : gl_texture->AcquireFrame();
      if (frame) {
        draw_frame(*frame, frame->pixelmap_.get());
      }
      return;
    }
    const auto* texture = dynamic_cast<const ohos::PixelTexture*>(command.texture.get());
    if (!texture) {
      throw std::logic_error("HuxerUI expected a HarmonyOS external texture");
    }
    if (const auto frame = texture->AcquireFrame()) {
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
                                       float scale, std::size_t first, std::size_t count, bool recording) {
  if (!scene.root || count == 0) return;
  if (RenderSceneHasBackdrop(scene.root)) {
    BackdropReplayBounds replay;
    const auto batches = PlanBackdropBatches(*scene.root, first, count, 1.0F / scale, &replay);
    if (!batches.empty()) {
      const Rect viewport{0, 0, static_cast<float>(OH_Drawing_CanvasGetWidth(canvas)),
                          static_cast<float>(OH_Drawing_CanvasGetHeight(canvas))};
      Backdrops backdrops{renderer, *scene.root, scale, viewport, recording, {}, {}};
      backdrops.Plan(first, batches, replay);
      backdrops.Replay(canvas, viewport, 0, backdrops.parts.size());
      return;
    }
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
  const auto flush = [&] {
    // The tree walk includes other slices. The last ordinary command in this slice is the replay limit.
    const auto end = std::min(cursor, first + replay.ordinary.size());
    Rect bounds;
    for (auto i = start; i < end; ++i) {
      include(bounds, replay.ordinary[i - first].bounds);
    }
    if (!bounds.IsEmpty()) parts.push_back({start, end, bounds});
    start = std::max(first, cursor);
  };
  const auto visit = [&](const Drawing& drawing) {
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
        start = cursor + 1;
        if (++draw == batches[batch].size()) {
          ++batch;
          draw = 0;
        }
      }
      ++cursor;
    }
  };
  const auto node = [&](auto&& self, const RenderNode& current, Transform2D parent) -> void {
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
    visit(current.content);
    const auto children = ComposeTransform(transform, current.children_transform);
    for (const auto* child : current.children) self(self, *child, children);
    visit(current.foreground);
    if (isolated) {
      flush();
      parts[index].group_end = parts.size();
    }
  };
  node(node, root, {});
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
    ScenePainter(renderer, canvas, part.first, part.end, this, &part).Draw(root);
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

void OhosRenderer::Paint(OH_Drawing_Canvas* canvas, const RenderScene& scene, float scale) {
  PaintSlice(canvas, scene, scale, 0, std::numeric_limits<std::size_t>::max());
}

void OhosRenderer::PaintSlice(OH_Drawing_Canvas* canvas, const RenderScene& scene, float scale,
                              std::size_t first_command, std::size_t command_count) {
  ScenePainter::Paint(*this, canvas, scene, scale, first_command, command_count, true);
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
  OH_Drawing_CanvasClear(canvas.get(), 0);
  // Bitmap canvases cannot play nested RecordCmds. Use the same plan with immediate drawing instead.
  ScenePainter::Paint(*this, canvas.get(), frame.scene, scale, 0, std::numeric_limits<std::size_t>::max(), false);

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
