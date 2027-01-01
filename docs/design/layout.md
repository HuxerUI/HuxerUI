# Layout, Virtualization, and Panes

This document defines measurement, placement, parent layout metadata, virtual item lifecycle, `TreeView` snapshotting, and resizable split/docking layouts. Public declarations live in [layout.h](../../include/huxerui/layout.h), [virtual_layout.h](../../include/huxerui/virtual_layout.h), and [view.h](../../include/huxerui/view.h). See [Layout and Scrolling](../guide/layout.md) for usage, [Scrolling](scrolling.md) for offset and input ownership, and [Rendering](rendering.md#layout-caching-and-invalidation) for measurement reuse.

## Constraints and measurement

Each parent supplies minimum and maximum outer dimensions in DIPs: a finite maximum bounds the axis, an infinite maximum leaves it unbounded, and equal limits make it tight. Runtime intersects `Frame` limits with parent constraints and clamps preferred dimensions into the result; on conflict, the nearest parent limit wins.

Modifier compilation merges explicit `Frame` fields in declaration order and rejects conflicting explicit bounds. After component defaults and variants resolve, an explicit minimum (including zero) replaces the default on that axis. Otherwise the final preferred size and maximum each cap the default minimum. Measurement and `LayoutPriority` allocation read the same resolved frame.

Runtime subtracts resolved `Padding` (including consumed safe-area edges) from outer constraints before calling the layout policy, then adds padding back to the returned content size and child origins. `LayoutContext::Measure()` measures each child under its own modifiers, returns its outer size, and updates `LayoutSize()`. Contexts and child references are borrowed only for the measurement call.

The returned `LayoutResult` determines which direct children participate. Measuring a child without placing it leaves that child mounted with its composition state and lifetime intact, but excludes it from drawing, input, focus traversal, and semantics. Ancestor presentation transforms resolve window geometry after placement.

Each `LayoutResult::Placement` stores an offset and an optional final outer size. Only the returned result commits these instructions. Discarding a trial result discards its size requests, although each call to `LayoutContext::Measure()` still updates the child's measured size.

For a placement with a size, Runtime measures the child under tight constraints on both axes before placing it, using the child's inherited safe area and title-bar metrics. The ordinary measurement cache applies. Matching outer dimensions alone cannot establish a cache hit because a different minimum can change descendant positions. A layout can defer this measurement only after the parent size and all offsets are determined.

`Stack` resolves horizontal stretch before vertical stretch. Children that change width contribute their remeasured heights. With both axes stretched, the final height can be applied at placement. With flexible width, vertical stretch still runs during measurement because a child's width can depend on its height.

## Parent layout metadata

`Grow` and `LayoutPriority` travel through the typed `LayoutValue<Key>` channel. A `Scope` exposes its own value when present and otherwise its single composed child's effective value, so an explicit `0` overrides a child value. An `Environment` boundary exposes its child's value. Lookup crosses only these transparent boundaries while declarations stay on their original nodes. `Frame` and `Padding` are node-local; `Spacing` and alignment belong to the declaring layout.

## Linear allocation

On a bounded main axis, `Row` and `Column` distribute remaining space after non-growing children and spacing in proportion to positive `Grow` factors. An unbounded main axis uses natural child sizes.

With ordinary `Grow` allocation and cross-axis stretch, non-growing children reserve their natural main sizes without the stretch minimum. Growing children receive their assigned main sizes before the layout resolves a loose cross extent. This keeps the space for wrapped text stable when an ancestor tightens the cross axis. A previously unbounded cross axis still needs a finite measurement even if the child already fits, since the new bound can activate nested `Grow` allocation.

A finite main-axis maximum combined with at least one explicit `LayoutPriority` (unspecified defaults to `0`) selects priority allocation. Starting from measured child sizes: if they fit, `Grow` divides surplus up to `Frame` maxima and redistributes leftover space as capped items saturate; if they overflow, the policy reserves each child's minimum up to its measured size and allocates remaining space in descending priority order (ties share proportionally to measured size above reserved minimum). Children remeasure against assigned extents, and a stretched row re-resolves cross extent after compression because wrapped text height can change. Overcommitted minima can still overflow the clamped container.

## Virtual item lifecycle

A `VirtualLayout` policy receives a candidate viewport, selects logical indices, requests items through `VirtualLayoutContext`, and places a subset of those requested items (each at most once) in content coordinates. `UiWindow` owns mounted identity, clipping, scroll state, interaction, and semantics; collection semantics describe committed placements without mounting extra items.

Item factories are deferred with no item composition scope of their own, must return a nonempty `View` (which may be a `Scope`), and reconcile under the virtual owner's effective `Environment`. Declaration-time dependencies attach to the declaring scope. Reapplying a compatible source clears cached deferred declarations and captured dependencies so the factory sees fresh inputs, while preserving compatible built-in measured extents.

One realization session shares requested items across candidate passes, matching compatible mounted nodes by root key (duplicate requested keys throw `std::logic_error`) or logical index. Final placements decide which items stay mounted — items may stay mounted within the policy's cache range outside the viewport, while omitted items unmount and retire their extensions and composition lifetimes. On eviction, the owner may save compatible `UseState` slots by key or index and restore them into a newly mounted scope on return; mounted nodes, effects, tasks, focus, and extensions follow normal mount/unmount lifetimes. Source changes prune out-of-range indexed state, whereas keyed state survives temporary removal while the same virtual owner stays mounted.

## Virtual geometry and offset corrections

`VirtualList` requires a bounded scroll axis; `VirtualGrid` requires bounded width and height and virtualizes rows vertically. Fixed extents skip estimation. Variable-extent policies retain measured metrics, estimate unmeasured items, and anchor by logical position plus intra-item or intra-row offset (a grid track count change may map the anchor to another row).

Single-axis policies report their axis and a scalar correction. Two-axis policies opt in before measurement, require bounded dimensions, and return viewport size plus full content extent. On each axis, `UiWindow` resolves pending item alignment before any proposed layout correction, clamps against measured content, and retries within the same session if the viewport changes; failing to settle within eight passes throws a layout invariant error (`std::logic_error`). Candidate offsets stay separate from the committed offset; placement applies and clamps the correction, publishes controller metrics, and subtracts that offset from item origins. Viewport changes rerun the virtual policy while stable item measurements hit the ordinary layout cache.

## Tree snapshots

`TreeView` owns one `Scope` that reads roots, the item-info provider, and synchronous `Children` snapshots for the expanded tree. It invokes the row factory for every visible logical item in the expanded tree (including offscreen rows) to read each returned root key without executing nested `Scope` bodies. Keys must be unique among logical siblings and are internally qualified by parent identity before entering the flat virtual layout; unkeyed rows use sibling position, and moving a keyed row to another parent creates a new identity.

The snapshot retains row declarations, resolved labels, controlled values, parent links, and event dispatch captures. Scrolling requests retained declarations and executes only realized row `Scope` bodies without repeating business factories or `Children` traversal until the tree `Scope` invalidates; local hooks inside row content must live in a composable or explicit `Scope`.

`TreeView` uses fixed row extents and a bounded vertical viewport. Structural updates anchor to the committed top item's identity and intra-row offset (falling back to a surviving parent or neighbor); an explicit scroll change after committed geometry overrides anchor restoration. A row containing the focused control stays realized outside the cache window, and removing its logical branch releases that control and restores navigation focus to the tree. Snapshot and semantic-frame work scale with expanded logical rows, while mounting, nested composition, measurement, and drawing scale with viewport, cache range, and focused row.

## Split and docking layouts

`SplitLayout` resizes ordinary panes by flattening child groups, skipping empty views, inserting themed separators, and clipping pane contents. `DockLayout` arranges declared `DockItem` panels under a controlled immutable `DockTree` value built on [Navigation](navigation.md) and [Drag and drop](drag-and-drop.md).

A `DockTree` tab group requires nonempty unique panel IDs and a member selection; a split requires at least two nonempty regions. Panel IDs are unique across the tree and must have matching `DockItem` declarations, though declared panels may be absent from the tree and an empty workspace is valid. `DockTree::With()` applies only `Frame` (merging populated fields) and `Grow` (last wins) left to right using View validation rules. Tree edits return new values, and application code may remove any panel regardless of whether its declaration shows a close affordance.

### Shared sizing and resize proposals

Both layouts resolve `DividerStyle` from the nearest theme. Only its thickness consumes layout space, clamped to the available main-axis budget and set to zero for hidden lines. The resize handle stays centered on the boundary and spans up to 8 DIPs independently of the line thickness. A thin line lets the handle overlap both pane edges. A thick line can paint outside the handle. Handles follow both panes in paint order so they receive pointer input first, stay inside their split, and share narrow interior panes at the midpoint. Hiding the line preserves the adjustable handle, axis resize cursor, keyboard focus, and `SemanticRole::Separator` with its range and adjustment actions.

The shared separator extension uses the node's hover state and its own active resize gesture to color the existing line. Drag feedback takes precedence even outside the handle. Neither state changes the line geometry or hit area.

| Configuration | Owner and extent |
| --- | --- |
| `Frame`/`Grow` on a `SplitLayout` child | That pane's allocation in the split |
| `Frame`/`Grow` on a `DockTree` child | That logical region's allocation in its parent split (including tab bar for a group) |
| `Frame` on `DockItem` content | The content's own measurement constraints (switching tabs never replaces group allocation) |
| `Frame`/`Grow` on the `DockTree` root | `DockLayout`'s allocation in its external parent (subsequent `View::With()` applies normally) |

`SplitLayout` and `DockLayout` share one private allocation algorithm: deduct separator space first; `Grow == 0` uses preferred main-axis `Frame` or natural size; positive `Grow` takes a weighted share of finite remaining space (preferred main `Frame` is not an extra base); `Frame` min/max clamp with redistribution among remaining eligible items; surplus stays unused when no eligible `Grow` items exist; parent constraints override overcommitted bounds while keeping actual extents finite and nonnegative; an unbounded main axis preserves natural sizes, ignores `Grow`, and disables separator resizing; an unbounded cross axis measures panes at allocated main extents first so wrapped text and aspect ratios resolve accurately. Window resizing and temporary clamping never mutate preferred `Frame`/`Grow` values or emit `Changed`.

Separator adjustments start from committed visible geometry and resize the two adjacent regions within feasible bounds while preserving other regions where feasible. Non-growing items update `frame.width`/`frame.height`, growing items update `grow.factor`, and min/max and cross-axis fields stay unchanged; when positive growth cannot reproduce an adjustment (such as collapsing to zero or shrinking a capped `Grow` pane), the proposal may switch that pane to `Grow(0)` plus a preferred main-axis `Frame`, so applications should apply both fields of every affected entry. `SplitLayout` emits all affected `SplitChange` entries in one callback, and `DockLayout` emits one proposed `DockTree`; rejecting a proposal leaves declared allocation unchanged, and initial measurement, programmatic updates, and window resizing never synthesize `Changed`.

Pointer drags map window coordinates into stable split-container coordinates rather than accumulating local separator deltas. Accepting proposals and invariant cross-axis changes preserve the drag session; topology/orientation changes, disablement, removal, window retirement, or baseline invalidation cancel before stale proposals fire. Cancel and Escape stop future proposals without rolling back accepted edits. Keyboard and semantic adjustments share this proposal path.

### Docking edits, custom tab bars, and cross-layout transfers

`Dock` moves an existing panel or inserts an absent declared panel relative to an existing target (`TabBefore`/`TabAfter` insert and select; `Left`/`Right`/`Top`/`Bottom` split beside the target's whole group, preserving the region's external `Frame`/`Grow` and starting inner regions with equal `Grow` without carrying a moved tab's old group sizing). `Select` activates in place; `Remove` ignores absent IDs, selects successor then predecessor, prunes empty groups, and collapses single-child splits while keeping outer `Frame`/`Grow`. Reopening an absent panel uses an explicit `Dock` target rather than hidden history.

Dragging previews drops until release proposes one complete tree edit: tab halves insert before/after, the empty default tab strip appends, panel edges split the group, and panel center inserts after the selected tab; cancellation or topology change aborts the transfer. Built-in tab context menus expose the same edits.

`TabBar` installs a composition factory receiving a borrowed `DockTabBarContext` (ordered IDs, resolved titles, close flags, selected ID); `DefaultBar` builds the standard bar (privately decorating `Tabs` labels), while an empty `View` omits the bar for full panel height. `BindTabDrag` and `BindTabDrop` attach typed drag/drop to custom bars; bound views capture panel ID, session, and topology independently of the borrowed context, and the custom bar owns focus, activation, closing, accessibility, and explicit drop targets.

`Workspace` assigns nonempty app-local workspace and layout IDs. Cross-layout transfer requires matching workspace IDs, distinct layout IDs, and `DockEvents::TransferRequested` on the receiver using app-scoped drag transport (refusing panel IDs already in the receiver). Only the receiver emits `TransferRequested` (source, destination, panel, optional `DockPlacement` where an empty target creates the first group in an empty layout); the application revalidates and publishes both trees and declarations together. Binding `DockEvents::DetachRequested` on the source emits the panel ID only on a confirmed release outside the application while the source topology is still current.

### Panel identity and retention

`DockLayout` mounts all declared `DockItem` content under one stable mounted parent keyed by item ID; the logical `DockTree` computes rectangles and places tabs, separators, and selected clipped pane slots without creating nested mounted split/page trees or extra `Environment` ancestors.

| Change | Content lifetime |
| --- | --- |
| Move across regions/tab groups or change splits | Retain compatible mounted content by item ID |
| Select another tab, or remove ID from `DockTree` while keeping `DockItem` | Keep mounted but unplaced (retains `State`, scroll offsets, `PlatformView`, `TaskScope`) |
| Remove `DockItem`, replace incompatibly, move to another `DockLayout`/`UiWindow`, or unmount `DockLayout` | Unmount or replace normally |

Only selected, present panels are measured, placed, and clipped to their bounded regions. Hiding a panel follows the `IndexedPages` cleanup rules in [Navigation](navigation.md) for focus, IME, pointer capture, and scroll momentum, and never dismisses application-owned layers.
