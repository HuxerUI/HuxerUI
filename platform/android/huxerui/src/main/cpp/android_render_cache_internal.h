#pragma once

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <list>
#include <optional>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

#include <huxerui/render_scene.h>

#include "graphics/geometry_internal.h"
#include "graphics/paint_internal.h"
#include "graphics/path_internal.h"
#include "internal_access.h"

namespace huxerui::detail {

struct AndroidBackdropCaptureRect {
  int left = 0;
  int top = 0;
  int width = 0;
  int height = 0;

  bool Empty() const noexcept {
    return width <= 0 || height <= 0;
  }
};

inline AndroidBackdropCaptureRect ComputeAndroidBackdropCaptureRect(
    const BackdropBatch& batch, int viewport_width, int viewport_height, float scale
) noexcept {
  if (viewport_width <= 0 || viewport_height <= 0 || !std::isfinite(scale) || scale <= 0.0F || batch.empty()) {
    return {};
  }
  const Transform2D to_pixels{scale, 0.0F, 0.0F, scale, 0.0F, 0.0F};
  int left = viewport_width;
  int top = viewport_height;
  int right = 0;
  int bottom = 0;
  const auto clamp_pixel = [](double value, int limit) {
    return static_cast<int>(std::clamp(value, 0.0, static_cast<double>(limit)));
  };
  for (const auto& draw : batch) {
    const Transform2D transform = ComposeTransform(to_pixels, draw.transform);
    const Rect read = TransformBounds(transform, BackdropAccess::SampleBounds(*draw.command));
    left = std::min(left, clamp_pixel(std::floor(read.x) - 1.0, viewport_width));
    top = std::min(top, clamp_pixel(std::floor(read.y) - 1.0, viewport_height));
    right = std::max(right, clamp_pixel(std::ceil(read.x + read.width) + 1.0, viewport_width));
    bottom = std::max(bottom, clamp_pixel(std::ceil(read.y + read.height) + 1.0, viewport_height));
  }
  if (right <= left || bottom <= top) {
    return {};
  }
  return {left, top, right - left, bottom - top};
}

struct AndroidRenderNodeBounds {
  int left = 0;
  int top = 0;
  int right = 0;
  int bottom = 0;

