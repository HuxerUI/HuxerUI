#include <catch2/catch_amalgamated.hpp>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

#include <huxerui/paint.h>
#include <huxerui/render_scene.h>

#include "android_render_cache_internal.h"

namespace huxerui::test {

TEST_CASE("AndroidRenderCachePlannerTracksSubtreeFingerprintsAcrossOuterTransforms") {
  RenderNode card_a;
  card_a.id = 100;
  {
    PaintContext paint(card_a.content, {0.0F, 0.0F, 320.0F, 64.0F});
    paint.DrawRect({0.0F, 0.0F, 320.0F, 64.0F}, Color::Rgb(245, 247, 250), 12.0F);
    paint.Finish();
  }

  RenderNode page;
  page.id = 10;
  page.children = {&card_a};

  RenderNode root;
  root.id = 1;
  root.children = {&page};

  std::vector<detail::AndroidRenderSubtreePlan> initial;
  detail::PrepareAndroidSubtreePlans(root, initial);
  REQUIRE(initial.size() == 3U);
  REQUIRE(initial[0].cacheable);
  REQUIRE(initial[1].cacheable);
  REQUIRE(initial[2].cacheable);
  CHECK(initial[1].visible_children == 1U);
  CHECK(initial[1].first_command == 0U);
  CHECK(initial[1].end_command == 1U);
  CHECK(initial[1].next_sibling_plan == 3U);

  // Moving and fading the page changes root's fingerprint while preserving page's inner fingerprint.
  page.offset = {-120.0F, 0.0F};
  page.opacity = 0.85F;
  std::vector<detail::AndroidRenderSubtreePlan> animated;
  detail::PrepareAndroidSubtreePlans(root, animated);
  REQUIRE(animated.size() == 3U);
  CHECK(animated[1].hash_hi == initial[1].hash_hi);
  CHECK(animated[1].hash_lo == initial[1].hash_lo);
  CHECK((animated[0].hash_hi != initial[0].hash_hi || animated[0].hash_lo != initial[0].hash_lo));

  // Rerecording the child drawing updates both the child and parent page fingerprints.
  {
    PaintContext paint(card_a.content, {0.0F, 0.0F, 320.0F, 64.0F});
    paint.DrawRect({0.0F, 0.0F, 320.0F, 64.0F}, Color::Rgb(230, 240, 255), 12.0F);
    paint.Finish();
  }
  std::vector<detail::AndroidRenderSubtreePlan> repainted;
  detail::PrepareAndroidSubtreePlans(root, repainted);
  REQUIRE(repainted.size() == 3U);
  CHECK((repainted[1].hash_hi != initial[1].hash_hi || repainted[1].hash_lo != initial[1].hash_lo));

  // Dynamic backdrop commands or unkeyed id == 0 nodes disable subtree caching cleanly.
  card_a.id = 0;
  std::vector<detail::AndroidRenderSubtreePlan> unkeyed;
  detail::PrepareAndroidSubtreePlans(root, unkeyed);
  REQUIRE(unkeyed.size() == 3U);
  CHECK_FALSE(unkeyed[2].cacheable);
  CHECK_FALSE(unkeyed[1].cacheable);
  CHECK_FALSE(unkeyed[0].cacheable);

  card_a.id = 100;
  {
    PaintContext paint(card_a.content, {0.0F, 0.0F, 320.0F, 64.0F});
    paint.DrawBackdrop({0.0F, 0.0F, 320.0F, 64.0F}, BackdropFilter::GaussianBlur(12.0F));
    paint.Finish();
  }
  std::vector<detail::AndroidRenderSubtreePlan> with_backdrop;
  detail::PrepareAndroidSubtreePlans(root, with_backdrop);
  REQUIRE(with_backdrop.size() == 3U);
  CHECK_FALSE(with_backdrop[2].cacheable);
  CHECK_FALSE(with_backdrop[1].cacheable);
}

TEST_CASE("AndroidRenderCacheIndexAllocatesFreshHandlesOnMissEvictsLruAndClearsOnGenerationChange") {
  CHECK(detail::AndroidRenderCacheIndex::default_max_drawings == 2048U);
  CHECK(detail::AndroidRenderCacheIndex::default_max_subtrees == 1024U);

  detail::AndroidRenderCacheIndex cache(/*max_drawings=*/2, /*max_subtrees=*/2);
  REQUIRE(cache.SyncGeneration(1));
  REQUIRE_FALSE(cache.SyncGeneration(1));

  std::vector<std::int64_t> evicted;
  const Rect bounds{0.0F, 0.0F, 100.0F, 40.0F};
  const auto draw_1 = cache.AcquireDrawingSlot(10, false, 1, 3, bounds, evicted);
  const auto draw_2 = cache.AcquireDrawingSlot(20, false, 1, 3, bounds, evicted);
  CHECK(evicted.empty());
  CHECK(draw_1 != draw_2);

  // Lookup hit moves slot 10 to MRU so slot 20 becomes LRU victim.
  const auto hit_1 = cache.LookupDrawing(10, false, 1, 3, bounds);
  REQUIRE(hit_1.has_value());
  CHECK(*hit_1 == draw_1);

  // Updating slot 10 to revision 2 allocates a fresh immutable RenderNode handle and retires old draw_1
  // from the Java lookup table without evicting sibling slot 20.
  CHECK_FALSE(cache.LookupDrawing(10, false, 2, 3, bounds).has_value());
  const auto updated_1 = cache.AcquireDrawingSlot(10, false, 2, 3, bounds, evicted);
  CHECK(updated_1 != draw_1);
  CHECK(updated_1 != draw_2);
  REQUIRE(evicted.size() == 1U);
  CHECK(evicted.front() == draw_1);

  // Inserting a third drawing evicts LRU slot 20 while keeping MRU updated_1.
  evicted.clear();
  const auto draw_3 = cache.AcquireDrawingSlot(30, false, 1, 3, bounds, evicted);
  CHECK(draw_3 != updated_1);
  REQUIRE(evicted.size() == 1U);
  CHECK(evicted.front() == draw_2);
  CHECK(cache.LookupDrawing(10, false, 2, 3, bounds) == updated_1);

  // Subtree handles also allocate a fresh handle on update and clear on generation change.
  evicted.clear();
  const auto sub_1 = cache.AcquireSubtreeSlot(10, 0x1111ULL, 0x2222ULL, 4U, evicted);
  const auto sub_2 = cache.AcquireSubtreeSlot(20, 0x3333ULL, 0x4444ULL, 2U, evicted);
  CHECK(evicted.empty());
  CHECK(sub_1 != updated_1);
  REQUIRE(cache.LookupSubtree(10, 0x1111ULL, 0x2222ULL, 4U) == sub_1);

  const auto updated_sub_1 = cache.AcquireSubtreeSlot(10, 0x5555ULL, 0x6666ULL, 4U, evicted);
  CHECK(updated_sub_1 != sub_1);
  REQUIRE(evicted.size() == 1U);
  CHECK(evicted.front() == sub_1);
  CHECK(cache.LookupSubtree(10, 0x5555ULL, 0x6666ULL, 4U) == updated_sub_1);
  CHECK(cache.LookupSubtree(20, 0x3333ULL, 0x4444ULL, 2U) == sub_2);

  REQUIRE(cache.SyncGeneration(2));
  CHECK(cache.DrawingCount() == 0U);
  CHECK(cache.SubtreeCount() == 0U);
  CHECK_FALSE(cache.LookupDrawing(10, false, 2, 3, bounds).has_value());
  CHECK_FALSE(cache.LookupSubtree(10, 0x5555ULL, 0x6666ULL, 4U).has_value());
}

TEST_CASE("AndroidBackdropCaptureRectComputesTightClampedSampleBounds") {
  RenderNode root;
  {
    PaintContext paint(root.content, {0.0F, 0.0F, 400.0F, 800.0F});
    paint.DrawRect({0.0F, 0.0F, 400.0F, 800.0F}, Color::White());
    paint.DrawBackdrop({100.0F, 700.0F, 200.0F, 60.0F}, BackdropFilter::GaussianBlur(10.0F), CornerRadii{30.0F});
    paint.Finish();
  }
  const auto batches = detail::PlanBackdropBatches(root, 0, 10, 1.0F / 3.0F);
  REQUIRE(batches.size() == 1U);

  // At 3x density (1200x2400), sample bounds expand by 3*10 = 30dp = 90px + 1px pad, clamped to viewport bottom.
  const auto capture = detail::ComputeAndroidBackdropCaptureRect(batches.front(), 1200, 2400, 3.0F);
  CHECK(capture.left == 209);
  CHECK(capture.top == 2009);
  CHECK(capture.left + capture.width == 991);
  CHECK(capture.top + capture.height == 2371);
  CHECK(capture.width < 1200);
  CHECK(capture.height < 2400);
}

TEST_CASE("AndroidRenderCachePlannerComputesSubtreeBoundsAcrossNegativeShadowsAndNestedTransforms") {
  RenderNode shadowed_leaf;
  shadowed_leaf.id = 101;
  shadowed_leaf.offset = {10.0F, 5.0F};
  shadowed_leaf.transform = Transform2D{2.0F, 0.0F, 0.0F, 1.5F, 3.0F, -2.0F};
  {
    PaintContext paint(shadowed_leaf.content, {0.0F, 0.0F, 40.0F, 20.0F});
    // Shadow extends into negative local coordinates: caster [2..42, -1..19] expanded by blur 12 => [-10..54, -13..31].
    paint.DrawShadow({4.0F, 4.0F, 36.0F, 16.0F}, Color::Rgb(0, 0, 0, 0.3F), {-2.0F, -3.0F}, 12.0F, 2.0F);
    paint.DrawRect({4.0F, 4.0F, 36.0F, 16.0F}, Color::White());
    paint.Finish();
  }

  RenderNode container;
  container.id = 100;
  container.children_transform = Transform2D{1.0F, 0.0F, 0.0F, 1.0F, -4.0F, 6.0F};
  container.children = {&shadowed_leaf};
  {
    PaintContext paint(container.foreground, {0.0F, 0.0F, 200.0F, 100.0F});
    paint.DrawRect({150.25F, 80.5F, 20.5F, 10.25F}, Color::Rgb(20, 120, 220));
    paint.Finish();
  }

  std::vector<detail::AndroidRenderSubtreePlan> plans;
  detail::PrepareAndroidSubtreePlans(container, plans);
  REQUIRE(plans.size() == 2U);

  const Rect leaf_bounds = plans[1].bounds;
  REQUIRE(leaf_bounds.x < 0.0F);
  REQUIRE(leaf_bounds.y < 0.0F);
  CHECK(leaf_bounds.x == Catch::Approx(-12.0F));
  CHECK(leaf_bounds.y == Catch::Approx(-13.0F));
  CHECK(leaf_bounds.x + leaf_bounds.width == Catch::Approx(52.0F));
  CHECK(leaf_bounds.y + leaf_bounds.height == Catch::Approx(31.0F));

  // Combined transform for shadowed_leaf inside container:
  // x' = (2.0 * x + 13.0) - 4.0 = 2.0 * x + 9.0 => [-15.0 .. 113.0]
  // y' = (1.5 * y + 3.0) + 6.0 = 1.5 * y + 9.0 => [-10.5 .. 55.5]
  // Unioned with foreground [150.25 .. 170.75, 80.5 .. 90.75] => [-15.0 .. 170.75, -10.5 .. 90.75].
  const Rect root_bounds = plans[0].bounds;
  CHECK(root_bounds.x == Catch::Approx(-15.0F));
  CHECK(root_bounds.y == Catch::Approx(-10.5F));
  CHECK(root_bounds.x + root_bounds.width == Catch::Approx(170.75F));
  CHECK(root_bounds.y + root_bounds.height == Catch::Approx(90.75F));

  const auto quantized = detail::QuantizeAndroidRenderNodeBounds(root_bounds);
  REQUIRE_FALSE(quantized.Empty());
  CHECK(quantized.left == -16);
  CHECK(quantized.top == -12);
  CHECK(quantized.right == 172);
  CHECK(quantized.bottom == 92);

  CHECK(detail::QuantizeAndroidRenderNodeBounds(Rect{}).Empty());
  CHECK(detail::QuantizeAndroidRenderNodeBounds(Rect{0.0F, 0.0F, 0.0F, 10.0F}).Empty());
}

TEST_CASE("AndroidRenderCacheIndexProtectsActiveRecordingHandlesFromLruEviction") {
  detail::AndroidRenderCacheIndex cache(/*max_drawings=*/2, /*max_subtrees=*/2);
  REQUIRE(cache.SyncGeneration(1));

  std::vector<std::int64_t> evicted;
  const auto parent = cache.AcquireSubtreeSlot(1, 0x10ULL, 0x20ULL, 2U, evicted);
  cache.BeginRecording(parent);
  const auto child_a = cache.AcquireSubtreeSlot(2, 0x30ULL, 0x40ULL, 1U, evicted);
  cache.BeginRecording(child_a);
  // Both existing slots are actively recording, so acquiring a third nested slot must not evict them.
  const auto child_b = cache.AcquireSubtreeSlot(3, 0x50ULL, 0x60ULL, 1U, evicted);
  CHECK(evicted.empty());
  CHECK(cache.SubtreeCount() == 3U);
  CHECK(cache.LookupSubtree(1, 0x10ULL, 0x20ULL, 2U) == parent);
  CHECK(cache.LookupSubtree(2, 0x30ULL, 0x40ULL, 1U) == child_a);
  CHECK(cache.LookupSubtree(3, 0x50ULL, 0x60ULL, 1U) == child_b);

  // Finishing child_a makes it eligible for eviction while parent remains protected.
  cache.EndRecording(child_a);
  const auto child_c = cache.AcquireSubtreeSlot(4, 0x70ULL, 0x80ULL, 1U, evicted);
  CHECK(child_c != parent);
  REQUIRE(evicted.size() == 2U);
  CHECK(std::ranges::find(evicted, parent) == evicted.end());
  CHECK(cache.LookupSubtree(1, 0x10ULL, 0x20ULL, 2U) == parent);

  cache.EndRecording(parent);

  // Mixed active/inactive drawing slots skip the active victim and evict the inactive one.
  evicted.clear();
  const Rect bounds{0.0F, 0.0F, 80.0F, 30.0F};
  const auto active_draw = cache.AcquireDrawingSlot(10, false, 1, 1, bounds, evicted);
  cache.BeginRecording(active_draw);
  const auto inactive_draw = cache.AcquireDrawingSlot(11, false, 1, 1, bounds, evicted);
  CHECK(evicted.empty());
  const auto next_draw = cache.AcquireDrawingSlot(12, false, 1, 1, bounds, evicted);
  CHECK(next_draw != active_draw);
  REQUIRE(evicted.size() == 1U);
  CHECK(evicted.front() == inactive_draw);
  CHECK(cache.LookupDrawing(10, false, 1, 1, bounds) == active_draw);
  cache.EndRecording(active_draw);
}

namespace {

struct SimRenderNode {
  struct Op {
    std::uint64_t draw_tag = 0;
    std::shared_ptr<SimRenderNode> child_node;
  };

