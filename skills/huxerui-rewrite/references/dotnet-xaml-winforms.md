# XAML and Windows Forms

## WPF, WinUI, UWP, Avalonia, and MAUI layout

Translate the row and column sizing policies of a XAML `Grid` before choosing a layout. Preserve shared tracks or spanning constraints with a custom layout when independent rows would drift apart.

| Source layout | HuxerUI mapping |
| --- | --- |
| `RowDefinitions="Auto,*,Auto"` | `Column { Header(), Body().With(Grow()), Footer() }.With(CrossAlign(CrossAxisAlignment::Stretch))` |
| `ColumnDefinitions="240,*"` | `Row { Sidebar().With(Frame{.width = 240.0F}), Content().With(Grow()) }.With(CrossAlign(CrossAxisAlignment::Stretch))` |
| `ColumnDefinitions="2*,3*"` | Apply `Grow(2.0F)` and `Grow(3.0F)` to the two children of a row. |
| `GridSplitter` | Use `SplitLayout` and write back both `frame` and `grow` from each `SplitChange`. |
| One grid cell with overlapping children | `Stack` with `Align(HorizontalAlignment::Stretch, VerticalAlignment::Stretch)` for stretched content |
| `WrapPanel` | `Flow { ... }.With(Spacing(gap))` uses the same gap between items and lines. |
| Uniform or adaptive card collection | `VirtualGrid(items, factory).Columns(GridColumns::Fixed(n))` or `.Columns(GridColumns::Adaptive(min_width))` |

For equal-height cards, apply `CrossAlign(CrossAxisAlignment::Stretch)` to the `Row` and put a `Spacer()` above each card’s actions. On a scrolling page, a vertical `ScrollView` lets the tallest card set the row height. A bounded parent may give the spacers the remaining window height instead.

Convert `Thickness(left, top, right, bottom)` to `EdgeInsets{top, right, bottom, left}`. For `BorderThickness="1,0,0,0"` use `Border::Left(color)`. Include the source border's reserved space in the inset calculation because HuxerUI paints borders without reducing the content area.

## MVVM, templates, and controls

- For `INotifyPropertyChanged`, expose observable model fields as `State<T>`. For `ObservableCollection<T>`, use `StateList<T>` or an observable collection snapshot. Carry the original item identity into each data template's key.
- Map `ICommand.Execute` to an event such as `.OnClick([vm] { vm->Save(); })` and `CanExecute` to `.With(Enabled(vm->CanSave()))`. Keep any running, cancellation, and error states of async commands.
- Translate `DataTemplateSelector` to a function selecting a view by item kind. For a `HierarchicalDataTemplate`, pass the child provider to `TreeView(roots, row_factory, info_fn).Children(children_fn)`. Consider Lib-DataTable for a `DataGrid`.
- Resolve `ResourceDictionary` values by role. Use theme styles for visual resources and packaged resources for localized strings or images. Preserve dynamic theme changes by reading the active theme in composition.
- Map `TextBlock` runs and hyperlinks to `AttributedText` and `TextSpan::Link`. For `InlineUIContainer`, `TextInlineObject` provides a layout slot. The application supplies drawing and interaction.
- Use `Select` for read-only choices, `ComboBox` for editable suggestions, `SpinBox` for `NumberBox` and `TextField(value).Secure()` for `PasswordBox`.
- For `ExtendsContentIntoTitleBar`, configure `WindowOptions{.chrome_mode = WindowChromeMode::Custom}` and place `WindowTitleBar` in the layout. Use `Backdrop(BackdropFilter::GaussianBlur(sigma))` for in-app blur. Check the host separately if the source depends on desktop wallpaper or system materials.

## Windows Forms

Identify which pixel dimensions came from designer scaling and which positions came from `Dock` or `Anchor`. Rebuild those relationships in logical units and check the result at multiple display scales.

- Combine top and bottom docked controls in a `Column` with a growing center. Use a `Row` for left and right docking. Preserve the docking order where edges intersect.
- For a dialog footer anchored to the bottom right, use `Row { Spacer(), cancel_button, ok_button }` and preserve keyboard default and cancel actions.
- Map `NotifyIcon` to `UseApplication().SystemTray()`. For `BackgroundWorker`, await `RunWorker` for blocking work and apply the result on the application thread. Stop form-specific timers and subscriptions when their owner is removed.