  bool Empty() const noexcept {
    return right <= left || bottom <= top;
  }
};

inline Rect UnionAndroidBounds(Rect first, Rect second) noexcept {
  if (first.IsEmpty()) {
    return second;
  }
  if (second.IsEmpty()) {
    return first;
  }
  const float left = std::min(first.x, second.x);
  const float top = std::min(first.y, second.y);
  const float right = std::max(first.x + first.width, second.x + second.width);
  const float bottom = std::max(first.y + first.height, second.y + second.height);
  return {left, top, right - left, bottom - top};
}

inline AndroidRenderNodeBounds QuantizeAndroidRenderNodeBounds(Rect rect) noexcept {
  if (rect.IsEmpty() || !std::isfinite(rect.x) || !std::isfinite(rect.y) || !std::isfinite(rect.width) ||
      !std::isfinite(rect.height)) {
    return {};
  }
  const double raw_left = std::floor(static_cast<double>(rect.x)) - 1.0;
  const double raw_top = std::floor(static_cast<double>(rect.y)) - 1.0;
  const double raw_right = std::ceil(static_cast<double>(rect.x) + static_cast<double>(rect.width)) + 1.0;
  const double raw_bottom = std::ceil(static_cast<double>(rect.y) + static_cast<double>(rect.height)) + 1.0;
  constexpr double kMaxCoord = 1048576.0;
  if (!std::isfinite(raw_left) || !std::isfinite(raw_top) || !std::isfinite(raw_right) || !std::isfinite(raw_bottom) ||
      raw_left < -kMaxCoord || raw_top < -kMaxCoord || raw_right > kMaxCoord || raw_bottom > kMaxCoord) {
    return {};
  }
  const int left = static_cast<int>(raw_left);
  const int top = static_cast<int>(raw_top);
  const int right = static_cast<int>(raw_right);
  const int bottom = static_cast<int>(raw_bottom);
  if (right <= left || bottom <= top) {
    return {};
  }
  return {left, top, right, bottom};
}

struct AndroidRenderSubtreePlan {
  bool cacheable = false;
  std::uint64_t hash_hi = 0;
  std::uint64_t hash_lo = 0;
  std::uint32_t visible_children = 0;
  std::size_t first_command = 0;
  std::size_t end_command = 0;
  std::size_t next_sibling_plan = 0;
  Rect bounds;
};

inline bool AndroidDrawingIsCacheable(const Drawing& drawing) noexcept {
  if (drawing.Commands().empty()) {
    return true;
  }
  if (drawing.Revision() == 0 || drawing.HasExternalTextureCommands() || BackdropAccess::HasCommands(drawing)) {
    return false;
  }
  return std::ranges::none_of(drawing.Commands(), [](const PaintCommand& command) {
    return std::holds_alternative<PlacePlatformViewCommand>(command);
  });
}

inline std::size_t AndroidRasterCommandCount(const Drawing& drawing) noexcept {
  std::size_t count = 0;
  for (const PaintCommand& command : drawing.Commands()) {
    if (!std::holds_alternative<PlacePlatformViewCommand>(command)) {
      ++count;
    }
  }
  return count;
}

inline void PrepareAndroidSubtreePlans(const RenderNode& root, std::vector<AndroidRenderSubtreePlan>& plans) {
  struct Fingerprint128 {
    std::uint64_t hi = 0x9e3779b97f4a7c15ULL;
    std::uint64_t lo = 0xbf58476d1ce4e5b9ULL;

    static std::uint64_t SplitMix64(std::uint64_t x) noexcept {
      x += 0x9e3779b97f4a7c15ULL;
      x = (x ^ (x >> 30U)) * 0xbf58476d1ce4e5b9ULL;
      x = (x ^ (x >> 27U)) * 0x94d049bb133111ebULL;
      return x ^ (x >> 31U);
    }

    static std::uint32_t FloatBits(float value) noexcept {
      return std::bit_cast<std::uint32_t>(value == 0.0F ? 0.0F : value);
    }

    void Mix(std::uint64_t value) noexcept {
      hi = SplitMix64(hi ^ value);
      lo = SplitMix64(lo ^ (value * 0x94d049bb133111ebULL + 0x517cc1b727220a95ULL));
    }

    void MixFloat(float value) noexcept {
      Mix(FloatBits(value));
    }

    void MixRect(Rect rect) noexcept {
      MixFloat(rect.x);
      MixFloat(rect.y);
      MixFloat(rect.width);
      MixFloat(rect.height);
    }

    void MixTransform(const Transform2D& transform) noexcept {
      MixFloat(transform.m11);
      MixFloat(transform.m12);
      MixFloat(transform.m21);
      MixFloat(transform.m22);
      MixFloat(transform.translate_x);
      MixFloat(transform.translate_y);
    }

    void MixPath(const Path& path) noexcept {
      const auto& elements = InternalAccess::Elements(path);
      Mix(elements.size());
      for (const PathElement& element : elements) {
        Mix(static_cast<std::uint64_t>(element.verb));
        for (const Point& point : element.points) {
          MixFloat(point.x);
          MixFloat(point.y);
        }
      }
    }

    void MixClip(const RenderClip& clip) noexcept {
      Mix(clip.index());
      std::visit(
          [this](const auto& value) {
            using Clip = std::decay_t<decltype(value)>;
            if constexpr (std::same_as<Clip, PushClipCommand>) {
              MixRect(value.rect);
              MixFloat(value.corner_radius);
            } else {
              MixPath(value.path);
              Mix(static_cast<std::uint64_t>(value.fill_rule));
            }
          },
          clip
      );
    }
  };

  plans.clear();
  std::size_t cursor = 0;
  const auto visit = [&](auto&& self, const RenderNode& node) -> std::size_t {
    const std::size_t index = plans.size();
    plans.emplace_back();
    const std::size_t first_command = cursor;
    cursor += AndroidRasterCommandCount(node.content);

    bool cacheable = node.id != 0 && AndroidDrawingIsCacheable(node.content) && AndroidDrawingIsCacheable(node.foreground);
    Fingerprint128 fingerprint;
    fingerprint.Mix(node.id);
    fingerprint.Mix(node.content.Revision());
    fingerprint.Mix(node.content.Commands().size());
    fingerprint.MixRect(node.content.Bounds());
    fingerprint.Mix(node.foreground.Revision());
    fingerprint.Mix(node.foreground.Commands().size());
    fingerprint.MixRect(node.foreground.Bounds());
    fingerprint.Mix(node.child_clips.size());
    for (const RenderClip& clip : node.child_clips) {
      fingerprint.MixClip(clip);
    }
    fingerprint.MixTransform(node.children_transform);

    Rect subtree_bounds = UnionAndroidBounds(node.content.Bounds(), node.foreground.Bounds());
    std::uint32_t visible_children = 0;
    for (const RenderNode* child : node.children) {
      if (child == nullptr) continue;
      const float opacity = std::clamp(child->opacity, 0.0F, 1.0F);
      if (!child->visible || opacity <= 0.0F) continue;
      ++visible_children;
      const std::size_t child_index = self(self, *child);
      const auto& child_plan = plans[child_index];
      cacheable = cacheable && child_plan.cacheable;
      if (!child_plan.bounds.IsEmpty()) {
        Transform2D child_transform = child->transform;
        child_transform.translate_x += child->offset.x;
        child_transform.translate_y += child->offset.y;
        const Transform2D combined = ComposeTransform(node.children_transform, child_transform);
        subtree_bounds = UnionAndroidBounds(subtree_bounds, TransformBounds(combined, child_plan.bounds));
      }
      fingerprint.Mix(child->id);
      fingerprint.MixFloat(child->offset.x);
      fingerprint.MixFloat(child->offset.y);
      fingerprint.MixTransform(child->transform);
      fingerprint.MixFloat(opacity);
      fingerprint.Mix(child_plan.hash_hi);
      fingerprint.Mix(child_plan.hash_lo);
    }

    cursor += AndroidRasterCommandCount(node.foreground);
    auto& plan = plans[index];
    plan.cacheable = cacheable;
    plan.hash_hi = fingerprint.hi;
    plan.hash_lo = fingerprint.lo;
    plan.visible_children = visible_children;
    plan.first_command = first_command;
    plan.end_command = cursor;
    plan.next_sibling_plan = plans.size();
    plan.bounds = subtree_bounds;
    return index;
  };

  if (root.visible && std::clamp(root.opacity, 0.0F, 1.0F) > 0.0F) {
    visit(visit, root);
  }
}

class AndroidRenderCacheIndex final {
public:
  struct Stats {
    std::uint64_t drawing_hits = 0;
    std::uint64_t drawing_misses = 0;
    std::uint64_t subtree_hits = 0;
    std::uint64_t subtree_misses = 0;
    std::uint64_t evictions = 0;
  };

