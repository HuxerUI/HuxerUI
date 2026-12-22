#include <huxerui/huxerui.h>

#include <files_example_resources.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace huxerui;

namespace {

enum class FileAction { Idle, Copy, Read, Write, Append, Export, Delete };

struct Entry {
  FileReference file;
  std::size_t id;
  bool expanded = false;
  bool loading = false;
  bool loaded = false;
  std::vector<std::shared_ptr<Entry>> children;

  std::string Label() const {
    const auto name = file.Name();
    return name.find_first_not_of(" \r\n\t") == std::string::npos ? "Untitled" : name;
  }
};

using Node = std::shared_ptr<Entry>;

struct Browser {
  std::vector<Node> roots;
  Node selected;
  std::size_t next_id = 0;

  std::vector<Node> Entries(std::vector<FileReference> files) {
    std::vector<Node> entries;
    for (auto& file : files) {
      entries.push_back(std::make_shared<Entry>(std::move(file), next_id++));
    }
    return entries;
  }
};

[[huxerui::composable]]
View FileTree(State<Browser> browser, State<std::string> status) {
  const auto tasks = UseTaskScope();
  const auto colors = UseTheme().colors;
  const Node selected = browser->selected;
  return TreeView<Node>(browser->roots, [colors](const Node& node) {
    const bool folder = node->file.Type() == FileType::Directory;
    return Row {
      Image(folder ? files_example::images::folder : files_example::images::file)
          .Tint(folder ? colors.primary : colors.on_surface_variant).With(Frame{18.0F, 18.0F}),
      Text(node->Label()).LineLimit(1).Overflow(TextOverflow::Ellipsis).With(Grow()),
      node->loading ? ProgressCircle().With(Frame{16.0F, 16.0F}) : View{},
    }.With(
        Spacing(8), CrossAlign(CrossAxisAlignment::Center),
        DragSource::FromFiles({node->file}, DragGesture{.minimum_press_duration = 0.25s})
    ).Key(node->id);
  }, [selected](const Node& node) {
    return TreeItemInfo{
        .label = node->Label(),
        .expandable = node->file.Type() == FileType::Directory,
        .expanded = node->expanded,
        .selected = node == selected,
    };
  }).Children([](const Node& node) {
    return node->children;
  }).OnExpandedChanged([=](Node node, bool expanded) {
    const bool load = expanded && !node->loaded && !node->loading;
    browser.Update([&](Browser&) {
      node->expanded = expanded;
      if (load) node->loading = true;
    });
    if (!load) return;
    tasks.Launch([=]() -> Task<void> {
      auto result = co_await node->file.ListChildrenAsync();
      const bool loaded = result.Succeeded();
      browser.Update([&](Browser& tree) {
        node->loading = false;
        node->loaded = loaded;
        if (node->loaded) node->children = tree.Entries(std::move(result).Value());
        else node->expanded = false;
      });
      if (!loaded) status = result.Error().message;
    });
  }).OnSelectionChanged([=](Node node, bool select) {
    browser.Update([&](Browser& tree) { tree.selected = select ? node : nullptr; });
  }).Label("Files").DisclosureIcon(files_example::images::disclosure).With(Frame{.height = 210.0F});
}

[[huxerui::composable]]
View DirectoryCopy(FileReference source, State<std::string> status, State<FileAction> action) {
  const FileAction current = action;
  const bool busy = current != FileAction::Idle;
  const auto picker = UseService<FilePicker>();
  const auto tasks = UseTaskScope();
  const File local = UseApplication().Directories().data_directory.Child("copied-directory");
  const auto overwrite = UseState(false);
  const auto active = UseState(TaskHandle{});
  const auto copy = [=](bool choose_destination) {
    action = FileAction::Copy;
    status = "Copying folder contents…";
    active = tasks.Launch([=, replace = bool(overwrite)]() -> Task<void> {
      std::optional<FileReference> output;
      if (choose_destination) {
        output = co_await picker->OpenDirectoryAsync(true);
        if (!output) {
          status = "No destination selected.";
          action = FileAction::Idle;
          co_return;
        }
      } else if (!(co_await local.CreateDirectoriesAsync())) {
        status = "Could not create the application directory.";
        action = FileAction::Idle;
        co_return;
      }
      auto result = output ? co_await source.CopyDirectoryContentsToAsync(*output, replace)
                           : co_await source.CopyDirectoryContentsToAsync(local, replace);
      status = result.Succeeded() ? "Copied " + std::to_string(result->files_copied) + " files to " +
          (output ? output->Name() : local.Path()) : result.Error().message;
      action = FileAction::Idle;
    });
  };
  return Column {
    Text("Copy all contents, including hidden files. Canceling keeps completed copies."),
    Checkbox("Overwrite existing files", overwrite).OnChanged([=](bool on) { overwrite = on; }).With(Enabled(!busy)),
    Flow {
      Button("Copy to app storage").OnClick([=] { copy(false); }).With(Enabled(!busy)),
      Button("Copy to folder…").OnClick([=] { copy(true); }).With(Enabled(!busy && picker->CanOpenDirectories(true))),
      Button("Cancel").OnClick([=] {
        active->Cancel();
        action = FileAction::Idle;
        status = "Copy canceled. A write already in progress may still finish.";
      }).With(Enabled(current == FileAction::Copy)),
    }.With(Spacing(8)),
  }.With(Spacing(8));
}

[[huxerui::composable]]
View FilesContent() {
  const auto& theme = UseTheme();
  const auto tasks = UseTaskScope();
  const auto picker = UseService<FilePicker>();
  const auto application = UseApplication();
  const auto& directories = application.Directories();
  const File local = directories.data_directory.Child("example.txt");
  const FilePickerFilter filter{
      .name = "Text files", .extensions = {"txt", "md", "json"}, .content_types = {"text/*", "application/json"},
  };
  const auto browser = UseState(Browser{});
  const auto status = UseState(std::string{"Select files or expand a folder to browse its contents."});
  const auto action = UseState(FileAction::Idle);
  const FileAction current = action;
  const bool busy = current != FileAction::Idle;
  const auto hovering = UseState(false);
  const auto content = UseState(TextEditingValue::FromText("Hello from HuxerUI."));
  const auto receive = [=](std::vector<FileReference> files) {
    const FileAction pending = action;
    if (pending != FileAction::Idle || files.empty()) return;
    browser.Update([&](Browser& tree) {
      tree.roots = tree.Entries(std::move(files));
      tree.selected = tree.roots.front();
    });
    status = "Selection ready. Open a file as text or copy a folder.";
  };
  const Node selected = browser->selected;
  const auto open_text = [=](auto file) {
    action = FileAction::Read;
    tasks.Launch([=]() -> Task<void> {
      auto result = co_await file.ReadStringAsync();
      if (result.Succeeded()) {
        content = TextEditingValue::FromText(std::move(result).Value());
        status = "Loaded into the editor.";
      } else {
        status = result.Error().message;
      }
      action = FileAction::Idle;
    });
  };
  const auto save = [=](FileAction mode) {
    action = mode;
    tasks.Launch([=, text = content->text]() -> Task<void> {
      const bool saved = mode == FileAction::Append ? co_await local.AppendStringAsync(text)
                                                    : co_await local.WriteStringAsync(text);
      if (saved && mode == FileAction::Export) {
        const auto result = co_await picker->SaveFileAsync(local, {.suggested_name = "example.txt", .filter = filter});
        status = result.saved ? "Exported." : "Export canceled or unavailable.";
      } else {
        status = saved ? "Updated example.txt." : "Could not write example.txt.";
      }
      action = FileAction::Idle;
    });
  };

  return ScrollView {
    Column {
      Text("Files", TextRole::Title),
      Flow {
        Button("Open files…").With(Enabled(!busy && picker->CanOpenFiles())).OnClick([=] {
          tasks.Launch([=]() -> Task<void> { receive(co_await picker->OpenFilesAsync(filter)); });
        }),
        Button("Open folder…").With(Enabled(!busy && picker->CanOpenDirectories())).OnClick([=] {
          tasks.Launch([=]() -> Task<void> {
            if (auto dir = co_await picker->OpenDirectoryAsync()) receive({*dir});
          });
        }),
      }.With(Spacing(8)),
      Column {
        Text(hovering ? "Release to browse" : "Drop text files or folders here", TextRole::Label),
        // Replacing the root selection unmounts the tree and cancels any pending child listings.
        browser->roots.empty() ? View{} : FileTree(browser, status).Key(browser->roots.front()->id),
      }.With(
          Padding(12), Spacing(8), CrossAlign(CrossAxisAlignment::Stretch), Enabled(!busy),
          Background(theme.colors.surface_container_low), CornerRadius(12),
          Border{hovering ? theme.colors.primary : theme.colors.outline, 1},
          FileDropTarget::Accepts({
              .extensions = filter.extensions,
              .content_types = filter.content_types,
              .entry_type = std::nullopt,
          })
      ).On<FileDropEvents::Entered>([=](const auto&, const auto&) { hovering = true; })
          .On<FileDropEvents::Exited>([=](const auto&, const auto&) { hovering = false; })
          .On<FileDropEvents::Dropped>([=](const auto& files, const auto&) { receive(files); })
          .On<FileDropEvents::Failed>([=](const IoError& error, const auto&) { status = error.message; }),
      selected ? Text(selected->Label(), TextRole::Title) : View{},
      selected && selected->file.Type() == FileType::Directory ?
          DirectoryCopy(selected->file, status, action).Key(selected->id) : View{},
      selected && selected->file.Type() == FileType::File ?
          Button("Open as text").OnClick([=] { open_text(selected->file); }).With(Enabled(!busy)) : View{},
      Text(status).With(Foreground(theme.colors.primary)),
      Divider(),
      Row {
        Text("Local draft", TextRole::Title).With(Grow()),
        Text("Drag example.txt").With(
            Padding(8), Foreground(theme.colors.primary),
            DragSource::FromFiles({FilePromise{
                .name = "example.txt",
                .mime_type = "text/plain",
                .write = [text = content->text](File destination) -> Task<IoResult<void>> {
                  if (co_await destination.WriteStringAsync(text)) co_return IoResult<void>::Success();
                  co_return IoResult<void>::Failure({IoErrorCode::Io, "Could not export the draft"});
                },
            }})
        ),
      }.With(CrossAlign(CrossAxisAlignment::Center)),
      Text("Drop a text file from the tree here to edit it. Drag the draft out to export a copy.")
          .With(Padding(8), DropTarget::Accepts<std::vector<FileReference>>([busy](const auto& files) {
            return !busy && files.size() == 1 && files.front().Type() == FileType::File;
          }))
          .On<DropEvents<std::vector<FileReference>>::Dropped>(
              [open_text](const auto& files, const DropEvent&) { open_text(files.front()); }),
      TextField(content).Label("example.txt").LineLimits(TextFieldLineLimits::MultiLine(3, 6))
          .OnChanged([=](const TextEditingValue& value) { content = value; }).With(Enabled(!busy)),
      Flow {
        Button("Write").OnClick([=] { save(FileAction::Write); }),
        Button("Append").OnClick([=] { save(FileAction::Append); }),
        Button("Read").OnClick([=] { open_text(local); }),
        Button("Delete").OnClick([=] {
          action = FileAction::Delete;
          tasks.Launch([=]() -> Task<void> {
            status = co_await local.DeleteAsync() ? "Deleted example.txt." : "Could not delete example.txt.";
            action = FileAction::Idle;
          });
        }),
        Button("Save as…").OnClick([=] { save(FileAction::Export); }).With(Enabled(picker->CanSaveFiles())),
      }.With(Spacing(8), Enabled(!busy)),
      SelectionArea {
        Text("Data  " + directories.data_directory.Path() + "\nCache  " + directories.cache_directory.Path() +
             "\nTemporary  " + directories.temporary_directory.Path() +
             "\nWorking  " + application.CurrentDirectory().Path()),
      },
    }.With(Padding(20), Spacing(12), CrossAlign(CrossAxisAlignment::Stretch)),
  }.With(ScrollBar(), Background(theme.colors.background));
}

} // namespace

View App() { return FilesContent(); }

const Application application{App, {.window = {.title = "HuxerUI Files", .initial_size = {820.0F, 720.0F}}}};
