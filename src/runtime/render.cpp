#include "mounted_node_internal.h"
#include "transition_internal.h"
#include "internal_access.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <optional>
#include <numeric>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "components/indication_internal.h"
#include "graphics/external_texture_internal.h"
#include "graphics/paint_internal.h"
#include "profiling_internal.h"
#include "text/text_internal.h"

namespace huxerui::detail {

Transform2D ResolveLocalTransform(const NodePresentation& presentation) {
  auto transform = presentation.local_transform;
  transform.translate_x += presentation.keyboard_translation.x;
  transform.translate_y += presentation.keyboard_translation.y;
  return transform;
}

namespace {

constexpr Rect fragment_source_bounds{-1.0e10F, -1.0e10F, 2.0e10F, 2.0e10F};

} // namespace

RenderClip InternalAccess::RenderClipShape(const ClipShape& shape) {
  return std::visit([](const auto& value) -> RenderClip {
    if constexpr (std::same_as<std::decay_t<decltype(value)>, ClipShape::RectangleData>) {
      return PushClipCommand{value.bounds, value.radius};
    } else {
      return PushPathClipCommand{value.path, value.fill_rule};
    }
  }, shape.data_);
}

MountedNode& ChildInPaintOrder(const MountedNode& node, std::size_t index) {
  return *node.children[node.child_paint_order.empty() ? index : node.child_paint_order[index]];
}

void FragmentRenderGroup::Clear() {
  roots.clear();
  nodes.clear();
  source_ids.clear();
}

void FragmentRenderGroup::Update(
    std::span<const RenderNode* const> sources, std::span<const TransitionFragment> fragments
) {
  if (fragments.empty()) {
    Clear();
    roots.assign(sources.begin(), sources.end());
    return;
  }
  for (const RenderNode* source : sources) {
    if (RenderSceneHasPlatformViews(source)) {
      throw std::logic_error("HuxerUI fragment sources cannot contain PlatformViews");
    }
  }

  // Instance identities use a separate range from mounted nodes, frozen scenes, and scene wrappers.
  static std::atomic<std::uint64_t> next_identity{0xC000000000000000ULL};
  std::size_t used = 0;
  const auto acquire = [&](std::uint64_t source_id) -> RenderNode& {
    if (used == nodes.size()) {
      nodes.push_back(std::make_unique<RenderNode>());
      source_ids.push_back(0);
    }
    RenderNode& node = *nodes[used];
    if (node.id == 0 || source_ids[used] != source_id) {
      node = {};
      node.id = next_identity.fetch_add(1, std::memory_order_relaxed);
      source_ids[used] = source_id;
    }
    ++used;
    return node;
  };
  const auto copy = [&](auto&& self, const RenderNode& source_node) -> const RenderNode* {
    RenderNode& node = acquire(source_node.id);
    if (node.content.Revision() != source_node.content.Revision()) { node.content = source_node.content; }
    if (node.foreground.Revision() != source_node.foreground.Revision()) { node.foreground = source_node.foreground; }
    node.offset = source_node.offset;
    node.transform = source_node.transform;
    node.children_transform = source_node.children_transform;
    node.child_clips = source_node.child_clips;
    node.opacity = source_node.opacity;
    node.visible = source_node.visible;
    node.revision = source_node.revision;
    node.children.clear();
    for (const RenderNode* child : source_node.children) {
      if (child) { node.children.push_back(self(self, *child)); }
    }
    return &node;
  };
  roots.clear();
  for (const TransitionFragment& fragment : fragments) {
    RenderNode& wrapper = acquire(0);
    wrapper.transform = fragment.transform;
    wrapper.opacity = fragment.opacity;
    wrapper.child_clips = {InternalAccess::RenderClipShape(fragment.source_clip)};
    wrapper.visible = fragment.opacity > 0.0F;
    wrapper.children.clear();
    ++wrapper.revision;
    for (const RenderNode* root : sources) {
      if (root) { wrapper.children.push_back(copy(copy, *root)); }
    }
    roots.push_back(&wrapper);
  }
  nodes.resize(used);
  source_ids.resize(used);
}

Drawing FrozenScene::CopyDrawing(const Drawing& source) {
  Drawing copy;
  copy.commands_ = source.commands_;
  copy.bounds_ = source.bounds_;
  copy.revision_ = source.revision_;
  copy.has_external_texture_commands_ = source.has_external_texture_commands_;
  copy.has_backdrop_commands_ = source.has_backdrop_commands_;
  std::erase_if(copy.commands_, [](const PaintCommand& command) {
    return std::holds_alternative<PlacePlatformViewCommand>(command);
  });
  return copy;
}

namespace {

RenderNode* FreezeRenderNode(const RenderNode& source, FrozenScene& scene, std::atomic<std::uint64_t>& next_identity) {
  auto frozen = std::make_unique<RenderNode>();
  RenderNode* const result = frozen.get();
  frozen->id = next_identity.fetch_sub(1, std::memory_order_relaxed);
  frozen->offset = source.offset;
  frozen->transform = source.transform;
  frozen->opacity = source.opacity;
  frozen->child_clips = source.child_clips;
  frozen->children_transform = source.children_transform;
  frozen->content = FrozenScene::CopyDrawing(source.content);
  frozen->foreground = FrozenScene::CopyDrawing(source.foreground);
  frozen->visible = source.visible;
  frozen->revision = source.revision;
  scene.nodes.push_back(std::move(frozen));
  result->children.reserve(source.children.size());
  for (const RenderNode* child : source.children) {
    if (child != nullptr) {
      result->children.push_back(FreezeRenderNode(*child, scene, next_identity));
    }
  }
  return result;
}

bool RenderNodeHasPlatformViews(const RenderNode& node) {
  const auto drawing_has_platform_view = [](const Drawing& drawing) {
    return std::any_of(drawing.Commands().begin(), drawing.Commands().end(), [](const PaintCommand& command) {
      return std::holds_alternative<PlacePlatformViewCommand>(command);
    });
  };
  if (drawing_has_platform_view(node.content) || drawing_has_platform_view(node.foreground)) {
    return true;
  }
  return std::any_of(node.children.begin(), node.children.end(), [](const RenderNode* child) {
    return child != nullptr && RenderNodeHasPlatformViews(*child);
  });
}

float AlignOffset(float available, float extent, HorizontalAlignment alignment) noexcept {
  if (alignment == HorizontalAlignment::End) {
    return available - extent;
  }
  return alignment == HorizontalAlignment::Center ? (available - extent) * 0.5F : 0.0F;
}

float AlignOffset(float available, float extent, VerticalAlignment alignment) noexcept {
  if (alignment == VerticalAlignment::End) {
    return available - extent;
  }
  return alignment == VerticalAlignment::Center ? (available - extent) * 0.5F : 0.0F;
}

void PaintImage(const ImageProperties& properties, PaintContext& context, Rect content,
                std::optional<Color> vector_tint, float opacity = 1.0F) {
  const Size intrinsic = properties.IntrinsicSize();
  if (intrinsic.width <= 0.0F || intrinsic.height <= 0.0F || content.IsEmpty()) {
    return;
  }
  const auto draw = [&](Rect source, Rect destination) {
    std::visit(
        [&](const auto& asset) {
          using Asset = std::decay_t<decltype(asset)>;
          if constexpr (std::same_as<Asset, ImageAsset> || std::same_as<Asset, Bitmap> ||
                        std::same_as<Asset, std::shared_ptr<ExternalTexture>>) {
            context.DrawImageRect(asset, source, destination, properties.sampling, opacity);
          } else if constexpr (std::same_as<Asset, VectorAsset>) {
            context.DrawImageRect(asset, source, destination, vector_tint, opacity);
          } else {
            throw std::logic_error("HuxerUI unresolved image resource reached retained paint recording");
          }
        },
        properties.source
    );
  };
  const Rect full_source{0.0F, 0.0F, intrinsic.width, intrinsic.height};
  if (properties.fit == ImageFit::Fill) {
    draw(full_source, content);
    return;
  }
  if (properties.fit == ImageFit::Cover) {
    const float scale = std::max(content.width / intrinsic.width, content.height / intrinsic.height);
    // Reversing a rounded scale can exceed an intrinsic extent by one ULP.
    const Size source_size{
        std::min(intrinsic.width, content.width / scale),
        std::min(intrinsic.height, content.height / scale),
    };
    Rect source{
        AlignOffset(intrinsic.width, source_size.width, properties.horizontal_alignment),
        AlignOffset(intrinsic.height, source_size.height, properties.vertical_alignment),
        source_size.width,
        source_size.height,
    };
    // End alignment can round offset + extent past the intrinsic bounds.
    source.width = std::min(source.width, intrinsic.width - source.x);
    source.height = std::min(source.height, intrinsic.height - source.y);
    draw(source, content);
    return;
  }
  float scale = 1.0F;
  if (properties.fit == ImageFit::Contain || properties.fit == ImageFit::ScaleDown) {
    scale = std::min(content.width / intrinsic.width, content.height / intrinsic.height);
    if (properties.fit == ImageFit::ScaleDown) {
      scale = std::min(1.0F, scale);
    }
  }
  const Size destination_size{intrinsic.width * scale, intrinsic.height * scale};
  const Rect destination{
      content.x + AlignOffset(content.width, destination_size.width, properties.horizontal_alignment),
      content.y + AlignOffset(content.height, destination_size.height, properties.vertical_alignment),
      destination_size.width,
      destination_size.height,
  };
  draw(full_source, destination);
}

void PaintImage(const MountedNode& node, PaintContext& context) {
  PaintImage(node.image_properties, context, node.ContentBounds(),
             node.resolved_foreground ? node.resolved_foreground : node.image_properties.tint);
}

void PaintLabelContent(const MountedNode& node, PaintContext& context, const TextStyle& text_style) {
  const LabelContentMetrics metrics = node.LayoutValueOr<LabelContentMetrics>({});
  const Rect content = node.ContentBounds();
  const float icon_width = std::min(std::max(0.0F, metrics.icon_size.width), content.width);
  const float icon_height = std::min(std::max(0.0F, metrics.icon_size.height), content.height);
  const bool show_label = metrics.show_label && !node.text.PlainText().empty();
  const auto cached = node.layout_cache.find(typeid(LabelLayoutCache));
  const auto* layout = cached == node.layout_cache.end() ? nullptr : std::any_cast<LabelLayoutCache>(&cached->second);
  const Size measured_text = show_label && layout != nullptr ? layout->text.size : Size{};
  const float spacing = show_label && icon_width > 0.0F ? std::max(0.0F, metrics.icon_spacing) : 0.0F;
  const float available_text_width = std::max(0.0F, content.width - icon_width - spacing);
  const float text_width = std::min(measured_text.width, available_text_width);
  const float group_width = icon_width + spacing + text_width;
  const float leading = content.x + std::max(0.0F, (content.width - group_width) * 0.5F);
  const Rect icon_bounds{
      leading,
      content.y + std::max(0.0F, (content.height - icon_height) * 0.5F),
      icon_width,
      icon_height,
  };
  PaintImage(node.image_properties, context, icon_bounds, text_style.foreground);
  if (!show_label || text_width <= 0.0F) {
    return;
  }
  context.DrawText({leading + icon_width + spacing, content.y, text_width, content.height}, node.text, text_style,
                   node.properties.text_layout_options);
}

} // namespace

Rect RenderClipBounds(const RenderClip& clip) {
  return std::visit(
      [](const auto& command) -> Rect {
        using Command = std::decay_t<decltype(command)>;
        if constexpr (std::is_same_v<Command, PushClipCommand>) {
          return command.rect;
        } else {
          return command.path.Bounds();
        }
      },
      clip
  );
}

std::vector<RenderClip> ResolveChildClips(const MountedNode& node) {
  std::vector<RenderClip> clips;
  clips.reserve(node.presentation.children_clips.size());
  for (const ClipShape& shape : node.presentation.children_clips) {
    clips.push_back(InternalAccess::RenderClipShape(shape));
  }
  if (node.properties.clip_children) {
    const CornerRadii corner_radii = NormalizeCornerRadii(node.bounds, node.resolved_surface.corner_radii);
    clips.emplace_back(PushClipCommand{node.bounds, corner_radii});
  }
  if (IsScrollContainer(node)) {
    const Rect bounds = node.ContentBounds();
    clips.emplace_back(PushClipCommand{bounds, 0.0F});
  }
  return clips;
}

Transform2D ResolveChildrenTransform(const MountedNode& node) {
  Point translation;
  if (const auto& scroll = node.scroll_state) {
    for (Axis axis : scroll->Axes()) {
      const float content_offset = node.kind == NodeKind::ScrollView ? scroll->Offset(axis) : 0.0F;
      float& component = axis == Axis::Vertical ? translation.y : translation.x;
      component = -content_offset - scroll->Motion(axis).overscroll_offset;
    }
  }
  const Transform2D scroll_transform = TranslationTransform(translation);
  return ComposeTransform(node.presentation.children_transform, scroll_transform);
}

namespace {

std::optional<Rect> UnionBounds(std::optional<Rect> left, Rect right) {
  if (right.IsEmpty()) {
    return left;
  }
  if (!left.has_value() || left->IsEmpty()) {
    return right;
  }
  const float min_x = std::min(left->x, right.x);
  const float min_y = std::min(left->y, right.y);
  const float max_x = std::max(left->x + left->width, right.x + right.width);
  const float max_y = std::max(left->y + left->height, right.y + right.height);
  return Rect{
      min_x,
      min_y,
      max_x - min_x,
      max_y - min_y,
  };
}

std::optional<Rect> ClipBounds(std::optional<Rect> bounds, const std::optional<Rect>& clip) {
  if (!bounds.has_value() || !clip.has_value()) {
    return bounds;
  }
  const Rect intersection = bounds->Intersection(*clip);
  return intersection.IsEmpty() ? std::nullopt : std::optional<Rect>{intersection};
}

std::optional<Rect> ResolveClip(const std::optional<Rect>& inherited_clip, const Transform2D& world_transform,
                                const std::vector<RenderClip>& local_clips) {
  std::optional<Rect> resolved = inherited_clip;
  for (const RenderClip& local_clip : local_clips) {
    const Rect world_clip = TransformBounds(world_transform, RenderClipBounds(local_clip));
    resolved = resolved.has_value() ? resolved->Intersection(world_clip) : world_clip;
  }
  return resolved;
}

struct BackdropRead {
  Rect sample;
  Rect output;
};

void SnapshotPaintReads(const Drawing& drawing, const Transform2D& world_transform,
                        const std::optional<Rect>& world_clip, std::vector<ExternalTextureUseSnapshot>& textures,
                        std::vector<BackdropRead>& backdrops) {
  if (!drawing.HasExternalTextureCommands() && !BackdropAccess::HasCommands(drawing)) {
    return;
  }
  Transform2D transform = world_transform;
  std::optional<Rect> clip = world_clip;
  std::vector<Transform2D> transforms;
  std::vector<std::optional<Rect>> clips;
  for (const PaintCommand& command : drawing.Commands()) {
    std::visit(
        [&](const auto& value) {
          using Command = std::decay_t<decltype(value)>;
          if constexpr (std::same_as<Command, DrawExternalTextureCommand>) {
            Rect bounds = TransformBounds(transform, value.destination);
            if (clip.has_value()) {
              bounds = bounds.Intersection(*clip);
            }
            if (!bounds.IsEmpty()) {
              textures.push_back({value.texture, value.texture->Revision(), bounds});
            }
          } else if constexpr (std::same_as<Command, DrawBackdropCommand>) {
            Rect output = TransformBounds(transform, value.rect);
            if (clip.has_value()) {
              output = output.Intersection(*clip);
            }
            if (!output.IsEmpty()) {
              backdrops.push_back({TransformBounds(transform, BackdropAccess::SampleBounds(value)), output});
            }
          } else if constexpr (std::same_as<Command, PushTransformCommand>) {
            transforms.push_back(transform);
            transform = ComposeTransform(transform, value.transform);
          } else if constexpr (std::same_as<Command, PopTransformCommand>) {
            transform = transforms.back();
            transforms.pop_back();
          } else if constexpr (std::same_as<Command, PushClipCommand>) {
            clips.push_back(clip);
            const Rect bounds = TransformBounds(transform, value.rect);
            clip = clip.has_value() ? clip->Intersection(bounds) : std::optional<Rect>{bounds};
          } else if constexpr (std::same_as<Command, PushPathClipCommand>) {
            clips.push_back(clip);
            const Rect bounds = TransformBounds(transform, value.path.Bounds());
            clip = clip.has_value() ? clip->Intersection(bounds) : std::optional<Rect>{bounds};
          } else if constexpr (std::same_as<Command, PopClipCommand>) {
            clip = clips.back();
            clips.pop_back();
          }
        },
        command
    );
  }
}

std::optional<Rect> SnapshotRenderNode(const RenderNode& node, const Transform2D& inherited_transform,
                                       const std::optional<Rect>& inherited_clip, RenderDamageSnapshot& snapshot,
                                       std::vector<BackdropRead>& backdrops) {
  RenderNodeSnapshot node_snapshot;
  node_snapshot.content_revision = node.content.Revision();
  node_snapshot.foreground_revision = node.foreground.Revision();
  node_snapshot.visible = node.visible;
  node_snapshot.opacity = node.opacity;
  node_snapshot.child_clips = node.child_clips;

  node_snapshot.children.reserve(node.children.size());
  for (const RenderNode* child : node.children) {
    if (child != nullptr) {
      node_snapshot.children.push_back(child->id);
    }
  }

  const Transform2D local_transform = ComposeTransform(TranslationTransform(node.offset), node.transform);
  node_snapshot.world_transform = ComposeTransform(inherited_transform, local_transform);
  node_snapshot.world_children_transform = ComposeTransform(node_snapshot.world_transform, node.children_transform);
  node_snapshot.world_clip = inherited_clip;
  if (!node.visible) {
    snapshot.insert_or_assign(node.id, std::move(node_snapshot));
    return std::nullopt;
  }

  SnapshotPaintReads(node.content, node_snapshot.world_transform, node_snapshot.world_clip,
                     node_snapshot.external_textures, backdrops);

  std::optional<Rect> own_bounds;
  own_bounds = UnionBounds(std::move(own_bounds), node.content.Bounds());
  own_bounds = UnionBounds(std::move(own_bounds), node.foreground.Bounds());
  if (own_bounds.has_value()) {
    own_bounds = TransformBounds(node_snapshot.world_transform, *own_bounds);
    own_bounds = ClipBounds(std::move(own_bounds), node_snapshot.world_clip);
  }
  if (own_bounds.has_value()) {
    node_snapshot.own_bounds = *own_bounds;
    node_snapshot.has_own_bounds = true;
  }

  node_snapshot.world_child_clip = ResolveClip(inherited_clip, node_snapshot.world_transform, node.child_clips);
  std::optional<Rect> subtree_bounds = own_bounds;
  for (const RenderNode* child : node.children) {
    if (child == nullptr) {
      continue;
    }
    const std::optional<Rect> child_bounds = SnapshotRenderNode(
        *child, node_snapshot.world_children_transform, node_snapshot.world_child_clip, snapshot, backdrops
    );
    if (child_bounds.has_value()) {
      subtree_bounds = UnionBounds(std::move(subtree_bounds), *child_bounds);
    }
  }
  SnapshotPaintReads(node.foreground, node_snapshot.world_transform, node_snapshot.world_clip,
                     node_snapshot.external_textures, backdrops);
  if (subtree_bounds.has_value()) {
    node_snapshot.subtree_bounds = *subtree_bounds;
    node_snapshot.has_subtree_bounds = true;
  }
  snapshot.insert_or_assign(node.id, std::move(node_snapshot));
  return subtree_bounds;
}

bool TouchesOrIntersects(Rect left, Rect right) {
  return left.x <= right.x + right.width && left.x + left.width >= right.x && left.y <= right.y + right.height &&
         left.y + left.height >= right.y;
}

void AddDamageRect(DamageRegion& damage, Rect rect, Rect viewport) {
  if (!std::isfinite(rect.x) || !std::isfinite(rect.y) || !std::isfinite(rect.width) || !std::isfinite(rect.height)) {
    damage.full = true;
    damage.rects = {viewport};
    return;
  }
  rect = rect.Intersection(viewport);
  if (rect.IsEmpty()) {
    return;
  }

  for (std::size_t index = 0; index < damage.rects.size();) {
    if (!TouchesOrIntersects(damage.rects[index], rect)) {
      ++index;
      continue;
    }
    rect = *UnionBounds(damage.rects[index], rect);
    damage.rects.erase(damage.rects.begin() + static_cast<std::ptrdiff_t>(index));
    index = 0;
  }
  damage.rects.push_back(rect);
}

void AddSnapshotBounds(DamageRegion& damage, const RenderNodeSnapshot& snapshot, bool subtree, Rect viewport) {
  if (subtree ? snapshot.has_subtree_bounds : snapshot.has_own_bounds) {
    AddDamageRect(damage, subtree ? snapshot.subtree_bounds : snapshot.own_bounds, viewport);
  }
}

void AddExternalTextureDamage(DamageRegion& damage, const std::vector<ExternalTextureUseSnapshot>& previous,
                              const std::vector<ExternalTextureUseSnapshot>& current, Rect viewport) {
  if (previous.size() != current.size()) {
    for (const ExternalTextureUseSnapshot& texture : previous) {
      AddDamageRect(damage, texture.bounds, viewport);
    }
    for (const ExternalTextureUseSnapshot& texture : current) {
      AddDamageRect(damage, texture.bounds, viewport);
    }
    return;
  }
  for (std::size_t index = 0; index < current.size(); ++index) {
    const ExternalTextureUseSnapshot& before = previous[index];
    const ExternalTextureUseSnapshot& after = current[index];
    if (before.texture != after.texture || before.bounds != after.bounds) {
      AddDamageRect(damage, before.bounds, viewport);
      AddDamageRect(damage, after.bounds, viewport);
    } else if (before.revision != after.revision) {
      AddDamageRect(damage, after.bounds, viewport);
    }
  }
}

std::unordered_map<ExternalTexture*, std::shared_ptr<ExternalTexture>> ExternalTextures(
    const RenderDamageSnapshot& scene) {
  std::unordered_map<ExternalTexture*, std::shared_ptr<ExternalTexture>> textures;
  for (const auto& [id, node] : scene) {
    for (const ExternalTextureUseSnapshot& texture : node.external_textures) {
      textures.try_emplace(texture.texture.get(), texture.texture);
    }
  }
  return textures;
}

void UpdateExternalTextureActivity(const RenderDamageSnapshot& previous, const RenderDamageSnapshot& current,
                                   const std::shared_ptr<ExternalTextureFrameRequester>& texture_frame_requester) {
  const auto previous_textures = ExternalTextures(previous);
  const auto current_textures = ExternalTextures(current);
  for (const auto& [identity, texture] : previous_textures) {
    if (!current_textures.contains(identity)) {
      texture_frame_requester->SetActive(texture, false);
    }
  }
  for (const auto& [identity, texture] : current_textures) {
    if (!previous_textures.contains(identity)) {
      texture_frame_requester->SetActive(texture, true);
    }
  }
}

bool CommonChildOrderChanged(const std::vector<std::uint64_t>& previous, const std::vector<std::uint64_t>& current) {
  if (previous == current) {
    return false;
  }
  const std::unordered_set<std::uint64_t> previous_ids(previous.begin(), previous.end());
  const std::unordered_set<std::uint64_t> current_ids(current.begin(), current.end());
  std::vector<std::uint64_t> previous_common;
  std::vector<std::uint64_t> current_common;
  previous_common.reserve(previous.size());
  current_common.reserve(current.size());
  for (std::uint64_t id : previous) {
    if (current_ids.contains(id)) {
      previous_common.push_back(id);
    }
  }
  for (std::uint64_t id : current) {
    if (previous_ids.contains(id)) {
      current_common.push_back(id);
    }
  }
  return previous_common != current_common;
}

void SortChildPaintOrder(MountedNode& node) {
  node.child_paint_order.clear();
  const auto less = [](const auto& first, const auto& second) {
    return first->presentation.z_index < second->presentation.z_index;
  };
  if (!std::is_sorted(node.children.begin(), node.children.end(), less)) {
    node.child_paint_order.resize(node.children.size());
    std::iota(node.child_paint_order.begin(), node.child_paint_order.end(), std::size_t{0});
    std::stable_sort(
        node.child_paint_order.begin(), node.child_paint_order.end(), [&](std::size_t first, std::size_t second) {
          return less(node.children[first], node.children[second]);
        }
    );
  }
}

struct ForegroundContext {
  std::optional<Color> normal;
  std::optional<Color> indication;
};

ForegroundContext ResolveForeground(MountedNode& node, ForegroundContext inherited) {
  const bool has_foreground = node.surface_indication && HasIndicationForeground(*node.surface_indication);
  const auto* layer = has_foreground ? ActiveIndicationLayer(*node.surface_indication, node.interaction) : nullptr;
  const auto local = layer ? layer->foreground : std::nullopt;
  // An independent activation target starts its own feedback while keeping the ordinary inherited color.
  if (has_foreground || (inherited.indication &&
      (!node.interaction.enabled || node.activation || HasEventBinding<ViewEvents::Click>(node.event_bindings)))) {
    inherited.indication = local;
  }
  auto color = local;
  if (node.properties.inherit_foreground && !color) {
    color = inherited.indication ? inherited.indication : inherited.normal;
  }
  if (color && node.text.PlainText().empty() && !node.image_properties.IsVector()) {
    color.reset();
  }
  if (node.resolved_foreground != color) {
    node.resolved_foreground = color;
    node.content_paint_dirty = true;
  }
  if (node.properties.foreground) {
    inherited.normal = node.properties.foreground;
  }
  return inherited;
}

void ResolvePresentationTreeImpl(MountedNode& node, const Transform2D& inherited_transform, float inherited_opacity,
                                 ForegroundContext inherited_foreground, const std::optional<Rect>& keyboard) {
  SortChildPaintOrder(node);
  node.presentation.keyboard_translation = {};
  const Transform2D node_transform =
      ComposeTransform(TranslationTransform(node.layout_offset), node.presentation.local_transform);
  node.presentation.resolved_transform = ComposeTransform(inherited_transform, node_transform);
  if (!node.participates_in_layout) {
    node.presentation.render_opacity = 0.0F;
    node.presentation.resolved_opacity = 0.0F;
    return;
  }
  if (keyboard && node.properties.avoid_keyboard_gap) {
    const Rect bounds = node.PresentationBounds();
    const float target_bottom = keyboard->y - *node.properties.avoid_keyboard_gap;
    if (!bounds.IsEmpty() && bounds.x < keyboard->x + keyboard->width && bounds.x + bounds.width > keyboard->x &&
        bounds.y < keyboard->y + keyboard->height && bounds.y + bounds.height > target_bottom) {
      const float lift = std::min(bounds.y + bounds.height - target_bottom, std::max(0.0F, bounds.y));
      // Convert the window-space displacement to the parent's axes before appending it to the local transform.
      auto parent_axes = inherited_transform;
      parent_axes.translate_x = 0.0F;
      parent_axes.translate_y = 0.0F;
      if (const auto translation = parent_axes.Inverse({0.0F, -lift})) {
        node.presentation.keyboard_translation = *translation;
        node.presentation.resolved_transform.translate_y -= lift;
      }
    }
  }
  if (node.view_handle) {
    // A geometry pass can realize additional virtual items after interaction was refreshed.
    node.PublishViewBinding();
    node.view_handle->geometry = ViewHandleGeometry{node.PresentationBounds(), node.presentation.resolved_transform};
  }
  // render_opacity is emitted as this node's group opacity. resolved_opacity is the inherited product used for
  // visibility and descendant geometry without baking ancestor opacity into retained paint commands.
  float render_opacity = std::clamp(node.presentation.local_opacity, 0.0F, 1.0F);
  // Apply disabled opacity only when entering a disabled subtree; descendants inherit the result without multiplying
  // the same disabled state again.
  if (node.applies_disabled_appearance) {
    render_opacity *= node.properties.disabled_opacity;
  }
  node.presentation.render_opacity = render_opacity;
  node.presentation.resolved_opacity = inherited_opacity * render_opacity;
  const Transform2D children_transform =
      ComposeTransform(node.presentation.resolved_transform, ResolveChildrenTransform(node));
  // Shared transitions can record subtrees before the final scene walk.
  const ForegroundContext foreground = ResolveForeground(node, inherited_foreground);
  for (auto& child : node.children) {
    ResolvePresentationTreeImpl(*child, children_transform, node.presentation.resolved_opacity, foreground, keyboard);
  }
}

void PaintNodeExtensionsBehindContent(MountedNode& node, PaintContext& context) {
  for (const auto& entry : node.extensions) {
    if (entry.extension) {
      entry.extension->PaintBehindContent(node, context);
    }
  }
}

void PaintNodeExtensionsAboveContent(MountedNode& node, PaintContext& context) {
  for (const auto& entry : node.extensions) {
    if (entry.extension) {
      entry.extension->PaintAboveContent(node, context);
    }
  }
}

void PaintFocusRing(const MountedNode& node, PaintContext& context) {
  const FocusRing& ring = node.properties.focus_ring;
  if (!node.interaction.enabled || !node.interaction.focus_visible || ring.width <= 0.0F) {
    return;
  }
  const Rect frame = node.indication_bounds_override.value_or(node.bounds);
  const float width = std::max(0.0F, ring.width);
  const float outset = std::max(0.0F, ring.offset) + width;
  CornerRadii radii = node.resolved_surface.corner_radii;
  radii.top_left += outset;
  radii.top_right += outset;
  radii.bottom_right += outset;
  radii.bottom_left += outset;
  context.DrawBorder(
      {
          frame.x - outset,
          frame.y - outset,
          frame.width + outset * 2.0F,
          frame.height + outset * 2.0F,
      },
      ring.color, StrokeStyle{.width = width}, radii);
}

void HideRenderTree(MountedNode& node) {
  node.presentation.children_fragments.clear();
  RenderNode& render_node = node.render_node;
  // Non-participating subtrees keep their retained RenderNode links so existing invisible PlatformView placements can
  // preserve native instances. Rebuild those links only after mounted child structure changes.
  if (!node.fragment_render_group && !node.render_structure_dirty && !render_node.visible) {
    return;
  }
  std::vector<const RenderNode*> children;
  children.reserve(node.children.size());
  for (auto& child : node.children) {
    HideRenderTree(*child);
    children.push_back(&child->render_node);
  }
  node.fragment_render_group.reset();
  bool changed = false;
  if (render_node.id != node.identity) {
    render_node.id = node.identity;
    changed = true;
  }
  if (render_node.opacity != 0.0F) {
    render_node.opacity = 0.0F;
    changed = true;
  }
  if (render_node.children != children) {
    render_node.children = std::move(children);
    changed = true;
  }
  if (render_node.visible) {
    render_node.visible = false;
    changed = true;
  }
  if (changed) {
    ++render_node.revision;
  }
  node.render_structure_dirty = false;
}

enum class PaintPhase { Content, Foreground };

void RecordOriginal(MountedNode& node, PaintPhase phase, Drawing& drawing) {
  if (phase == PaintPhase::Content) {
    HUXERUI_PROFILE_SCOPE(profile_content, PaintContent, node.identity);
    HUXERUI_PROFILE_COUNT(PaintRecords);
    const Rect bounds = node.bounds;
    const Rect canvas_bounds = node.kind == NodeKind::Canvas
                                   ? Rect{
                                         0.0F,
                                         0.0F,
                                         std::max(0.0F, bounds.width - node.resolved_padding.Horizontal()),
                                         std::max(0.0F, bounds.height - node.resolved_padding.Vertical()),
                                     }
                                   : bounds;
    PaintContext content = InternalAccess::CreatePaintContext(
        drawing, canvas_bounds,
        node.kind == NodeKind::Canvas ? node.properties.text_layout_options.shaping.locale : std::string{}
    );
    std::optional<VisualFill> background = node.properties.background;
    TextStyle text_style = node.properties.text_style;
    const auto* disabled = node.DisabledSurface();
    if (disabled && disabled->background) {
      background = disabled->background;
    }
    if (disabled && disabled->foreground) {
      text_style.foreground = *disabled->foreground;
    }
    if (node.resolved_foreground) {
      text_style.foreground = *node.resolved_foreground;
    }
    const CornerRadii& radii = node.resolved_surface.corner_radii;
    const std::optional<Shadow>& shadow = node.resolved_surface.shadow;
    if (shadow && shadow->color.alpha > 0.0F) {
      content.DrawShadow(bounds, shadow->color, shadow->offset, shadow->blur_radius, shadow->spread, radii);
    }
    const auto* layer = node.surface_indication ? ActiveIndicationLayer(*node.surface_indication, node.interaction)
                                                : nullptr;
    const auto& backdrop = disabled && disabled->backdrop ? disabled->backdrop
                           : layer && layer->backdrop ? layer->backdrop : node.properties.backdrop;
    if (backdrop) {
      content.DrawBackdrop(bounds, *backdrop, radii);
    }
    if (background.has_value()) {
      PaintVisualFill(content, node.kind == NodeKind::Divider ? node.ContentBounds() : bounds, *background, radii);
    }
    PaintNodeExtensionsBehindContent(node, content);
    if (node.kind == NodeKind::Text) {
      if (node.image_properties.HasValue() || node.layout_values.contains(typeid(LabelContentMetrics))) {
        PaintLabelContent(node, content, text_style);
      } else if (const auto& paragraph = node.cached_paragraph_layout;
                 paragraph && node.ui_window != nullptr &&
                 paragraph->CanDraw(*node.ui_window, node.ContentBounds().width, node.text, text_style,
                                    node.properties.text_layout_options)) {
        paragraph->Draw(*node.ui_window, content, node.ContentBounds(), node.text, text_style,
                        node.properties.text_layout_options.vertical_align);
      } else {
        if (node.cached_paragraph_layout && !node.cached_paragraph_layout->HasOverflowPolicy()) {
          node.cached_paragraph_layout.reset();
        }
        content.DrawText(node.ContentBounds(), node.text, text_style, node.properties.text_layout_options);
      }
    } else if (node.kind == NodeKind::Button || node.kind == NodeKind::Chip || node.kind == NodeKind::IconButton) {
      if (node.image_properties.HasValue()) {
        PaintLabelContent(node, content, text_style);
      } else {
        content.DrawText(bounds, node.text, text_style, node.properties.text_layout_options);
      }
    } else if ((node.kind == NodeKind::Checkbox || node.kind == NodeKind::RadioButton ||
                node.kind == NodeKind::Switch) &&
               !node.text.PlainText().empty()) {
      content.DrawText(ResolveToggleLabelBounds(node), node.text, text_style, node.properties.text_layout_options);
    } else if (node.kind == NodeKind::Image) {
      PaintImage(node, content);
    } else if (node.kind == NodeKind::PlatformView) {
      InternalAccess::PaintPlatformView(node, content);
    } else if (node.kind == NodeKind::Canvas && node.canvas_painter) {
      const Point content_origin{node.resolved_padding.left, node.resolved_padding.top};
      if (content_origin != Point{}) {
        content.PushTransform(TranslationTransform(content_origin));
      }
      node.canvas_painter(content, {canvas_bounds.width, canvas_bounds.height});
      if (content_origin != Point{}) {
        content.PopTransform();
      }
    }
    content.Finish();
  } else {
    HUXERUI_PROFILE_SCOPE(profile_foreground, PaintForeground, node.identity);
    HUXERUI_PROFILE_COUNT(PaintRecords);
    const Rect bounds = node.bounds;
    PaintContext foreground{drawing, bounds};
    if (const std::optional<Border>& border = node.resolved_surface.border) {
      PaintSurfaceBorder(foreground, bounds, *border, node.resolved_surface.corner_radii);
    }
    PaintNodeExtensionsAboveContent(node, foreground);
    PaintFocusRing(node, foreground);
    foreground.Finish();
  }
}

struct PaintInterceptor {
  MountedNode* root = nullptr;
  NodeExtension* extension = nullptr;
};

} // namespace

// A clean original stays in the scene until the callback releases its borrowed references. Otherwise record the
// replacement directly into the scene and use the same scratch slot for an original only if it is requested.
struct PaintInterception {
  struct Phase {
    PaintPhase phase;
    Drawing& output;
    bool original_in_output;
    std::optional<Drawing> scratch{};
    std::optional<PaintContext> painter{};