  static constexpr std::size_t default_max_drawings = 2048;
  static constexpr std::size_t default_max_subtrees = 1024;

  explicit AndroidRenderCacheIndex(
      std::size_t max_drawings = default_max_drawings, std::size_t max_subtrees = default_max_subtrees
  ) noexcept
      : max_drawings_(max_drawings), max_subtrees_(max_subtrees) {}

  bool SyncGeneration(int generation) noexcept {
    if (generation_ == generation) {
      return false;
    }
    Clear();
    generation_ = generation;
    return true;
  }

  void Clear() noexcept {
    drawings_map_.clear();
    drawings_lru_.clear();
    subtrees_map_.clear();
    subtrees_lru_.clear();
    active_handles_.clear();
  }

  void BeginRecording(std::int64_t handle) {
    active_handles_.push_back(handle);
  }

  void EndRecording(std::int64_t handle) noexcept {
    for (auto iterator = active_handles_.rbegin(); iterator != active_handles_.rend(); ++iterator) {
      if (*iterator == handle) {
        active_handles_.erase(std::next(iterator).base());
        return;
      }
    }
  }

  bool IsRecording(std::int64_t handle) const noexcept {
    return std::ranges::find(active_handles_, handle) != active_handles_.end();
  }

  std::optional<std::int64_t> LookupDrawing(
      std::uint64_t node_id, bool foreground, std::uint64_t revision, std::size_t command_count, Rect bounds
  ) {
    const DrawingSlot slot{node_id, foreground};
    if (const auto found = drawings_map_.find(slot); found != drawings_map_.end()) {
      auto entry = found->second;
      if (entry->revision == revision && entry->command_count == command_count && entry->bounds == bounds) {
        drawings_lru_.splice(drawings_lru_.begin(), drawings_lru_, entry);
        ++stats_.drawing_hits;
        return entry->handle;
      }
    }
    ++stats_.drawing_misses;
    return std::nullopt;
  }

