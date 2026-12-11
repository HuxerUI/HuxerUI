#include "runtime_test_support.h"

#include <numeric>

namespace huxerui::test {

int virtual_item_factory_calls = 0;
int virtual_grid_factory_calls = 0;
int built_in_grid_factory_calls = 0;
int virtual_strip_measure_calls = 0;
State<std::vector<int>> virtual_reorder_items;
State<std::vector<int>> virtual_unkeyed_items;
StateList<int> virtual_state_items;
State<bool> variable_height_expanded;
State<bool> variable_grid_height_expanded;
State<int> virtual_list_declaration_revision;
State<int> virtual_grid_declaration_revision;
State<bool> horizontal_virtual_list;
ScrollController custom_virtual_scroll;

class TestTwoAxisGrid final : public VirtualLayout<TestTwoAxisGrid> {
public:
  static constexpr std::size_t rows = 10000;
  static constexpr std::size_t columns = 100;

  TestTwoAxisGrid(Size cell, int& factory_calls)
      : VirtualLayout(rows * columns, [&factory_calls](std::size_t index) {
          ++factory_calls;
          return Text::Format("Cell {}", index).Key(index);
        }) {
    EnableBothAxes();
    SetLayoutValue(typeid(CellExtent), cell);
  }

  static std::optional<Rect> ItemBounds(ViewNode& node, std::size_t index) {
    const Size cell = node.LayoutValueOr<CellExtent>({});
    return Rect{static_cast<float>(index % columns) * cell.width, static_cast<float>(index / columns) * cell.height,
                cell.width, cell.height};
  }

  static VirtualLayoutResult Measure(VirtualLayoutContext& context, ViewNode& node, Constraints) {
    const auto viewport = context.Viewport();
    const Size cell = node.LayoutValueOr<CellExtent>({});
    VirtualLayoutResult result;
    result.SetSize(viewport.size)
        .SetContentSize({columns * cell.width, rows * cell.height})
        .SetCollectionSemantics(SemanticRole::Grid, SemanticRole::GridCell,
                                {.item_count = context.ItemCount(), .row_count = rows, .column_count = columns});
    auto& previous = node.Cache<Size>();
    if (previous.width > 0.0F && previous != cell) {
      result.SetScrollOffset(Axis::Horizontal, viewport.offset.x * (cell.width / previous.width))
          .SetScrollOffset(Axis::Vertical, viewport.offset.y * (cell.height / previous.height));
    }
    previous = cell;
    const auto first_row = static_cast<std::size_t>(viewport.offset.y / cell.height);
    const auto first_column = static_cast<std::size_t>(viewport.offset.x / cell.width);
    const auto last_row = static_cast<std::size_t>(std::ceil((viewport.offset.y + viewport.size.height) / cell.height));
    const auto last_column =
        static_cast<std::size_t>(std::ceil((viewport.offset.x + viewport.size.width) / cell.width));
    for (std::size_t row = first_row; row < std::min(rows, last_row); ++row) {
      for (std::size_t column = first_column; column < std::min(columns, last_column); ++column) {
        const std::size_t index = row * columns + column;
        auto& item = context.Item(index);
        context.Measure(item, {cell.width, cell.width, cell.height, cell.height});
        result.Place(item, {column * cell.width, row * cell.height},
                     {.index = index, .row_index = row, .column_index = column});
      }
    }
    return result;
  }

private:
  struct CellExtent {
    using Value = Size;
  };
};

class TestVirtualStrip final : public VirtualLayout<TestVirtualStrip> {
public:
  using VirtualLayout::VirtualLayout;

  static VirtualLayoutResult
  Measure(VirtualLayoutContext& context, ViewNode&, huxerui::Constraints constraints) {
    ++virtual_strip_measure_calls;
    constexpr float item_extent = 25.0F;
    const auto viewport = context.Viewport();
    const std::size_t count = context.ItemCount();
    const std::size_t first =
        count == 0 ? 0
                   : std::min(
                         count - 1,
                         static_cast<std::size_t>(std::floor(std::max(0.0F, viewport.offset.y) / item_extent))
                     );
    const std::size_t visible_count = static_cast<std::size_t>(std::ceil(viewport.size.height / item_extent)) + 1;
    const std::size_t last = std::min(count, first + visible_count);

    VirtualLayoutResult result;
    for (std::size_t index = first; index < last; ++index) {
      ViewNode& item = context.Item(index);
      context.Measure(item, constraints.LooseHeight().TightHeight(item_extent));
      result.Place(item, {0.0F, static_cast<float>(index) * item_extent});
    }

    const float content_height = static_cast<float>(count) * item_extent;
    const Size size = constraints.Constrain({constraints.max_width, content_height});
    result.SetAxis(Axis::Vertical).SetSize(size).SetContentSize({size.width, content_height});
    return result;
  }

  static std::optional<float>
  ScrollOffsetForItem(ViewNode&, std::size_t index, ScrollAlignment alignment, float viewport_extent) {
    constexpr float item_extent = 25.0F;
    const float start = static_cast<float>(index) * item_extent;
    switch (alignment) {
    case ScrollAlignment::Center:
      return start - (viewport_extent - item_extent) * 0.5F;
    case ScrollAlignment::End:
      return start - (viewport_extent - item_extent);
    case ScrollAlignment::Start:
      return start;
    }
    return start;
  }
};

struct TestGridSpan {
  using Value = std::size_t;
};

struct TestGridSpans {
  using Value = std::vector<std::size_t>;
};

class TestVirtualGrid final : public VirtualLayout<TestVirtualGrid> {
public:
  using VirtualLayout::VirtualLayout;

  TestVirtualGrid Spans(std::vector<std::size_t> spans) && {
    SetLayoutValue(typeid(TestGridSpans), std::move(spans));
    return std::move(*this);
  }

