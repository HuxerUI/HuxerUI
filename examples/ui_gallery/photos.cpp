#include "gallery.h"

#include <algorithm>
#include <utility>

namespace gallery {

using namespace huxerui;

Poster PhotoPoster(const Album& album, std::size_t index) {
  if (index < photos.size()) {
    auto poster = NewPoster(index);
    if (album.Name(index) != photos[index].name) poster.title = album.items[index].name;
    return poster;
  }
  return {
      .photo = index,
      .imported = album.items[index].imported,
      .title = TextEditingValue::FromText(album.Name(index)),
      .kicker = TextEditingValue::FromText("Field notes"),
  };
}

namespace {

Poster Cover(const Album& album, std::size_t index) {
  if (album.items[index].draft) return *album.items[index].draft;
  return PhotoPoster(album, index);
}

View Grid(Views cells) {
  Views rows;
  for (std::size_t start = 0; start < cells.size(); start += 3) {
    Views row;
    for (std::size_t i = start; i < start + 3; ++i) {
      View item = i < cells.size() ? std::move(cells[i]) : View(Spacer());
      row.push_back(std::move(item).With(Grow()));
    }
    rows.push_back(Row(std::move(row)).With(Spacing(12.0F)));
  }
  return Column(std::move(rows)).With(CrossAlign(fill), Spacing(14.0F));
}

} // namespace

[[huxerui::composable]]
View AddScene(DialogContext dialog, Gallery gallery, Poster poster) {
  const auto film = gallery.films[0];
  const auto& clips = film->clips;
  const auto match = std::ranges::find_if(clips, [&](const Clip& clip) { return clip.poster.photo == poster.photo; });
  const auto slot = UseState(match == clips.end() ? 0U : static_cast<std::size_t>(match - clips.begin()));
  Views choices;
  for (std::size_t i = 0; i < clips.size(); ++i) {
    choices.push_back(Column {
      Stack {}.With(
          Frame{.height = 64.0F}, PhotoFill(clips[i].poster.Image()), CornerRadius(8),
          Border{slot == i ? UseTheme().colors.primary : Color::Transparent(), 3}
      ),
      Text("0" + std::to_string(i + 1), TextRole::Label).Align(TextAlign::Center),
    }.With(CrossAlign(fill), Spacing(6.0F)).OnClick([slot, i] { slot = i; }));
  }
  return Modal({
    Text("Add to Dolomites", TextRole::Title),
    Caption("Replace scene"),
    Grid(std::move(choices)),
    Row {
      Action("Cancel", images::left, [dialog] { dialog.Dismiss(); }),
      Spacer().With(Grow()),
      Button("Replace & preview").OnClick([=] {
        // Transfer a copy. Later edits to the print must not rewrite a published scene.
        film.Update([&](Film& value) {
          value.clips[slot].poster = poster;
          value.time = static_cast<float>(slot) * 3.0F;
        });
        dialog.Dismiss();
        gallery.project = 0;
        gallery.page = Motion;
      }),
    }.With(CrossAlign(middle)),
  });
}

namespace {

[[huxerui::composable]]
View PosterEditor(Gallery gallery, Poster poster) {
  const auto album = gallery.album;
  const auto update = [album, index = poster.photo](auto field, const auto& value) {
    album.Update([&](Album& a) {
      auto copy = Cover(a, index);
      copy.*field = value;
      a.items[index].draft = std::move(copy);
    });
  };
  Views swatches;
  constexpr std::array names{"Ivory", "Ink blue", "Lemon", "Peach", "Mint"};
  for (std::size_t i = 0; i < inks.size(); ++i) {
    const bool active = poster.ink == i;
    swatches.push_back(Stack {
      active ? Symbol(images::check, i == 1 ? Color::White() : Color::Black()) : View{},
    }.With(
        Frame{32.0F, 32.0F}, centered, Background(inks[i]), CornerRadius(16),
        Border{active ? UseTheme().colors.primary : UseTheme().colors.outline, active ? 2.0F : 1.0F},
        Tooltip(names[i]), Semantics{.role = SemanticRole::Button, .label = names[i]}
    ).OnClick([=] { update(&Poster::ink, i); }));
  }
  const bool compact = gallery.Compact();
  auto title = Field("Headline", TextField(poster.title).MaxLength(32).OnChanged([=](const TextEditingValue& value) {
    update(&Poster::title, value);
  }));
  auto kicker = Field("Kicker", TextField(poster.kicker).MaxLength(40).OnChanged([=](const TextEditingValue& value) {
    update(&Poster::kicker, value);
  }));
  const auto align = [album](std::size_t i) {
    album.Update([&](Album& a) {
      auto copy = Cover(a, a.poster);
      copy.alignment = i;
      copy.position.x = 0.5F * static_cast<float>(i);
      a.items[a.poster].draft = std::move(copy);
    });
  };
  return Column {
    Row {
      Text("Lettering", TextRole::Title).With(Grow()),
      IconButton(images::reset, "Restore original").OnClick([album] {
        album.Update([](Album& a) { a.items[a.poster].draft.reset(); });
      }),
    }.With(CrossAlign(middle)),
    std::move(title),
    std::move(kicker),
    Field("Typeface", SegmentedButton({"Italic", "Grotesk", "Serif"}, poster.typeface)
        .OnChanged([=](std::size_t i) { update(&Poster::typeface, i); })),
    Field("Alignment", Inspectable(gallery, Sample::Align,
        SegmentedButton({"Left", "Center", "Right"}, poster.alignment).OnChanged(align))),
    Field("Size    " + std::to_string(static_cast<int>(poster.size)) + " pt", Inspectable(gallery, Sample::Size,
        Slider(poster.size).Range(40, 116).Step(1).OnChanged([=](float v) { update(&Poster::size, v); }))),
    Field("Ink", Row(std::move(swatches)).With(Spacing(14.0F))),
    Divider(),
    Row {
      Text("Paper border").With(Grow()),
      Inspectable(gallery, Sample::Border,
          Switch(poster.border).OnChanged([=](bool v) { update(&Poster::border, v); })),
    }.With(CrossAlign(middle)),
    Row {
      Text("Alpine stamp").With(Grow()),
      Switch(poster.stamp).OnChanged([=](bool v) { update(&Poster::stamp, v); }),
    }.With(CrossAlign(middle)),
  }.With(Padding(18.0F), Spacing(compact ? 10.0F : 12.0F), CrossAlign(fill));
}

} // namespace

[[huxerui::composable]]
View PhotoPicker(DialogContext dialog, Gallery gallery, std::function<void(std::size_t)> pick) {
  Views choices;
  const auto album = gallery.album;
  for (std::size_t i = 0; i < album->items.size(); ++i) {
    if (album->items[i].removed) continue;
    choices.push_back(Stack {}.With(
        Frame{.height = 70.0F}, PhotoFill(album->Image(i)), CornerRadius(8.0F), Tooltip(album->Name(i))
    ).OnClick([=] { dialog.Dismiss(); pick(i); }));
  }
  return Modal({
    Text("Choose photo", TextRole::Title),
    choices.empty() ? Caption("No photos") : Grid(std::move(choices)),
  });
}

[[huxerui::composable]]
View PostersPage(Gallery gallery) {
  const auto dialog = UseDialog();
  const auto album = gallery.album;
  const Poster poster = Cover(album, album->poster);
  const bool compact = gallery.Compact();
  const float panel = std::clamp(gallery.width * 0.30F, 270.0F, 335.0F);
  const float compact_width = gallery.PinPreview() ? std::clamp((gallery.height - 448) * 0.8F, 94.0F, 350.0F) : 340.0F;
  const float width = compact ? std::clamp(gallery.width - 32, 90.0F, compact_width) :
      std::min(gallery.width - panel - 52, std::clamp((gallery.height - 230) * 0.8F, 325.0F, 465.0F));
  const float height = width * 1.25F;
  const auto move = [=](const DragEvent& event) {
    album.Update([&](Album& a) {
      auto next = Cover(a, a.poster);
      next.position = {std::clamp(event.position.x / width, 0.0F, 1.0F),
                       std::clamp(event.position.y / height, 0.0F, 1.0F)};
      a.items[a.poster].draft = std::move(next);
    });
  };
  const auto pick = [album](std::size_t i) { album.Update([i](Album& a) { a.poster = i; }); };
  const auto choose = [=] { dialog.Show(PhotoPicker, gallery, pick); };
  UseReveal(gallery, Sample::Picker, choose);
  Views strip;
  std::array<std::size_t, 5> covers{0, 1, 2, 4, 7};
  if (std::ranges::find(covers, poster.photo) == covers.end()) covers.back() = poster.photo;
  for (const auto i : covers) {
    if (album->items[i].removed) continue;
    strip.push_back(Stack {}.With(
        Frame{std::clamp(width * 0.145F, 36.0F, 59.0F), 37.0F}, PhotoFill(album->Image(i)), CornerRadius(7),
        Border{poster.photo == i ? UseTheme().colors.primary : Color::Transparent(), 2}, Tooltip(album->Name(i))
    ).OnClick([pick, i] { pick(i); }));
  }
  strip.push_back(Inspectable(gallery, Sample::Picker, IconButton(images::grid, "All photos").OnClick(choose)));
  auto board = Column {
    Inspectable(gallery, Sample::Drag, Print(poster).With(
        Frame{width, height}, Shadow{.color = Color::Rgb(5, 22, 60, 0.2F), .blur_radius = 14}, DragGesture{}
    ).On<DragEvents::Changed>(move)),
    Row(std::move(strip)).With(Spacing(compact ? 5.0F : 9.0F), CrossAlign(middle)),
  }.With(Spacing(16.0F), CrossAlign(middle), Padding(16.0F), Background(UseTheme().colors.surface_container_high));
  auto editor = PosterEditor(gallery, poster).Key(poster.photo);
  const auto send = [=] {
    album.Update([&](Album& a) { a.items[a.poster].draft = poster; });
    dialog.Show(AddScene, gallery, poster);
  };
  return Column {
    Toolbar("Poster workshop", "4:5", Button("Add to film").OnClick(send), compact),
    Divider(),
    compact ? CompactEditor(gallery, std::move(board), std::move(editor)) : View(Row {
      std::move(board).With(Grow()),
      std::move(editor).With(Frame{.width = panel}),
    }.With(CrossAlign(fill))),
  }.With(CrossAlign(fill));
}

} // namespace gallery