  std::int64_t AcquireDrawingSlot(
      std::uint64_t node_id, bool foreground, std::uint64_t revision, std::size_t command_count, Rect bounds,
      std::vector<std::int64_t>& evicted_handles
  ) {
    const DrawingSlot slot{node_id, foreground};
    if (const auto found = drawings_map_.find(slot); found != drawings_map_.end()) {
      auto entry = found->second;
      // Committed RenderNodes are immutable: retire the old handle from the Java table without mutating it in place.
      evicted_handles.push_back(entry->handle);
      entry->handle = next_handle_++;
      entry->revision = revision;
      entry->command_count = command_count;
      entry->bounds = bounds;
      drawings_lru_.splice(drawings_lru_.begin(), drawings_lru_, entry);
      return entry->handle;
    }
    while (drawings_lru_.size() >= max_drawings_ && !drawings_lru_.empty()) {
      auto victim = drawings_lru_.end();
      for (auto iterator = drawings_lru_.end(); iterator != drawings_lru_.begin();) {
        --iterator;
        if (!IsRecording(iterator->handle)) {
          victim = iterator;
          break;
        }
      }
      if (victim == drawings_lru_.end()) {
        break;
      }
      evicted_handles.push_back(victim->handle);
      drawings_map_.erase(victim->slot);
      drawings_lru_.erase(victim);
      ++stats_.evictions;
    }
    const std::int64_t handle = next_handle_++;
    drawings_lru_.push_front({slot, handle, revision, command_count, bounds});
    drawings_map_.emplace(slot, drawings_lru_.begin());
    return handle;
  }

  void EraseDrawingSlot(std::uint64_t node_id, bool foreground) {
    const DrawingSlot slot{node_id, foreground};
    if (const auto found = drawings_map_.find(slot); found != drawings_map_.end()) {
      drawings_lru_.erase(found->second);
      drawings_map_.erase(found);
    }
  }

  std::optional<std::int64_t> LookupSubtree(
      std::uint64_t node_id, std::uint64_t hash_hi, std::uint64_t hash_lo, std::uint32_t visible_children
  ) {
    if (const auto found = subtrees_map_.find(node_id); found != subtrees_map_.end()) {
      auto entry = found->second;
      if (entry->hash_hi == hash_hi && entry->hash_lo == hash_lo && entry->visible_children == visible_children) {
        subtrees_lru_.splice(subtrees_lru_.begin(), subtrees_lru_, entry);
        ++stats_.subtree_hits;
        return entry->handle;
      }
    }
    ++stats_.subtree_misses;
    return std::nullopt;
  }