    bool IsOriginal(const Drawing& drawing) const {
      return original_in_output ? &output == &drawing : scratch && &*scratch == &drawing;
    }

    const Drawing& Original(MountedNode& node) {
      if (original_in_output) return output;
      if (!scratch) RecordOriginal(node, phase, scratch.emplace());
      return *scratch;
    }
  };

  MountedNode& node;
  const ViewNode& root;
  bool source_dirty;
  Phase content;
  Phase foreground;
  bool subtree = false;
  bool reuse_output = false;

  PaintContext& Replace(Phase& phase, bool replace_subtree = false) {
    if (reuse_output || (replace_subtree != subtree && (content.painter || foreground.painter))) {
      throw std::logic_error("HuxerUI cannot combine incompatible paint replacements");
    }
    subtree = replace_subtree;
    if (!phase.painter) {
      phase.painter.emplace(phase.original_in_output ? phase.scratch.emplace() : phase.output, node.bounds);
    }
    return *phase.painter;
  }

  void Commit(Phase& phase) {
    if (phase.painter) {
      phase.painter->Finish();
      if (!phase.original_in_output) return;
    } else if (subtree) {
      if (phase.output.Commands().empty()) return;
      phase.scratch.emplace();
    } else if (phase.original_in_output) {
      return;
    } else if (!phase.scratch) {
      RecordOriginal(node, phase.phase, phase.output);
      return;
    }
    // Damage and fragment instances compare the revision of the published drawing, even across source switches.
    phase.scratch->revision_ = phase.output.Revision() + 1;
    phase.output = std::move(*phase.scratch);
  }