  static VirtualLayoutResult
  Measure(VirtualLayoutContext& context, ViewNode& node, huxerui::Constraints constraints) {
    constexpr float minimum_cell_width = 30.0F;
    constexpr float row_height = 20.0F;
    constexpr float cache_extent = row_height;
    const huxerui::VirtualViewport viewport = context.Viewport();
    const std::size_t columns =
        std::max(std::size_t{1}, static_cast<std::size_t>(std::floor(viewport.size.width / minimum_cell_width)));
    const float cell_width = viewport.size.width / static_cast<float>(columns);
    const auto* spans = node.LayoutValue<TestGridSpans>();
    auto& cache = node.Cache<GridCache>();

    const bool had_layout = cache.initialized;
    const bool columns_changed = had_layout && cache.columns != columns;
    const std::size_t previous_anchor = cache.anchor_index;
    const float previous_anchor_delta = cache.anchor_delta;
    cache.Prepare(context.ItemCount(), columns, spans == nullptr ? std::vector<std::size_t>{} : *spans);

    float scroll_offset = viewport.offset.y;
    if (columns_changed && previous_anchor < cache.cells.size()) {
      scroll_offset = static_cast<float>(cache.cells[previous_anchor].row) * row_height + previous_anchor_delta;
    }
    const float content_height = static_cast<float>(cache.row_count) * row_height;
    scroll_offset = std::clamp(scroll_offset, 0.0F, std::max(0.0F, content_height - viewport.size.height));

    const std::size_t visible_row = static_cast<std::size_t>(std::floor(scroll_offset / row_height));
    cache.anchor_index = cache.FirstIndexInRow(visible_row);
    cache.anchor_delta = scroll_offset - static_cast<float>(visible_row) * row_height;

    const std::size_t first_row =
        static_cast<std::size_t>(std::floor(std::max(0.0F, scroll_offset - cache_extent) / row_height));
    const std::size_t last_row = std::min(
        cache.row_count,
        static_cast<std::size_t>(std::ceil((scroll_offset + viewport.size.height + cache_extent) / row_height))
    );

    VirtualLayoutResult result;
    result.SetCollectionSemantics(
        SemanticRole::Grid,
        SemanticRole::GridCell,
        SemanticCollection{
            .item_count = context.ItemCount(),
            .row_count = cache.row_count,
            .column_count = columns,
        }
    );
    for (std::size_t index = 0; index < cache.cells.size(); ++index) {
      const GridCell& cell = cache.cells[index];
      if (cell.row < first_row || cell.row >= last_row) {
        continue;
      }

      ViewNode& item = context.Item(index);
      if (item.LayoutValueOr<TestGridSpan>(std::size_t{1}) != cell.span) {
        throw std::logic_error("HuxerUI test virtual grid item span does not match its plan");
      }
      context.Measure(
          item,
          constraints.Loose().TightWidth(cell_width * static_cast<float>(cell.span)).TightHeight(row_height)
      );
      result.Place(
          item,
          {
              static_cast<float>(cell.column) * cell_width,
              static_cast<float>(cell.row) * row_height,
          },
          SemanticCollectionItem{
              .index = index,
              .row_index = cell.row,
              .column_index = cell.column,
              .column_span = cell.span,
          }
      );
    }

    const Size size = constraints.Constrain({viewport.size.width, content_height});
    return result.SetAxis(Axis::Vertical)
        .SetSize(size)
        .SetContentSize({size.width, content_height})
        .SetScrollOffset(scroll_offset);
  }

private:
  struct GridCell {
    std::size_t row;
    std::size_t column;
    std::size_t span;
  };

  struct GridCache {
    void Prepare(std::size_t item_count, std::size_t next_columns, const std::vector<std::size_t>& next_spans) {
      if (initialized && columns == next_columns && spans == next_spans && cells.size() == item_count) {
        return;
      }

      columns = next_columns;
      spans = next_spans;
      cells.clear();
      cells.reserve(item_count);
      std::size_t row = 0;
      std::size_t column = 0;
      for (std::size_t index = 0; index < item_count; ++index) {
        const std::size_t requested_span = index < spans.size() ? spans[index] : std::size_t{1};
        const std::size_t span = std::clamp(requested_span, std::size_t{1}, columns);
        if (column > 0 && column + span > columns) {
          ++row;
          column = 0;
        }
        cells.push_back({row, column, span});
        column += span;
        if (column == columns) {
          ++row;
          column = 0;
        }
      }
      row_count = row + (column > 0 ? 1 : 0);
      initialized = true;
    }

    std::size_t FirstIndexInRow(std::size_t row) const {
      const auto found =
          std::find_if(cells.begin(), cells.end(), [row](const GridCell& cell) { return cell.row >= row; });
      return found == cells.end() ? cells.size() : static_cast<std::size_t>(found - cells.begin());
    }

    bool initialized = false;
    std::size_t columns = 0;
    std::vector<std::size_t> spans;
    std::vector<GridCell> cells;
    std::size_t row_count = 0;
    std::size_t anchor_index = 0;
    float anchor_delta = 0.0F;
  };
};

class OrphanSemanticItemLayout final : public VirtualLayout<OrphanSemanticItemLayout> {
public:
  using VirtualLayout::VirtualLayout;

  static VirtualLayoutResult
  Measure(VirtualLayoutContext& context, ViewNode&, huxerui::Constraints constraints) {
    ViewNode& item = context.Item(0);
    const Size item_size = context.Measure(item, constraints.Loose());
    VirtualLayoutResult result;
    result.Place(item, {}, SemanticCollectionItem{.index = 0});
    return result.SetSize(constraints.Constrain(item_size)).SetContentSize(item_size);
  }
};

class OutOfBoundsSemanticItemLayout final : public VirtualLayout<OutOfBoundsSemanticItemLayout> {
public:
  using VirtualLayout::VirtualLayout;

  static VirtualLayoutResult
  Measure(VirtualLayoutContext& context, ViewNode&, huxerui::Constraints constraints) {
    ViewNode& item = context.Item(0);
    const Size item_size = context.Measure(item, constraints.Loose());
    VirtualLayoutResult result;
    result.SetCollectionSemantics(
        SemanticRole::List,
        SemanticRole::ListItem,
        SemanticCollection{
            .item_count = 1,
            .row_count = 1,
            .column_count = 1,
        }
    );
    result.Place(item, {}, SemanticCollectionItem{.index = 1, .row_index = 0, .column_index = 0});
    return result.SetSize(constraints.Constrain(item_size)).SetContentSize(item_size);
  }
};

class RemeasuringVirtualHost final : public Layout<RemeasuringVirtualHost> {
public:
  using Layout::Layout;