  std::int64_t AcquireSubtreeSlot(
      std::uint64_t node_id, std::uint64_t hash_hi, std::uint64_t hash_lo, std::uint32_t visible_children,
      std::vector<std::int64_t>& evicted_handles
  ) {
    if (const auto found = subtrees_map_.find(node_id); found != subtrees_map_.end()) {
      auto entry = found->second;
      evicted_handles.push_back(entry->handle);
      entry->handle = next_handle_++;
      entry->hash_hi = hash_hi;
      entry->hash_lo = hash_lo;
      entry->visible_children = visible_children;
      subtrees_lru_.splice(subtrees_lru_.begin(), subtrees_lru_, entry);
      return entry->handle;
    }
    while (subtrees_lru_.size() >= max_subtrees_ && !subtrees_lru_.empty()) {
      auto victim = subtrees_lru_.end();
      for (auto iterator = subtrees_lru_.end(); iterator != subtrees_lru_.begin();) {
        --iterator;
        if (!IsRecording(iterator->handle)) {
          victim = iterator;
          break;
        }
      }
      if (victim == subtrees_lru_.end()) {
        break;
      }
      evicted_handles.push_back(victim->handle);
      subtrees_map_.erase(victim->node_id);
      subtrees_lru_.erase(victim);
      ++stats_.evictions;
    }
    const std::int64_t handle = next_handle_++;
    subtrees_lru_.push_front({node_id, handle, hash_hi, hash_lo, visible_children});
    subtrees_map_.emplace(node_id, subtrees_lru_.begin());
    return handle;
  }

  void EraseSubtreeSlot(std::uint64_t node_id) {
    if (const auto found = subtrees_map_.find(node_id); found != subtrees_map_.end()) {
      subtrees_lru_.erase(found->second);
      subtrees_map_.erase(found);
    }
  }

  const Stats& GetStats() const noexcept {
    return stats_;
  }

  void ResetStats() noexcept {
    stats_ = {};
  }

  std::size_t DrawingCount() const noexcept {
    return drawings_lru_.size();
  }

  std::size_t SubtreeCount() const noexcept {
    return subtrees_lru_.size();
  }

private:
  struct DrawingSlot {
    std::uint64_t node_id = 0;
    bool foreground = false;

    bool operator==(const DrawingSlot&) const = default;
  };

  struct DrawingSlotHash {
    std::size_t operator()(const DrawingSlot& slot) const noexcept {
      std::size_t seed = std::hash<std::uint64_t>{}(slot.node_id);
      seed ^= std::hash<bool>{}(slot.foreground) + static_cast<std::size_t>(0x9e3779b9U) + (seed << 6U) + (seed >> 2U);
      return seed;
    }
  };

  struct DrawingEntry {
    DrawingSlot slot;
    std::int64_t handle = 0;
    std::uint64_t revision = 0;
    std::size_t command_count = 0;
    Rect bounds;
  };

  struct SubtreeEntry {
    std::uint64_t node_id = 0;
    std::int64_t handle = 0;
    std::uint64_t hash_hi = 0;
    std::uint64_t hash_lo = 0;
    std::uint32_t visible_children = 0;
  };

