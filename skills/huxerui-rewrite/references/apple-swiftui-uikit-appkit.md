# SwiftUI, UIKit, and AppKit

## SwiftUI ownership and effects

| SwiftUI | HuxerUI |
| --- | --- |
| `@State`, `@Binding` | Use `UseState(initial)` for local ownership. Pass the handle by value to a child, or accept a controlled value and emit a change. |
| `@StateObject`, `@ObservedObject`, `@Observable` | Keep the model at its original lifetime boundary and observe its `State<T>` fields. Rebuilding a view should preserve the owned model. |
| `@Environment` | Supply subtree values with `ProvideEnvironment`. Read `UseSystemThemeBrightness()` for the host appearance and `UseTheme().brightness` for the inherited palette. |
| `.onAppear`, `.onDisappear` | For mount-bound work, call `Lifecycle([] { OnMount(); return [] { OnUnmount(); }; })` during composition. Retained pages can disappear while still mounted. Gate visibility-dependent work on the selected page or window lifecycle. |
| `.task(id: query)` | Capture a task scope during composition, launch the request in `Lifecycle(setup, query)` and cancel it in cleanup. Use the same [keyed effect pattern as Compose](compose-android-arkui.md#state-and-effects). |

## SwiftUI layout and presentation

For a badge built with `.padding(.horizontal, 10).padding(.vertical, 4).background(...).overlay(...).padding(.leading, 8)`, combine the inner insets as `Padding(EdgeInsets::Symmetric(10.0F, 4.0F))` on the decorated text. Keep the last 8 points outside the capsule. Use row spacing only if that gap applies to every adjacent pair.

- `VStack` and `HStack` center their children across the stack by default. Preserve this with `CrossAlign(CrossAxisAlignment::Center)` and supply the measured `Spacing`. For `ZStack(alignment: .topTrailing)`, check layout direction before mapping to physical `Stack` alignment.
- For `LazyVStack` or a long `List`, use `VirtualList`. For an adaptive `LazyVGrid`, use `VirtualGrid(items, factory).Columns(GridColumns::Adaptive(160.0F))`. Map `OutlineGroup` to `TreeView(roots, row_factory, info_fn).Children(children_fn)`.
- For `NavigationStack(path:)`, own a typed navigation path and pass it to `NavigationStack(root_factory, path_state, route_builder)`. When collapsing a `NavigationSplitView` to a single pane, preserve the selected detail and Back behavior.
- For `TabView`, share the index with `IndexedPages` or a swipeable `Pager`. Map `SecureField` to `TextField(value).Secure()` and `TextEditor` to `TextField(value).LineLimits(TextFieldLineLimits::MultiLine())`.
- Match `.sheet`, `.alert`, `.popover`, and `.contextMenu` to `UseBottomSheet()`, `UseDialog()`, `UsePopup()`, and `UseMenu()`. Bind an anchor for popovers. For `.matchedGeometryEffect`, match IDs with `SharedElement` or `SharedBounds`.
- For translucent materials, inspect the destination theme's floating surfaces before adding `Backdrop(BackdropFilter::GaussianBlur(sigma))`. Check contrast over actual content.

## UIKit

Translate Auto Layout or SnapKit edge constraints to parent insets and stretch. For `UIStackView`, use equal `Grow` factors for equal shares, or `MainAlign(MainAxisAlignment::SpaceBetween)` for distributed gaps. Keep a custom layout for dependencies between measured siblings.

Carry diffable data source IDs into keyed table or collection rows. Keep controller-owned state outside short-lived cells. For a retained UIKit control such as a map, use the [platform view bridge](../../huxerui-app-development/references/platform-views.md).

Check for existing keyboard notification observers before enabling SDK avoidance. Default `KeyboardAvoidance::Resize` already adjusts the viewport. For a fixed page, choose `Overlay` and attach `AvoidKeyboard` to the accessory bar. Limit `PreventFocusChange{}` to non-editing controls so a field in the bar can still acquire focus.

## AppKit

- For full-size content, use `WindowOptions{.chrome_mode = WindowChromeMode::Custom, .title_bar_height = 38.0F}` and `WindowTitleBar`. The title bar reserves space for window controls.
- Move application commands to macOS-only `AppOptions::menu_bar` and per-window menus to `MenuBar(menus)`. It publishes to the system menu bar and returns an empty `View` on macOS. Apply the theme to a nonempty parent.
- Map `NSSplitViewController` to `SplitLayout` and persist both `frame` and `grow` changes. For `NSOutlineView`, use the disclosure, expansion, and indent guide options of `TreeView`.
- For `NSStatusItem`, obtain `UseApplication().SystemTray()` and register activation once. Check availability before hiding the last window.
