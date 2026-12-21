#include "gallery.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace gallery {

using namespace huxerui;

namespace {

using Date = std::chrono::year_month_day;
constexpr std::array weekdays{"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};
constexpr std::array months{"January", "February", "March", "April", "May", "June",
                            "July", "August", "September", "October", "November", "December"};

Date Day(const Trip& trip, std::size_t offset) {
  return trip.start + std::chrono::days{static_cast<int>(offset)};
}

std::string Month(Date date) {
  return months[static_cast<unsigned>(date.month()) - 1];
}

std::string DayLabel(Date date, bool brief = false) {
  const std::string name = weekdays[std::chrono::weekday{date}.c_encoding()];
  const auto day = std::to_string(static_cast<unsigned>(date.day()));
  return brief ? name.substr(0, 3) + " " + day : name + ", " + day + " " + Month(date);
}

std::string Digits(int n) {
  return std::string(n < 10 ? "0" : "") + std::to_string(n);
}

std::string Clock(int minutes) {
  return Digits(minutes / 60) + ":" + Digits(minutes % 60);
}

std::string Price(int euros) {
  return "€" + std::to_string(euros);
}

void SaveStop(Gallery gallery, Stop stop) {
  gallery.trip.Update([&](Trip& trip) {
    const auto found = std::ranges::find(trip.stops, stop.id, &Stop::id);
    if (found != trip.stops.end()) {
      *found = stop;
    } else {
      if (!stop.id) stop.id = trip.next_id++;
      trip.stops.push_back(stop);
    }
    trip.day = stop.day;
    trip.active = stop.id;
  });
}

View Detail(std::string label, std::string value) {
  return Row {
    Caption(std::move(label)).With(Grow()),
    Text(std::move(value), TextRole::Label),
  }.With(CrossAlign(middle));
}

[[huxerui::composable]]
View Pass(DialogContext dialog, Gallery gallery, Stop stop) {
  const auto& place = places[stop.place];
  return Modal({
    Row {
      Symbol(images::ticket, UseTheme().colors.primary, 22.0F),
      Text("Trip pass", TextRole::Title),
    }.With(Spacing(8.0F), CrossAlign(middle)),
    Stack {
      Image(place.scenes[1]).Fit(ImageFit::Cover),
      Column {
        Spacer().With(Grow()),
        Text(place.name, TextRole::Title).With(FontSize(24.0F), Foreground(Color::White())),
      }.With(Padding(14.0F)),
    }.With(Frame{.height = 128.0F}, stretch, CornerRadius(12.0F), ClipChildren()),
    Detail(stop.name, Price(stop.guests * place.price)),
    Detail(DayLabel(Day(gallery.trip, stop.day)), Clock(stop.minute)),
    Detail("Travelers", std::to_string(stop.guests)),
    Canvas([ink = Color::Rgb(31, 47, 72)](PaintContext& paint, Size size) {
      for (float x = 0; x < size.width;) {
        const float width = 1.0F + static_cast<int>(x) % 4;
        paint.DrawRect({x, 0, width, size.height}, ink);
        x += width + 1 + static_cast<int>(x) % 3;
      }
    }).With(Frame{.height = 36.0F}),
    Caption("Gallery preview · Not valid for travel"),
    Button("View in planner").OnClick([=] {
      dialog.Dismiss();
      gallery.page = Planner;
    }),
  });
}

[[huxerui::composable]]
View Reservation(Gallery gallery) {
  const auto dialog = UseDialog();
  const Visit visit = gallery.visit;
  const auto& place = places[visit.place];
  const auto& theme = UseTheme();
  const auto& stops = gallery.trip->stops;
  const auto saved = std::ranges::find_if(stops, [visit](const Stop& stop) {
    return stop.guests && stop.place == visit.place && stop.day == visit.day;
  });
  const int minute = place.times[visit.time];
  const bool same = saved != stops.end() && saved->minute == minute && saved->guests == visit.guests;
  const Stop stop{saved == stops.end() ? 0 : saved->id, visit.day, visit.place, minute, place.activity, visit.guests};
  const auto start = Day(gallery.trip, 0);
  const auto end = Day(gallery.trip, 2);
  const auto month = start.month() == end.month() ? Month(start) : Month(start) + " – " + Month(end);
  Views dates_row;
  for (std::size_t i = 0; i < 3; ++i) {
    const auto date = Day(gallery.trip, i);
    const bool selected = i == visit.day;
    const auto ink = Foreground(selected ? theme.colors.on_primary : theme.colors.on_surface);
    dates_row.push_back(Column {
      Text(DayLabel(date, true).substr(0, 3)).With(FontSize(12.0F), ink),
      Text(std::to_string(static_cast<unsigned>(date.day())), TextRole::Label).With(FontSize(15.0F), ink),
    }.With(
        Grow(), Padding(7.0F), CrossAlign(middle), CornerRadius(9.0F),
        Background(selected ? theme.colors.primary : Color::Transparent()),
        Border{selected ? theme.colors.primary : theme.colors.outline, 1.0F},
        Semantics{.role = SemanticRole::Button, .label = DayLabel(date)}, theme.interactions.indication
    ).OnClick([=] { gallery.visit.Update([i](Visit& v) { v.day = i; }); }));
  }
  Views controls{
    Row {
      Column {
        Text(place.activity, TextRole::Title).With(FontSize(21.0F)),
        Caption(place.detail),
      }.With(Grow(), Spacing(4.0F)),
      Symbol(place.icon, theme.colors.on_surface, 21.0F),
    }.With(CrossAlign(middle)),
    Column {
      Detail(month, std::to_string(static_cast<int>(start.year()))),
      Row(std::move(dates_row)).With(Spacing(7.0F)),
    }.With(Spacing(8.0F), CrossAlign(fill)),
    Field("Start time", Inspectable(gallery, Sample::Departure, SegmentedButton({
        Clock(place.times[0]), Clock(place.times[1]), Clock(place.times[2])}, visit.time)
        .OnChanged([gallery](std::size_t index) { gallery.visit.Update([index](Visit& v) { v.time = index; }); }))),
    Row {
      Column {
        Text("Travelers", TextRole::Label),
        Caption(Price(place.price) + " per person"),
      }.With(Grow(), Spacing(3.0F)),
      Inspectable(gallery, Sample::Guests, SpinBox(visit.guests).Range(1, 8).Decimals(0)
          .ButtonPlacement(SpinBoxButtonPlacement::Split)
          .OnChanged([gallery](double value) {
            gallery.visit.Update([value](Visit& v) { v.guests = static_cast<int>(value); });
          })).With(Frame{.width = 124.0F}),
    }.With(CrossAlign(middle)),
    Divider(),
    Row {
      Text(same ? "In your trip" : "Total", TextRole::Label).With(Grow()),
      Text(Price(visit.guests * place.price), TextRole::Title).With(FontSize(23.0F)),
    }.With(CrossAlign(middle)),
    Inspectable(gallery, Sample::Reserve,
        Button(same ? "View in planner" : stop.id ? "Update trip" : "Add to trip  +").OnClick([=] {
          SaveStop(gallery, stop);
          if (same) gallery.page = Planner;
          else dialog.Show(Pass, gallery, stop);
        }).With(Frame{.height = 44.0F})),
  };
  return Column(std::move(controls)).With(
      Padding(gallery.Compact() ? 18.0F : 23.0F), Spacing(gallery.Compact() ? 14.0F : 20.0F), CrossAlign(fill),
      UseGlass(gallery.glass && !gallery.Compact())
  );
}

[[huxerui::composable]]
View Destination(Gallery gallery, std::function<void()> discover) {
  const bool compact = gallery.Compact();
  const auto& place = places[gallery.visit->place];
  const float width = std::clamp(gallery.width * (compact ? 0.21F : 0.105F), 65.0F, 108.0F);
  const float scale = compact ? 0.13F : gallery.visit->place == 2 ? 0.092F : 0.106F;
  const auto font = Font::Named(serif, std::clamp(gallery.width * scale, 42.0F, 120.0F));
  Views options;
  for (std::size_t i = 0; i < places.size(); ++i) {
    const bool selected = gallery.visit->place == i;
    options.push_back(Column {
      Stack {}.With(
          Frame{width, width * 0.64F}, PhotoFill(photos[i].image), CornerRadius(10.0F),
          Border{Color::White(), selected ? 3.0F : 0.6F}
      ),
      Text(places[i].name, selected ? TextRole::Label : TextRole::Body)
          .With(FontSize(12.0F), Foreground(Color::White())),
    }.With(
        CrossAlign(middle), Spacing(7.0F), CornerRadius(10.0F),
        Semantics{.role = SemanticRole::Button, .label = places[i].name}, UseTheme().interactions.indication
    ).OnClick([gallery, i] {
      gallery.visit.Update([i](Visit& v) { v.place = v.day = i; v.time = 0; });
    }));
  }
  return Column {
    Row {
      Symbol(images::pin, Color::White()),
      Text(std::string(place.area) + "  ·  ITALY", TextRole::Label).With(FontSize(12.0F), Foreground(Color::White())),
    }.With(Spacing(7.0F), CrossAlign(middle)),
    Text(place.name).Style({font.WithSlant(FontSlant::Italic), Color::White()}).LineLimit(1),
    Text(std::string(place.elevation) + (compact ? "" : "    ·    Dolomites"), TextRole::Label)
        .With(FontSize(13.0F), Foreground(Color::White())),
    Text("More to explore  ↓", TextRole::Label).With(
        FontSize(13.0F), Foreground(Color::White()), Padding(EdgeInsets::Symmetric(0, 10.0F)),
        UseTheme().interactions.indication
    ).OnClick(discover),
    Spacer().With(Grow()),
    Row(std::move(options)).With(Spacing(compact ? 11.0F : 15.0F)),
  };
}

struct Filters {
  float low = 0;
  float high = 50;
  bool by_price = false;
  std::array<bool, 3> activities{true, true, true};
};

[[huxerui::composable]]
View Refine(Gallery gallery, State<Filters> filters, std::function<void()> close) {
  const Filters current = filters;
  const auto draft = UseState(current);
  Views activities;
  for (std::size_t i = 0; i < places.size(); ++i) {
    activities.push_back(Checkbox(places[i].activity, draft->activities[i]).OnChanged([=](bool checked) {
      draft.Update([=](Filters& f) { f.activities[i] = checked; });
    }));
  }
  const auto sort = [=](bool value) { draft.Update([=](Filters& f) { f.by_price = value; }); };
  return Column {
    Text("Filter experiences", TextRole::Title),
    Field("Price per person  ·  " + Price(static_cast<int>(draft->low)) + " – " + Price(static_cast<int>(draft->high)),
        Inspectable(gallery, Sample::Budget, RangeSlider(draft->low, draft->high).Range(0, 50).Step(1)
            .OnChanged([=](float low, float high) {
              draft.Update([=](Filters& f) { f.low = low; f.high = high; });
            }))),
    Field("Activities", Column(std::move(activities)).With(Spacing(3.0F))),
    Field("Sort by", Inspectable(gallery, Sample::Sort, Row {
      RadioButton("Featured", !draft->by_price).OnChanged([=](bool on) { if (on) sort(false); }),
      RadioButton("Price", draft->by_price).OnChanged([=](bool on) { if (on) sort(true); }),
    }.With(Spacing(12.0F)))),
    Row {
      Action("Reset", images::reset, [=] { draft = Filters{}; }),
      Spacer().With(Grow()),
      Button("Apply").OnClick([=] {
        filters = static_cast<const Filters&>(draft);
        close();
      }),
    }.With(CrossAlign(middle)),
  }.With(CrossAlign(fill), Padding(20.0F), Spacing(14.0F));
}

[[huxerui::composable]]
View Discover(Gallery gallery, ScrollController scroll, float top, std::size_t edition, std::function<void()> refresh) {
  const auto query = UseState(TextEditingValue{});
  const auto period = UseState<std::size_t>(0);
  const auto filters = UseState(Filters{});
  const auto popup = UsePopup();
  const auto anchor = UseViewHandle();
  const auto sheet = UseBottomSheet();
  const bool compact = gallery.Compact();
  const auto show = [=] {
    if (compact) {
      sheet.Show([=](BottomSheetContext context) {
        return Refine(gallery, filters, [=] { context.Dismiss(); });
      });
    } else {
      popup.Show(anchor, [=](PopupContext context) {
        return ScrollView {
          Refine(gallery, filters, [=] { context.Dismiss(); }),
        }.With(Frame{.width = 328.0F, .max_height = 408.0F}, UseEnvironment<DialogStyle>().surface);
      }, {.placement = {AnchorSide::Below, AnchorAlignment::End}, .trap_focus = true});
    }
  };
  UseReveal(gallery, Sample::Discover, [=] { scroll.ScrollTo(top); });
  UseReveal(gallery, Sample::Chips, [=] { scroll.ScrollTo(top); });
  const auto open_filters = [=] {
    scroll.ScrollTo(top);
    show();
  };
  UseReveal(gallery, Sample::Filters, open_filters);
  UseReveal(gallery, Sample::Budget, open_filters);
  UseReveal(gallery, Sample::Sort, open_filters);
  const auto clear = [=] {
    query = TextEditingValue{};
    period = 0;
    filters = Filters{};
  };
  std::vector<std::string> suggestions;
  for (const auto& place : places) {
    if (Matches(place.name, query->text) || Matches(place.area, query->text) || Matches(place.activity, query->text)) {
      suggestions.emplace_back(place.name);
    }
  }
  auto search = ComboBox(query, suggestions).LeadingIcon(images::search).Placeholder("Destination or activity")
      .OnChanged([=](const TextEditingValue& text) { query = text; })
      .OnSelected([=](std::size_t, const TextEditingValue& text) { query = text; });
  Views times;
  constexpr std::array labels{"Any time", "Morning", "Afternoon", "Evening"};
  for (std::size_t i = 0; i < labels.size(); ++i) {
    times.push_back(Chip(labels[i], period == i).OnChanged([=](bool on) { period = on ? i : 0; }));
  }
  std::vector<std::size_t> picks;
  for (std::size_t j = 0; j < photos.size(); ++j) {
    const auto i = (j + edition) % photos.size();
    const auto& place = places[i % 3];
    const int time = place.times[i / 3];
    const std::size_t slot = time < 720 ? 1 : time < 1080 ? 2 : 3;
    if ((period == 0 || period == slot) && filters->activities[i % 3] && place.price >= filters->low &&
        place.price <= filters->high && std::ranges::find(suggestions, place.name) != suggestions.end()) {
      picks.push_back(i);
    }
  }
  if (filters->by_price) {
    std::ranges::stable_sort(picks, {}, [](std::size_t i) { return places[i % 3].price; });
  }
  Views rows;
  const std::size_t columns = compact ? 1 : 3;
  for (std::size_t start = 0; start < picks.size(); start += columns) {
    Views cards;
    for (std::size_t column = 0; column < columns; ++column) {
      if (start + column >= picks.size()) {
        cards.push_back(Spacer().With(Grow()));
        continue;
      }
      const auto i = picks[start + column];
      const auto& place = places[i % 3];
      const auto choose = [=] {
        gallery.visit.Update([=](Visit& visit) { visit.place = visit.day = i % 3; visit.time = i / 3; });
        scroll.ScrollTo(0);
      };
      cards.push_back(Column {
        Stack {
          Text(Clock(place.times[i / 3]), TextRole::Label).With(
              Padding(8.0F), Foreground(Color::White()), Background(Color::Rgb(5, 22, 49, 0.56F)), CornerRadius(9)
          ),
        }.With(
            Frame{.height = compact ? 165.0F : std::clamp(gallery.width * 0.16F, 120.0F, 240.0F)},
            PhotoFill(place.scenes[i / 3]), Padding(11.0F), CornerRadius(14.0F),
            Align(HorizontalAlignment::Start, VerticalAlignment::End)
        ),
        Row {
          Text(place.name, TextRole::Title).With(Grow(), FontSize(17.0F)),
          Text(Price(place.price), TextRole::Label),
        }.With(CrossAlign(middle)),
        Caption(place.activity),
      }.With(Grow(), Spacing(7.0F), CrossAlign(fill), CornerRadius(14), UseTheme().interactions.indication)
          .OnClick(choose).Key(i));
    }
    rows.push_back(Row(std::move(cards)).With(Spacing(18.0F)));
  }
  if (rows.empty()) {
    rows.push_back(Column {
      Caption("No experiences match your search."),
      Action("Clear filters", images::reset, clear),
    }.With(Spacing(12.0F)));
  }
  return Column {
    Row {
      Text("More to explore", TextRole::Title).With(FontSize(compact ? 22.0F : 27.0F), Grow()),
      IconButton(images::reset, "Refresh suggestions").OnClick(refresh),
    }.With(CrossAlign(middle)),
    Row {
      Inspectable(gallery, Sample::Discover, std::move(search)).With(Grow()),
      Inspectable(gallery, Sample::Filters, Action("Filters", images::tune, show).With(anchor)),
    }.With(Spacing(9.0F), CrossAlign(middle)),
    Inspectable(gallery, Sample::Chips, Flow(std::move(times)).With(Spacing(7.0F))),
    Column(std::move(rows)).With(Spacing(22.0F), CrossAlign(fill)),
  }.With(Padding(compact ? 17.0F : 38.0F), Spacing(16.0F), CrossAlign(fill));
}

[[huxerui::composable]]
View TripDates(DialogContext dialog, Gallery gallery) {
  const auto start = UseState(Day(gallery.trip, 0));
  return Modal({
    Text("First day of the trip", TextRole::Title),
    Caption("All three days move together, including your reservations."),
    Inspectable(gallery, Sample::Date, DatePicker(start).OnChanged([=](Date date) { start = date; })),
    Button("Update dates").OnClick([=] {
      gallery.trip.Update([=](Trip& trip) { trip.start = Date(start); });
      dialog.Dismiss();
    }),
  });
}

[[huxerui::composable]]
View EditStop(DialogContext dialog, Gallery gallery, Stop stop) {
  const auto name = UseState(TextEditingValue::FromText(stop.name));
  const auto day = UseState(stop.day);
  const auto place = UseState(stop.place);
  const auto time = UseState(std::chrono::minutes{stop.minute});
  const auto clock = UseState(gallery.Inspecting(Sample::Time));
  if (clock) {
    return Modal({
      Text("Start time", TextRole::Title),
      Inspectable(gallery, Sample::Time, TimePicker(time).Step(std::chrono::minutes{5})
          .OnChanged([=](std::chrono::minutes value) { time = value; })),
      Button("Done").OnClick([=] { clock = false; }),
    });
  }
  std::vector<std::string> dates;
  for (std::size_t i = 0; i < 3; ++i) dates.push_back(DayLabel(Day(gallery.trip, i)));
  const bool valid = name->text.find_first_not_of(" \t") != std::string::npos;
  return Modal({
    Text(stop.id ? "Edit stop" : "Add stop", TextRole::Title),
    TextField(name).Label("Activity").MaxLength(40).OnChanged([name](const TextEditingValue& text) { name = text; }),
    Field("Location", Picker({places[0].name, places[1].name, places[2].name}, place,
                            [place](std::size_t value) { place = value; })),
    Field("Day", Picker(std::move(dates), day, [day](std::size_t value) { day = value; })),
    Field("Start time", Action(Clock(static_cast<int>(time->count())), images::edit, [=] { clock = true; })),
    Row {
      Action("Cancel", images::left, [dialog] { dialog.Dismiss(); }),
      Spacer().With(Grow()),
      Button("Save stop").OnClick([=] {
        SaveStop(gallery, {stop.id, day, place, static_cast<int>(time->count()), name->text});
        dialog.Dismiss();
      }).With(Enabled(valid)),
    }.With(CrossAlign(middle)),
  });
}

constexpr float stop_height = 68.0F;

void SwapStops(State<Trip> trip, int id, int other) {
  trip.Update([=](Trip& t) {
    const auto a = std::ranges::find(t.stops, id, &Stop::id);
    const auto b = std::ranges::find(t.stops, other, &Stop::id);
    if (a == t.stops.end() || b == t.stops.end() || a->guests || b->guests || a->day != b->day) return;
    std::swap(a->minute, b->minute);
    if (a->minute == b->minute) std::iter_swap(a, b);
    t.active = id;
  });
}

[[huxerui::composable]]
View StopRow(Gallery gallery, Stop stop, bool selected, std::vector<int> order) {
  const auto& c = UseTheme().colors;
  const auto menu = UseMenu();
  const auto dialog = UseDialog();
  const auto snack = UseSnackBar();
  const auto dy = UseState(0.0F);
  const auto anchor = UseViewHandle();
  const auto actions = [=]() -> std::vector<MenuEntry> {
    if (stop.guests) return {MenuItem("Show pass", [=] { dialog.Show(Pass, gallery, stop); })};
    return {
      MenuItem("Edit stop", [=] { dialog.Show(EditStop, gallery, stop); }),
      MenuItem("Duplicate on next day", [=] {
        auto copy = stop;
        copy.id = 0;
        copy.day = (copy.day + 1) % 3;
        SaveStop(gallery, copy);
      }),
    };
  };
  if (selected) UseReveal(gallery, Sample::Menu, [=] { menu.Show(anchor, actions()); });
  auto grip = stop.guests ? Symbol(images::ticket, c.on_surface_variant) :
      Inspectable(gallery, Sample::Reorder, Symbol(images::menu, c.on_surface_variant, 16.0F)
          .With(Frame{30.0F, 36.0F}, DragGesture{.axis = Axis::Vertical}, Tooltip("Drag to swap start times"))
          .On<DragEvents::Changed>([=](const DragEvent& event) { dy = event.translation.y; })
          .On<DragEvents::Canceled>([=](const DragEvent&) { dy = 0; })
          .On<DragEvents::Ended>([=](const DragEvent& event) {
            dy = 0;
            const auto from = std::ranges::find(order, stop.id) - order.begin();
            const auto to = from + std::lround(event.translation.y / stop_height);
            if (to < 0 || to >= static_cast<std::ptrdiff_t>(order.size()) || from == to) return;
            if (!order[to]) snack.Show("Reserved times are fixed");
            else SwapStops(gallery.trip, stop.id, order[to]);
          }));
  return Row {
    Caption(Clock(stop.minute)),
    Stack {
      Symbol(stop.guests ? places[stop.place].icon : images::pin, selected ? c.on_primary : c.on_surface_variant),
    }.With(
        Frame{32.0F, 32.0F}, centered, CornerRadius(16), Background(selected ? c.primary : c.surface_container_high)
    ),
    Column {
      Text(stop.name, TextRole::Label).LineLimit(1).Overflow(TextOverflow::Ellipsis)
          .With(Foreground(selected ? c.on_primary_container : c.on_surface)),
      Caption(places[stop.place].name),
    }.With(Grow(), Spacing(3.0F)),
    std::move(grip),
  }.With(
      anchor, Spacing(9.0F), Padding(9.0F), CrossAlign(middle), CornerRadius(10.0F), LongPressGesture{},
      Offset(Point{0, dy}), Background(dy != 0 ? c.surface_container_high :
          selected ? c.primary_container : Color::Transparent()), UseTheme().interactions.indication
  ).OnClick([gallery, stop] { gallery.trip.Update([&](Trip& trip) { trip.active = stop.id; }); })
      .On<ViewEvents::ContextMenuRequested>([=](Point point) { menu.ShowAt(point, actions()); })
      .On<LongPressEvents::Started>([=](const LongPressEvent& e) { menu.ShowAt(e.window_position, actions()); });
}

[[huxerui::composable]]
View Packing(Gallery gallery) {
  const auto trip = gallery.trip;
  const auto count = std::ranges::count(trip->packed, true);
  const auto expanded = UseState(false);
  UseReveal(gallery, Sample::Packing, [=] { expanded = true; });
  UseReveal(gallery, Sample::Progress, [=] { expanded = true; });
  Views items;
  if (expanded) {
    constexpr std::array names{"Hiking boots", "Water bottle", "Camera", "Rain jacket"};
    for (std::size_t i = 0; i < names.size(); ++i) {
      items.push_back(Checkbox(names[i], trip->packed[i]).OnChanged([=](bool on) {
        trip.Update([=](Trip& value) { value.packed[i] = on; });
      }));
    }
  }
  return Column {
    Row {
      Text("Packing list", TextRole::Label).With(Grow()),
      Caption(std::to_string(count) + " / 4"),
      Symbol(expanded ? images::up : images::right, UseTheme().colors.on_surface_variant, 15),
    }.With(Spacing(10.0F), CrossAlign(middle), Padding(6.0F)).OnClick([=] { expanded = !expanded; }),
    Inspectable(gallery, Sample::Progress, ProgressBar(static_cast<float>(count) / 4.0F)),
    Inspectable(gallery, Sample::Packing, Column(std::move(items)).With(Spacing(3.0F))),
  }.With(Spacing(8.0F), CrossAlign(fill));
}

[[huxerui::composable]]
View StopDetail(Gallery gallery, Stop stop) {
  const auto dialog = UseDialog();
  const auto snack = UseSnackBar();
  const auto& place = places[stop.place];
  const auto edit = [=] {
    if (stop.guests) {
      const auto slot = std::ranges::find(place.times, stop.minute) - place.times.begin();
      gallery.visit = Visit{stop.place, stop.day, static_cast<std::size_t>(slot), stop.guests};
      gallery.page = Explore;
    } else {
      dialog.Show(EditStop, gallery, stop);
    }
  };
  const auto remove = [=] {
    dialog.Show("Remove stop?", "Remove " + stop.name + " from your trip?", "Remove", "Cancel", [=] {
      gallery.trip.Update([&](Trip& trip) {
        std::erase_if(trip.stops, [&](const Stop& item) { return item.id == stop.id; });
        trip.active = 0;
      });
      snack.Show("Stop removed", "Undo", [=] {
        if (stop.guests && std::ranges::any_of(gallery.trip->stops, [&](const Stop& item) {
              return item.guests && item.place == stop.place && item.day == stop.day;
            })) return;
        SaveStop(gallery, stop);
      });
    });
  };
  return Row {
    gallery.width >= 870 ? Stack {}.With(
        Frame{116.0F, 88.0F}, PhotoFill(photos[stop.place].image), CornerRadius(10.0F)
    ) : View{},
    Column {
      Caption(Clock(stop.minute) + "  ·  " + place.name),
      Text(stop.name, TextRole::Title).LineLimit(1).Overflow(TextOverflow::Ellipsis).With(FontSize(16.0F)),
      Row {
        stop.guests ? Button("Pass").OnClick([=] { dialog.Show(Pass, gallery, stop); }) : View{},
        Action("Edit", images::edit, edit),
        IconButton(images::trash, "Remove stop").OnClick(remove),
      }.With(Spacing(6.0F), CrossAlign(middle)),
    }.With(Grow(), Spacing(5.0F)),
  }.With(CrossAlign(middle), Padding(14.0F), Spacing(14.0F), UseGlass(gallery.glass));
}

[[huxerui::composable]]
View RouteMap(Gallery gallery, std::vector<Stop> stops, int selected_id, float height) {
  const auto& c = UseTheme().colors;
  const float panel = std::clamp(gallery.width * 0.4F, 326.0F, 470.0F);
  const float width = gallery.Compact() ? gallery.width : gallery.width - panel;
  const float area = height - 155.0F;
  const auto active = std::ranges::find(stops, selected_id, &Stop::id);
  const std::size_t n = stops.size();
  std::vector<Point> points;
  Views marks;
  for (std::size_t i = 0; i < n; ++i) {
    const float t = n == 1 ? 0.5F : static_cast<float>(i) / static_cast<float>(n - 1);
    const Point point{width * (0.2F + 0.6F * t), area * (0.78F - 0.4F * std::sin(3.14F * t))};
    points.push_back(point);
    const auto stop = stops[i];
    const bool selected = selected_id == stop.id;
    if (n > 6 && !selected) continue;
    marks.push_back(Text(n <= 4 ? Clock(stop.minute) : std::to_string(i + 1), TextRole::Label).Align(TextAlign::Center)
        .VerticalAlign(TextVerticalAlign::Center)
        .With(
            Frame{n <= 4 ? 65.0F : 36.0F, 36.0F}, CornerRadius(18.0F),
            Offset(Point{point.x - width / 2, point.y - height / 2}),
            Foreground(selected ? Color::White() : c.on_surface), Background(selected ? c.primary : c.surface),
            UseTheme().interactions.indication
        ).OnClick([=] { gallery.trip.Update([&](Trip& trip) { trip.active = stop.id; }); }).Key(stop.id));
  }
  const auto zoom = UseState(1.0F);
  auto map = Stack {
    Image(images::terrain).Fit(ImageFit::Cover),
    Canvas([points, color = c.primary](PaintContext& paint, Size) {
      if (points.size() < 2) return;
      Path path;
      path.MoveTo(points.front());
      for (std::size_t i = 1; i < points.size(); ++i) {
        const auto a = points[i - 1];
        const auto b = points[i];
        path.CubicTo({a.x + 44, a.y}, {b.x - 44, b.y - 20}, b);
      }
      paint.StrokePath(path, Color::White(), StrokeStyle{.width = 7});
      paint.StrokePath(path, color, StrokeStyle{.width = 3.5F, .dash_pattern = {9, 5}});
    }),
    Stack(std::move(marks)).With(centered),
  }.With(stretch);
  return Stack {
    Magnify(std::move(map), zoom, width, height),
    Column {
      Row {
        Text::Format(TextRole::Label, "DOLOMITES   /   DAY 0{}", gallery.trip->day + 1)
            .With(Grow(), FontSize(12.0F), Foreground(Color::Rgb(24, 77, 74))),
        IconButton(zoom == 1 ? images::plus : images::reset, "Zoom map")
            .With(Background(c.surface), CornerRadius(20))
            .OnClick([=] { zoom = zoom == 1 ? 1.5F : 1.0F; }),
      }.With(CrossAlign(middle)),
      Spacer().With(Grow()),
      active == stops.end() ? View{} : StopDetail(gallery, *active),
    }.With(CrossAlign(fill), Padding(gallery.Compact() ? 12.0F : 20.0F)),
  }.With(Frame{.height = height}, stretch, ClipChildren());
}

} // namespace

[[huxerui::composable]]
View ExplorePage(Gallery gallery) {
  const auto visit = gallery.visit;
  const bool compact = gallery.Compact();
  const float height = compact ? std::clamp(gallery.width * 0.72F, 270.0F, 400.0F)
                               : std::max(550.0F, gallery.height - gallery.HeaderHeight());
  const auto image = places[visit->place].scenes[visit->time];
  const auto scroll = UseScrollController();
  const auto refreshing = UseState(false);
  const auto edition = UseState<std::size_t>(0);
  const auto tasks = UseTaskScope();
  const auto snack = UseSnackBar();
  const float top = height + (compact ? 420.0F : 0.0F);
  const auto refresh = [=] {
    if (refreshing) return;
    refreshing = true;
    tasks.Launch([=]() -> Task<void> {
      co_await Delay(std::chrono::milliseconds{450});
      edition += 1;
      refreshing = false;
      if (scroll.Offset() < height) {
        snack.Show("Fresh suggestions", "Explore", [=] { scroll.ScrollTo(top); });
      }
    });
  };
  const std::optional<Sample> sample = gallery.inspect;
  Lifecycle([=] {
    if (sample && *sample <= Sample::Departure) scroll.ScrollTo(compact ? height : 0.0F);
    if (sample == Sample::Refresh || sample == Sample::Glass) scroll.ScrollTo(0);
  }, sample);
  const auto hero = Stack {
    Image(image).Fit(ImageFit::Cover),
    Canvas([](PaintContext& paint, Size size) {
      const Rect bounds{0, 0, size.width, size.height};
      paint.DrawRect(bounds, LinearGradient{
          .start = {}, .end = {0.62F, 0.28F},
          .stops = {{0, Color::Rgb(6, 22, 53, 0.56F)}, {1, Color::Transparent()}},
      });
      paint.DrawRect(bounds, LinearGradient{
          .start = {0, 1}, .end = {0, 0.68F},
          .stops = {{0, Color::Rgb(4, 22, 44, 0.7F)}, {1, Color::Transparent()}},
      });
    }),
    Row {
      Destination(gallery, [=] { scroll.ScrollTo(top); }).With(Grow()),
      compact ? View{} : Stack {
        Inspectable(gallery, Sample::Glass, Reservation(gallery)),
      }.With(Frame{.width = std::clamp(gallery.width * 0.33F, 290.0F, 350.0F)},
             Align(HorizontalAlignment::Stretch, VerticalAlignment::Center)),
    }.With(Padding(compact ? 18.0F : gallery.width < 850 ? 24.0F : 44.0F), CrossAlign(fill)),
  }.With(Frame{.height = height}, stretch, ClipChildren());
  auto feed = ScrollView {
    Column {
      hero,
      compact ? Reservation(gallery) : View{},
      Discover(gallery, scroll, top, edition, refresh),
    }.With(CrossAlign(fill)),
  }.Controller(scroll).With(ScrollBar());
  return Inspectable(gallery, Sample::Refresh, RefreshBox(std::move(feed), refreshing).OnRefresh(refresh));
}

[[huxerui::composable]]
View PlannerPage(Gallery gallery) {
  const auto dialog = UseDialog();
  const std::size_t day = gallery.trip->day;
  const std::array controllers{UseScrollController(), UseScrollController(), UseScrollController()};
  const auto scroll = controllers[day];
  std::vector<Stop> list;
  for (const auto& item : gallery.trip->stops) {
    if (item.day == day) list.push_back(item);
  }
  std::ranges::stable_sort(list, {}, &Stop::minute);
  const auto found = std::ranges::find(list, gallery.trip->active, &Stop::id);
  const int active = found != list.end() ? found->id : list.empty() ? 0 : list.front().id;
  std::vector<int> order;
  for (const auto& stop : list) order.push_back(stop.guests ? 0 : stop.id);
  const auto select_day = [gallery](std::size_t next) {
    gallery.trip.Update([next](Trip& trip) {
      trip.day = next;
      trip.active = 0;
    });
  };
  const bool compact = gallery.Compact();
  const auto add = [=] { dialog.Show(EditStop, gallery, Stop{0, day, day, 870, ""}); };
  const auto dates = [=] { dialog.Show(TripDates, gallery); };
  UseReveal(gallery, Sample::Date, dates);
  UseReveal(gallery, Sample::Time, add);
  UseReveal(gallery, Sample::Dialog, add);
  const Date start = Day(gallery.trip, 0);
  const Date end = Day(gallery.trip, 2);
  const auto period = Month(start).substr(0, 3) + " " + std::to_string(static_cast<unsigned>(start.day())) + " – " +
      (start.month() == end.month() ? "" : Month(end).substr(0, 3) + " ") +
      std::to_string(static_cast<unsigned>(end.day()));
  const float height = std::max(516.0F, gallery.height - gallery.HeaderHeight() - 66.0F);
  const auto row = [=](const Stop& item) { return StopRow(gallery, item, item.id == active, order).Key(item.id); };
  const float limit = compact ? 4 * stop_height : std::max(2 * stop_height, height - 364.0F);
  const auto position = static_cast<std::size_t>(std::ranges::find(list, active, &Stop::id) - list.begin());
  Lifecycle([=] {
    if (position < list.size()) scroll.ScrollToItem(position, ScrollAlignment::Center);
  }, active, position);
  const float extent = std::min(limit, static_cast<float>(list.size()) * stop_height);
  auto timeline = Column {
    SegmentedButton({DayLabel(start, true), DayLabel(Day(gallery.trip, 1), true), DayLabel(end, true)}, day)
        .OnChanged(select_day),
    Row {
      Caption(DayLabel(Day(gallery.trip, day))).With(Grow()),
      Action("Dates", images::edit, dates),
    }.With(Spacing(4.0F), CrossAlign(middle)),
    list.empty() ? Caption("Nothing planned yet") :
        Inspectable(gallery, gallery.Inspecting(Sample::Menu) ? Sample::Menu : Sample::Stops,
            VirtualList(list, row).ItemExtent(stop_height).Controller(scroll)
                .With(Frame{.height = extent}, ScrollBar()).Key(day)),
    Inspectable(gallery, Sample::Dialog, Stack {
      Action("Add stop", images::plus, add),
    }.With(centered)),
    Divider(),
    Packing(gallery),
  }.With(Padding(compact ? 14.0F : 21.0F), Spacing(13.0F), CrossAlign(fill));
  auto map = Inspectable(gallery, Sample::Map, RouteMap(gallery, list, active, compact ? 415.0F : height).Key(day));
  const auto album = [gallery, day, active] {
    gallery.album.Update([&](Album& value) {
      const auto& stops = gallery.trip->stops;
      const auto current = std::ranges::find(stops, active, &Stop::id);
      value.selected = current == stops.end() ? day : current->place;
      value.filter = 0;
    });
    gallery.page = Library;
  };
  return Column {
    Toolbar("My trip", "Dolomites · " + period, Action("Trip photos", images::camera, album), compact),
    Divider(),
    compact ? View(Column {
      std::move(timeline),
      std::move(map),
    }.With(CrossAlign(fill))) : View(Row {
      std::move(timeline).With(Frame{.width = std::clamp(gallery.width * 0.4F, 326.0F, 470.0F)}),
      std::move(map).With(Grow()),
    }),
  }.With(CrossAlign(fill));
}

} // namespace gallery