  std::size_t max_drawings_;
  std::size_t max_subtrees_;
  int generation_ = 0;
  std::int64_t next_handle_ = 1;
  std::vector<std::int64_t> active_handles_;
  std::list<DrawingEntry> drawings_lru_;
  std::unordered_map<DrawingSlot, std::list<DrawingEntry>::iterator, DrawingSlotHash> drawings_map_;
  std::list<SubtreeEntry> subtrees_lru_;
  std::unordered_map<std::uint64_t, std::list<SubtreeEntry>::iterator> subtrees_map_;
  Stats stats_;
};

template <typename Range, typename Host, typename ReplayFn>
bool ReplayAndroidCachedDrawing(
    AndroidRenderCacheIndex& cache, std::vector<std::int64_t>& evicted_handles, const Drawing& drawing,
    std::uint64_t node_identity, bool foreground, Range* range, Host&& host, ReplayFn&& replay
) {
  if (drawing.Commands().empty()) {
    return true;
  }
  const std::size_t raster_count = AndroidRasterCommandCount(drawing);
  bool full_drawing = range == nullptr;
  if (range != nullptr) {
    if (range->cursor + raster_count <= range->first || range->cursor >= range->end) {
      range->cursor += raster_count;
      return true;
    }
    full_drawing = range->cursor >= range->first && range->cursor + raster_count <= range->end;
  }

  if (range != nullptr && range->use_render_node_cache && full_drawing && node_identity != 0 &&
      AndroidDrawingIsCacheable(drawing)) {
    const std::uint64_t revision = drawing.Revision();
    const std::size_t command_count = drawing.Commands().size();
    const Rect bounds = drawing.Bounds();
    const AndroidRenderNodeBounds node_bounds = QuantizeAndroidRenderNodeBounds(bounds);
    if (!node_bounds.Empty()) {
      if (const auto hit = cache.LookupDrawing(node_identity, foreground, revision, command_count, bounds)) {
        const bool drawn = host.DrawCached(*hit);
        if (host.HasException()) {
          return false;
        }
        if (drawn) {
          range->cursor += raster_count;
          return true;
        }
      }

      const std::int64_t handle =
          cache.AcquireDrawingSlot(node_identity, foreground, revision, command_count, bounds, evicted_handles);
      auto recording = host.BeginRecording(handle, node_bounds);
      if (host.HasException()) {
        cache.EraseDrawingSlot(node_identity, foreground);
        evicted_handles.push_back(handle);
        return false;
      }
      if (!host.IsValidCanvas(recording)) {
        cache.EraseDrawingSlot(node_identity, foreground);
        evicted_handles.push_back(handle);
      } else {
        cache.BeginRecording(handle);
        const std::size_t saved_first = range->first;
        const std::size_t saved_end = range->end;
        const std::size_t saved_cursor = range->cursor;
        const bool saved_cache = std::exchange(range->use_render_node_cache, false);
        range->first = 0;
        range->end = raster_count;
        range->cursor = 0;
        const bool ok = replay(host.UnwrapCanvas(recording));
        range->first = saved_first;
        range->end = saved_end;
        range->cursor = saved_cursor + raster_count;
        range->use_render_node_cache = saved_cache;

        const bool committed = host.EndRecording(handle, ok);
        cache.EndRecording(handle);
        if (!committed) {
          cache.EraseDrawingSlot(node_identity, foreground);
        }
        return committed;
      }
    }
  }

  return replay(host.TargetCanvas());
}

template <typename Range, typename Host, typename ReplayFn>
bool ReplayAndroidCachedSubtree(
    AndroidRenderCacheIndex& cache, std::vector<std::int64_t>& evicted_handles, const RenderNode& node,
    const AndroidRenderSubtreePlan* plan, Range* range, Host&& host, ReplayFn&& replay
) {
  const bool has_plan = range != nullptr && plan != nullptr;
  const bool full_node = has_plan && range->first <= plan->first_command && plan->end_command <= range->end;
  const AndroidRenderNodeBounds subtree_bounds =
      has_plan ? QuantizeAndroidRenderNodeBounds(plan->bounds) : AndroidRenderNodeBounds{};
  if (has_plan && range->use_render_node_cache && full_node && plan->cacheable && !node.children.empty() &&
      !subtree_bounds.Empty()) {
    if (const auto hit = cache.LookupSubtree(node.id, plan->hash_hi, plan->hash_lo, plan->visible_children)) {
      const bool drawn = host.DrawCached(*hit);
      if (host.HasException()) {
        return false;
      }
      if (drawn) {
        range->cursor = plan->end_command;
        return true;
      }
    }

    const std::int64_t handle =
        cache.AcquireSubtreeSlot(node.id, plan->hash_hi, plan->hash_lo, plan->visible_children, evicted_handles);
    auto recording = host.BeginRecording(handle, subtree_bounds);
    if (host.HasException()) {
      cache.EraseSubtreeSlot(node.id);
      evicted_handles.push_back(handle);
      return false;
    }
    if (!host.IsValidCanvas(recording)) {
      cache.EraseSubtreeSlot(node.id);
      evicted_handles.push_back(handle);
    } else {
      cache.BeginRecording(handle);
      const std::size_t saved_first = range->first;
      const std::size_t saved_end = range->end;
      range->first = plan->first_command;
      range->end = plan->end_command;
      range->cursor = plan->first_command;
      const bool rendered = replay(host.UnwrapCanvas(recording));
      range->first = saved_first;
      range->end = saved_end;
      range->cursor = plan->end_command;

      const bool committed = host.EndRecording(handle, rendered);
      cache.EndRecording(handle);
      if (!committed) {
        cache.EraseSubtreeSlot(node.id);
      }
      return committed;
    }
  }

  return replay(host.TargetCanvas());
}

} // namespace huxerui::detail
