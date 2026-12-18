# Navigation and Page Containers

HuxerUI separates stack history (`NavigationStack`), peer-page retention (`IndexedPages`, `Pager`), and navigation chrome (`TopAppBar`, `NavigationBar`, `NavigationPane`, `DrawerLayout`). All live in the application tree rather than `LayerStack`, inheriting `Environment`, participating in layout, and retaining ordinary `RecomposeScope`s. Public declarations live in [navigation.h](../../include/huxerui/navigation.h), [web/navigation.h](../../include/huxerui/web/navigation.h), [view.h](../../include/huxerui/view.h), [event.h](../../include/huxerui/event.h), and [modifier.h](../../include/huxerui/modifier.h).

## NavigationStack

`NavigationStack` coordinates four layers: the stack owns logical history and retained entries, `NavigationController` / `RouteNavigationController<Route>` mutate it, `NavigationStackLayout` measures and overlays active or transitioning pages, and transition extensions drive presentation transforms and opacity.

### Factory stack and entry ownership

Factory stacks accept a root page factory (`NavigationStack(root_factory)`). `NavigationController::Push()` appends an entry, `Pop()` removes the top entry (returning `false` at depth 1 or when disconnected), and `Replace()` replaces the top entry (at depth 1, installing a new unpoppable root). Empty factories throw `std::invalid_argument`; `Push`/`Replace` on a disconnected controller throw `std::logic_error`; read-only queries return `0` or `false` after disconnection. All controller mutations run on the UI thread owning `UiWindow`.

Pages are factories rather than pre-built `View`s so each entry composes inside its own `RecomposeScope` under the `NavigationStack`'s boundary `Environment` rather than a caller's narrower scope. Bound factory arguments are stored by value and must be safe to copy across recomposition. Factory stacks are non-serializable because factories can capture arbitrary state or handles.

Each stack scope strongly owns one private `NavigationCoordinator`, while public controller handles hold weak references to prevent reference cycles. Controller mutations invalidate only that stack's scope, and parent `Environment` changes reconcile entries without replacing page scopes. Each `Push` or `Replace` assigns a monotonic entry ID wrapped in a keyed `Stack { Scope(factory) }.Key(id)` so pushing the same factory twice yields two independent scopes. Covered entries stay mounted (preserving local state, scroll offsets, extensions, and `Drawing`s) until popped or replaced; exiting entries stay mounted until their exit animation finishes; cancelled predictive pops unmount neither participant. `Depth()` and `CanPop()` reflect logical target history, excluding render-only exiting entries.

Only one visual transition executes at a time. Commands issued during an active transition update logical targets and enter a private queue. A predictive `Pop` reserves its logical decrement at `Begin` (using an uncommitted queue entry behind any active transition; `Commit` makes it executable and `Cancel` restores depth). Reduced motion settles queued operations without intermediate frames.

### Layout, interaction, and lifecycle

`NavigationStackLayout` fills bounded parent dimensions, uses the maximum extent of participating entries in unbounded dimensions, measures only the active page at rest (or source and destination during transitions), places pages at content origin, and clips to stack bounds. Covered entries outside the active pair retain committed geometry without re-measuring or contributing damage.

During programmatic or predictive transitions, both participating pages disable content interaction through `UiWindow`'s shared disabled-subtree cleanup (cancelling pointer capture/observers, clearing hover and focus, and ending owned IME sessions with `TextInputEndReason::FocusLost`) while container-level Back stays active. Returning to a retained page restores component and scroll state without automatically focusing a previous `TextField` or reopening the IME. Navigation provides no `OnPageEnter`/`OnAppear` hooks; `Lifecycle` tracks mount/unmount and controlled state expresses visibility policy. Failed page factories keep the scope invalidated without partial topology commit; unmounting releases factories and abandons queued operations without callbacks.

## Typed routed navigation