  static LayoutResult Measure(LayoutContext& context, ViewNode& node, Constraints constraints) {
    LayoutResult result;
    if (node.ChildCount() == 0) {
      return result.SetSize(constraints.Constrain({}));
    }
    ViewNode& child = node.ChildAt(0);
    context.Measure(child, Constraints{100.0F, 100.0F, 300.0F, 300.0F});
    context.Measure(child, Constraints{100.0F, 100.0F, 100.0F, 100.0F});
    result.Place(child, {});
    return result.SetSize(constraints.Constrain({100.0F, 300.0F}));
  }
};

View StatefulListRow(int index) {
  HUXERUI_SCOPE({
    auto taps = UseState(0);
    return Button(std::to_string(index) + ":" + std::to_string(taps.Get()))
        .With(huxerui::Frame{100.0F, 20.0F})
        .OnClick([taps] { taps += 1; });
  });
}

View StatefulForEachScrollApp() {
  std::vector<int> items(100);
  std::iota(items.begin(), items.end(), 0);
  return ScrollView{
      Column{
          ForEach(items, [](int index) { return StatefulListRow(index).Key(index); }),
      },
  };
}

View VirtualListApp() {
  std::vector<int> items(1000);
  std::iota(items.begin(), items.end(), 0);
  return VirtualList(
             items,
             [](int index) {
               ++virtual_item_factory_calls;
               return Text(std::to_string(index)).Key(index);
             }
  ).ItemExtent(20.0F);
}

View StatefulVirtualListApp() {
  std::vector<int> items(1000);
  std::iota(items.begin(), items.end(), 0);
  return VirtualList(items, [](int index) { return StatefulListRow(index).Key(index); }).ItemExtent(20.0F);
}

View ReorderableStatefulVirtualListApp() {
  std::vector<int> initial_items(100);
  std::iota(initial_items.begin(), initial_items.end(), 0);
  auto items = UseState(std::move(initial_items));
  virtual_reorder_items = items;
  return VirtualList(items, [](int index) { return StatefulListRow(index).Key(index); }).ItemExtent(20.0F);
}

View UnkeyedStatefulVirtualListApp() {
  std::vector<int> initial_items(100);
  std::iota(initial_items.begin(), initial_items.end(), 0);
  auto items = UseState(std::move(initial_items));
  virtual_unkeyed_items = items;
  return VirtualList(items, [](int index) { return StatefulListRow(index); }).ItemExtent(20.0F);
}

View VariableVirtualListApp() {
  auto expanded = UseState(false);
  variable_height_expanded = expanded;
  const bool first_expanded = expanded.Get();
  std::vector<int> items(100);
  std::iota(items.begin(), items.end(), 0);
  return VirtualList(items, [first_expanded](int index) {
    const float height = index == 0 && first_expanded ? 40.0F : index % 2 == 0 ? 20.0F : 40.0F;
    return Text(std::to_string(index)).With(huxerui::Frame{100.0F, height}).Key(index);
  });
}

View TinyVariableVirtualListApp() {
  std::vector<int> items(1000);
  std::iota(items.begin(), items.end(), 0);
  return VirtualList(items, [](int index) {
    return Text(std::to_string(index)).With(huxerui::Frame{100.0F, 1.0F}).Key(index);
  });
}

View RedeclaredVariableVirtualListApp() {
  auto revision = UseState(0);
  virtual_list_declaration_revision = revision;
  const int current_revision = revision.Get();
  return VirtualList(std::size_t{30}, [current_revision](std::size_t index) {
    return Scope([current_revision, index] {
             return Text(std::to_string(current_revision) + ":" + std::to_string(index))
                 .With(huxerui::Frame{100.0F, 200.0F});
           })
        .Key(index);
  })
      .EstimatedItemExtent(120.0F)
      .CacheExtent(0.0F);
}

View RemeasuredVirtualListApp() {
  return RemeasuringVirtualHost {
    VirtualList(std::size_t{30}, [](std::size_t index) {
      return Text(std::to_string(index)).With(huxerui::Frame{100.0F, 100.0F}).Key(index);
    })
        .ItemExtent(100.0F)
        .CacheExtent(0.0F),
  };
}

View FixedHorizontalVirtualListApp() {
  std::vector<int> items(1000);
  std::iota(items.begin(), items.end(), 0);
  return VirtualList(
             items,
             [](int index) { return Text(std::to_string(index)).With(huxerui::Frame{20.0F, 100.0F}).Key(index); }
  )
      .ScrollAxis(Axis::Horizontal)
      .ItemExtent(20.0F);
}

View VariableHorizontalVirtualListApp() {
  std::vector<int> items(100);
  std::iota(items.begin(), items.end(), 0);
  return VirtualList(
             items,
             [](int index) {
               const float width = index % 2 == 0 ? 20.0F : 40.0F;
               return Text(std::to_string(index)).With(huxerui::Frame{width, 100.0F}).Key(index);
             }
  ).ScrollAxis(Axis::Horizontal);
}

View StatefulHorizontalVirtualListApp() {
  std::vector<int> items(1000);
  std::iota(items.begin(), items.end(), 0);
  return VirtualList(items, [](int index) { return StatefulListRow(index).Key(index); })
      .ScrollAxis(Axis::Horizontal)
      .ItemExtent(100.0F);
}

View VirtualStateListApp() {
  auto items = UseStateList<int>({7, 8, 9});
  virtual_state_items = items;
  return VirtualList(items, [](int index) { return Text(std::to_string(index)).Key(index); }).ItemExtent(20.0F);
}

View CustomVirtualLayoutApp() {
  auto scroll = UseScrollController();
  custom_virtual_scroll = scroll;
  return TestVirtualStrip(std::size_t{100}, [](std::size_t index) { return Text(std::to_string(index)).Key(index); })
      .Controller(scroll)
      .With(huxerui::ScrollBar{}, huxerui::Padding{0.0F});
}

View NestedCustomVirtualLayoutApp() {
  return Column {
    TestVirtualStrip(std::size_t{100}, [](std::size_t index) { return Text(std::to_string(index)).Key(index); }),
  };
}

View CustomVirtualGridApp() {
  std::vector<std::size_t> spans(200, std::size_t{1});
  for (std::size_t index = 0; index < spans.size(); index += 7) {
    spans[index] = 2;
  }

  return TestVirtualGrid(
             spans.size(),
             [spans](std::size_t index) {
               ++virtual_grid_factory_calls;
               return StatefulListRow(static_cast<int>(index)).LayoutValue<TestGridSpan>(spans[index]).Key(index);
             }
  )
      .With(huxerui::Padding{0.0F})
      .Spans(std::move(spans));
}

View OrphanSemanticItemApp() {
  return OrphanSemanticItemLayout(std::size_t{1}, [](std::size_t) { return Text("Item"); });
}

View OutOfBoundsSemanticItemApp() {
  return OutOfBoundsSemanticItemLayout(std::size_t{1}, [](std::size_t) { return Text("Item"); });
}

View BuiltInVirtualGridApp() {
  std::vector<std::size_t> spans(200, std::size_t{1});
  for (std::size_t index = 0; index < spans.size(); index += 7) {
    spans[index] = 2;
  }

  return VirtualGrid(
             spans.size(),
             [](std::size_t index) {
               ++built_in_grid_factory_calls;
               return StatefulListRow(static_cast<int>(index)).Key(index);
             }
  )
      .Columns(GridColumns::Adaptive(30.0F))
      .RowExtent(20.0F)
      .RowSpacing(4.0F)
      .ColumnSpacing(5.0F)
      .CacheExtent(0.0F)
      .ItemSpans(std::move(spans));
}

View VariableVirtualGridApp() {
  auto expanded = UseState(false);
  variable_grid_height_expanded = expanded;
  const bool first_expanded = expanded.Get();
  return VirtualGrid(
             std::size_t{100},
             [first_expanded](std::size_t index) {
               float height = 0.0F;
               switch (index % 4) {
               case 0:
                 height = index == 0 && first_expanded ? 60.0F : 20.0F;
                 break;
               case 1:
                 height = 40.0F;
                 break;
               case 2:
                 height = 30.0F;
                 break;
               case 3:
                 height = 10.0F;
                 break;
               }
               return Text(std::to_string(index)).With(huxerui::Frame{100.0F, height}).Key(index);
             }
  )
      .Columns(GridColumns::Fixed(2))
      .EstimatedRowExtent(35.0F)
      .RowSpacing(5.0F);
}

View RedeclaredVariableVirtualGridApp() {
  auto revision = UseState(0);
  virtual_grid_declaration_revision = revision;
  const int current_revision = revision.Get();
  return VirtualGrid(std::size_t{60}, [current_revision](std::size_t index) {
    return Scope([current_revision, index] {
             return Text(std::to_string(current_revision) + ":" + std::to_string(index))
                 .With(huxerui::Frame{.height = 200.0F});
           })
        .Key(index);
  })
      .Columns(GridColumns::Fixed(2))
      .EstimatedRowExtent(120.0F)
      .CacheExtent(0.0F);
}

View AdaptiveAxisVirtualListApp() {
  auto horizontal = UseState(false);
  horizontal_virtual_list = horizontal;
  std::vector<int> items(1000);
  std::iota(items.begin(), items.end(), 0);
  return VirtualList(
             items,
             [](int index) { return Text(std::to_string(index)).With(huxerui::Frame{20.0F, 20.0F}).Key(index); }
  )
      .ScrollAxis(horizontal.Get() ? Axis::Horizontal : Axis::Vertical)
      .ItemExtent(20.0F);
}

TEST_CASE("TestForEachStateSurvivesScrolling") {
  TestPlatform platform;
  UiWindow runtime{StatefulForEachScrollApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  auto* first_button = root->children[0]->children[0]->children[0].get();
  for (int tap = 0; tap < 4; ++tap) {
    InvokeClick(*first_button);
  }
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->children[0]->children[0]->children[0]->text.PlainText() == "0:4");

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          0.0F,
          1000.0F,
      }
  );
  runtime.BuildFrame();
  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          0.0F,
          -1000.0F,
      }
  );
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_y == 0.0F);
  REQUIRE(root->children[0]->children[0]->children[0]->text.PlainText() == "0:4");
}