  static void Record(MountedNode& node, PaintInterceptor selected) {
    static std::atomic<std::uint64_t> next_id{1};
    auto& extension = *selected.extension;
    if (!extension.interceptor_id_) extension.interceptor_id_ = next_id.fetch_add(1, std::memory_order_relaxed);
    if (!node.paint_interception_cache) node.paint_interception_cache = std::make_unique<PaintInterceptionCache>();
    auto& previous = *node.paint_interception_cache;
    const auto& root = *selected.root;
    // Movement and animation can change the replacement while the target's original local geometry remains reusable.
    const bool source_dirty = previous.interceptor_id != extension.interceptor_id_ || node.content_paint_dirty ||
                              node.foreground_paint_dirty;
    if (!source_dirty && previous.interceptor_revision == extension.interceptor_revision_ &&
        previous.root_bounds == root.bounds && previous.root_to_window == root.presentation.resolved_transform &&
        previous.target_to_window == node.presentation.resolved_transform) {
      return;
    }

    auto& output = node.render_node;
    PaintInterception paint{
        node, root, source_dirty,
        {PaintPhase::Content, output.content, !previous.content_replaced && !node.content_paint_dirty},
        {PaintPhase::Foreground, output.foreground, !previous.foreground_replaced && !node.foreground_paint_dirty},
    };
    // An exception during recording must never leave a partially written output eligible for reuse.
    node.content_paint_dirty = node.foreground_paint_dirty = true;
    PaintInterceptContext context{paint};
    extension.InterceptPaint(node, context);
    if (!paint.reuse_output) {
      const auto content_revision = output.content.Revision();
      const auto foreground_revision = output.foreground.Revision();
      paint.Commit(paint.content);
      paint.Commit(paint.foreground);
      if (output.content.Revision() != content_revision || output.foreground.Revision() != foreground_revision) {
        ++output.revision;
      }
      previous.content_replaced = paint.content.painter.has_value();
      // Subtree replacement occupies the content slot and suppresses the original foreground.
      previous.foreground_replaced = paint.subtree || paint.foreground.painter.has_value();
      previous.subtree_replaced = paint.subtree;
    }
    previous.interceptor_id = extension.interceptor_id_;
    previous.interceptor_revision = extension.interceptor_revision_;
    previous.root_to_window = root.presentation.resolved_transform;
    previous.root_bounds = root.bounds;
    previous.target_to_window = node.presentation.resolved_transform;
    node.content_paint_dirty = node.foreground_paint_dirty = false;
  }
};

namespace {

// The last local declaration wins for this node. Only a subtree declaration changes what children inherit.
PaintInterceptor SelectInterceptor(MountedNode& node, PaintInterceptor& inherited) {
  PaintInterceptor selected = inherited;
  for (const auto& entry : node.extensions) {
    const auto scope = entry.extension->PaintInterceptScope();
    if (scope == NodeExtension::PaintScope::None) continue;
    selected = {&node, entry.extension.get()};
    if (scope == NodeExtension::PaintScope::Subtree) inherited = selected;
  }
  return selected;
}

PaintInterceptor RecordNodePaint(MountedNode& node, PaintInterceptor inherited) {
  if (const auto selected = SelectInterceptor(node, inherited); selected.extension) {
    PaintInterception::Record(node, selected);
    return inherited;
  }

  if (node.paint_interception_cache) {
    node.content_paint_dirty |= node.paint_interception_cache->content_replaced;
    node.foreground_paint_dirty |= node.paint_interception_cache->foreground_replaced;
    node.paint_interception_cache.reset();
  }
  if (node.content_paint_dirty || node.foreground_paint_dirty) {
    if (node.content_paint_dirty) RecordOriginal(node, PaintPhase::Content, node.render_node.content);
    if (node.foreground_paint_dirty) RecordOriginal(node, PaintPhase::Foreground, node.render_node.foreground);
    node.content_paint_dirty = node.foreground_paint_dirty = false;
    ++node.render_node.revision;
  }
  return inherited;
}

void PaintNodeWithinClip(MountedNode& node, const Rect& clip, const RenderNode* extra_child,
                         ForegroundContext inherited_foreground, PaintInterceptor inherited) {
  HUXERUI_PROFILE_COMPONENT(node);
  RenderNode& render_node = node.render_node;
  const Transform2D local_transform = ResolveLocalTransform(node.presentation);
  const Transform2D children_transform = ResolveChildrenTransform(node);
  const Transform2D& transform = node.presentation.resolved_transform;
  const float opacity = node.presentation.resolved_opacity;

  Rect child_clip = clip;
  std::vector<RenderClip> child_clips = ResolveChildClips(node);
  for (const RenderClip& render_clip : child_clips) {
    child_clip = child_clip.Intersection(TransformBounds(transform, RenderClipBounds(render_clip)));
  }
  if (!node.presentation.children_fragments.empty()) {
    // Record complete sources: a fragment can bring previously culled content back into the viewport.
    child_clip = fragment_source_bounds;
  }

  const ForegroundContext foreground = ResolveForeground(node, inherited_foreground);
  const auto interceptor = RecordNodePaint(node, inherited);
  const bool subtree_replaced = node.paint_interception_cache && node.paint_interception_cache->subtree_replaced;
  bool changed = false;

  std::optional<Rect> own_paint_bounds;
  own_paint_bounds = UnionBounds(std::move(own_paint_bounds), render_node.content.Bounds());
  own_paint_bounds = UnionBounds(std::move(own_paint_bounds), render_node.foreground.Bounds());
  const bool own_visible =
      opacity > 0.0F && own_paint_bounds.has_value() && TransformBounds(transform, *own_paint_bounds).Intersects(clip);

  bool descendants_need_link_reset = false;
  std::vector<const RenderNode*> children;
  if (!subtree_replaced) children.reserve(node.children.size());
  for (std::size_t index = 0; index < node.children.size(); ++index) {
    MountedNode& child = ChildInPaintOrder(node, index);
    if (subtree_replaced) {
      HideRenderTree(child);
      continue;
    }
    if (child.participates_in_layout) {
      PaintNodeWithinClip(child, child_clip, nullptr, foreground, interceptor);
    } else {
      HideRenderTree(child);
    }
    descendants_need_link_reset = descendants_need_link_reset || child.render_structure_dirty;
    children.push_back(&child.render_node);
  }
  if (!subtree_replaced && !node.presentation.children_fragments.empty()) {
    if (!node.fragment_render_group) { node.fragment_render_group = std::make_unique<FragmentRenderGroup>(); }
    node.fragment_render_group->Update(children, node.presentation.children_fragments);
    children = node.fragment_render_group->roots;
  } else {
    node.fragment_render_group.reset();
  }
  if (!subtree_replaced && node.presentation.overlay) { children.push_back(node.presentation.overlay); }
  if (extra_child != nullptr) {
    children.push_back(extra_child);
  }
  const bool visible = !node.presentation.suppress_render &&
      (own_visible || std::any_of(children.begin(), children.end(), [](const RenderNode* child) {
        return child != nullptr && child->visible;
      }));

  if (render_node.id != node.identity) {
    render_node.id = node.identity;
    changed = true;
  }
  if (render_node.offset != node.layout_offset) {
    render_node.offset = node.layout_offset;
    changed = true;
  }
  if (render_node.transform != local_transform) {
    render_node.transform = local_transform;
    changed = true;
  }
  if (render_node.opacity != node.presentation.render_opacity) {
    render_node.opacity = node.presentation.render_opacity;
    changed = true;
  }
  if (render_node.child_clips != child_clips) {
    render_node.child_clips = std::move(child_clips);
    changed = true;
  }
  if (render_node.children_transform != children_transform) {
    render_node.children_transform = children_transform;
    changed = true;
  }
  if (render_node.children != children) {
    render_node.children = std::move(children);
    changed = true;
  }
  if (render_node.visible != visible) {
    render_node.visible = visible;
    changed = true;
  }
  if (changed) {
    ++render_node.revision;
  }
  // Hidden ancestors must still reach fragment instances once to reconnect mounted links and release the caches.
  node.render_structure_dirty = node.fragment_render_group || descendants_need_link_reset;
}

} // namespace

void PaintVisualFill(PaintContext& context, Rect bounds, const VisualFill& fill, CornerRadii corner_radii,
                     float opacity) {
  opacity = std::clamp(opacity, 0.0F, 1.0F);
  if (opacity <= 0.0F || bounds.IsEmpty()) {
    return;
  }
  std::visit(
      [&](const auto& value) {
        using Value = std::decay_t<decltype(value)>;
        if constexpr (std::same_as<Value, Brush>) {
          context.DrawRect(bounds, detail::ModulateBrush(value, {}, opacity), corner_radii);
        } else {
          ImageProperties properties;
          properties.fit = value.fit;
          properties.horizontal_alignment = value.horizontal_alignment;
          properties.vertical_alignment = value.vertical_alignment;
          properties.sampling = value.sampling;
          properties.tint = value.tint;
          const float image_opacity = opacity * std::clamp(value.opacity, 0.0F, 1.0F);
          std::visit(
              [&](const auto& source) {
                using Source = std::decay_t<decltype(source)>;
                if constexpr (std::same_as<Source, ImageResource>) {
                  throw std::logic_error("HuxerUI unresolved image fill resource reached retained paint recording");
                } else {
                  properties.source = source;
                }
              },
              value.source
          );
          if (image_opacity <= 0.0F || !properties.HasValue()) {
            return;
          }
          context.PushClip(bounds, corner_radii);
          PaintImage(properties, context, bounds, properties.tint, image_opacity);
          context.PopClip();
        }
      },
      fill.Get()
  );
}

void PaintSurfaceBorder(PaintContext& context, Rect bounds, const Border& border, CornerRadii corner_radii) {
  if (!border.IsVisible() || bounds.IsEmpty()) {
    return;
  }
  if (border.IsUniform()) {
    if (border.widths.top > 0.0F) {
      context.DrawBorder(bounds, border.color, StrokeStyle{.width = border.widths.top}, corner_radii);
    }
    return;
  }
  const float top = std::max(0.0F, border.widths.top);
  const float right = std::max(0.0F, border.widths.right);
  const float bottom = std::max(0.0F, border.widths.bottom);
  const float left = std::max(0.0F, border.widths.left);
  const CornerRadii outer = NormalizeCornerRadii(bounds, corner_radii);
  const bool has_radii = outer != CornerRadii{};
  const float inner_width = bounds.width - left - right;
  const float inner_height = bounds.height - top - bottom;
  if (inner_width <= 0.0F || inner_height <= 0.0F) {
    context.DrawRect(bounds, border.color, outer);
    return;
  }
  const int active_edges =
      (top > 0.0F ? 1 : 0) + (right > 0.0F ? 1 : 0) + (bottom > 0.0F ? 1 : 0) + (left > 0.0F ? 1 : 0);
  if (active_edges == 1) {
    if (has_radii) {
      context.PushClip(bounds, outer);
    }
    if (top > 0.0F) {
      context.DrawRect({bounds.x, bounds.y, bounds.width, std::min(top, bounds.height)}, border.color);
    } else if (right > 0.0F) {
      const float w = std::min(right, bounds.width);
      context.DrawRect({bounds.x + bounds.width - w, bounds.y, w, bounds.height}, border.color);
    } else if (bottom > 0.0F) {
      const float h = std::min(bottom, bounds.height);
      context.DrawRect({bounds.x, bounds.y + bounds.height - h, bounds.width, h}, border.color);
    } else {
      context.DrawRect({bounds.x, bounds.y, std::min(left, bounds.width), bounds.height}, border.color);
    }
    if (has_radii) {
      context.PopClip();
    }
    return;
  }
  const Rect inner{bounds.x + left, bounds.y + top, inner_width, inner_height};
  const CornerRadii inner_radii{
      (left > 0.0F && top > 0.0F) ? std::max(0.0F, outer.top_left - std::max(left, top)) : 0.0F,
      (right > 0.0F && top > 0.0F) ? std::max(0.0F, outer.top_right - std::max(right, top)) : 0.0F,
      (right > 0.0F && bottom > 0.0F) ? std::max(0.0F, outer.bottom_right - std::max(right, bottom)) : 0.0F,
      (left > 0.0F && bottom > 0.0F) ? std::max(0.0F, outer.bottom_left - std::max(left, bottom)) : 0.0F,
  };
  Path ring = Path::RoundedRect(inner, inner_radii);
  ring.MoveTo({bounds.x, bounds.y})
      .LineTo({bounds.x + bounds.width, bounds.y})
      .LineTo({bounds.x + bounds.width, bounds.y + bounds.height})
      .LineTo({bounds.x, bounds.y + bounds.height})
      .Close();
  if (has_radii) {
    context.PushClip(bounds, outer);
  }
  context.FillPath(std::move(ring), border.color, PathFillRule::EvenOdd);
  if (has_radii) {
    context.PopClip();
  }
}

std::shared_ptr<FrozenScene> FreezeRenderScene(const RenderNode* root) {
  auto frozen = std::make_shared<FrozenScene>();
  if (root == nullptr) {
    return frozen;
  }
  static std::atomic<std::uint64_t> next_identity{0xEFFFFFFFFFFFFFFFULL};
  frozen->root = FreezeRenderNode(*root, *frozen, next_identity);
  return frozen;
}

std::shared_ptr<FrozenScene> CaptureRenderSubtree(MountedNode& source, bool record) {
  static std::atomic<std::uint64_t> next_identity{0xD000000000000000ULL};
  auto scene = std::make_shared<FrozenScene>();
  bool supported = true;
  // A shared marker can start below an interceptor, before the main scene has been recorded.
  PaintInterceptor inherited;
  std::vector<MountedNode*> path;
  auto* window_root = const_cast<MountedNode*>(InternalAccess::MountedRoot(*source.ui_window));
  if (window_root && FindNodePath(*window_root, source.identity, path)) {
    for (auto* ancestor : path) {
      if (ancestor == &source) break;
      if (record) {
        const auto selected = SelectInterceptor(*ancestor, inherited);
        if (!selected.extension) continue;
        PaintInterception::Record(*ancestor, selected);
      }
      if (ancestor->paint_interception_cache && ancestor->paint_interception_cache->subtree_replaced) return nullptr;
    }
  }
  const auto capture = [&](auto&& self, MountedNode& node, bool root, PaintInterceptor active) -> const RenderNode* {
    HUXERUI_PROFILE_COMPONENT(node);
    if (!node.participates_in_layout) { return nullptr; }
    if (node.kind == NodeKind::PlatformView || !node.presentation.children_fragments.empty()) {
      supported = false;
      return nullptr;
    }
    if (record) active = RecordNodePaint(node, active);
    if (node.render_node.content.HasExternalTextureCommands() || node.render_node.foreground.HasExternalTextureCommands()) {
      supported = false;
      return nullptr;
    }
    auto copy = std::make_unique<RenderNode>();
    RenderNode& result = *copy;
    result.id = next_identity.fetch_add(1, std::memory_order_relaxed);
    result.offset = root ? Point{} : node.layout_offset;
    result.transform = root ? Transform2D{} : ResolveLocalTransform(node.presentation);
    result.opacity = root ? 1.0F : node.presentation.render_opacity;
    result.child_clips = ResolveChildClips(node);
    result.children_transform = ResolveChildrenTransform(node);
    result.content = node.render_node.content;
    result.foreground = node.render_node.foreground;
    scene->nodes.push_back(std::move(copy));
    if (!node.paint_interception_cache || !node.paint_interception_cache->subtree_replaced) {
      for (std::size_t index = 0; index < node.children.size(); ++index) {
        if (const auto* child = self(self, ChildInPaintOrder(node, index), false, active)) {
          result.children.push_back(child);
        }
      }
    }
    result.visible = result.opacity > 0.0F && (!result.content.Bounds().IsEmpty() || !result.foreground.Bounds().IsEmpty() ||
        std::any_of(result.children.begin(), result.children.end(), [](const RenderNode* child) { return child->visible; }));
    return &result;
  };
  scene->root = capture(capture, source, true, inherited);
  return supported && scene->root && scene->root->visible ? scene : nullptr;
}

bool RenderSceneHasPlatformViews(const RenderNode* root) {
  return root != nullptr && RenderNodeHasPlatformViews(*root);
}

void ResolvePresentationTree(MountedNode& node, const std::optional<Rect>& keyboard_bounds) {
  ResolvePresentationTreeImpl(node, Transform2D{}, 1.0F, {}, keyboard_bounds);
}

void UpdateRenderScene(MountedNode& node, Rect clip, const RenderNode* overlay) {
  PaintNodeWithinClip(node, clip, overlay, {}, {});
}

Rect OpacityGroupBounds(const RenderNode& group) {
  if (!group.visible || group.opacity <= 0.0F) return {};

  std::optional<Rect> bounds;
  for (const RenderNode* child : group.children) {
    if (!child) continue;
    const Rect local = OpacityGroupBounds(*child);
    if (local.IsEmpty()) continue;
    const auto transform = ComposeTransform(TranslationTransform(child->offset), child->transform);
    bounds = UnionBounds(bounds, TransformBounds(ComposeTransform(group.children_transform, transform), local));
  }
  // Child clips apply after mapping children into the group, but never clip its own paint.
  if (bounds) {
    for (const auto& clip : group.child_clips) {
      *bounds = bounds->Intersection(RenderClipBounds(clip));
    }
  }
  bounds = UnionBounds(bounds, group.content.Bounds());
  return UnionBounds(bounds, group.foreground.Bounds()).value_or(Rect{});
}

bool RenderSceneHasBackdrop(const RenderNode* root) {
  if (root == nullptr || !root->visible || root->opacity <= 0.0F) {
    return false;
  }
  return BackdropAccess::HasCommands(root->content) || BackdropAccess::HasCommands(root->foreground) ||
         std::ranges::any_of(root->children, RenderSceneHasBackdrop);
}

std::vector<BackdropBatch> PlanBackdropBatches(
    const RenderNode& root, std::size_t first, std::size_t count, float pixel_padding, BackdropReplayBounds* replay) {
  struct RoundedClipStack {
    std::array<BackdropRoundedClip, 2> items{};
    std::uint8_t count = 0;
  };

  struct Planner {
    std::size_t first;
    std::size_t count;
    float padding;
    BackdropReplayBounds* replay;
    std::size_t cursor = 0;
    std::vector<BackdropBatch> batches;
    std::vector<Rect> writes;
    Rect capture;
    double capture_area = 0.0;
    bool leading = true;

    static bool IsAxisAligned(Transform2D transform) {
      return transform.m12 == 0.0F && transform.m21 == 0.0F;
    }

    static bool IsUniformPositiveAxisAligned(Transform2D transform) {
      return transform.m11 > 0.0F && transform.m11 == transform.m22 && IsAxisAligned(transform);
    }

    static bool IsRectangular(const PushClipCommand& clip, Transform2D transform) {
      return clip.corner_radii == CornerRadii{} && IsAxisAligned(transform);
    }

    static bool IsRectangular(const PushPathClipCommand&, Transform2D) {
      return false;
    }

    bool TryAddRoundedClip(const PushClipCommand& clip, Transform2D transform, RoundedClipStack& rounded_clips) const {
      if (!clip.corner_radii.IsUniform() || clip.corner_radii.top_left <= 0.0F ||
          !IsUniformPositiveAxisAligned(transform) || rounded_clips.count >= rounded_clips.items.size()) {
        return false;
      }
      const Rect world = TransformBounds(transform, clip.rect);
      const float max_radius = 0.5F * std::min(world.width, world.height);
      if (max_radius <= 0.0F) {
        return true;
      }
      if (replay != nullptr) {
        const float radius = std::min(clip.corner_radii.top_left * transform.m11, max_radius);
        rounded_clips.items[rounded_clips.count] = {world, radius};
      }
      ++rounded_clips.count;
      return true;
    }

    bool TryAddRoundedClip(const PushPathClipCommand&, Transform2D, RoundedClipStack&) const {
      return false;
    }

    static std::size_t CountSubtreeBackdrops(const RenderNode& node, std::size_t limit = 2) {
      if (!node.visible || node.opacity <= 0.0F) {
        return 0;
      }
      std::size_t total = 0;
      const auto count_drawing = [&](const Drawing& drawing) {
        if (!BackdropAccess::HasCommands(drawing)) {
          return;
        }
        for (const auto& command : drawing.Commands()) {
          if (std::holds_alternative<DrawBackdropCommand>(command) && ++total >= limit) {
            return;
          }
        }
      };
      count_drawing(node.content);
      if (total >= limit) {
        return total;
      }
      for (const RenderNode* child : node.children) {
        if (child != nullptr) {
          total += CountSubtreeBackdrops(*child, limit - total);
          if (total >= limit) {
            return total;
          }
        }
      }
      count_drawing(node.foreground);
      return total;
    }

    static double Area(Rect rect) {
      return static_cast<double>(rect.width) * rect.height;
    }

    void Barrier() {
      capture = {};
      capture_area = 0.0;
      writes.clear();
    }

    void Add(const DrawBackdropCommand& command, std::size_t index, Transform2D transform,
             const std::optional<Rect>& clip, bool complex_clip_or_isolated, float opacity,
             const RoundedClipStack& rounded_clips) {
      Rect output = TransformBounds(transform, command.rect);
      if (clip) output = output.Intersection(*clip);
      if (output.IsEmpty() || !InverseTransform(transform)) {
        return;
      }
      const Rect sample = TransformBounds(transform, BackdropAccess::SampleBounds(command));
      const Rect read{sample.x - padding, sample.y - padding, sample.width + 2.0F * padding,
                      sample.height + 2.0F * padding};
      Rect united = read;
      bool compatible = !capture.IsEmpty() && batches.back().size() < 64;
      if (compatible) {
        const BackdropDraw& anchor = batches.back().front();
        const auto& settings = BackdropAccess::Sampling(command.filter);
        const auto* shader = BackdropAccess::Shader(command.filter);
        const auto* anchor_shader = BackdropAccess::Shader(anchor.command->filter);
        united = *UnionBounds(capture, read);
        const auto& initial = anchor.transform;
        const bool same_scale = settings.blur_sigma == 0.0F ||
            (initial.m11 == transform.m11 && initial.m12 == transform.m12 &&
             initial.m21 == transform.m21 && initial.m22 == transform.m22);
        // The batch captures at its first draw. If intervening paint touches a later read, start a new capture.
        // Limit the union area to avoid capturing mostly empty space between widely separated draws.
        compatible = anchor.opacity == 1.0F && opacity == 1.0F &&
            (shader == nullptr) == (anchor_shader == nullptr) && (!shader || *shader == *anchor_shader) &&
            settings.blur_sigma == BackdropAccess::Sampling(anchor.command->filter).blur_sigma && same_scale &&
            Area(united) <= (capture_area + Area(read)) * 2.0 &&
            std::ranges::none_of(writes, [&](Rect write) { return TouchesOrIntersects(write, read); });
      }
      if (!compatible) {
        Barrier();
        batches.emplace_back();
        united = read;
      }
      batches.back().push_back({index, &command, transform, clip, complex_clip_or_isolated, opacity,
                                rounded_clips.items, rounded_clips.count});
      capture = united;
      capture_area += Area(read);
      Write(output);
    }

    void Write(Rect rect) {
      if (!capture.IsEmpty() && !rect.IsEmpty()) {
        writes.push_back({rect.x - padding, rect.y - padding, rect.width + 2.0F * padding,
                          rect.height + 2.0F * padding});
      }
    }

    void VisitDrawing(const Drawing& drawing, Transform2D transform, std::optional<Rect> clip, bool isolated,
                      bool complex_clip, float opacity, bool in_opacity_group, RoundedClipStack rounded_clips) {
      const Rect drawing_bounds = TransformBounds(transform, drawing.Bounds());
      struct SavedClip {
        std::optional<Rect> clip;
        bool complex = false;
        std::uint8_t rounded_count = 0;
      };
      std::vector<Transform2D> transforms;
      std::vector<SavedClip> clips;
      for (const auto& command : drawing.Commands()) {
        if (std::holds_alternative<PlacePlatformViewCommand>(command)) {
          leading = false;
          Barrier();
          continue;
        }
        const std::size_t index = cursor++;
        const bool in_slice = index >= first && index - first < count;
        std::visit([&](const auto& value) {
          using Command = std::decay_t<decltype(value)>;
          if constexpr (std::same_as<Command, PushTransformCommand>) {
            transforms.push_back(transform);
            transform = ComposeTransform(transform, value.transform);
          } else if constexpr (std::same_as<Command, PopTransformCommand>) {
            transform = transforms.back();
            transforms.pop_back();
          } else if constexpr (std::same_as<Command, PushClipCommand> || std::same_as<Command, PushPathClipCommand>) {
            clips.push_back({clip, complex_clip, rounded_clips.count});
            if (!IsRectangular(value, transform) && !TryAddRoundedClip(value, transform, rounded_clips)) {
              complex_clip = true;
            }
            const Rect bounds = TransformBounds(transform, RenderClipBounds(value));
            clip = clip ? clip->Intersection(bounds) : bounds;
          } else if constexpr (std::same_as<Command, PopClipCommand>) {
            clip = clips.back().clip;
            complex_clip = clips.back().complex;
            rounded_clips.count = clips.back().rounded_count;
            clips.pop_back();
          } else if (in_slice) {
            if constexpr (std::same_as<Command, DrawBackdropCommand>) {
              leading = false;
              Add(value, index, transform, clip, isolated || complex_clip, opacity, rounded_clips);
            } else {
              Rect bounds = drawing_bounds;
              if constexpr (std::same_as<Command, DrawRectCommand> || std::same_as<Command, DrawTextCommand>) {
                bounds = TransformBounds(transform, value.rect);
              } else if constexpr (std::same_as<Command, DrawImageCommand>) {
                bounds = TransformBounds(transform, value.destination);
              }
              if (replay != nullptr) {
                // Use the recording's bounds for text, shadows, and other paint that can extend past its geometry.
                const Rect replay_bounds = std::same_as<Command, DrawRectCommand> ? bounds : drawing_bounds;
                const auto slot = index - first;
                if (replay->ordinary.size() <= slot) replay->ordinary.resize(slot + 1);
                replay->ordinary[slot] = {clip ? replay_bounds.Intersection(*clip) : replay_bounds, in_opacity_group};
                if constexpr (std::same_as<Command, DrawRectCommand>) {
                  const auto* color = std::get_if<Color>(&value.brush.Get());
                  leading = leading && replay->leading_fills.size() < 4 && !in_opacity_group && !complex_clip &&
                            rounded_clips.count == 0 && value.corner_radii == CornerRadii{} &&
                            IsAxisAligned(transform) && color && color->alpha == 1.0F;
                  if (leading) {
                    replay->leading_fills.push_back({index, replay->ordinary[slot].bounds, *color});
                  }
                } else {
                  leading = false;
                }
              }
              if constexpr (std::same_as<Command, DrawExternalTextureCommand>) {
                Barrier();
              } else {
                Write(clip ? bounds.Intersection(*clip) : bounds);
              }
            }
          }
        }, command);
      }
    }

    void Node(const RenderNode& node, Transform2D transform, const std::optional<Rect>& clip, bool isolated = false,
              bool complex_clip = false, float opacity = 1.0F, RoundedClipStack rounded_clips = {}) {
      if (!node.visible || node.opacity <= 0.0F || (cursor >= first && cursor - first >= count)) {
        return;
      }
      const float local_opacity = std::clamp(node.opacity, 0.0F, 1.0F);
      const auto first_batch = batches.size();
      if (local_opacity < 1.0F) {
        Barrier();
        // A translucent subtree with multiple backdrops or nested fractional opacity requires an isolated group target.
        if (opacity < 1.0F || CountSubtreeBackdrops(node, 2) > 1) {
          isolated = true;
        }
      }
      const float resolved_opacity = opacity * local_opacity;
      const bool in_opacity_group = isolated || resolved_opacity < 1.0F;
      transform = ComposeTransform(transform, ComposeTransform(TranslationTransform(node.offset), node.transform));
      VisitDrawing(node.content, transform, clip, isolated, complex_clip, resolved_opacity, in_opacity_group,
                   rounded_clips);
      const auto child_clip = ResolveClip(clip, transform, node.child_clips);
      bool complex_child_clip = complex_clip;
      auto child_rounded = rounded_clips;
      for (const RenderClip& local : node.child_clips) {
        std::visit([&](const auto& command) {
          if (!IsRectangular(command, transform) && !TryAddRoundedClip(command, transform, child_rounded)) {
            complex_child_clip = true;
          }
        }, local);
      }
      const auto child_transform = ComposeTransform(transform, node.children_transform);
      for (const RenderNode* child : node.children) {
        if (child != nullptr) {
          Node(*child, child_transform, child_clip, isolated, complex_child_clip, resolved_opacity, child_rounded);
        }
      }
      VisitDrawing(node.foreground, transform, clip, isolated, complex_clip, resolved_opacity, in_opacity_group,
                   rounded_clips);
      if (local_opacity < 1.0F) {
        for (auto index = first_batch; index < batches.size(); ++index) {
          batches[index].front().opacity_groups.push_back(&node);
        }
        Barrier();
      }
    }
  };

  if (replay != nullptr) *replay = {};
  Planner planner{first, count, pixel_padding, replay, 0, {}, {}, {}, 0.0, true};
  planner.Node(root, Transform2D{}, std::nullopt);
  return std::move(planner.batches);
}

std::optional<Rect> PlanBackdropRepaint(
    std::span<std::vector<BackdropBatch>> slice_batches, Rect dirty_bounds, Rect viewport, float scale) {
  const auto clear_all = [&] {
    for (auto& batches : slice_batches) {
      batches.clear();
    }
  };
  if (viewport.IsEmpty() || !(scale > 0.0F)) {
    clear_all();
    return std::nullopt;
  }
  const auto snap = [&](Rect rect) -> Rect {
    const Rect clamped = rect.Intersection(viewport);
    if (clamped.IsEmpty()) {
      return {};
    }
    const double left = std::floor(static_cast<double>(clamped.x) * scale) / scale;
    const double top = std::floor(static_cast<double>(clamped.y) * scale) / scale;
    const double right = std::ceil(static_cast<double>(clamped.x + clamped.width) * scale) / scale;
    const double bottom = std::ceil(static_cast<double>(clamped.y + clamped.height) * scale) / scale;
    return Rect{
        static_cast<float>(left),
        static_cast<float>(top),
        static_cast<float>(std::max(0.0, right - left)),
        static_cast<float>(std::max(0.0, bottom - top)),
    }.Intersection(viewport);
  };
  Rect required = snap(dirty_bounds);
  if (required.IsEmpty()) {
    clear_all();
    return std::nullopt;
  }

  struct BatchEnvelope {
    std::optional<Rect> output;
    std::optional<Rect> sample;
    bool active = false;
  };
  const float sample_padding = 2.0F / scale;
  std::vector<std::vector<BatchEnvelope>> envelopes(slice_batches.size());
  for (std::size_t s = 0; s < slice_batches.size(); ++s) {
    const auto& batches = slice_batches[s];
    envelopes[s].resize(batches.size());
    for (std::size_t b = 0; b < batches.size(); ++b) {
      BatchEnvelope& env = envelopes[s][b];
      for (const BackdropDraw& draw : batches[b]) {
        Rect output = TransformBounds(draw.transform, draw.command->rect);
        if (draw.clip) {
          output = output.Intersection(*draw.clip);
        }
        if (!output.IsEmpty()) {
          env.output = UnionBounds(env.output, output);
        }
        const Rect sample = TransformBounds(draw.transform, BackdropAccess::SampleBounds(*draw.command));
        if (!sample.IsEmpty()) {
          env.sample = UnionBounds(env.sample, Rect{
              sample.x - sample_padding, sample.y - sample_padding,
              sample.width + 2.0F * sample_padding, sample.height + 2.0F * sample_padding});
        }
      }
    }
  }

  bool any_active = false;
  bool changed = true;
  while (changed) {
    changed = false;
    for (std::size_t s = slice_batches.size(); s > 0; --s) {
      auto& slice_env = envelopes[s - 1];
      for (std::size_t b = slice_env.size(); b > 0; --b) {
        BatchEnvelope& env = slice_env[b - 1];
        if (!env.active && env.output.has_value() && TouchesOrIntersects(required, *env.output)) {
          env.active = true;
          any_active = true;
          changed = true;
          if (env.sample.has_value()) {
            const Rect next = snap(*UnionBounds(required, *env.sample));
            if (!next.IsEmpty()) {
              required = next;
            }
          }
        }
      }
    }
  }
  if (!any_active) {
    clear_all();
    return std::nullopt;
  }
  for (std::size_t s = 0; s < slice_batches.size(); ++s) {
    auto& batches = slice_batches[s];
    const auto& slice_env = envelopes[s];
    std::size_t write = 0;
    for (std::size_t b = 0; b < batches.size(); ++b) {
      if (slice_env[b].active) {
        if (write != b) {
          batches[write] = std::move(batches[b]);
        }
        ++write;
      }
    }
    batches.resize(write);
  }
  return required;
}

std::optional<Rect> PlanBackdropRepaint(
    std::vector<BackdropBatch>& batches, Rect dirty_bounds, Rect viewport, float scale) {
  return PlanBackdropRepaint(std::span<std::vector<BackdropBatch>>{&batches, 1}, dirty_bounds, viewport, scale);
}

Rect BackdropGroupBounds(const RenderNode& group, std::span<const BackdropBatch> remaining, float scale) {
  std::optional<Rect> bounds;
  for (const auto& batch : remaining) {
    // Group boundaries split batches, and a subtree's draws are contiguous even after damage pruning.
    const auto& draw = batch.front();
    if (std::ranges::find(draw.opacity_groups, &group) == draw.opacity_groups.end()) break;
    const auto transform = ComposeTransform(Transform2D{scale, 0, 0, scale, 0, 0}, draw.transform);
    bounds = UnionBounds(bounds, TransformBounds(transform, BackdropAccess::SampleBounds(*draw.command)));
  }
  if (!bounds) return {};
  const float left = std::floor(bounds->x) - 1.0F;
  const float top = std::floor(bounds->y) - 1.0F;
  return {left, top, std::ceil(bounds->x + bounds->width) + 1.0F - left,
          std::ceil(bounds->y + bounds->height) + 1.0F - top};
}

DamageRegion ComputeDamageRegion(
    const RenderNode* root,
    Size viewport,
    RenderDamageSnapshot& committed_scene,
    Size& committed_viewport,
    bool& has_committed_scene,
    const std::shared_ptr<ExternalTextureFrameRequester>& texture_frame_requester
) {
  const Rect viewport_bounds{
      0.0F,
      0.0F,
      viewport.width,
      viewport.height,
  };
  RenderDamageSnapshot current_scene;
  std::vector<BackdropRead> backdrops;
  if (root != nullptr) {
    SnapshotRenderNode(*root, Transform2D{}, std::nullopt, current_scene, backdrops);
  }

  DamageRegion damage;
  if (!has_committed_scene || committed_viewport != viewport) {
    damage.full = true;
    if (!viewport_bounds.IsEmpty()) {
      damage.rects.push_back(viewport_bounds);
    }
  } else {
    for (const auto& [id, current] : current_scene) {
      const auto previous_entry = committed_scene.find(id);
      if (previous_entry == committed_scene.end()) {
        AddSnapshotBounds(damage, current, true, viewport_bounds);
        continue;
      }

      const RenderNodeSnapshot& previous = previous_entry->second;
      const bool presentation_changed = current.visible != previous.visible || current.opacity != previous.opacity ||
                                        current.world_transform != previous.world_transform ||
                                        current.world_children_transform != previous.world_children_transform ||
                                        current.world_clip != previous.world_clip ||
                                        current.world_child_clip != previous.world_child_clip ||
                                        current.child_clips != previous.child_clips;
      if (presentation_changed || CommonChildOrderChanged(previous.children, current.children)) {
        // Presentation and ordering changes can move or recomposite descendant pixels, so both old and new subtree
        // bounds must be invalidated.
        AddSnapshotBounds(damage, previous, true, viewport_bounds);
        AddSnapshotBounds(damage, current, true, viewport_bounds);
      } else if (
          current.content_revision != previous.content_revision ||
          current.foreground_revision != previous.foreground_revision
      ) {
        // A rerecorded drawing affects this node's content or foreground only; unchanged descendants remain valid.
        AddSnapshotBounds(damage, previous, false, viewport_bounds);
        AddSnapshotBounds(damage, current, false, viewport_bounds);
      } else {
        AddExternalTextureDamage(damage, previous.external_textures, current.external_textures, viewport_bounds);
      }
    }

    for (const auto& [id, previous] : committed_scene) {
      if (!current_scene.contains(id)) {
        AddSnapshotBounds(damage, previous, true, viewport_bounds);
      }
    }
    // Earlier paint can invalidate a filter without rerecording it. Walk in paint order so its changed output
    // can also invalidate later filters in the same pass.
    for (const BackdropRead& backdrop : backdrops) {
      if (std::ranges::any_of(damage.rects, [&](Rect rect) { return TouchesOrIntersects(rect, backdrop.sample); })) {
        AddDamageRect(damage, backdrop.output, viewport_bounds);
      }
    }
  }

  UpdateExternalTextureActivity(committed_scene, current_scene, texture_frame_requester);
  committed_scene = std::move(current_scene);
  committed_viewport = viewport;
  has_committed_scene = true;
  return damage;
}

void DeactivateExternalTextures(
    RenderDamageSnapshot& committed_scene,
    const std::shared_ptr<ExternalTextureFrameRequester>& texture_frame_requester
) {
  for (const auto& [identity, texture] : ExternalTextures(committed_scene)) {
    texture_frame_requester->SetActive(texture, false);
  }
  committed_scene.clear();
}

} // namespace huxerui::detail