  bool has_display_list = false;
  bool committed_once = false;
  bool mutated_after_commit = false;
  std::vector<Op> ops;

  void DiscardDisplayList() noexcept {
    if (committed_once) {
      mutated_after_commit = true;
    }
    has_display_list = false;
    ops.clear();
  }
};

struct SimulatedApi29RenderNodeCache {
  std::unordered_map<std::int64_t, std::shared_ptr<SimRenderNode>> nodes;
  std::vector<std::shared_ptr<SimRenderNode>> recording_stack;
  std::function<bool(std::int64_t, detail::AndroidRenderNodeBounds)> should_fail_begin;

  bool Draw(SimRenderNode* canvas, std::int64_t key) const {
    const auto found = nodes.find(key);
    if (found == nodes.end() || !found->second || !found->second->has_display_list) {
      return false;
    }
    canvas->ops.push_back({0, found->second});
    return true;
  }

  SimRenderNode* BeginRecording(std::int64_t key, detail::AndroidRenderNodeBounds bounds) {
    if (bounds.Empty() || (should_fail_begin && should_fail_begin(key, bounds))) {
      return nullptr;
    }
    auto node = std::make_shared<SimRenderNode>();
    nodes[key] = node;
    recording_stack.push_back(node);
    return node.get();
  }