TEST_CASE("TestVirtualListVirtualization") {
  virtual_item_factory_calls = 0;

  TestPlatform platform;
  UiWindow runtime{VirtualListApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  const FlattenedScene& initial = runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->virtual_state->source.size == 1000);
  REQUIRE(root->children.size() < root->virtual_state->source.size);
  const auto materialized_items = root->virtual_state->item_declarations.size();
  REQUIRE(materialized_items == root->children.size());
  REQUIRE(virtual_item_factory_calls == static_cast<int>(materialized_items));
  REQUIRE(!root->virtual_state->realized_indices.empty());
  REQUIRE(root->virtual_state->realized_indices.front() == 0);
  REQUIRE(root->scroll_state->content_height == 20000.0F);
  REQUIRE(FirstText(initial) == "0");
  REQUIRE(ContainsText(initial, "4"));
  REQUIRE(!ContainsText(initial, "5"));

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          0.0F,
          1000.0F,
      }
  );
  const FlattenedScene& scrolled = runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_y == 1000.0F);
  REQUIRE(root->virtual_state->realized_indices.front() == 40);
  REQUIRE(root->virtual_state->realized_indices.back() == 65);
  REQUIRE(!root->virtual_state->item_state_cache);
  REQUIRE(virtual_item_factory_calls < 1000);
  REQUIRE(FirstText(scrolled) == "50");
  REQUIRE(ContainsText(scrolled, "54"));
  REQUIRE(!ContainsText(scrolled, "55"));

  const std::size_t visible_position = 50 - root->virtual_state->realized_indices.front();
  REQUIRE(root->children[visible_position]->layout_offset.y == 0.0F);

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          0.0F,
          50000.0F,
      }
  );
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_y == 19900.0F);
  REQUIRE(root->virtual_state->realized_indices.back() == 999);

  TestPlatform state_runtime_platform{platform.platform_resources};
  UiWindow state_runtime{VirtualStateListApp, state_runtime_platform};
  state_runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});
  const FlattenedScene& state_list = state_runtime.BuildFrame();
  REQUIRE(FirstText(state_list) == "7");

  virtual_state_items.Insert(0, 6);
  REQUIRE(FirstText(state_runtime.BuildFrame()) == "6");
}

TEST_CASE("TestVirtualListStateSurvivesCacheEviction") {
  TestPlatform platform;
  UiWindow runtime{StatefulVirtualListApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  auto* first_button = root->children[0]->children[0].get();
  for (int tap = 0; tap < 4; ++tap) {
    InvokeClick(*first_button);
  }
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->children[0]->children[0]->text.PlainText() == "0:4");

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          0.0F,
          1000.0F,
      }
  );
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root->virtual_state->realized_indices.front() > 0);
  REQUIRE(root->children.size() < root->virtual_state->source.size);
  REQUIRE(root->virtual_state->item_state_cache != nullptr);
  REQUIRE(root->virtual_state->item_state_cache->keyed.contains(std::int64_t{0}));

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          0.0F,
          -1000.0F,
      }
  );
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_y == 0.0F);
  REQUIRE(root->virtual_state->realized_indices.front() == 0);
  REQUIRE(
      (!root->virtual_state->item_state_cache ||
       !root->virtual_state->item_state_cache->keyed.contains(std::int64_t{0}))
  );
  REQUIRE(root->children[0]->children[0]->text.PlainText() == "0:4");
}

TEST_CASE("TestVirtualListStateSurvivesKeyRemovalAndReinsertion") {
  TestPlatform platform;
  UiWindow runtime{ReorderableStatefulVirtualListApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  auto* first_button = root->children[0]->children[0].get();
  for (int tap = 0; tap < 4; ++tap) {
    InvokeClick(*first_button);
  }
  runtime.BuildFrame();

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          0.0F,
          1000.0F,
      }
  );
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->virtual_state->item_state_cache->keyed.contains(std::int64_t{0}));

  virtual_reorder_items.Update([](auto& items) { items.erase(items.begin()); });
  runtime.BuildFrame();
  REQUIRE(runtime.RootNode()->virtual_state->item_state_cache->keyed.contains(std::int64_t{0}));

  virtual_reorder_items.Update([](auto& items) { items.push_back(0); });
  runtime.BuildFrame();

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          0.0F,
          5000.0F,
      }
  );
  runtime.BuildFrame();

  root = runtime.RootNode();
  const auto found = std::find_if(root->children.begin(), root->children.end(), [](const auto& child) {
    return child->key == huxerui::detail::ViewKey{std::int64_t{0}};
  });
  REQUIRE(found != root->children.end());
  REQUIRE((*found)->children[0]->text.PlainText() == "0:4");
}

TEST_CASE("TestVirtualListPrunesOutOfRangeIndexState") {
  TestPlatform platform;
  UiWindow runtime{UnkeyedStatefulVirtualListApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          0.0F,
          5000.0F,
      }
  );
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  const auto position =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), std::size_t{99});
  REQUIRE(position != root->virtual_state->realized_indices.end());
  const std::size_t child_index = static_cast<std::size_t>(position - root->virtual_state->realized_indices.begin());
  InvokeClick(*root->children[child_index]->children[0]);
  runtime.BuildFrame();

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          0.0F,
          -5000.0F,
      }
  );
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->virtual_state->item_state_cache != nullptr);
  REQUIRE(root->virtual_state->item_state_cache->indexed.contains(std::size_t{99}));

  virtual_unkeyed_items.Update([](auto& items) { items.resize(10); });
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(
      (!root->virtual_state->item_state_cache ||
       !root->virtual_state->item_state_cache->indexed.contains(std::size_t{99}))
  );
}

TEST_CASE("TestVariableVirtualListMeasurementAndAnchor") {
  TestPlatform platform;
  UiWindow runtime{VariableVirtualListApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children[0]->measured_size.height == 20.0F);
  REQUIRE(root->children[1]->measured_size.height == 40.0F);
  REQUIRE(root->children[2]->layout_offset.y == 60.0F);

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          0.0F,
          70.0F,
      }
  );
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_y == 70.0F);
  const auto item_two =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), std::size_t{2});
  REQUIRE(item_two != root->virtual_state->realized_indices.end());
  std::size_t child_index = static_cast<std::size_t>(item_two - root->virtual_state->realized_indices.begin());
  REQUIRE(root->children[child_index]->layout_offset.y == -10.0F);

  variable_height_expanded = true;
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_y == 90.0F);
  const auto anchored_item =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), std::size_t{2});
  REQUIRE(anchored_item != root->virtual_state->realized_indices.end());
  child_index = static_cast<std::size_t>(anchored_item - root->virtual_state->realized_indices.begin());
  REQUIRE(root->children[child_index]->layout_offset.y == -10.0F);
}

TEST_CASE("TestVariableVirtualListRefinesEstimatedExtent") {
  TestPlatform platform;
  UiWindow runtime{TinyVariableVirtualListApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->scroll_state->content_height == 1000.0F);
  REQUIRE(root->virtual_state->realized_indices.back() >= 99);
}