Routed stacks reuse the same mounting, transition, and Back engine over an application-owned `State<NavigationPath<Route>>` and a total destination resolver `Route -> View`:

```cpp
auto path = UseState(NavigationPath<AppRoute>{});
return NavigationStack(AppShell, path, ResolveAppRoute);
```

`Route` must be copy-constructible and equality-comparable (typically a `std::variant` of small value structs containing stable IDs rather than Views, callbacks, or `FileReference`s). `NavigationPath<Route>` stores the ordered routes above the fixed root (an empty path displays only the root; `Replace()` throws `std::logic_error` on an empty path). A stack is exclusively factory-driven or route-driven for its mounted lifetime.

Reconciliation compares previous and next route sequences by longest equal prefix: appending one element resolves as `Push`, removing the last as `Pop`, replacing the last as `Replace`, and any other change as a single path replacement (initial construction commits the full path immediately without animating). Equal-prefix entries preserve their private IDs and scopes; changed suffixes receive new monotonic IDs; duplicate equal routes produce distinct scopes by sequence position.

`UseNavigation()` / `UseRootNavigation()` resolve the nearest or outermost compatible factory stack, and `UseNavigation<Route>()` / `UseRootNavigation<Route>()` resolve the nearest or outermost routed stack for `Route` along a parent-linked weak chain in private `Environment` (scoped to one `UiWindow`, never process-global). Calling outside a matching stack throws `std::logic_error`.

### Application activation and Web URL integration

Application activations (Open With, deep links, share intents; see [Application Activation](application.md)) deliver initial activations before first root composition and subsequent activations on the UI thread. Applications convert passive `FileReference` activations into domain IDs inside their document service before updating `NavigationPath` rather than placing `FileReference` into restorable routes.

For Web ([web/navigation.h](../../include/huxerui/web/navigation.h)), `web::BrowserNavigationStack(root, path, resolver, codec)` layers Browser History synchronization above a routed stack using an application-supplied `Decode`/`Encode` codec. On mount it decodes the current URL before committing (falling back to the initial path and restoring canonical URL on invalid decode). Only `RouteNavigationController::Push()` invokes `history.pushState()`; `Replace()` and direct `State` writes invoke `history.replaceState()`. `Pop()` uses `history.back()` only when the current entry was created by the same adapter from the requested parent path, otherwise calling `replaceState()` so popping an initial deep link does not leave the app. `popstate` and hash changes decode into `State` without echoing history writes. At most one `BrowserNavigationStack` may own a browser document's History at a time.

## Page transition customization

