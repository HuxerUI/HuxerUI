#include "gallery.h"

#include <algorithm>
#include <cctype>
#include <memory>
#include <type_traits>
#include <utility>

namespace gallery {

using namespace huxerui;

namespace {

constexpr std::array accents{
    Color::Rgb(23, 93, 236), Color::Rgb(0, 121, 99), Color::Rgb(112, 65, 206),
    Color::Rgb(180, 47, 99), Color::Rgb(185, 75, 18),
};
constexpr std::array labels{"Explore", "Planner", "Library", "Posters", "Motion"};

View HuxerUIBrandMark() {
  return Canvas([](PaintContext& paint, Size size) {
    const float sx = size.width / 240.0F;
    const float sy = size.height / 240.0F;
    const auto pt = [sx, sy](float x, float y) -> Point { return {x * sx, y * sy}; };
    const Rect full{0.0F, 0.0F, size.width, size.height};

    const Brush blue_grad = LinearGradient{
        .start = {0.0F, 0.0F},
        .end = {1.0F, 1.0F},
        .stops = {{0.0F, Color::Rgb(56, 189, 248)}, {1.0F, Color::Rgb(37, 99, 235)}},
    };
    const Brush aqua_grad = LinearGradient{
        .start = {0.0F, 1.0F},
        .end = {1.0F, 0.0F},
        .stops = {
            {0.0F, Color::Rgb(52, 211, 153)},
            {0.52F, Color::Rgb(34, 211, 238)},
            {1.0F, Color::Rgb(56, 189, 248)},
        },
    };
    const Brush sky_grad = LinearGradient{
        .start = {1.0F, 0.0F},
        .end = {0.0F, 1.0F},
        .stops = {{0.0F, Color::Rgb(14, 165, 233)}, {1.0F, Color::Rgb(125, 211, 252)}},
    };

    paint.FillPath(
        Path{}.MoveTo(pt(28, 81)).LineTo(pt(88, 21)).LineTo(pt(88, 81)).LineTo(pt(28, 141)).Close(),
        blue_grad, full
    );
    paint.FillPath(
        Path{}.MoveTo(pt(212, 159)).LineTo(pt(152, 219)).LineTo(pt(152, 159)).LineTo(pt(212, 99)).Close(),
        blue_grad, full
    );
    paint.FillPath(
        Path{}.MoveTo(pt(28, 155)).LineTo(pt(88, 95)).LineTo(pt(138, 95)).LineTo(pt(28, 205)).Close(),
        aqua_grad, full
    );
    paint.FillPath(
        Path{}.MoveTo(pt(212, 85)).LineTo(pt(152, 145)).LineTo(pt(102, 145)).LineTo(pt(212, 35)).Close(),
        aqua_grad, full
    );
    paint.FillPath(
        Path{}.MoveTo(pt(28, 219)).LineTo(pt(88, 159)).LineTo(pt(88, 219)).Close(),
        sky_grad, full
    );
    paint.FillPath(
        Path{}.MoveTo(pt(212, 21)).LineTo(pt(152, 81)).LineTo(pt(152, 21)).Close(),
        sky_grad, full
    );
  }).With(Frame{.width = 28.0F, .height = 28.0F});
}

} // namespace

View Symbol(ImageResource image, Color tint, float size) {
  return Image(image).Fit(ImageFit::Contain).Tint(tint).With(Frame{.width = size, .height = size});
}

[[huxerui::composable]]
View Caption(std::string text) {
  return Text(std::move(text)).With(FontSize(12.5F), Foreground(UseTheme().colors.on_surface_variant));
}

View Field(std::string label, View control) {
  return Column {
    Caption(std::move(label)),
    std::move(control),
  }.With(Spacing(6.0F), CrossAlign(fill));
}

[[huxerui::composable]]
View Action(std::string label, ImageResource icon, std::function<void()> click) {
  const auto& theme = UseTheme();
  return Row {
    Symbol(icon, theme.colors.on_surface),
    Text(std::move(label), TextRole::Label).With(FontSize(13.0F)),
  }.With(
      Padding(EdgeInsets::Symmetric(10.0F, 8.0F)), Spacing(7.0F), CrossAlign(middle), CornerRadius(9.0F),
      Border{theme.colors.outline, 1.0F}, theme.interactions.indication
  ).OnClick(std::move(click));
}

View Toolbar(std::string title, std::string detail, View action, bool compact) {
  return Row {
    Text(std::move(title), TextRole::Title).With(FontSize(compact ? 17.0F : 20.0F)),
    compact ? View{} : Caption("/    " + detail),
    Spacer().With(Grow()),
    std::move(action),
  }.With(Spacing(8.0F), CrossAlign(middle), Padding(EdgeInsets::Symmetric(compact ? 12.0F : 22.0F, 12.0F)));
}

View Picker(std::vector<std::string> items, std::size_t selected, std::function<void(std::size_t)> change) {
  return Select(std::move(items), selected, [](const std::string& name) {
    return Text(name).LineLimit(1).With(FontSize(13.0F)).Key(name);
  }).OnChanged(std::move(change));
}

SurfaceStyle UseGlass(bool enabled) {
  const auto& c = UseTheme().colors;
  Color background = c.surface;
  background.alpha = enabled ? 0.79F : 1.0F;
  return {
      .background = background,
      .border = Border{Color::Rgb(255, 255, 255, 0.31F), 1.0F},
      .corner_radii = CornerRadii{20.0F},
      .backdrop = enabled ? std::optional{BackdropFilter::GaussianBlur(16.0F)} : std::nullopt,
  };
}

[[huxerui::composable]]
View Modal(Views children) {
  return ScrollView {
    Column(std::move(children)).With(Padding(20.0F), Spacing(16.0F), CrossAlign(fill)),
  }.With(Frame{.width = 392.0F, .max_height = 530.0F}, UseEnvironment<DialogStyle>().surface);
}

View CompactEditor(Gallery gallery, View preview, View controls) {
  if (gallery.PinPreview()) {
    return Column {
      gallery.height < 420 ? View{} : std::move(preview),
      ScrollView {
        std::move(controls),
      }.With(Grow(), ScrollBar()).Key("controls"),
    }.With(Grow(), CrossAlign(fill));
  }
  return Column {
    std::move(preview),
    std::move(controls),
  }.With(CrossAlign(fill));
}

[[huxerui::composable]]
View Magnify(View content, State<float> zoom, float width, float height) {
  const auto offset = UseState(Point{});
  const auto move = [=](float factor, Point delta) {
    const float scale = std::clamp(zoom * factor, 1.0F, 4.0F);
    const float x = width * (scale - 1) / 2;
    const float y = height * (scale - 1) / 2;
    offset = Point{std::clamp(offset->x + delta.x, -x, x), std::clamp(offset->y + delta.y, -y, y)};
    zoom = scale;
  };
  View frame = Stack {
    View(content).With(Scale(zoom), Offset(zoom == 1.0F ? Point{} : static_cast<Point>(offset))),
  }.With(stretch, ClipChildren(), MultiTapGesture{}, TransformGesture{})
      .On<MultiTapEvents::Recognized>([=](const MultiTapEvent&) {
        offset = Point{};
        zoom = zoom > 1.0F ? 1.0F : 2.0F;
      })
      .On<TransformEvents::Changed>([=](const TransformEvent& event) { move(event.scale, event.pan); });
  if (zoom > 1.0F) {
    frame = std::move(frame).With(DragGesture{}).On<DragEvents::Changed>([=](const DragEvent& event) {
      move(1, event.delta);
    });
  }
  return frame;
}

bool Matches(const std::string& text, const std::string& query) {
  if (query.empty()) return true;
  return std::ranges::search(text, query, [](unsigned char a, unsigned char b) {
    return std::tolower(a) == std::tolower(b);
  }).begin() != text.end();
}

void UseReveal(Gallery gallery, Sample sample, std::function<void()> show) {
  const bool pending = gallery.reveal->has_value() && gallery.reveal->value() == sample;
  Lifecycle([=] {
    if (!pending) return;
    gallery.reveal = std::nullopt;
    show();
  }, pending);
}

[[huxerui::composable]]
View Inspectable(Gallery gallery, Sample sample, View control) {
  if (gallery.Inspecting(sample)) {
    return View(control).With(Shadow{.color = UseTheme().colors.primary, .spread = 2.0F});
  }
  return control;
}

namespace {

struct Example {
  Page page;
  const char* title;
  const char* location;
  const char* code;
};

constexpr std::array examples{
    Example{Explore, "Button", "Booking", R"(Button("Add to trip").OnClick(reserve))"},
    Example{Explore, "SpinBox", "Travelers", "SpinBox(guests).Range(1, 8).Decimals(0)"},
    Example{Explore, "SegmentedButton", "Departure", "SegmentedButton(times, visit.time).OnChanged(pick)"},
    Example{Explore, "ComboBox", "Destination search", "ComboBox(query, places).OnSelected(select)"},
    Example{Explore, "Flow · Chip", "Time of day", "Chip(label, selected).OnChanged(filter)"},
    Example{Explore, "Popup · BottomSheet", "Filters", "popup.Show(anchor, Filters)"},
    Example{Explore, "RangeSlider", "Price per person", "RangeSlider(low, high).Range(0, 50).Step(1)"},
    Example{Explore, "RadioButton", "Sort by price", R"(RadioButton("Price", by_price).OnChanged(sort))"},
    Example{Explore, "RefreshBox", "Pull to refresh", "RefreshBox(feed, refreshing).OnRefresh(refresh)"},
    Example{Explore, "BackdropFilter", "Booking surface", "BackdropFilter::GaussianBlur(16.0F)"},
    Example{Planner, "Dialog", "Add stop", "dialog.Show(EditStop, gallery, stop)"},
    Example{Planner, "DatePicker", "Trip dates", "DatePicker(start).OnChanged(reschedule)"},
    Example{Planner, "TimePicker", "Time of a stop", "TimePicker(time).Step(std::chrono::minutes{5})"},
    Example{Planner, "VirtualList · Keys", "Daily itinerary",
            "VirtualList(stops, row).ItemExtent(68).Controller(scroll)"},
    Example{Planner, "DragGesture", "Swap stop times", "handle.With(DragGesture{.axis = Axis::Vertical})"},
    Example{Planner, "Canvas · TransformGesture", "Trail map",
            "map.With(TransformGesture{}).On<TransformEvents::Changed>(move)"},
    Example{Planner, "Checkbox", "Packing list", "Checkbox(label, packed).OnChanged(toggle)"},
    Example{Planner, "ProgressBar", "Packing progress", "ProgressBar(packed / 4.0F)"},
    Example{Planner, "Menu · LongPressGesture", "Stop actions", "menu.ShowAt(point, entries)"},
    Example{Library, "TreeView", "Collections", "TreeView<Id>(roots, row, info).Children(children)"},
    Example{Library, "SplitLayout", "Resizable panes", "SplitLayout{folders, photos, details}.OnChanged(resize)"},
    Example{Library, "Breadcrumb", "Collection path", R"(Breadcrumb({"Library", folder}).OnSelected(browse))"},
    Example{Library, "VirtualGrid", "Thumbnails", "VirtualGrid(count, tile).Columns(GridColumns::Adaptive(132))"},
    Example{Library, "VirtualList", "Photo details", "VirtualList(count, row).ItemExtent(62)"},
    Example{Library, "ScrollController", "10,000 frames", "scroll.ScrollToItem(4999)"},
    Example{Library, "FileDropTarget · FilePicker", "Import photos",
            "auto files = co_await picker->OpenFilesAsync(filter)"},
    Example{Library, "Selection", "Batch actions", "selection.Update([i](auto& ids) { ids.push_back(i); })"},
    Example{Library, "SharedElement", "Photo preview", "preview.With(SharedElement(index))"},
    Example{Library, "Pager · MultiTapGesture", "Swipe or double-tap", "Pager(pages, index).DragEnabled(zoom == 1)"},
    Example{Library, "TextField", "Photo name", "TextField(name).MaxLength(64).OnChanged(rename)"},
    Example{Posters, "Slider", "Lettering", "Slider(size).Range(40, 116).Step(1).OnChanged(resize)"},
    Example{Posters, "Switch", "Paper border", "Switch(poster.border).OnChanged(set_border)"},
    Example{Posters, "SegmentedButton", "Text alignment", "SegmentedButton(labels, alignment).OnChanged(align)"},
    Example{Posters, "DragGesture", "Move headline",
            "Print(poster).With(DragGesture{}).On<DragEvents::Changed>(move)"},
    Example{Posters, "Dialog · Image", "Cover photo", "dialog.Show(PhotoPicker, gallery, pick)"},
    Example{Motion, "Select · PageTransition", "Scene transition",
            "preview.With(PageTransition{.replace = transition})"},
    Example{Motion, "Slider", "Transition duration", "Slider(duration).Range(0.2F, 1.8F).Step(0.1F)"},
    Example{Motion, "IconButton", "Playback", R"(IconButton(icon, "Playback").OnClick(toggle))"},
    Example{Motion, "Slider", "Scrub timeline", "Slider(player.clock).Range(0, total).OnChanged(seek)"},
};

static_assert(examples.size() == static_cast<std::size_t>(Sample::Scrub) + 1);

Sample FirstExample(std::size_t page) {
  const auto found = std::ranges::find(examples, page, &Example::page);
  return static_cast<Sample>(found - examples.begin());
}

[[huxerui::composable]]
View Index(DialogContext context, Gallery gallery) {
  const auto query = UseState(TextEditingValue{});
  const auto& c = UseTheme().colors;
  Views entries;
  for (std::size_t page = 0; page < labels.size(); ++page) {
    bool first = true;
    for (std::size_t i = 0; i < examples.size(); ++i) {
      const auto& item = examples[i];
      if (item.page != page || !Matches(std::string(labels[page]) + " " + item.title + " " + item.location,
                                        query->text)) continue;
      const auto sample = static_cast<Sample>(i);
      if (gallery.Compact() && (sample == Sample::Split || sample == Sample::Glass)) continue;
      if (gallery.width < 370 && sample == Sample::Path) continue;
      if (first) {
        entries.push_back(Text(labels[page], TextRole::Title).With(FontSize(16.0F), Padding(9.0F)));
        first = false;
      }
      const auto jump = [=] {
        context.Dismiss();
        gallery.page = page;
        gallery.inspect = sample;
        gallery.reveal = sample;
      };
      entries.push_back(Row {
        Column {
          Text(item.title, TextRole::Label),
          Caption(item.location),
        }.With(Grow(), Spacing(3.0F)),
        Symbol(images::right, c.on_surface_variant, 14.0F),
      }.With(
          CrossAlign(middle), Padding(10.0F), CornerRadius(9.0F), UseTheme().interactions.indication,
          Background(gallery.Inspecting(sample) ? c.primary_container : Color::Transparent())
      ).OnClick(jump).Key(i));
    }
  }
  if (entries.empty()) entries.push_back(Caption("No matching components"));
  return Column {
    Row {
      Text("Inspect", TextRole::Title).With(Grow()),
      Caption("HuxerUI Gallery"),
    }.With(CrossAlign(middle)),
    TextField(query).LeadingIcon(images::search).Placeholder("Find a component or interaction")
        .OnChanged([=](const TextEditingValue& value) { query = value; }),
    ScrollView {
      Column(std::move(entries)).With(CrossAlign(fill)),
    }.With(Grow(), ScrollBar()),
  }.With(
      Frame{.width = 408.0F, .height = std::min(558.0F, gallery.height - 32.0F)}, Padding(18.0F),
      Spacing(12.0F), CrossAlign(fill), UseEnvironment<DialogStyle>().surface
  );
}

[[huxerui::composable]]
View Inspector(Gallery gallery) {
  const auto dialog = UseDialog();
  const auto& sample = examples[static_cast<std::size_t>(gallery.inspect->value())];
  const auto& c = UseTheme().colors;
  auto pick = Action(sample.title, images::search, [=] { dialog.Show(Index, gallery); });
  const bool sheet = gallery.Inspecting(Sample::Filters) && gallery.Compact();
  auto code = Text(sheet ? "sheet.Show(Filters)" : sample.code).Style({Font::Monospace(12.0F), c.on_surface});
  View content = gallery.Compact() ? View(Column {
    std::move(pick),
    std::move(code),
  }.With(Spacing(6.0F))) : View(Row {
    std::move(pick),
    std::move(code).With(Grow()),
  }.With(Spacing(16.0F), CrossAlign(middle)));
  return std::move(content).With(Padding(EdgeInsets::Symmetric(14.0F, 9.0F)), Background(c.surface_container_high));
}

[[huxerui::composable]]
View Appearance(Gallery gallery) {
  Views swatches;
  constexpr std::array names{"Cobalt", "Jade", "Iris", "Berry", "Ember"};
  for (std::size_t i = 0; i < accents.size(); ++i) {
    const bool selected = gallery.accent == i;
    swatches.push_back(Stack {
      Stack {
        selected ? Symbol(images::check, Color::White()) : View{},
      }.With(Frame{28.0F, 28.0F}, centered, CornerRadius(14.0F), Background(accents[i])),
    }.With(
        Frame{36.0F, 36.0F}, centered, CornerRadius(18.0F),
        Border{selected ? accents[i] : Color::Transparent(), 2.0F}, Tooltip(names[i]),
        Semantics{.role = SemanticRole::Button, .label = names[i]}
    ).OnClick([gallery, i] { gallery.accent = i; }));
  }
  return Column {
    Text("Huxer Design", TextRole::Title),
    SegmentedButton({"System", "Light", "Dark"}, gallery.appearance)
        .OnChanged([gallery](std::size_t value) { gallery.appearance = value; }),
    Field("Accent", Row(std::move(swatches)).With(Spacing(10.0F))),
    Row {
      Text("Frosted glass").With(Grow()),
      Switch(gallery.glass).OnChanged([gallery](bool on) { gallery.glass = on; }),
    }.With(CrossAlign(middle)),
  }.With(
      Frame{.width = 296.0F}, Padding(18.0F), Spacing(16.0F), CrossAlign(fill), UseEnvironment<DialogStyle>().surface
  );
}

[[huxerui::composable]]
View Header(Gallery gallery) {
  using Bar = std::conditional_t<desktop, WindowTitleBar, Row>;
  const bool stacked = gallery.StackedTabs();
  const bool compact = gallery.Compact();
  const bool icon_only = desktop ? gallery.width < 530 : gallery.width < 370 || (!compact && gallery.width < 845);
  const auto anchor = UseViewHandle();
  const auto popup = UsePopup();
  auto tabs = UseEnvironment<TabsStyle>();
  tabs.minimum_height = stacked ? stacked_tabs_height : gallery.BarHeight();
  tabs.label_style.font = Font::System(compact ? 11.8F : 13.5F).WithWeight(FontWeight::Medium);
  tabs.minimum_item_width = 0;
  tabs.item_padding = EdgeInsets::Symmetric(compact ? 1.0F : 7.0F, 0);
  tabs.expand_items = true;
  tabs.divider_height = 0;
  auto nav = Tabs({"Explore", "Planner", "Library", "Posters", "Motion"}, gallery.page)
      .OnChanged([gallery](std::size_t page) { gallery.page = page; });
  const auto dialog = UseDialog();
  const auto inspect = [=] {
    if (gallery.inspect->has_value()) {
      gallery.inspect = std::nullopt;
      gallery.reveal = std::nullopt;
    } else {
      dialog.Show(Index, gallery);
    }
  };
  View navigation;
  if (stacked) {
    navigation = Spacer().With(Grow());
  } else if (desktop) {
    // WindowTitleBar reserves the system controls. Leave space around the tabs for dragging.
    navigation = Stack {
      ProvideEnvironment(tabs, std::move(nav).With(Frame{.max_width = 446.0F})),
    }.With(Grow(), centered, Padding(EdgeInsets::Symmetric(24.0F, 0)));
  } else {
    const float width = std::clamp(gallery.width - 280.0F, 0.0F, 462.0F);
    navigation = ProvideEnvironment(tabs, std::move(nav).With(Frame{.width = width}));
  }
  const bool center_tabs = !desktop && !stacked;
  auto bar = Bar {
    HuxerUIBrandMark(),
    desktop && gallery.width < 410 ? View{} : Text("HuxerUI", TextRole::Title).With(FontSize(15.0F)),
    desktop && gallery.width < 470 ? View{} : Text("Gallery").With(FontSize(15.0F)),
    center_tabs ? Spacer().With(Grow()) : View{},
    std::move(navigation),
    center_tabs ? Spacer().With(Grow()) : View{},
    IconButton(images::palette, "Huxer Design").With(anchor, Tooltip("Appearance")).OnClick([=] {
      popup.Show(anchor, [gallery] { return Appearance(gallery); },
                 {.placement = {AnchorSide::Below, AnchorAlignment::End}, .trap_focus = true});
    }),
    icon_only
        ? View(IconButton(images::code, "Inspect").OnClick(inspect))
        : Action(gallery.inspect->has_value() ? "Close" : "Inspect", images::code, inspect),
  }.With(
      Frame{.height = gallery.BarHeight()}, Padding(EdgeInsets::Symmetric(compact ? 10.0F : 18.0F, 0)),
      Spacing(4.0F), CrossAlign(middle)
  );
  return Column {
    std::move(bar),
    stacked ? ProvideEnvironment(tabs, std::move(nav)) : View{},
    Divider(),
  }.With(CrossAlign(fill));
}

[[huxerui::composable]]
View Shell(Gallery gallery) {
  const std::size_t page = gallery.page;
  View body;
  switch (page) {
  case Explore: body = ExplorePage(gallery); break;
  case Planner: body = PlannerPage(gallery); break;
  case Library: body = LibraryPage(gallery); break;
  case Posters: body = PostersPage(gallery); break;
  case Motion: body = MotionPage(gallery); break;
  }
  const bool inspecting = gallery.inspect->has_value();
  auto segments = UseEnvironment<SegmentedButtonStyle>();
  segments.minimum_segment_width = 0.0F;
  segments.padding = EdgeInsets::Symmetric(5.0F, 7.0F);
  segments.label_style.font = Font::System(12.5F).WithWeight(FontWeight::Medium);
  if (page != Library && page != Explore && !gallery.PinPreview()) {
    const auto scroll = UseScrollController();
    body = ScrollView {
      std::move(body),
    }.Controller(scroll).With(ScrollBar());
    const std::optional<Sample> sample = gallery.inspect;
    Lifecycle([=] {
      if (!sample) return;
      const bool low = *sample == Sample::Size || *sample == Sample::Border || *sample == Sample::Duration ||
          *sample == Sample::Scrub || *sample == Sample::Play || *sample == Sample::Map;
      scroll.ScrollTo(low ? scroll.MaxOffset() : 0.0F);
    }, sample);
  }
  return ProvideEnvironment(segments, Column {
    Header(gallery),
    inspecting ? Inspector(gallery) : View{},
    std::move(body).With(Grow()).Key(page),
  }.With(CrossAlign(fill), Background(UseTheme().colors.surface)));
}

} // namespace

View App() {
  const auto size = UseWindow().ClientSize();
  const auto page = UseState<std::size_t>(Explore);
  const auto sample = UseState(std::optional<Sample>{});
  const auto reveal = UseState(std::optional<Sample>{});
  Gallery gallery{
      page, sample, reveal, UseState<std::size_t>(0), UseState<std::size_t>(0), UseState(true),
      UseState(Visit{}), UseState(Trip{}), UseState(Album{}), UseState<std::size_t>(0),
      {UseState(NewFilm(false)), UseState(NewFilm(true))}, UseState(std::make_shared<FormCache>()),
      size.width, size.height,
  };
  Lifecycle([page, sample, reveal] {
    if (sample->has_value() && examples[static_cast<std::size_t>(sample->value())].page != page) {
      sample = FirstExample(page);
      reveal = std::nullopt;
    }
  }, std::size_t{page});
  const bool dark = gallery.appearance == 0 ? UseSystemThemeBrightness() == ThemeBrightness::Dark :
      gallery.appearance == 2;
  auto theme = dark ? HuxerDarkThemeSpec() : HuxerLightThemeSpec();
  auto& colors = theme.colors;
  colors.primary = accents[gallery.accent];
  colors.on_primary = Color::White();
  colors.on_primary_container = dark ? Color::Rgb(164, 190, 255) : colors.primary;
  colors.primary_container = colors.primary;
  colors.primary_container.alpha = dark ? 0.22F : 0.11F;
  theme.interactions.focus_ring.color = colors.primary;
  return Theme {
    HuxerThemeDefinition(theme, {.glass = gallery.glass}),
    Shell(gallery),
  };
}

} // namespace gallery

const huxerui::Application application{
    gallery::App,
    {
        .window = {
            .title = "HuxerUI Gallery",
            .initial_size = {1040.0F, 740.0F},
            .minimum_size = huxerui::Size{320.0F, 460.0F},
            .chrome_mode = gallery::desktop ? huxerui::WindowChromeMode::Custom : huxerui::WindowChromeMode::System,
            .title_bar_height = gallery::title_bar_height,
        },
        .viewport_breakpoints = huxerui::ViewportBreakpoints{700.0F, 920.0F},
#if defined(HUXERUI_ENABLE_PROFILING) && HUXERUI_ENABLE_PROFILING
        .show_debug_overlay = true,
#endif
    }
};
