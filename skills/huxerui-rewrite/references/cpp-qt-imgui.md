# Qt Widgets, QML, and Dear ImGui

## Keep reusable C++ logic

Identify which models, codecs, and algorithms work independently of the source UI. Keep Qt ownership and event delivery intact for objects still shared with Qt. At the HuxerUI boundary, convert `QString` to UTF-8 and keep text offsets in the units expected by the destination API. Watch for borrowed string views that outlive the conversion buffer.

For a `Q_PROPERTY` with a change signal, expose the current value as `State<T>` or adapt the existing signal to update it on the application thread. Release subscriptions when their receiving scope ends. Move blocking work to `RunWorker` when the operation is independent of Qt's event loop and thread affinity.

## Qt Widgets

| Qt construct | HuxerUI mapping |
| --- | --- |
| `QMainWindow`, `QDockWidget` | Use `MenuBar(menus)` and place a flexible `DockLayout(items, tree)` between the tool and status bars. Preserve panel IDs, selected tabs, and split sizes in the controlled `DockTree`. |
| `QVBoxLayout`, `QHBoxLayout` | Convert `setContentsMargins(l, t, r, b)` to `Padding(EdgeInsets{t, r, b, l})` and `setSpacing(s)` to `Spacing(s)`. Use `Spacer().With(Grow(weight))` for stretch. |
| `QFormLayout`, `QGridLayout` | Align form labels with a shared column width. For an external caption, keep `.Label(...)` on `TextField` or `SpinBox` and set `TextFieldStyle::label_placement` to `TextFieldLabelPlacement::Hidden`. Use a custom layout for spans or width negotiation across rows. |
| `QStackedWidget`, `QTabWidget` | Use `IndexedPages(pages, current_index)` and bind `Tabs` to the same index for tabbed pages. |
| `QSplitter` | Use `SplitLayout` with the matching `Orientation`. In `OnChanged`, apply both `change.frame` and `change.grow` for each `change.index`. |
| `QScrollArea` | Use `ScrollView(content).ScrollBothAxes()` when both axes scroll. Verify how the original widget resizes to the viewport. |
| `QListView`, `QTreeView` | Use `VirtualList` or `TreeView(roots, row_factory, info_fn).Children(children_fn)`. Preserve selection and expansion by model ID across sorting and filtering. |
| `QComboBox` | Use `Select` for fixed choices and `ComboBox` for editable text with suggestions. |
| `QLineEdit`, `QPlainTextEdit` | Use `TextField`, with `.Secure()` for passwords or `.LineLimits(TextFieldLineLimits::MultiLine())` for multiline plain text. Check rich document requirements separately for `QTextEdit`. |
| `QShortcut`, `QSystemTrayIcon` | Use `UseWindow().OnShortcut(...)` for window-local commands and `UseApplication().SystemTray()` for the tray. Reserve OS-wide shortcuts for commands that must work outside the app. |
| `QPainter` in `paintEvent` | Record standalone drawing through `Canvas` or use a node extension for decoration. |
| `.qrc`, `tr()` and `.ts` | Move artwork and translated catalogs into [packaged resources](../../huxerui-app-development/references/resources-files-network.md). Convert positional substitutions from `%1`, `%2` to `{0}`, `{1}`. Review plural forms separately. |

For SVGs from `.qrc`, preserve any positioning and inline class-based styles before removing unsupported `x`, `y`, `xml:space` and `class` attributes from the root `<svg>`. `hrc` accepts plain `<title>` elements.

## QML and Qt Quick

- For `anchors.fill` with margins, use a stretched child inside an inset parent. Use `Stack` alignment for `anchors.centerIn` or edge pins. Express sibling chains such as `anchors.top: header.bottom` with adjacent children in a column. Map `font.pixelSize` directly to logical units and convert `font.pointSize` using the source logical DPI (typically `points * 96 / 72` on desktop).
- Move property bindings into the composition that reads their inputs. Preserve whether an invisible item still participates in layout and retains state.
- Translate `Repeater` to `ForEach` for a small group and use a virtual layout for a long `ListView` or `GridView`. A 200 ms `Behavior on opacity` maps to `Opacity(AnimateTo(alpha, TweenSpec{0.20, Easing::EaseInOut}))` with a `float` target.

## Dear ImGui

Separate frame-time actions from declarations. Translate `if (ImGui::Button("Run")) StartJob()` to `Button("Run").OnClick(...)`. Move persistent local variables to the owning panel or model. Carry `PushID` or hidden `##` identity into stable keys, especially when visible labels repeat.

- Group `SameLine()` runs into rows. A scrolling `BeginChild` can become a `ScrollView`. For `ImGuiListClipper`, provide a virtual item factory.
- Use `DockLayout` for docked panels and `SplitLayout` for resizable inspector columns. For spreadsheet-style `BeginTable` content, check Lib-DataTable.
- Map `InputText` buffers to controlled editing values. Convert `InputInt` to `SpinBox(value).Decimals(0)` and `DragFloatRange2` to `RangeSlider(start, end)`. Handle changes through callbacks.
- Move draw-list commands to `Canvas`. For continuous visual feedback, schedule frames only while active and invalidate retained paint when the visual state changes.