  void EndRecording(SimRenderNode* parent, std::int64_t key, bool commit) {
    if (recording_stack.empty()) {
      return;
    }
    auto node = recording_stack.back();
    recording_stack.pop_back();
    node->has_display_list = !node->ops.empty();
    if (commit && parent != nullptr && node->has_display_list) {
      node->committed_once = true;
      parent->ops.push_back({0, node});
    } else if (!commit) {
      node->DiscardDisplayList();
      if (const auto found = nodes.find(key); found != nodes.end() && found->second == node) {
        nodes.erase(found);
      }
    } else if (!node->has_display_list) {
      if (const auto found = nodes.find(key); found != nodes.end() && found->second == node) {
        nodes.erase(found);
      }
    }
  }

  void Evict(std::int64_t key) {
    const auto found = nodes.find(key);
    if (found != nodes.end() && std::ranges::find(recording_stack, found->second) == recording_stack.end()) {
      nodes.erase(found);
    }
  }

  void Clear() {
    nodes.clear();
    recording_stack.clear();
  }
};

void FlattenDisplayList(const SimRenderNode& node, std::vector<std::uint64_t>& output) {
  CHECK_FALSE(node.mutated_after_commit);
  for (const auto& op : node.ops) {
    if (op.child_node) {
      CHECK(op.child_node->has_display_list);
      FlattenDisplayList(*op.child_node, output);
    } else {
      output.push_back(op.draw_tag);
    }
  }
}

struct SimulatedRange {
  std::size_t first = 0;
  std::size_t end = 0;
  std::size_t cursor = 0;
  bool use_render_node_cache = true;
  const std::vector<detail::AndroidRenderSubtreePlan>* plans = nullptr;
};

struct SimulatedCacheHost {
  SimulatedApi29RenderNodeCache& hwui;
  SimRenderNode* canvas = nullptr;

