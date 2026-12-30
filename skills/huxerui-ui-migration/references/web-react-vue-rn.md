# Web, React Native, and desktop web shells

## CSS and Tailwind

Measure the computed layout at the source viewport. Resolve custom properties, inherited text styles, and theme-specific values before converting utility classes. Map shared colors and radii to the project's theme. If editable stylesheets are part of the product, verify the required selectors and properties against Lib-CSS.

| CSS behavior | HuxerUI mapping |
| --- | --- |
| `box-sizing`, padding, margin | `Frame` describes outer dimensions. Include padding in the requested size and keep margins outside the decorated child. Map `padding-left: 8px` to `Padding(EdgeInsets::Left(8.0F))` at a 1:1 logical scale. A painted `Border` reserves no space. |
| `border-bottom`, `border-left`, `border-dashed` | `Border::Bottom(color, width)` or `Border::Left(color, width)`. Declarative `Border` is solid-only; draw dashed strokes in `Canvas` or a `NodeExtension` with `StrokeStyle{.dash_pattern = ...}`. |
| `overflow: hidden` with rounded corners | `.With(CornerRadius(radius), ClipChildren())` |
| Flex direction, justification, alignment | Use `Row` or `Column`, `MainAlign` for distribution and `CrossAlign` for the other axis. Set stretch explicitly when the CSS depends on it. For an `inline-flex` row sized to its contents, keep the default `MainAlign(MainAxisAlignment::Start)` and avoid growing children. |
| `flex: 1`, `margin-left: auto`, `<div class="w-10" />` | Give the flexible child `Grow()`, or insert a `Spacer()` before trailing actions. For a fixed empty gap cell, use `Stack {}.With(Frame{.width = 40.0F})` rather than `Spacer()` (which carries `Grow(1.0F)`). Check intrinsic sizes where the source uses `flex-basis` or `flex-shrink`. |
| `flex-wrap: wrap` with `gap` | `Flow { ... }.With(Spacing(8.0F))` uses the same gap between items and rows. Preserve unequal gaps with a custom layout when needed. |
| `repeat(3, 1fr)`, `repeat(auto-fill, minmax(220px, 1fr))` | For large grids use `VirtualGrid(items, factory).Columns(GridColumns::Fixed(3))` or `.Columns(GridColumns::Adaptive(220.0F))`. Set `RowSpacing` and `ColumnSpacing` independently. |
| `position: absolute`, `position: fixed`, portals | Anchor local badges in a `Stack`, keep pinned bars outside the scrolling content, and use a popup or dialog for a separate focus or dismissal boundary. |
| `line-height: 1.6`, `line-height: 24px` | `LineHeight::Multiple(1.6F)` and `LineHeight::AtLeast(24.0F)` set minimums. Compare line breaks and baselines for mixed fonts. |
| Inline `<code>` | Set `TextSpanStyle::font_family` to `FontFamily::Monospace()`. Use `TextSpanBackground` for a visual capsule. Its `outset` does not advance the next glyph. |
| `backdrop-filter: blur(...)`, `cursor: pointer` | `Backdrop(BackdropFilter::GaussianBlur(sigma))` and `PointerCursor(PointerCursorKind::Hand)` |
| Media queries | Match the app's viewport breakpoints with `UseViewportClass()`. Use the measured container width for a container query. |

## React, Vue, and Svelte

- Map `useState`, `ref`, and `$state` to `UseState`. For shared Pinia (`defineStore`), Zustand, or Redux stores, provide a C++ service via `ApplicationContext::Provide(std::make_shared<AppStore>())` and read it with `UseService<AppStore>()`, initializing every `State<T>` member with an initial value (`State<std::vector<Item>> items{std::vector<Item>{}};`, never default-initialized `State<T>{}`). Read dependencies near the consumer for derived values, and retain a separate cache only when the source depends on stable identity or expensive computation.
- For `useEffect`, `watch`, and mount hooks, distinguish initial setup from later changes. Call `Lifecycle(setup, dep)` directly in the composition for setup and cleanup. A watcher that skips its initial invocation needs a separate change check.
- Bind a DOM ref used for focus or popup anchoring with `auto handle = UseViewHandle()` and `.With(handle)`. Use `ViewEvents::Hover` for enter and leave, `ViewEvents::KeyDown` for focused control keys, and `UseWindow().OnShortcut(Key::K, {.meta = true}, ...)` during composition for window-level `window.addEventListener('keydown', ...)` shortcuts such as `⌘K` command palettes (`ViewEvents::KeyIntercept` requires an already-focused descendant).
- Map a `<button>` with a leading SVG and visible text to `Button(icon, label)`—local `.With(Background(...), Foreground(...), Border(...))` overrides both label color and vector icon tint for secondary, outline, or ghost presets (override `ButtonStyle::disabled` in a local `Theme` when disabled transparent buttons should remain unfilled). For an icon-only action, use `IconButton(icon, accessible_name)`. Convert ternary branches returning distinct `TypedView` types explicitly (`cond ? View(a) : View(b)`). When a `<kbd>` hint or count badge needs separate layout, compose a `Row` and preserve keyboard activation, focus, pointer feedback and a single accessible button action.
- For compact segmented pill strips (`<TabsList>`), use `SegmentedButton` when all items are enabled, or `Tabs` with `TabIndicatorStyle::Pill` when individual `TabItem::Enabled(false)` states are needed (wrapping `Tabs` in an outer horizontal `ScrollView` when it should hug its tabs rather than fill the row).
- When converting JSX icon components (`lucide-react`, Tabler, brand SVGs) into `resources/images/*.svg` for `hrc`, strip `<title>` tags and invisible zero-stroke bounding `<path>` elements, and chain `Image(res).Fit(...).Tint(...)` before `.With(Frame{...})`.
- Preserve the distinction between conditional mounting (`v-if`) and retained inactive pages (`IndexedPages`). Check which state should survive a route change.
- Carry React keys or Vue `:key` values into the child views in `ForEach` or a virtual item factory. For routing, use `NavigationStack`. On Web, `web::BrowserNavigationStack` from `<huxerui/web/navigation.h>` can synchronize one stack with browser history through a route codec.

## Electron and Tauri

Separate window commands from application services. Preserve a process boundary where the application relies on isolation.

- Map custom chrome to `WindowOptions{.chrome_mode = WindowChromeMode::Custom}` and `WindowTitleBar`. Use `WindowChromeMode::None` for a frameless window and mark draggable regions with `WindowDragRegion`.
- Open additional desktop windows with `UseApplication().OpenWindow(factory, options)`. Use `MenuBar(menus)` for window commands and the application handle for tray and global shortcuts. See [window ownership](../../huxerui-app-development/references/navigation-and-window.md).
- Acquire `UseService<FilePicker>()` during composition for open and save dialogs. Retain the returned `FileReference` when an external file lacks a local path. `SaveFileAsync` takes a source `File`. For shell actions, check `ApplicationHandle::ExternalOpenSupport()` before opening a URI or revealing a file.

## React Native and Mini-Programs

React Native views commonly stack stretched children vertically. Use `Column` with `CrossAlign(CrossAxisAlignment::Stretch)` for that case. Preserve `FlatList` item IDs and check safe-area and keyboard insets before adding padding.

For a 750-unit Mini-Program canvas, scale `rpx` by the actual logical viewport width divided by 750. The factor 0.5 applies only at width 375. Map `swiper` to `Pager` and choose `ScrollView` or `VirtualList` based on the amount of content.