TEST_CASE("TestVariableVirtualListRetainsMetricsAcrossItemDeclarationRefresh") {
  TestPlatform platform;
  UiWindow runtime{RedeclaredVariableVirtualListApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 300.0F}});
  runtime.BuildFrame();

  runtime.HandleScrollInput({{50.0F, 150.0F}, 0.0F, 10000.0F});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  const float content_height = root->scroll_state->content_height;
  const float scroll_offset = root->scroll_state->offset_y;
  REQUIRE(std::abs(scroll_offset - (content_height - root->ContentBounds().height)) < 0.01F);

  virtual_list_declaration_revision = 1;
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->scroll_state->content_height == content_height);
  REQUIRE(root->scroll_state->offset_y == scroll_offset);
  const auto last =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), 29);
  REQUIRE(last != root->virtual_state->realized_indices.end());
  const std::size_t position = static_cast<std::size_t>(last - root->virtual_state->realized_indices.begin());
  REQUIRE(root->children[position]->children.front()->text.PlainText() == "1:29");
  const float last_end = root->children[position]->layout_offset.y + root->children[position]->bounds.height;
  REQUIRE(std::abs(last_end - root->ContentBounds().height) < 0.01F);
}

TEST_CASE("TestVirtualListCommitsScrollCorrectionAfterFinalParentMeasurement") {
  TestPlatform platform;
  UiWindow runtime{RemeasuredVirtualListApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 300.0F}});
  runtime.BuildFrame();

  runtime.HandleScrollInput({{50.0F, 50.0F}, 0.0F, 10000.0F});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children.size() == 1);
  const auto* list = root->children.front().get();
  REQUIRE(list->bounds.height == 100.0F);
  REQUIRE(list->scroll_state->content_height == 3000.0F);
  REQUIRE(list->scroll_state->offset_y == 2900.0F);
  REQUIRE_FALSE(list->virtual_state->pending_scroll_offset.has_value());
}

TEST_CASE("TestFixedHorizontalVirtualListLayoutAndScrolling") {
  TestPlatform platform;
  UiWindow runtime{FixedHorizontalVirtualListApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->kind == huxerui::detail::NodeKind::VirtualLayout);
  REQUIRE(root->scroll_state->axis == Axis::Horizontal);
  REQUIRE(root->scroll_state->content_width == 20000.0F);

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          1000.0F,
          0.0F,
      }
  );
  const FlattenedScene& scrolled = runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_x == 1000.0F);
  REQUIRE(root->virtual_state->realized_indices.front() == 40);
  REQUIRE(root->virtual_state->realized_indices.back() == 65);
  REQUIRE(FirstText(scrolled) == "50");
  const std::size_t visible_position = 50 - root->virtual_state->realized_indices.front();
  REQUIRE(root->children[visible_position]->layout_offset.x == 0.0F);
}

TEST_CASE("TestVariableHorizontalVirtualListMeasurementAndScrolling") {
  TestPlatform platform;
  UiWindow runtime{VariableHorizontalVirtualListApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children[0]->measured_size.width == 20.0F);
  REQUIRE(root->children[1]->measured_size.width == 40.0F);
  REQUIRE(root->children[2]->layout_offset.x == 60.0F);

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          70.0F,
          0.0F,
      }
  );
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_x == 70.0F);
  const auto item_two =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), std::size_t{2});
  REQUIRE(item_two != root->virtual_state->realized_indices.end());
  const std::size_t child_index = static_cast<std::size_t>(item_two - root->virtual_state->realized_indices.begin());
  REQUIRE(root->children[child_index]->layout_offset.x == -10.0F);
}

TEST_CASE("TestHorizontalVirtualListStateSurvivesCacheEviction") {
  TestPlatform platform;
  UiWindow runtime{StatefulHorizontalVirtualListApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  auto* first_button = root->children[0]->children[0].get();
  for (int tap = 0; tap < 4; ++tap) {
    InvokeClick(*first_button);
  }
  runtime.BuildFrame();

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          2000.0F,
          0.0F,
      }
  );
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root->virtual_state->realized_indices.front() > 0);
  REQUIRE(root->virtual_state->item_state_cache != nullptr);
  REQUIRE(root->virtual_state->item_state_cache->keyed.contains(std::int64_t{0}));

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          -2000.0F,
          0.0F,
      }
  );
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_x == 0.0F);
  REQUIRE(root->children[0]->children[0]->text.PlainText() == "0:4");
}

TEST_CASE("TestCustomVirtualLayoutProtocol") {
  TestPlatform platform;
  UiWindow runtime{CustomVirtualLayoutApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  const FlattenedScene& initial = runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->kind == huxerui::detail::NodeKind::VirtualLayout);
  REQUIRE(root->virtual_layout_descriptor->type == typeid(TestVirtualStrip));
  REQUIRE(root->children.size() == 5);
  REQUIRE(root->virtual_state->realized_indices.front() == 0);
  REQUIRE(FirstText(initial) == "0");
  REQUIRE(huxerui::detail::ResolveScrollBarGeometry(*root, huxerui::detail::ScrollAxis(*root)).has_value());

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          0.0F,
          250.0F,
      }
  );
  const FlattenedScene& scrolled = runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_y == 250.0F);
  REQUIRE(root->virtual_state->realized_indices.front() == 10);
  REQUIRE(root->children.size() == 5);
  REQUIRE(FirstText(scrolled) == "10");

  REQUIRE(custom_virtual_scroll.ScrollToItem(std::size_t{20}, ScrollAlignment::Center));
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_y == 462.5F);
  const auto centered =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), std::size_t{20});
  REQUIRE(centered != root->virtual_state->realized_indices.end());
  const std::size_t centered_position = static_cast<std::size_t>(centered - root->virtual_state->realized_indices.begin());
  REQUIRE(root->children[centered_position]->layout_offset.y == 37.5F);
}

TEST_CASE("Hidden virtual pages retain pending measurement without invalidating visible layout", "[hidden-virtual]") {
  static bool nested;
  nested = GENERATE(false, true);
  static bool use_pager;
  use_pager = GENERATE(false, true);
  static State<std::size_t> selected_page;
  CAPTURE(nested, use_pager);
  virtual_strip_measure_calls = 0;
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    auto selected = UseState<std::size_t>(0);
    selected_page = selected;
    View hidden = TestVirtualStrip(100, [](std::size_t index) { return Text(std::to_string(index)); });
    if (nested) {
      hidden = Stack {std::move(hidden)};
    }
    if (use_pager) {
      return Pager({Text("visible"), std::move(hidden)}, selected);
    }
    return IndexedPages({Text("visible"), std::move(hidden)}, selected);
  }, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();
  const auto* root = runtime.RootNode();
  const auto* page = root->children[1].get();
  const auto* hidden = nested ? page->children.front().get() : page;
  REQUIRE(hidden->virtual_state != nullptr);
  REQUIRE(hidden->virtual_state->viewport_dirty);
  REQUIRE_FALSE(page->participates_in_layout);
  REQUIRE(virtual_strip_measure_calls == 0);
  const auto root_revision = root->measure_revision;
  const auto visible_revision = root->children[0]->measure_revision;
  const auto hidden_identity = hidden->identity;
  for (int frame = 0; frame < 4; ++frame) {
    runtime.BuildFrame();
    REQUIRE(root->measure_revision == root_revision);
    REQUIRE(root->children[0]->measure_revision == visible_revision);
    REQUIRE(hidden->virtual_state->viewport_dirty);
    REQUIRE(page->measure_dirty);
    REQUIRE(virtual_strip_measure_calls == 0);
  }

  selected_page = 1;
  runtime.BuildFrame();
  SettlePresentation(platform, runtime);
  REQUIRE(page->participates_in_layout);
  REQUIRE_FALSE(hidden->virtual_state->viewport_dirty);
  REQUIRE(hidden->identity == hidden_identity);
  REQUIRE_FALSE(hidden->children.empty());
  REQUIRE(ContainsText(runtime.BuildFrame(), "0"));
}