  SimRenderNode* TargetCanvas() const noexcept {
    return canvas;
  }

  bool HasException() const noexcept {
    return false;
  }

  bool DrawCached(std::int64_t handle) const {
    return hwui.Draw(canvas, handle);
  }

  SimRenderNode* BeginRecording(std::int64_t handle, detail::AndroidRenderNodeBounds bounds) const {
    return hwui.BeginRecording(handle, bounds);
  }

  bool IsValidCanvas(SimRenderNode* recording) const noexcept {
    return recording != nullptr;
  }

  SimRenderNode* UnwrapCanvas(SimRenderNode* recording) const noexcept {
    return recording;
  }

  bool EndRecording(std::int64_t handle, bool ok) const {
    hwui.EndRecording(ok ? canvas : nullptr, handle, ok);
    return ok;
  }
};

bool RenderSimulatedDrawing(
    detail::AndroidRenderCacheIndex& cache, std::vector<std::int64_t>& evicted_handles,
    SimulatedApi29RenderNodeCache& hwui, SimRenderNode* canvas, const Drawing& drawing, std::uint64_t node_id,
    bool foreground, SimulatedRange& range
) {
  SimulatedCacheHost host{hwui, canvas};
  return detail::ReplayAndroidCachedDrawing(
      cache,
      evicted_handles,
      drawing,
      node_id,
      foreground,
      &range,
      host,
      [&](SimRenderNode* target) {
        for (const PaintCommand& command : drawing.Commands()) {
          if (std::holds_alternative<PlacePlatformViewCommand>(command)) {
            continue;
          }
          const bool selected = range.cursor >= range.first && range.cursor < range.end;
          ++range.cursor;
          if (!selected) {
            continue;
          }
          const std::uint64_t tag =
              (node_id << 16U) | (static_cast<std::uint64_t>(drawing.Revision()) << 4U) | (foreground ? 1ULL : 0ULL);
          target->ops.push_back({tag, nullptr});
        }
        return true;
      }
  );
}

bool RenderSimulatedTree(
    detail::AndroidRenderCacheIndex& cache, std::vector<std::int64_t>& evicted_handles,
    SimulatedApi29RenderNodeCache& hwui, SimRenderNode* canvas, const RenderNode& node, SimulatedRange& range,
    std::size_t plan_index
) {
  if (!node.visible || node.opacity <= 0.0F) {
    return true;
  }
  const bool has_plan = range.plans != nullptr && plan_index < range.plans->size();
  const detail::AndroidRenderSubtreePlan* plan = has_plan ? &(*range.plans)[plan_index] : nullptr;
  if (plan != nullptr && (plan->end_command <= range.first || plan->first_command >= range.end)) {
    range.cursor = plan->end_command;
    return true;
  }
  SimulatedCacheHost host{hwui, canvas};
  return detail::ReplayAndroidCachedSubtree(
      cache,
      evicted_handles,
      node,
      plan,
      &range,
      host,
      [&](SimRenderNode* target) {
        if (!RenderSimulatedDrawing(cache, evicted_handles, hwui, target, node.content, node.id, false, range)) {
          return false;
        }
        std::size_t child_plan = has_plan ? plan_index + 1 : 0;
        for (const RenderNode* child : node.children) {
          if (child == nullptr || !child->visible || child->opacity <= 0.0F) {
            continue;
          }
          if (!RenderSimulatedTree(cache, evicted_handles, hwui, target, *child, range, child_plan)) {
            return false;
          }
          if (has_plan) {
            child_plan = (*range.plans)[child_plan].next_sibling_plan;
          }
        }
        return RenderSimulatedDrawing(cache, evicted_handles, hwui, target, node.foreground, node.id, true, range);
      }
  );
}

void RecordSolidCard(Drawing& drawing, Color color) {
  PaintContext paint(drawing, {0.0F, 0.0F, 120.0F, 40.0F});
  paint.DrawRect({0.0F, 0.0F, 120.0F, 40.0F}, color, 8.0F);
  paint.Finish();
}

} // namespace

TEST_CASE("AndroidRenderCachePreservesParentReferencedAndSameFrameRenderNodesAcrossLruEviction") {
  detail::AndroidRenderCacheIndex cache(/*max_drawings=*/3, /*max_subtrees=*/6);
  REQUIRE(cache.SyncGeneration(1));
  SimulatedApi29RenderNodeCache hwui;
  std::vector<std::int64_t> evicted_handles;

  // Settings section with two nested row subtrees and leaf drawings.
  RenderNode row_a_leaf;
  row_a_leaf.id = 111;
  RecordSolidCard(row_a_leaf.content, Color::Rgb(240, 80, 80));
  RenderNode row_a;
  row_a.id = 11;
  row_a.children = {&row_a_leaf};

  RenderNode row_b_leaf;
  row_b_leaf.id = 112;
  RecordSolidCard(row_b_leaf.content, Color::Rgb(80, 180, 240));
  RenderNode row_b;
  row_b.id = 12;
  row_b.children = {&row_b_leaf};

  RenderNode settings_section;
  settings_section.id = 10;
  RecordSolidCard(settings_section.content, Color::Rgb(250, 250, 252));
  settings_section.children = {&row_a, &row_b};

  std::vector<RenderNode> list_leaves(6);
  std::vector<RenderNode> list_rows(6);
  for (std::size_t index = 0; index < list_rows.size(); ++index) {
    list_leaves[index].id = 300 + index;
    RecordSolidCard(list_leaves[index].content, Color::Rgb(100, 120, static_cast<std::uint8_t>(index * 30)));
    list_rows[index].id = 200 + index;
    list_rows[index].children = {&list_leaves[index]};
  }

  std::vector<detail::AndroidRenderSubtreePlan> last_plans;
  auto render_frame = [&](const std::vector<const RenderNode*>& visible_list_rows) {
    RenderNode list_container;
    list_container.id = 20;
    list_container.children = visible_list_rows;

    RenderNode root;
    root.id = 1;
    root.children = {&settings_section, &list_container};

    detail::PrepareAndroidSubtreePlans(root, last_plans);
    REQUIRE_FALSE(last_plans.empty());

    auto frame_root = std::make_shared<SimRenderNode>();
    SimulatedRange range{0, last_plans[0].end_command, 0, true, &last_plans};
    REQUIRE(RenderSimulatedTree(cache, evicted_handles, hwui, frame_root.get(), root, range, 0));
    CHECK(range.cursor == last_plans[0].end_command);

    // Flush evictions before returning, matching DrawSlice's EvictionFlusher running before RenderThread syncs.
    for (const std::int64_t evicted : evicted_handles) {
      hwui.Evict(evicted);
    }
    evicted_handles.clear();
    return frame_root;
  };

  const auto tag_for = [](std::uint64_t node_id, std::uint64_t revision = 1) {
    return (node_id << 16U) | (revision << 4U);
  };

  // Frame 1 populates settings_section (and nested row_a/row_b) plus one list row.
  const auto frame_1 = render_frame({&list_rows[0]});
  const auto row_a_plan = last_plans[2];
  const auto row_b_plan = last_plans[4];
  std::vector<std::uint64_t> pixels_1;
  FlattenDisplayList(*frame_1, pixels_1);
  CHECK(pixels_1 == std::vector<std::uint64_t>{tag_for(10), tag_for(111), tag_for(112), tag_for(300)});

  // Frame 2 hits settings_section (moving parent to MRU without refreshing row_a/row_b) while scrolling three new
  // list rows evicts row_a, row_b, and their leaf drawings from the cache and Java table.
  const std::uint64_t hits_before = cache.GetStats().subtree_hits;
  const auto frame_2 = render_frame({&list_rows[1], &list_rows[2], &list_rows[3]});
  CHECK(cache.GetStats().subtree_hits == hits_before + 1);
  CHECK_FALSE(cache.LookupSubtree(11, row_a_plan.hash_hi, row_a_plan.hash_lo, row_a_plan.visible_children).has_value());
  CHECK_FALSE(cache.LookupSubtree(12, row_b_plan.hash_hi, row_b_plan.hash_lo, row_b_plan.visible_children).has_value());
  CHECK_FALSE(cache.LookupDrawing(111, false, row_a_leaf.content.Revision(), 1, row_a_leaf.content.Bounds()).has_value());
  CHECK_FALSE(cache.LookupDrawing(112, false, row_b_leaf.content.Revision(), 1, row_b_leaf.content.Bounds()).has_value());

  // Frame 3 hits settings_section again after its children were evicted; nested DisplayLists remain intact.
  const auto frame_3 = render_frame({&list_rows[2], &list_rows[3], &list_rows[4]});
  CHECK(cache.GetStats().subtree_hits >= hits_before + 2);
  std::vector<std::uint64_t> pixels_3;
  FlattenDisplayList(*frame_3, pixels_3);
  CHECK(
      pixels_3 ==
      std::vector<std::uint64_t>{
          tag_for(10),
          tag_for(111),
          tag_for(112),
          tag_for(302),
          tag_for(303),
          tag_for(304),
      }
  );

  // Frame 4 renders 10 subtrees and 9 drawings in a single frame (exceeding both max_subtrees=6 and max_drawings=3
  // within the same frame and flushing evictions immediately); earlier nodes in the same frame stay intact.
  const auto overflow_frame =
      render_frame({&list_rows[0], &list_rows[1], &list_rows[2], &list_rows[3], &list_rows[4], &list_rows[5]});
  CHECK(hwui.nodes.size() <= 9U);
  std::vector<std::uint64_t> overflow_pixels;
  FlattenDisplayList(*overflow_frame, overflow_pixels);
  CHECK(
      overflow_pixels ==
      std::vector<std::uint64_t>{
          tag_for(10),
          tag_for(111),
          tag_for(112),
          tag_for(300),
          tag_for(301),
          tag_for(302),
          tag_for(303),
          tag_for(304),
          tag_for(305),
      }
  );

  // Re-recording row_a_leaf on Frame 5 allocates fresh handles without mutating in-flight frames,
  // and clearing the cache leaves in-flight frame trees intact.
  const std::uint64_t old_rev = row_a_leaf.content.Revision();
  RecordSolidCard(row_a_leaf.content, Color::Rgb(40, 220, 120));
  const std::uint64_t new_rev = row_a_leaf.content.Revision();
  REQUIRE(new_rev != old_rev);

  const auto frame_5 = render_frame({&list_rows[4], &list_rows[5]});
  hwui.Clear();

  std::vector<std::uint64_t> pixels_2_after_clear;
  FlattenDisplayList(*frame_2, pixels_2_after_clear);
  CHECK(
      pixels_2_after_clear ==
      std::vector<std::uint64_t>{
          tag_for(10, old_rev),
          tag_for(111, old_rev),
          tag_for(112, old_rev),
          tag_for(301),
          tag_for(302),
          tag_for(303),
      }
  );

  std::vector<std::uint64_t> pixels_5_after_clear;
  FlattenDisplayList(*frame_5, pixels_5_after_clear);
  CHECK(
      pixels_5_after_clear ==
      std::vector<std::uint64_t>{
          tag_for(10, old_rev),
          tag_for(111, new_rev),
          tag_for(112, old_rev),
          tag_for(304),
          tag_for(305),
      }
  );
}

TEST_CASE("AndroidRenderCacheFallsBackToDirectReplayAndAdvancesCursorWhenBeginRecordingReturnsNull") {
  detail::AndroidRenderCacheIndex cache;
  REQUIRE(cache.SyncGeneration(1));
  SimulatedApi29RenderNodeCache hwui;
  std::vector<std::int64_t> evicted_handles;

  RenderNode leaf_a;
  leaf_a.id = 51;
  RecordSolidCard(leaf_a.content, Color::Rgb(200, 60, 60));
  RenderNode subtree_a;
  subtree_a.id = 50;
  RecordSolidCard(subtree_a.content, Color::Rgb(240, 240, 240));
  subtree_a.children = {&leaf_a};

  RenderNode leaf_b;
  leaf_b.id = 61;
  RecordSolidCard(leaf_b.content, Color::Rgb(60, 200, 60));
  RenderNode subtree_b;
  subtree_b.id = 60;
  RecordSolidCard(subtree_b.content, Color::Rgb(220, 220, 220));
  subtree_b.children = {&leaf_b};

  RenderNode trailing_leaf;
  trailing_leaf.id = 70;
  RecordSolidCard(trailing_leaf.content, Color::Rgb(60, 60, 200));

  RenderNode root;
  root.id = 1;
  root.children = {&subtree_a, &subtree_b, &trailing_leaf};

  std::vector<detail::AndroidRenderSubtreePlan> plans;
  detail::PrepareAndroidSubtreePlans(root, plans);
  REQUIRE_FALSE(plans.empty());
  REQUIRE(plans[0].end_command == 5U);

  // Fail BeginRecording for root (call 1), subtree_a (call 2), and subtree_b's content drawing (call 6, after
  // subtree_b itself succeeds on call 5), exercising both subtree-level and drawing-level null-recording fallback.
  std::size_t begin_calls = 0;
  hwui.should_fail_begin = [&](std::int64_t, detail::AndroidRenderNodeBounds) {
    ++begin_calls;
    return begin_calls == 1U || begin_calls == 2U || begin_calls == 6U;
  };

  SimRenderNode frame_root;
  SimulatedRange range{0, plans[0].end_command, 0, true, &plans};
  REQUIRE(RenderSimulatedTree(cache, evicted_handles, hwui, &frame_root, root, range, 0));
  CHECK(range.cursor == 5U);
  CHECK(evicted_handles.size() == 3U);

  // Failed slots were cleaned up from the cache index while successful siblings remained cached.
  CHECK_FALSE(cache.LookupSubtree(subtree_a.id, plans[1].hash_hi, plans[1].hash_lo, plans[1].visible_children).has_value());
  CHECK_FALSE(
      cache.LookupDrawing(subtree_b.id, false, subtree_b.content.Revision(), 1, subtree_b.content.Bounds()).has_value()
  );
  CHECK(
      cache.LookupDrawing(trailing_leaf.id, false, trailing_leaf.content.Revision(), 1, trailing_leaf.content.Bounds())
          .has_value()
  );

  const auto tag_for = [](std::uint64_t node_id) {
    return (node_id << 16U) | (1ULL << 4U);
  };
  std::vector<std::uint64_t> rendered_ops;
  FlattenDisplayList(frame_root, rendered_ops);
  CHECK(
      rendered_ops ==
      std::vector<std::uint64_t>{
          tag_for(50),
          tag_for(51),
          tag_for(60),
          tag_for(61),
          tag_for(70),
      }
  );
}

} // namespace huxerui::test