Page motion uses `TransitionSpec` from [Animation](animation.md#extensible-transitions). `NavigationStyle::motion` supplies defaults (Flat: full-width slide; Material: parallax slide; both with reversed `Pop`). Attaching `PageTransition` to the page root (lookup crosses transparent `Scope` and `Environment` boundaries and rejects arbitrary descendants) replaces the themed policy; `PageTransition{}` or an absent theme policy selects immediate switches.

| Operation | Selected effect |
| --- | --- |
| `Push` | Incoming page's `push` |
| `Pop` or predictive Back | Departing page's `pop` |
| `Replace` or path replacement | Incoming page's `replace` |

One retained controller drives both pages and shared elements. Predictive Back seeks progress directly and settles from the current sample without start delay (`Commit` settles to `1`, `Cancel` settles to `0`). Transition frames are presentation-only and do not recompose, remeasure, or rerecord clean `Drawing`s; viewport resizes remeasure the visible pair while keeping normalized progress.

## Shared-element transitions

`SharedElement` and `SharedBounds` follow the matcher, retention, and fallback rules in [Shared transitions](animation.md#shared-transitions). Navigation scopes matching strictly to its outgoing and incoming pages (excluding nested `NavigationStack`s) and skips capture on immediate, initial, and reduced-motion transitions. `Push` and `Replace` prefer destination configuration; `Pop` prefers departing configuration and samples in reverse. Matched pairs suppress real source/destination painting before page-fragment capture and render above pages and below `TransitionSpec::Paint` decoration and window layers inside the stack clip. Later invalidation ends only the affected pair while page motion continues.

## Back event model

`BackEvent` ([event.h](../../include/huxerui/event.h)) carries `Begin`, `Update`, `Cancel`, or `Commit` and normalized progress; `UiWindow::HandleBack()` issues a `Commit`. `UiWindow` routes Back in fixed order:

```text
TextSelectionOverlay
  -> topmost public Layer not passing through Cancel
  -> deepest enabled application consumer in reverse paint order
       (ViewEvents::BackRequested before NodeExtension::OnBack on the same node)
  -> platform fallback
```

The selected consumer is captured by stable framework handle at `Begin` and receives `Update`, `Cancel`, and `Commit`; if it disappears mid-gesture, the transaction terminates safely without falling through to window close. An inner `NavigationStack` at depth 1 returns `false` from `OnBack()` so routing continues to enclosing stacks.

`ViewEvents::BackRequested` (`Event<void()>`) is commit-only: its presence claims the Back transaction at `Begin` (suppressing predictive preview), runs only at `Commit`, and does nothing on `Cancel`. An explicit `navigation.Pop()` bypasses `BackRequested`.

Desktop and Web hosts dispatch `Escape` as Commit-only Back (Web never drives browser history automatically). Android (minimum API 23) maps API 34+ `OnBackAnimationCallback` to all four phases, API 33 `OnBackInvokedCallback` and API 23–32 Activity Back to `Commit`, and invokes Activity fallback when unhandled (`HuxerUIActivity` owns registration/fallback; embedded `HuxerUIView` exposes `UiWindow` Back without finishing the Activity). iOS installs no unconditional edge recognizer so embedded views do not steal `UINavigationController` interactive pop.

## App bars, destination selectors, and drawers

`TopAppBar` combines a bar-owned `StringVariant` title (single-line, `Heading` semantics, `Start` or `Center` clamped between leading and trailing regions), an optional leading View, and trailing action Views. Excess actions clip with their hit regions; secondary overflow belongs to an explicit `Menu`. `TopAppBar` consumes available top and horizontal [window insets](windowing.md) in edge-to-edge layouts.

`NavigationBar` (horizontal, icons required) and `NavigationPane` (vertical, compact icon-only or expanded icon-and-label, scrollable) are controlled selectors sharing `NavigationItem`, `NavigationEvents::Changed`, and keyboard traversal skipping disabled items, with separate `NavigationBarStyle` and `NavigationPaneStyle` Theme styles. Both publish a `Navigation` semantic collection of real `Button` item nodes (whereas `Tabs` publishes `TabList` with real `Tab` nodes), excluding decorative descendants.

`DrawerLayout` hosts main content alongside strongly typed `StartDrawer` and `EndDrawer` children in the application tree (not `LayerStack`); an empty `StartDrawer` or `EndDrawer` omits that side while preserving keyed identity for any remaining drawer. Controlled modal open state emits `DrawerEvents::OpenChanged` from scrim taps, slop-arbitrated inward edge drags (which preserve clicks, hover, and orthogonal scrolls on edge-aligned workspace controls), and Back; a retained extension animates modal panel transform and scrim opacity without recomposition or relayout. Modal drawers trap focus until exit completes through `UiWindow`'s generic highest-painted trap, whereas inline drawers omit scrim, focus trapping, edge drags, and Back handling.

`DrawerLayout` adapts to `ViewportClass`: `Compact` makes both modal, `Medium` makes Start inline and End modal, and `Expanded` makes both inline. When local width constraints cannot fit `DrawerStyle::minimum_content_width` plus inline drawer minima, End falls back to modal first and Start follows if needed; when both modal drawers are open, End stacks above Start and closes first on Back. Adaptive master-detail splits are composed by branching on `ViewportClass` with `NavigationPath` or selection hoisted above the branch.

## IndexedPages

`IndexedPages(pages, selected_index)` ([view.h](../../include/huxerui/view.h)) presents one controlled peer page while keeping every page mounted in the application tree. Construction rejects empty page lists, empty Views, and out-of-range indices with `std::invalid_argument`; there is no `OnChanged` event or transition animation. It measures and places only the selected child (loose constraints size to the selected page, not the maximum across inactive pages). Pages reconcile by position or `View::Key`, and independent scroll positions are achieved by placing a `ScrollView` inside each page.

`IndexedPages`, `NavigationStack`, `Pager`, and custom layouts share one generic **layout participation** rule in `UiWindow`: a child participates in the committed UI only when its parent includes it in committed `LayoutResult::Placements()` (propagated through transparent single-child wrappers; `VirtualLayout` uses realized placements). Non-participating subtrees stay mounted—preserving local `State`, `Lifecycle`, `TaskScope`, scroll offsets, and `PlatformView` identity—while being excluded from paint, hit testing, scroll/focus/Back routing, semantics, IME, `NodeExtension` frame/geometry callbacks, and system-bar appearance. Becoming non-participating cancels active pointer/press/hover/focus/IME state and stops scroll momentum without auto-restoring focus on return; already-created `PlatformView`s keep invisible placements (initially inactive ones may defer native creation), and `ExternalTexture`s release visibility subscriptions while inactive. Extension traversal tracks structural presence separately from active participation. Retention is in-process only and provides no process-restoration codec.

## Pager

`Pager(pages, selected_index)` ([view.h](../../include/huxerui/view.h)) presents one controlled page from a non-empty retained set with animated programmatic switches and direct one-page dragging (`.ScrollAxis()`, `.DragEnabled()`, `.Reverse()` applied after natural layout direction, `.OnChanged()`). Its paging axis must be bounded; unbounded measurement throws a usage error.

`Pager` mounts as a `ScrollView`-kind node with a private layout and retained paging extension storing displayed index, drag/release phase, retained transition peer, settle progress, and local transition slots. At rest it measures and places only the selected page (publishing private content extent for scroll recognition); drags and programmatic jumps measure and place only source and target peers (non-adjacent jumps skip intermediate pages; unplaced pages follow layout participation and defer pending virtual measurement). Local slot coordinates remap displacement across accepted/rejected drags, retargeting, reversal, and viewport resizes without discontinuities.

`Pager` configures `ScrollView`'s allowed-source policy to accept direct drag and active touchpad contact (`ScrollSource::Drag` and `ScrollSource::Touchpad`, including interrupting an active settle animation on a new `Touchpad` gesture once layout is ready by rebasing onto the controlled target without geometry jumps) while ignoring discrete wheel, scrollbar, controller, focus reveal, drag-drop auto-scroll, runtime or platform momentum (`ScrollSource::Momentum`), and overscroll, and letting orthogonal movement reach ancestor scrollables. On direct or touchpad release, the extension consumes release velocity and emits at most one adjacent `PagerEvents::Changed`; committing settles to the new page, rejecting or canceling rebounds to the controlled page using Theme motion (immediate under reduced motion). Programmatic index updates animate without emitting `Changed`. Changing axis, direction, or page count cancels incompatible transient geometry; disabling drag mid-gesture settles back to the committed page without cancelling programmatic animations.

`Pager` publishes `ScrollView` semantics with page count and attaches collection-item metadata and selected state to pages (author semantics take precedence). Only the committed page is interactive and semantically active during tentative drags or transitions; the inactive peer uses local interaction disablement. The extension maps semantic `Scroll` actions to adjacent `Changed` proposals.

Implementation is contained in `src/components/navigation.cpp` and `src/components/navigation_ui.cpp`; `UiWindow` provides only generic Back routing, layout participation, and disabled-subtree cleanup without concrete navigation or theme branches.