TEST_CASE("Hidden virtual pages resume pending scroll with updated content and viewport", "[hidden-virtual]") {
  static bool nested;
  nested = GENERATE(false, true);
  static State<std::size_t> selected_page;
  static State<int> content_revision;
  static ScrollController scroll;
  CAPTURE(nested);
  virtual_strip_measure_calls = 0;
  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    auto selected = UseState<std::size_t>(1);
    auto revision = UseState(0);
    selected_page = selected;
    content_revision = revision;
    scroll = UseScrollController();
    View hidden = TestVirtualStrip(100, [value = revision.Get()](std::size_t index) {
      return Text(std::to_string(value) + ":" + std::to_string(index)).Key(index);
    }).Controller(scroll);
    if (nested) {
      hidden = Stack {std::move(hidden)};
    }
    return IndexedPages({Text("visible"), std::move(hidden)}, selected);
  }, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  REQUIRE(ContainsText(runtime.BuildFrame(), "0:0"));
  const auto* root = runtime.RootNode();
  const auto* page = root->children[1].get();
  const auto* hidden = nested ? page->children.front().get() : page;
  const auto hidden_identity = hidden->identity;
  REQUIRE(scroll.ScrollTo(250.0F));
  REQUIRE(hidden->virtual_state->viewport_dirty);
  selected_page = 0;
  runtime.BuildFrame();
  REQUIRE_FALSE(page->participates_in_layout);
  const int measure_calls = virtual_strip_measure_calls;

  content_revision = 1;
  runtime.SetWindowMetrics({.viewport = {120.0F, 150.0F}});
  runtime.BuildFrame();
  const auto root_revision = root->measure_revision;
  const auto visible_revision = root->children[0]->measure_revision;
  for (int frame = 0; frame < 4; ++frame) {
    runtime.BuildFrame();
    REQUIRE(root->measure_revision == root_revision);
    REQUIRE(root->children[0]->measure_revision == visible_revision);
    REQUIRE(hidden->virtual_state->viewport_dirty);
    REQUIRE(page->measure_dirty);
    REQUIRE(virtual_strip_measure_calls == measure_calls);
  }

  selected_page = 1;
  const auto& restored = runtime.BuildFrame();
  REQUIRE(page->participates_in_layout);
  REQUIRE_FALSE(hidden->virtual_state->viewport_dirty);
  REQUIRE(hidden->identity == hidden_identity);
  REQUIRE(hidden->virtual_state->realized_indices.front() == 10);
  REQUIRE(hidden->children.size() == 7);
  REQUIRE(ContainsText(restored, "1:10"));
  REQUIRE(scroll.Offset() == Catch::Approx(250.0F));
  REQUIRE(scroll.ViewportExtent() == Catch::Approx(150.0F));

  const auto restored_revision = root->measure_revision;
  REQUIRE(scroll.ScrollTo(300.0F));
  REQUIRE(ContainsText(runtime.BuildFrame(), "1:12"));
  REQUIRE(root->measure_revision > restored_revision);
  REQUIRE_FALSE(hidden->virtual_state->viewport_dirty);
}

TEST_CASE("TestVirtualLayoutSkipsCleanPolicyAndStableItemMeasurement") {
  virtual_strip_measure_calls = 0;

  TestPlatform platform;
  UiWindow runtime{NestedCustomVirtualLayoutApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->children.size() == 1);
  const auto* virtual_layout = root->children.front().get();
  REQUIRE(virtual_strip_measure_calls == 1);
  const std::uint64_t initial_measure_revision = root->measure_revision;
  const std::uint64_t initial_layout_revision = root->layout_revision;
  std::unordered_map<std::size_t, std::pair<std::uint64_t, std::uint64_t>> initial_items;
  for (std::size_t position = 0; position < virtual_layout->children.size(); ++position) {
    initial_items.emplace(
        virtual_layout->virtual_state->realized_indices[position],
        std::pair{
            virtual_layout->children[position]->identity,
            virtual_layout->children[position]->measure_revision,
        }
    );
  }

  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(virtual_strip_measure_calls == 1);
  REQUIRE(root->measure_revision == initial_measure_revision);
  REQUIRE(root->layout_revision == initial_layout_revision);

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          0.0F,
          25.0F,
      }
  );
  runtime.BuildFrame();

  root = runtime.RootNode();
  virtual_layout = root->children.front().get();
  REQUIRE(virtual_strip_measure_calls == 2);
  REQUIRE(root->measure_revision > initial_measure_revision);
  for (std::size_t position = 0; position < virtual_layout->children.size(); ++position) {
    const auto previous = initial_items.find(virtual_layout->virtual_state->realized_indices[position]);
    if (previous == initial_items.end()) {
      continue;
    }
    REQUIRE(virtual_layout->children[position]->identity == previous->second.first);
    REQUIRE(virtual_layout->children[position]->measure_revision == previous->second.second);
  }

  const std::uint64_t scrolled_measure_revision = root->measure_revision;
  const std::uint64_t scrolled_layout_revision = root->layout_revision;
  runtime.BuildFrame();
  root = runtime.RootNode();
  REQUIRE(virtual_strip_measure_calls == 2);
  REQUIRE(root->measure_revision == scrolled_measure_revision);
  REQUIRE(root->layout_revision == scrolled_layout_revision);

  runtime.SetWindowMetrics({.viewport = {100.0F, 125.0F}});
  runtime.BuildFrame();
  REQUIRE(virtual_strip_measure_calls == 3);
  REQUIRE(runtime.RootNode()->measure_revision > scrolled_measure_revision);
}