namespace huxerui {

const ViewNode& PaintInterceptContext::Root() const noexcept {
  return paint_.root;
}

bool PaintInterceptContext::IsSourceDirty() const noexcept {
  return paint_.source_dirty;
}

const Drawing& PaintInterceptContext::OriginalContent() {
  return paint_.content.Original(paint_.node);
}

const Drawing& PaintInterceptContext::OriginalForeground() {
  return paint_.foreground.Original(paint_.node);
}

std::vector<Rect> PaintInterceptContext::TextLineBounds(const Drawing& drawing, std::size_t command_index) {
  if ((!paint_.content.IsOriginal(drawing) && !paint_.foreground.IsOriginal(drawing)) ||
      command_index >= drawing.Commands().size()) {
    throw std::invalid_argument("HuxerUI text line bounds require a valid original drawing command");
  }
  const auto& command = drawing.Commands()[command_index];
  const auto* text = std::get_if<DrawTextCommand>(&command);
  if (!text) throw std::invalid_argument("HuxerUI text line bounds require a DrawTextCommand");
  if (text->rect.IsEmpty()) return {};

  const auto bounds = [&](std::span<const TextLineMetrics> lines, float height) {
    Point origin{text->rect.x + text->paragraph_offset.x, text->rect.y + text->paragraph_offset.y};
    const float extra = std::max(0.0F, text->rect.height - height);
    if (text->options.vertical_align == TextVerticalAlign::Center) {
      origin.y += extra * 0.5F;
    } else if (text->options.vertical_align == TextVerticalAlign::Bottom) {
      origin.y += extra;
    }
    std::vector<Rect> result;
    result.reserve(lines.size());
    for (const auto& line : lines) {
      const Rect& rect = line.bounds;
      result.push_back({rect.x + origin.x, rect.y + origin.y, rect.width, rect.height});
    }
    return result;
  };
  if (const auto* prepared = detail::InternalAccess::TextLayoutForPaint(drawing, command)) {
    return bounds(prepared->LineMetrics(), prepared->Measure().height);
  }
  const auto layout = paint_.node.ui_window->CreateTextLayout(text->text, text->style, text->rect.width, text->options);
  return bounds(layout.Lines(), layout.Metrics().size.height);
}

PaintContext& PaintInterceptContext::ReplaceContent() {
  return paint_.Replace(paint_.content);
}

PaintContext& PaintInterceptContext::ReplaceForeground() {
  return paint_.Replace(paint_.foreground);
}

PaintContext& PaintInterceptContext::ReplaceSubtree() {
  return paint_.Replace(paint_.content, true);
}

bool PaintInterceptContext::TryReuse() {
  if (paint_.content.painter || paint_.foreground.painter) {
    throw std::logic_error("HuxerUI cannot reuse intercepted paint after starting a replacement");
  }
  paint_.reuse_output = !paint_.source_dirty;
  return paint_.reuse_output;
}

} // namespace huxerui
