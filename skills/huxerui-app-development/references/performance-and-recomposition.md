# Performance and Recomposition

HuxerUI tracks `State<T>` reads per `RecomposeScope` and only invalidates scopes that actually read a changed cell. Good app performance comes from keeping subscriptions narrow, keeping composition pure, and driving high-frequency visuals in the presentation/paint layer instead of recomposing.

## Sink state and defer reads

Passing a `State<T>` handle by value does **not** subscribe the passing scope—only reading its value (implicit conversion to `T`, `state->member`, `Text(state)`, `Text::Format(..., state)`) subscribes the active `RecomposeScope`. Because `[[huxerui::composable]]` compiles into a type-erased `[=]` `Scope` lambda without parameter-equality smart-skipping, **re-running a parent scope always re-runs every child `Scope` inside it**; skipping parent and sibling recomposition happens only when `State<T>` reads are deferred into leaf `[[huxerui::composable]]` functions.

```cpp
// Avoid: reading high-frequency state in the page root forces the entire screen to recompose on every keystroke.
[[huxerui::composable]]
View BadEditorScreen(State<TextEditingValue> query, State<int> elapsed_seconds, State<std::vector<Item>> items) {
  const std::string q = query->text;
  const int sec = elapsed_seconds;
  return Column {
    HeaderBar(sec),
    SearchInput(query),
    ExpensiveCatalog(items, q),
  };
}

// Prefer: page root holds layout only; each leaf composable reads only the State<T> it displays.
[[huxerui::composable]]
View TimerBadge(State<int> elapsed_seconds) {
  return Text::Format("{}s", elapsed_seconds);
}

[[huxerui::composable]]
View SearchBar(State<TextEditingValue> query) {
  return TextField(query)
      .Placeholder("Search")
      .OnChanged([query](TextEditingValue next) { query = std::move(next); });
}

[[huxerui::composable]]
View GoodEditorScreen(State<TextEditingValue> query, State<int> elapsed_seconds, State<std::vector<Item>> items) {
  return Column {
    Row {
      Text("Catalog", TextRole::Title),
      Spacer(),
      TimerBadge(elapsed_seconds),
    },
    SearchBar(query),
    CatalogList(items, query),
  };
}
```

- **When to pass `State<T>` vs plain values `T`**:
  - Pass **`State<T>`** into a `[[huxerui::composable]]` leaf for high-frequency or localized mutable state (text input `TextEditingValue`, timers/heartbeats, sliders, active selection, scroll HUDs) so the parent does not read and subscribe to it.
  - Pass **plain values `T` (or `std::shared_ptr<const T>` for large read-only snapshots)** to reusable display components (`InfoCard`, `StatusPill`), low-frequency configuration, and `VirtualList`/`ForEach` item rows—keep them unannotated ordinary functions when they read no hooks and need no recomposition isolation.
  - Avoid passing large `std::vector` or heavy structs directly into a `[[huxerui::composable]]` parameter list: `hcg`'s `[=]` `Scope` lambda copies every parameter by value; pass a lightweight `State<std::vector<T>>`, `StateList<T>`, or `std::shared_ptr<const T>` handle instead.
- **Defer reads to `[[huxerui::composable]]` boundaries**: an ordinary non-composable helper shares its caller's `RecomposeScope`, so moving a read into an unannotated function still subscribes the parent. Annotate the leaf function `[[huxerui::composable]]` when it isolates a high-frequency or localized state subscription.
- **Avoid monolithic `State<PageModel>` blobs**: storing 15 unrelated fields in one `State<PageModel>` forces every scope reading any field to recompose when one field changes. Split independent update cadences (e.g., playback progress, search text, selection, loaded list) into separate `State<T>` / `StateList<T>` cells in your app model or screen state.
- **Prefer `==` equality on state types**: writes compare `==` before invalidating subscribers, so define `bool operator==(const T&) const = default;` on custom value structs and avoid writing freshly constructed identical copies unnecessarily.
- **Keep derived/shared snapshots outside high-frequency loops**: derive filtered/sorted lists when inputs change (or in `RunWorker()` for large datasets) rather than recomputing them inside every parent recomposition.

## Partition recomposition scopes deliberately

- Break large screens into cohesive `[[huxerui::composable]]` regions (toolbar, sidebar, inspector, status strip, list item row) so state writes in one pane do not rebuild unrelated panes.
- Do not annotate trivial stateless wrappers (`View Badge(const std::string& text)`) that read no hooks and need no isolation.
- Remember the app root passed to `Application` already owns a scope—do not annotate it.
- Keep `UseState` identity stable across reorders: attach stable semantic `.Key(id)` to dynamic stateful siblings and conditional stateful branches (`show ? View(Panel().Key("panel")) : View{}`).

## Lists, virtualization, and composition purity

- **Virtualize medium/large collections**: switch from `ScrollView` + `Column { ForEach(...) }` to `VirtualList` or `VirtualGrid` once item counts exceed ~30–50 items (or earlier if rows are rich/stateful).
- **Use exact extents when rows have fixed height**: pass `.ItemExtent(h)` for uniform rows so scroll extent and jumps stay O(1); use `.EstimatedItemExtent(h)` only when rows genuinely vary in height.
- **Keep composition and item builders fast and pure**:
  - Never run disk I/O, network calls, database queries, image decoding, full-table sorting/filtering, or `FontFamily::From*` loading during composition.
  - Retain immutable assets (`FontFamily`, `BackdropShader`, `ImageAsset`, `Bitmap`) in app state, services, or `Lifecycle` setup—never recreate them per frame.
  - Launch async work only from event callbacks, committed `Lifecycle` setup, or app hooks (`UseTaskScope()` / `UseApplicationTaskScope()`), and offload blocking CPU work with `RunWorker()` / `WorkerSequence`.

## Animation, paint, and GPU efficiency

- **Never animate through per-frame `State` writes**: use `AnimateTo` (`Opacity`, `Offset`, `Scale`, `Rotation`, `ViewMotion`), `SharedElement`/`SharedBounds`, `SceneTransitionHandle`, or a retained `NodeExtension` + `MotionController`. Presentation modifiers update drawing and hit testing without re-running composition or parent layout.
- **Idle cleanly in `NodeExtension::OnFrame`**: return `{.needs_frame = true}` only while an animation or continuous update is actually active (or use `wake_after` for spaced timers). Leaving `needs_frame = true` unconditionally keeps the frame scheduler active.
- **Separate frame scheduling from paint invalidation.** Returning `needs_frame = true` leaves cached drawings intact. Use `InvalidatePaint()` for changes to the original drawing (defaulting to the foreground phase). When only the [intercepted output](modifiers.md#paint-interception) changes, use `InvalidateInterceptedPaint()` to keep the original drawings valid. Make custom `NodeExtension` specs equality-comparable so unchanged recompositions skip `Update`.
- **Use `Backdrop` sparingly**: Gaussian blur and custom backdrop shaders capture and filter underlying pixels per decorated node; reserve them for floating bars, sheets, popups, or hero panels rather than dozens of scrolling list rows.
- **Stream frames and large images cleanly**: use `ExternalTexture` for video/camera/GPU surfaces instead of re-encoding PNG/JPEG bitmaps on every frame; prescale oversized static raster images to display dimensions with `Bitmap::Resize` on a worker when loading user photos into grids.
- **Throttle continuous external streams**: coalesce high-frequency worker progress callbacks or sensor/network updates before writing `State` or updating `LocalNotification` progress.