TEST_CASE("TestCustomVirtualGridProtocol") {
  virtual_grid_factory_calls = 0;

  TestPlatform platform;
  UiWindow runtime{CustomVirtualGridApp, platform};
  runtime.SetWindowMetrics({.viewport = {90.0F, 40.0F}});
  const FrameCommit& initial_commit = runtime.BuildCommit();

  const auto semantic_grid =
      std::ranges::find(initial_commit.semantic_frame->nodes, SemanticRole::Grid, &SemanticNode::role);
  REQUIRE(semantic_grid != initial_commit.semantic_frame->nodes.end());
  REQUIRE((semantic_grid->collection ==
           SemanticCollection{.item_count = 200, .row_count = 86, .column_count = 3}));
  REQUIRE_FALSE(semantic_grid->children.empty());
  const auto first_semantic_item = std::ranges::find(
      initial_commit.semantic_frame->nodes,
      semantic_grid->children.front(),
      &SemanticNode::id
  );
  REQUIRE(first_semantic_item != initial_commit.semantic_frame->nodes.end());
  REQUIRE(first_semantic_item->role == SemanticRole::GridCell);
  const SemanticCollectionItem first_semantic_position{
      .index = 0,
      .row_index = 0,
      .column_index = 0,
      .column_span = 2,
  };
  REQUIRE(first_semantic_item->collection_item == first_semantic_position);

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->kind == huxerui::detail::NodeKind::VirtualLayout);
  REQUIRE(root->virtual_layout_descriptor->type == typeid(TestVirtualGrid));
  REQUIRE(root->children.size() < root->virtual_state->source.size);

  const auto first =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), std::size_t{0});
  const auto second =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), std::size_t{1});
  REQUIRE(first != root->virtual_state->realized_indices.end());
  REQUIRE(second != root->virtual_state->realized_indices.end());
  const std::size_t first_position = static_cast<std::size_t>(first - root->virtual_state->realized_indices.begin());
  const std::size_t second_position = static_cast<std::size_t>(second - root->virtual_state->realized_indices.begin());
  REQUIRE(root->children[first_position]->bounds.width == 60.0F);
  REQUIRE(root->children[second_position]->layout_offset.x == 60.0F);
  REQUIRE(root->children[second_position]->bounds.width == 30.0F);

  auto* first_button = root->children[first_position]->children[0].get();
  for (int tap = 0; tap < 4; ++tap) {
    InvokeClick(*first_button);
  }
  runtime.BuildFrame();

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {45.0F, 20.0F},
          0.0F,
          200.0F,
      }
  );
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->virtual_state->item_state_cache != nullptr);
  REQUIRE(root->virtual_state->item_state_cache->keyed.contains(std::uint64_t{0}));

  std::size_t anchor_index = root->virtual_state->source.size;
  for (std::size_t position = 0; position < root->children.size(); ++position) {
    if (root->children[position]->layout_offset.y == 0.0F) {
      anchor_index = root->virtual_state->realized_indices[position];
      break;
    }
  }
  REQUIRE(anchor_index < root->virtual_state->source.size);
  const std::uint64_t identity = root->identity;

  runtime.SetWindowMetrics({.viewport = {60.0F, 40.0F}});
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->identity == identity);
  const auto resized_anchor =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), anchor_index);
  REQUIRE(resized_anchor != root->virtual_state->realized_indices.end());
  const std::size_t resized_position =
      static_cast<std::size_t>(resized_anchor - root->virtual_state->realized_indices.begin());
  REQUIRE(root->children[resized_position]->layout_offset.y == 0.0F);

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {30.0F, 20.0F},
          0.0F,
          -10000.0F,
      }
  );
  runtime.BuildFrame();

  root = runtime.RootNode();
  const auto restored =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), std::size_t{0});
  REQUIRE(restored != root->virtual_state->realized_indices.end());
  const std::size_t restored_position = static_cast<std::size_t>(restored - root->virtual_state->realized_indices.begin());
  REQUIRE(root->children[restored_position]->bounds.width == 60.0F);
  REQUIRE(root->children[restored_position]->children[0]->text.PlainText() == "0:4");
  REQUIRE(virtual_grid_factory_calls < 200);
}

TEST_CASE("VirtualCollectionResultRejectsItemMetadataWithoutCollection") {
  TestPlatform platform;
  UiWindow runtime{OrphanSemanticItemApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});

  REQUIRE_THROWS_AS(runtime.BuildCommit(), std::logic_error);
}

TEST_CASE("VirtualCollectionResultRejectsItemMetadataOutsideCollectionBounds") {
  TestPlatform platform;
  UiWindow runtime{OutOfBoundsSemanticItemApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 40.0F}});

  REQUIRE_THROWS_AS(runtime.BuildCommit(), std::logic_error);
}

TEST_CASE("TestBuiltInVirtualGridLayoutStateAndResizeAnchor") {
  built_in_grid_factory_calls = 0;

  TestPlatform platform;
  UiWindow runtime{BuiltInVirtualGridApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 48.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  REQUIRE(root->kind == huxerui::detail::NodeKind::VirtualLayout);
  REQUIRE(root->virtual_layout_descriptor->type == typeid(VirtualGrid));
  REQUIRE(root->children.size() < root->virtual_state->source.size);

  const auto first =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), std::size_t{0});
  const auto second =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), std::size_t{1});
  REQUIRE(first != root->virtual_state->realized_indices.end());
  REQUIRE(second != root->virtual_state->realized_indices.end());
  const std::size_t first_position = static_cast<std::size_t>(first - root->virtual_state->realized_indices.begin());
  const std::size_t second_position = static_cast<std::size_t>(second - root->virtual_state->realized_indices.begin());
  REQUIRE(root->children[first_position]->bounds.width == 65.0F);
  REQUIRE(root->children[second_position]->layout_offset.x == 70.0F);
  REQUIRE(root->children[second_position]->bounds.width == 30.0F);

  auto* first_button = root->children[first_position]->children[0].get();
  for (int tap = 0; tap < 4; ++tap) {
    InvokeClick(*first_button);
  }
  runtime.BuildFrame();

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 24.0F},
          0.0F,
          240.0F,
      }
  );
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_y == 240.0F);
  REQUIRE(root->virtual_state->item_state_cache != nullptr);
  REQUIRE(root->virtual_state->item_state_cache->keyed.contains(std::uint64_t{0}));

  std::size_t anchor_index = root->virtual_state->source.size;
  for (std::size_t position = 0; position < root->children.size(); ++position) {
    if (root->children[position]->layout_offset.y == 0.0F) {
      anchor_index = root->virtual_state->realized_indices[position];
      break;
    }
  }
  REQUIRE(anchor_index < root->virtual_state->source.size);
  const std::uint64_t identity = root->identity;

  runtime.SetWindowMetrics({.viewport = {65.0F, 48.0F}});
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->identity == identity);
  const auto resized_anchor =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), anchor_index);
  REQUIRE(resized_anchor != root->virtual_state->realized_indices.end());
  const std::size_t resized_position =
      static_cast<std::size_t>(resized_anchor - root->virtual_state->realized_indices.begin());
  REQUIRE(root->children[resized_position]->layout_offset.y == 0.0F);

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {32.0F, 24.0F},
          0.0F,
          -10000.0F,
      }
  );
  runtime.BuildFrame();

  root = runtime.RootNode();
  const auto restored =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), std::size_t{0});
  REQUIRE(restored != root->virtual_state->realized_indices.end());
  const std::size_t restored_position = static_cast<std::size_t>(restored - root->virtual_state->realized_indices.begin());
  REQUIRE(root->children[restored_position]->bounds.width == 65.0F);
  REQUIRE(root->children[restored_position]->children[0]->text.PlainText() == "0:4");
  REQUIRE(built_in_grid_factory_calls < 200);

  bool invalid_columns_rejected = false;
  try {
    GridColumns::Fixed(0);
  } catch (const std::invalid_argument&) {
    invalid_columns_rejected = true;
  }
  REQUIRE(invalid_columns_rejected);
}

TEST_CASE("TestVariableVirtualGridMeasurementAndAnchor") {
  TestPlatform platform;
  UiWindow runtime{VariableVirtualGridApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 60.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  const auto item_two =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), std::size_t{2});
  REQUIRE(item_two != root->virtual_state->realized_indices.end());
  std::size_t item_two_position = static_cast<std::size_t>(item_two - root->virtual_state->realized_indices.begin());
  REQUIRE(root->children[item_two_position]->layout_offset.y == 45.0F);

  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 30.0F},
          0.0F,
          80.0F,
      }
  );
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_y == 80.0F);
  const auto item_four =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), std::size_t{4});
  REQUIRE(item_four != root->virtual_state->realized_indices.end());
  std::size_t item_four_position = static_cast<std::size_t>(item_four - root->virtual_state->realized_indices.begin());
  REQUIRE(root->children[item_four_position]->layout_offset.y == 0.0F);

  variable_grid_height_expanded = true;
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->scroll_state->offset_y == 100.0F);
  const auto anchored_item =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), std::size_t{4});
  REQUIRE(anchored_item != root->virtual_state->realized_indices.end());
  item_four_position = static_cast<std::size_t>(anchored_item - root->virtual_state->realized_indices.begin());
  REQUIRE(root->children[item_four_position]->layout_offset.y == 0.0F);
}

