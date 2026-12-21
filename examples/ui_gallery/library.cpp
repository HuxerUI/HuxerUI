#include "gallery.h"

#include <algorithm>
#include <utility>

namespace gallery {

using namespace huxerui;

namespace {

using Ids = std::vector<std::size_t>;
enum Folder : std::size_t { All, Favorites, Edited, Seceda, Braies, Lagazuoi, Imports, Archive, Trash };
constexpr std::array folders{"All photos", "Favorites", "Posters", "Seceda", "Braies", "Lagazuoi", "Imports",
                             "Contact sheets", "Trash"};
constexpr std::size_t archive_size = 10000;

bool Belongs(const AlbumPhoto& item, std::size_t folder) {
  if (item.removed) return folder == Trash;
  switch (folder) {
  case All: return true;
  case Favorites: return item.favorite;
  case Edited: return item.draft.has_value();
  case Trash: return false;
  default: return item.folder + Seceda == folder;
  }
}

[[huxerui::composable]]
View Folders(Gallery gallery, std::function<void(std::size_t)> pick) {
  const auto expanded = UseState(true);
  const auto selected = gallery.album->filter;
  const auto& c = UseTheme().colors;
  auto tree = TreeView<std::size_t>(Ids{All, Favorites, Edited, Archive, Trash}, [ink = c.on_surface_variant](auto i) {
    const std::array icons{images::camera, images::heart, images::layers, images::pin, images::pin, images::pin,
                           images::plus, images::grid, images::trash};
    return Row {
      Symbol(icons[i], ink, 15),
      Text(folders[i]).LineLimit(1).Overflow(TextOverflow::Ellipsis).With(Grow(), FontSize(13.0F)),
    }.With(Spacing(8.0F), CrossAlign(middle)).Key(i);
  }, [=](std::size_t i) {
    return TreeItemInfo{.label = folders[i], .expandable = i == All, .expanded = i == All && expanded,
                        .selected = i == selected};
  }).Children([](std::size_t i) { return i == All ? Ids{Seceda, Braies, Lagazuoi, Imports} : Ids{}; })
      .OnExpandedChanged([=](std::size_t, bool value) { expanded = value; })
      .OnSelectionChanged([=](std::size_t i, bool value) { if (value) pick(i); })
      .OnActivated(pick)
      .Label("Collections")
      .DisclosureIcon(images::right)
      .ItemExtent(38.0F);
  return Column {
    Caption("COLLECTIONS").With(Padding(8.0F)),
    Inspectable(gallery, Sample::Tree, std::move(tree)).With(Grow(), ScrollBar()),
  }.With(CrossAlign(fill), Spacing(6.0F), Padding(10.0F), Background(c.background));
}

[[huxerui::composable]]
View MovePhotos(DialogContext dialog, State<Album> album, Ids ids) {
  Views choices{Text("Move to collection", TextRole::Title)};
  for (std::size_t folder = Seceda; folder <= Imports; ++folder) {
    choices.push_back(Action(folders[folder], folder == Imports ? images::camera : images::pin, [=] {
      album.Update([&](Album& a) {
        for (auto i : ids) a.items[i].folder = folder - Seceda;
      });
      dialog.Dismiss();
    }));
  }
  return Modal(std::move(choices));
}

[[huxerui::composable]]
View Details(Gallery gallery, std::size_t i, View preview, std::optional<BottomSheetContext> sheet) {
  const auto album = gallery.album;
  const auto dialog = UseDialog();
  const auto& item = album->items[i];
  const bool star = item.favorite;
  const auto rename = [=](const TextEditingValue& name) {
    album.Update([&](Album& a) { a.items[i].name = name; });
  };
  const auto send = [=] {
    auto poster = PhotoPoster(album, i);
    poster.title = TextEditingValue::FromText(album->Name(i));
    poster.position.y = 0.67F;
    poster.stamp = poster.border = false;
    if (sheet) sheet->Dismiss();
    dialog.Show(AddScene, gallery, poster);
  };
  const auto edit = [=] {
    album.Update([i](Album& a) { a.poster = i; });
    if (sheet) sheet->Dismiss();
    gallery.page = Posters;
  };
  const auto meta = i < photos.size() ? std::string(places[photos[i].place].name) + "  ·  " + photos[i].time :
      std::to_string(item.imported.PixelWidth()) + " × " + std::to_string(item.imported.PixelHeight()) + " px";
  if (album->filter == Archive) {
    return Column {
      std::move(preview),
      Text(album->Name(i), TextRole::Title),
      Caption("10,000 frames · Sample contact sheets"),
    }.With(Spacing(12.0F), CrossAlign(fill), Padding(16.0F));
  }
  return Column {
    std::move(preview),
    Row {
      Column {
        Text(folders[item.folder + Seceda], TextRole::Title).With(FontSize(18.0F)),
        Caption(meta),
      }.With(Grow(), Spacing(3.0F)),
      IconButton(images::heart, star ? "Remove favorite" : "Add favorite")
          .OnClick([=] { album.Update([=](Album& a) { a.items[i].favorite = !star; }); })
          .With(Background(star ? UseTheme().colors.primary_container : Color::Transparent()), CornerRadius(10)),
    }.With(CrossAlign(middle)),
    Field("Photo name", Inspectable(gallery, Sample::Name,
        TextField(item.name).Placeholder(album->Name(i)).MaxLength(64).OnChanged(rename).Key(i))),
    item.removed ? View(Button("Restore photo").OnClick([=] {
      if (sheet) sheet->Dismiss();
      album.Update([i](Album& a) { a.items[i].removed = false; });
    })) : View(Column {
      Button("Make poster").OnClick(edit),
      Action("Add to film", images::film, send),
    }.With(CrossAlign(fill), Spacing(9.0F))),
  }.With(Spacing(14.0F), CrossAlign(fill), Padding(16.0F));
}

[[huxerui::composable]]
View Lightbox(Gallery gallery, Ids ids, std::size_t index, std::function<void()> back) {
  const auto album = gallery.album;
  const auto zoom = UseState(1.0F);
  const auto sheet = UseBottomSheet();
  const auto pos = static_cast<std::size_t>(std::ranges::find(ids, index) - ids.begin());
  const auto select = [=](std::size_t page) {
    zoom = 1.0F;
    album.Update([&](Album& a) { a.selected = ids[page]; });
  };
  const auto details = [=] {
    sheet.Show([=](BottomSheetContext context) { return Details(gallery, index, View{}, context); });
  };
  UseReveal(gallery, Sample::Name, details);
  Views pages;
  for (auto i : ids) {
    auto photo = Image(album->Image(i)).Fit(ImageFit::Contain);
    pages.push_back(i == index ? Magnify(std::move(photo), zoom, gallery.width, gallery.height - 240).Key(i) :
                                 View(std::move(photo).Key(i)));
  }
  auto viewer = Pager(std::move(pages), pos).DragEnabled(zoom == 1.0F).OnChanged(select)
      .With(SharedElement(index));
  return Column {
    Row {
      Action("Back", images::left, back),
      Text(album->Name(index), TextRole::Label).LineLimit(1).Overflow(TextOverflow::Ellipsis).With(Grow()),
      IconButton(images::edit, "Details").OnClick(details),
    }.With(Spacing(12.0F), CrossAlign(middle)),
    Inspectable(gallery, gallery.Inspecting(Sample::Preview) ? Sample::Preview : Sample::Zoom,
        std::move(viewer)).With(Grow()),
    Row {
      IconButton(images::left, "Previous").OnClick([=] { select((pos + ids.size() - 1) % ids.size()); }),
      Text::Format("{} / {}", pos + 1, ids.size()),
      IconButton(images::right, "Next").OnClick([=] { select((pos + 1) % ids.size()); }),
      Spacer().With(Grow()),
      IconButton(zoom > 1 ? images::reset : images::expand, "Zoom").OnClick([=] { zoom = zoom > 1 ? 1.0F : 2.0F; }),
      Text::Format("{}%", static_cast<int>(zoom * 100)).With(FontSize(13.0F)),
    }.With(Spacing(4.0F), CrossAlign(middle)),
  }.With(CrossAlign(fill), Spacing(10.0F), Padding(14.0F)).On<ViewEvents::BackRequested>(back);
}

[[huxerui::composable]]
View ContactSheet(Gallery gallery, Ids ids, std::size_t index, bool list, State<bool> selecting,
                  State<Ids> selection, ScrollController scroll, std::function<void()> open) {
  const auto album = gallery.album;
  const bool archive = album->filter == Archive;
  const bool trash = album->filter == Trash;
  const auto menu = UseMenu();
  const auto dialog = UseDialog();
  const auto& c = UseTheme().colors;
  const auto cancel = [=] {
    selection = Ids{};
    selecting = false;
  };
  const auto move = [=](Ids chosen) {
    dialog.Show(MovePhotos, album, std::move(chosen));
    cancel();
  };
  const auto remove = [=](const Ids& chosen) {
    album.Update([&](Album& a) {
      for (auto i : chosen) a.items[i].removed = !trash;
    });
    cancel();
  };
  const auto favorite = [=](const Ids& chosen, bool value) {
    album.Update([&](Album& a) {
      for (auto i : chosen) a.items[i].favorite = value;
    });
    cancel();
  };
  const auto count = archive ? archive_size : ids.size();
  const bool multi = selecting;
  const Ids marked = selection;
  const auto tile = [=, primary = c.primary, tint = c.primary_container](std::size_t row) {
    // Only the sample archive repeats the originals. Each virtual row has its own stable frame number.
    const auto i = ids[row % ids.size()];
    const bool active = !archive && (multi ? std::ranges::find(marked, i) != marked.end() : index == i);
    const auto pick = [=] {
      if (multi) {
        selection.Update([i](Ids& chosen) {
          if (!std::erase(chosen, i)) chosen.push_back(i);
        });
      } else {
        album.Update([i](Album& a) { a.selected = i; });
        if (gallery.Compact() || active) open();
      }
    };
    const bool star = album->items[i].favorite;
    const auto context = [=](Point point) {
      std::vector<MenuEntry> entries;
      if (!trash) {
        entries.emplace_back(MenuItem(star ? "Remove favorite" : "Add favorite", [=] { favorite({i}, !star); }));
        entries.emplace_back(MenuItem("Move to…", [=] { move({i}); }));
        entries.emplace_back(MenuSection{});
      }
      entries.emplace_back(MenuItem(trash ? "Restore" : "Move to trash", [=] { remove({i}); }));
      menu.ShowAt(point, std::move(entries));
    };
    View thumb = Stack {
      (multi ? active : star && !archive) ? Stack {
        Symbol(multi ? images::check : images::heart, Color::White(), 14),
      }.With(
          Frame{23.0F, 23.0F}, centered, CornerRadius(12), Background(multi ? primary : Color::Rgb(6, 14, 32, 0.38F))
      ) : View{},
    }.With(
        PhotoFill(album->Image(i)), CornerRadius(9.0F), Padding(6.0F),
        Align(HorizontalAlignment::End, VerticalAlignment::Start),
        Border{active ? primary : Color::Transparent(), 2.5F}
    );
    if (gallery.Compact() && !archive) thumb = std::move(thumb).With(SharedElement(i));
    const auto name = archive ? "Frame " + std::to_string(row + 1) : album->Name(i);
    auto title = Text(name, TextRole::Label).LineLimit(1).Overflow(TextOverflow::Ellipsis).With(FontSize(12.5F));
    View card = list ? View(Row {
      std::move(thumb).With(Frame{68.0F, 48.0F}),
      Column {
        std::move(title),
        Caption(folders[album->items[i].folder + Seceda]),
      }.With(Grow(), Spacing(3.0F)),
    }.With(Spacing(12.0F), Padding(5.0F), Background(active ? tint : Color::Transparent()), CrossAlign(middle))) :
        View(Column {
          std::move(thumb).With(Grow()),
          std::move(title),
        }.With(Spacing(6.0F), CrossAlign(fill)));
    if (!archive) {
      card = std::move(card).With(LongPressGesture{})
          .On<ViewEvents::ContextMenuRequested>(context)
          .On<LongPressEvents::Started>([=](const LongPressEvent& e) { context(e.window_position); });
    }
    return std::move(card).With(CornerRadius(9), Semantics{.role = SemanticRole::Button, .label = name})
        .OnClick(pick).Key(archive ? row : i);
  };
  View content = list ? View(VirtualList(count, tile).ItemExtent(62.0F).Controller(scroll)) :
      View(VirtualGrid(count, tile).Columns(GridColumns::Adaptive(gallery.Compact() ? 118.0F : 132.0F))
          .RowExtent(136.0F).ColumnSpacing(12.0F).RowSpacing(15.0F).Controller(scroll));
  View commands;
  if (archive) {
    commands = Inspectable(gallery, Sample::Jump, Row {
      Caption("10,000").With(Grow()),
      IconButton(images::up, "First frame").OnClick([=] { scroll.ScrollToItem(0); }),
      Button("5,000").OnClick([=] { scroll.ScrollToItem(4999); }),
      IconButton(images::right, "Last frame").OnClick([=] { scroll.ScrollToItem(count - 1); }),
    }.With(CrossAlign(middle)));
  } else if (multi) {
    commands = Row {
      Text::Format("{} selected", selection->size()).With(Grow(), FontSize(12.0F)),
      trash ? View{} : IconButton(images::heart, "Favorite").OnClick([=] { favorite(marked, true); }),
      trash ? View{} : IconButton(images::layers, "Move to").OnClick([=] { move(marked); }),
      IconButton(trash ? images::reset : images::trash, trash ? "Restore" : "Move to trash")
          .OnClick([=] { remove(marked); }),
    }.With(CrossAlign(middle), Enabled(!marked.empty()));
  }
  return Column {
    std::move(commands),
    Inspectable(gallery, list ? Sample::List : Sample::Grid, std::move(content)).With(ScrollBar(), Grow()),
  }.With(Grow(), CrossAlign(fill), Spacing(8.0F));
}

struct Panes {
  std::array<Frame, 3> frames{
      Frame{.width = 195.0F, .min_width = 164.0F, .max_width = 280.0F},
      Frame{.min_width = 230.0F},
      Frame{.width = 302.0F, .min_width = 234.0F, .max_width = 425.0F},
  };
  std::array<Grow, 3> grows{Grow(0), Grow(), Grow(0)};
};

} // namespace

[[huxerui::composable]]
View LibraryPage(Gallery gallery) {
  const auto album = gallery.album;
  const auto sheet = UseBottomSheet();
  const auto scroll = UseScrollController();
  const auto snack = UseSnackBar();
  const auto transition = UseSharedTransition();
  const auto large = UseState(false);
  const auto list = UseState(false);
  const auto selection = UseState(Ids{});
  const auto selecting = UseState(false);
  const auto query = UseState(TextEditingValue{});
  const auto panes = UseState(Panes{});
  const auto hovering = UseState(false);
  const auto picker = UseService<FilePicker>();
  const auto tasks = UseTaskScope();
  const bool compact = gallery.Compact();
  const bool sidebar = gallery.width >= 900;
  const auto folder = album->filter;
  const bool archive = folder == Archive;
  Ids ids;
  for (std::size_t i = 0; i < album->items.size(); ++i) {
    if (archive ? i < photos.size() : Belongs(album->items[i], folder) && Matches(album->Name(i), query->text)) {
      ids.push_back(i);
    }
  }
  const auto found = std::ranges::find(ids, album->selected);
  const auto index = found != ids.end() ? *found : ids.empty() ? 0 : ids.front();
  const auto change = [=](std::size_t next) {
    scroll.ScrollTo(0);
    selection = Ids{};
    selecting = false;
    query = TextEditingValue{};
    large = false;
    album.Update([next](Album& a) { a.filter = next; });
  };
  const auto browse = [=] {
    sheet.Show([=](BottomSheetContext context) {
      return Folders(gallery, [=](std::size_t i) {
        change(i);
        context.Dismiss();
      }).With(Frame{.height = 436.0F});
    });
  };
  const auto toggle = [=] { transition.Run(TweenSpec{0.26}, [large] { large = !large; }); };
  const auto import_photos = [=](std::vector<FileReference> files) {
    tasks.Launch([=]() -> Task<void> {
      try {
        auto selected = files;
        if (selected.empty()) {
          selected = co_await picker->OpenFilesAsync(FilePickerFilter{
              .name = "Photos", .extensions = {"png", "jpg", "jpeg"}, .content_types = {"image/png", "image/jpeg"},
          });
        }
        if (selected.empty()) co_return;
        std::vector<AlbumPhoto> additions;
        for (const auto& file : selected) {
          auto bytes = co_await file.ReadBytesAsync();
          if (!bytes.Succeeded()) continue;
          try {
            auto image = ImageAsset::FromEncoded(std::move(bytes).Value());
            if ((co_await image.DecodeAsync()).HasValue()) {
              additions.push_back({.name = TextEditingValue::FromText(file.Name()), .folder = Imports - Seceda,
                                   .imported = std::move(image)});
            }
          } catch (const std::exception&) {
            // A malformed file should not discard the other photos in this drop.
          }
        }
        if (!additions.empty()) {
          change(Imports);
          album.Update([&](Album& a) {
            a.selected = a.items.size();
            for (auto& item : additions) a.items.push_back(std::move(item));
          });
        }
        if (additions.size() < selected.size()) snack.Show("Some photos could not be opened");
      } catch (const std::exception& error) {
        snack.Show(std::string(error.what()));
      }
    });
  };
  const auto reveal = [=](Sample sample) {
    change(sample == Sample::Jump ? Archive : All);
    list = sample == Sample::List;
    selecting = sample == Sample::Select;
    large = sample == Sample::Zoom || (compact && (sample == Sample::Preview || sample == Sample::Name));
    if (sample == Sample::Tree && !sidebar) browse();
  };
  if (gallery.reveal->has_value()) {
    const auto sample = gallery.reveal->value();
    if (sample >= Sample::Tree && sample <= Sample::Name && !(sample == Sample::Name && compact && large)) {
      Lifecycle([=] {
        reveal(sample);
        if (!(sample == Sample::Name && compact)) gallery.reveal = std::nullopt;
      }, sample);
    }
  }
  if (large && !ids.empty()) {
    return Stack {
      Lightbox(gallery, ids, index, toggle),
    }.With(stretch, transition.Scope());
  }

  auto toolbar = Row {
    sidebar ? View{} : IconButton(images::menu, "Collections").OnClick(browse),
    Inspectable(gallery, Sample::Path, gallery.width < 370 ?
        View(Text(folders[folder], TextRole::Label).LineLimit(1).OnClick(browse)) :
        View(Breadcrumb({"Library", folders[folder]}).OnSelected([=](std::size_t) { change(All); }))).With(Grow()),
    compact || archive ? View{} : Caption(std::to_string(ids.size()) + " photos"),
    IconButton(list ? images::grid : images::list, list ? "Grid" : "List").OnClick([=] { list = !list; }),
    archive ? View{} : Inspectable(gallery, Sample::Select,
        IconButton(images::check, selecting ? "Done" : "Select photos").OnClick([=] {
          selecting = !selecting;
          selection = Ids{};
        }).With(CornerRadius(12), Background(selecting ? UseTheme().colors.primary_container : Color::Transparent()))),
    Inspectable(gallery, Sample::Drop, compact ?
        View(IconButton(images::plus, "Import photos").OnClick([=] { import_photos({}); })) :
        Action("Import", images::plus, [=] { import_photos({}); })).With(Enabled(picker->CanOpenFiles())),
  }.With(Padding(EdgeInsets::Symmetric(compact ? 6.0F : 16.0F, 9.0F)), Spacing(4.0F), CrossAlign(middle));
  auto grid = Column {
    archive ? View{} : TextField(query).LeadingIcon(images::search).Placeholder("Find a photo")
        .OnChanged([=](const TextEditingValue& text) {
          query = text;
          selection = Ids{};
        }),
    ids.empty() ? Caption("No photos here").With(Padding(15.0F)) :
        ContactSheet(gallery, ids, index, list, selecting, selection, scroll, toggle).Key(folder),
  }.With(CrossAlign(fill), Spacing(12.0F), Padding(14.0F));
  View body = std::move(grid);
  if (!compact) {
    auto preview = Stack {
      Symbol(images::expand, Color::White(), 18),
    }.With(
        Frame{.height = 185.0F}, Align(HorizontalAlignment::End, VerticalAlignment::Start), Padding(12.0F),
        PhotoFill(album->Image(index)), SharedElement(index), CornerRadius(12.0F)
    ).OnClick(toggle);
    auto detail = ScrollView {
      ids.empty() ? Caption("Select a photo").With(Padding(16.0F)) :
          Details(gallery, index, Inspectable(gallery, Sample::Preview, std::move(preview)), std::nullopt),
    }.With(Background(UseTheme().colors.background), ScrollBar());
    const std::size_t first = sidebar ? 0 : 1;
    Views columns;
    if (sidebar) columns.push_back(Folders(gallery, change).With(panes->frames[0], panes->grows[0]).Key("folders"));
    columns.push_back(std::move(body).With(panes->frames[1], panes->grows[1]).Key("photos"));
    columns.push_back(std::move(detail).With(panes->frames[2], panes->grows[2]).Key("details"));
    body = Inspectable(gallery, Sample::Split, SplitLayout(std::move(columns))
        .OnChanged([=](const std::vector<SplitChange>& changes) {
          panes.Update([&](Panes& p) {
            for (const auto& change : changes) {
              p.frames[first + change.index] = change.frame;
              p.grows[first + change.index] = change.grow;
            }
          });
        }));
  }
  auto browser = Column {
    std::move(toolbar),
    Divider(),
    std::move(body).With(Grow()),
  }.With(
      CrossAlign(fill), Border{hovering ? UseTheme().colors.primary : Color::Transparent(), 2},
      FileDropTarget::Accepts({.extensions = {"jpg", "jpeg", "png"}, .content_types = {"image/jpeg", "image/png"}})
  ).On<FileDropEvents::Entered>([=](const auto&, const auto&) { hovering = true; })
      .On<FileDropEvents::Exited>([=](const auto&, const auto&) { hovering = false; })
      .On<FileDropEvents::Dropped>([=](const auto& files, const auto&) {
        hovering = false;
        import_photos(files);
      })
      .On<FileDropEvents::Failed>([=](const IoError& error, const auto&) {
        hovering = false;
        snack.Show(error.message);
      });
  return Stack {
    std::move(browser),
  }.With(stretch, transition.Scope());
}

} // namespace gallery