TEST_CASE("TestVariableVirtualGridRetainsMetricsAcrossItemDeclarationRefresh") {
  TestPlatform platform;
  UiWindow runtime{RedeclaredVariableVirtualGridApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 300.0F}});
  runtime.BuildFrame();

  runtime.HandleScrollInput({{50.0F, 150.0F}, 0.0F, 10000.0F});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  REQUIRE(root != nullptr);
  const float content_height = root->scroll_state->content_height;
  const float scroll_offset = root->scroll_state->offset_y;
  REQUIRE(std::abs(scroll_offset - (content_height - root->ContentBounds().height)) < 0.01F);

  virtual_grid_declaration_revision = 1;
  runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->scroll_state->content_height == content_height);
  REQUIRE(root->scroll_state->offset_y == scroll_offset);
  const auto last =
      std::find(root->virtual_state->realized_indices.begin(), root->virtual_state->realized_indices.end(), 59);
  REQUIRE(last != root->virtual_state->realized_indices.end());
  const std::size_t position = static_cast<std::size_t>(last - root->virtual_state->realized_indices.begin());
  REQUIRE(root->children[position]->children.front()->text.PlainText() == "1:59");
  const float last_end = root->children[position]->layout_offset.y + root->children[position]->bounds.height;
  REQUIRE(std::abs(last_end - root->ContentBounds().height) < 0.01F);
}

TEST_CASE("Disabled two-axis virtual layout still aligns controller items", "[scroll2d]") {
  static ScrollController horizontal;
  static ScrollController vertical;
  static int factory_calls;
  factory_calls = 0;

  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    horizontal = UseScrollController();
    vertical = UseScrollController();
    return TestTwoAxisGrid(Size{40.0F, 20.0F}, factory_calls)
        .Controller(Axis::Horizontal, horizontal)
        .Controller(Axis::Vertical, vertical)
        .With(Enabled(false));
  }, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 80.0F}});
  runtime.BuildFrame();
  REQUIRE_FALSE(runtime.RootNode()->interaction.enabled);

  constexpr std::size_t target = 6000 * TestTwoAxisGrid::columns + 99;
  REQUIRE(horizontal.ScrollToItem(target, ScrollAlignment::End));
  REQUIRE(vertical.ScrollToItem(target, ScrollAlignment::Center));
  for (int frame = 0; frame < 4; ++frame) {
    runtime.BuildFrame();
  }
  REQUIRE(horizontal.Offset() == 3880.0F);
  REQUIRE(vertical.Offset() == 119970.0F);
  const auto* root = runtime.RootNode();
  const auto item = std::find(root->virtual_state->realized_indices.begin(),
                              root->virtual_state->realized_indices.end(), target);
  REQUIRE(item != root->virtual_state->realized_indices.end());
}

TEST_CASE("Two-axis virtualization commits corrected offsets and visible cells together", "[scroll2d]") {
  static State<Size> cell;
  static ScrollController horizontal;
  static ScrollController vertical;
  static int factory_calls;
  factory_calls = 0;

  TestPlatform platform;
  UiWindow runtime{[]() -> View {
    cell = UseState(Size{40.0F, 20.0F});
    horizontal = UseScrollController(90.0F);
    vertical = UseScrollController(52.0F);
    return TestTwoAxisGrid(cell.Get(), factory_calls)
        .Controller(Axis::Horizontal, horizontal)
        .Controller(Axis::Vertical, vertical);
  }, platform};
  runtime.SetWindowMetrics({.viewport = {120.0F, 80.0F}});

  const auto check_commit = [&](Point offset, Size extent) {
    const auto& frame = *runtime.BuildCommit().semantic_frame;
    const auto grid = std::ranges::find(frame.nodes, SemanticRole::Grid, &SemanticNode::role);
    REQUIRE(grid != frame.nodes.end());
    REQUIRE(grid->collection->item_count == 1000000);
    REQUIRE(grid->scroll == vertical.Metrics());
    REQUIRE(grid->additional_scroll == horizontal.Metrics());
    REQUIRE(Point{horizontal.Offset(), vertical.Offset()} == offset);
    REQUIRE_FALSE(grid->children.empty());
    REQUIRE(grid->children.size() <= 54);
    const auto first = std::ranges::find(frame.nodes, grid->children.front(), &SemanticNode::id);
    REQUIRE(first != frame.nodes.end());
    const auto row = static_cast<std::size_t>(offset.y / extent.height);
    const auto column = static_cast<std::size_t>(offset.x / extent.width);
    REQUIRE(first->collection_item->row_index == row);
    REQUIRE(first->collection_item->column_index == column);
    REQUIRE(first->bounds == Rect{column * extent.width - offset.x, row * extent.height - offset.y,
                                   extent.width, extent.height});
    return grid->id;
  };

  const auto id = check_commit({90.0F, 52.0F}, {40.0F, 20.0F});
  REQUIRE(runtime.CoreRuntime().PerformSemanticAction(id, {SemanticActionKind::Scroll, Point{10.0F, 8.0F}}));
  check_commit({100.0F, 60.0F}, {40.0F, 20.0F});
  REQUIRE(factory_calls < 50);

  constexpr std::size_t target = 6000 * TestTwoAxisGrid::columns + 99;
  REQUIRE(horizontal.ScrollToItem(target, ScrollAlignment::End));
  REQUIRE(vertical.ScrollToItem(target, ScrollAlignment::Center));
  check_commit({3880.0F, 119970.0F}, {40.0F, 20.0F});
  REQUIRE(runtime.HandleScrollInput({{50.0F, 30.0F}, 20.0F, 30.0F}) == Point{0.0F, 30.0F});
  check_commit({3880.0F, 120000.0F}, {40.0F, 20.0F});

  cell = Size{20.0F, 10.0F};
  check_commit({1880.0F, 60000.0F}, {20.0F, 10.0F});
  REQUIRE(factory_calls < 180);
}

TEST_CASE("TestVirtualListAxisChangePreservesAnchorAndIdentity") {
  TestPlatform platform;
  UiWindow runtime{AdaptiveAxisVirtualListApp, platform};
  runtime.SetWindowMetrics({.viewport = {100.0F, 100.0F}});
  runtime.BuildFrame();

  const auto* root = runtime.RootNode();
  const std::uint64_t identity = root->identity;
  runtime.HandleScrollInput(
      ScrollInputEvent{
          {50.0F, 50.0F},
          0.0F,
          1000.0F,
      }
  );
  runtime.BuildFrame();
  REQUIRE(FirstText(runtime.BuildFrame()) == "50");

  horizontal_virtual_list = true;
  const FlattenedScene& horizontal = runtime.BuildFrame();

  root = runtime.RootNode();
  REQUIRE(root->identity == identity);
  REQUIRE(root->scroll_state->axis == Axis::Horizontal);
  REQUIRE(root->scroll_state->offset_x == 1000.0F);
  REQUIRE(root->virtual_state->realized_indices.front() == 40);
  REQUIRE(FirstText(horizontal) == "50");
  const std::size_t visible_position = 50 - root->virtual_state->realized_indices.front();
  REQUIRE(root->children[visible_position]->layout_offset.x == 0.0F);
}

} // namespace huxerui::test
