#include "runtime_test_support.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <ranges>
#include <stdexcept>
#include <utility>

#include "application/system_task_internal.h"
#include "graphics/geometry_internal.h"
#include "io/file_internal.h"
#include "io/http_internal.h"

namespace huxerui::test {

const std::vector<PaintCommand>& FlattenedScene::Commands() const noexcept {
  return commands_;
}

void FlattenedScene::Append(const Drawing& drawing) {
  commands_.insert(commands_.end(), drawing.Commands().begin(), drawing.Commands().end());
}

void FlattenedScene::Append(const RenderNode& node) {
  if (!node.visible) {
    return;
  }
  Transform2D transform = node.transform;
  transform.translate_x += node.offset.x;
  transform.translate_y += node.offset.y;
  const bool transformed = !transform.IsIdentity();
  if (transformed) {
    commands_.emplace_back(PushTransformCommand{transform});
  }
  Append(node.content);
  for (const RenderClip& clip : node.child_clips) {
    std::visit([this](const auto& command) { commands_.emplace_back(command); }, clip);
  }
  const bool children_transformed = !node.children_transform.IsIdentity();
  if (children_transformed) {
    commands_.emplace_back(PushTransformCommand{node.children_transform});
  }
  for (const RenderNode* child : node.children) {
    if (child != nullptr) {
      Append(*child);
    }
  }
  if (children_transformed) {
    commands_.emplace_back(PopTransformCommand{});
  }
  for (std::size_t index = 0; index < node.child_clips.size(); ++index) {
    commands_.emplace_back(PopClipCommand{});
  }
  Append(node.foreground);
  if (transformed) {
    commands_.emplace_back(PopTransformCommand{});
  }
}

void FlattenedScene::Update(const RenderFrame& frame) {
  commands_.clear();
  if (frame.scene.root != nullptr) {
    Append(*frame.scene.root);
  }
}

RuntimeLifetime::RuntimeLifetime(
    const Application& application,
    huxerui::Runtime& runtime,
    std::optional<ApplicationActivation> startup,
    ApplicationLifecycleState lifecycle
)
    : runtime_(runtime) {
  detail::InternalAccess::InitializeRuntime(runtime_, application, std::move(startup), true, lifecycle);
}

RuntimeLifetime::~RuntimeLifetime() {
  detail::InternalAccess::RetireRuntime(runtime_);
}

void RuntimeLifetime::RequestShutdown() {
  runtime_.RequestShutdown();
}

void RuntimeLifetime::HandleApplicationActivation(ApplicationActivation activation) {
  runtime_.HandleApplicationActivation(std::move(activation));
}

void RuntimeLifetime::UpdateApplicationLifecycleState(ApplicationLifecycleState state) {
  runtime_.UpdateApplicationLifecycleState(state);
}

UiWindow::UiWindow(
    huxerui::RootFactory root_factory,
    huxerui::UiWindow& platform,
    huxerui::AppOptions options,
    huxerui::ApplicationActivation startup_activation
)
    : application_(std::make_unique<huxerui::Application>(root_factory, std::move(options))),
      application_runtime_(&dynamic_cast<huxerui::Runtime&>(platform)),
      runtime_(platform) {
  try {
    detail::InternalAccess::InitializeRuntime(*application_runtime_, *application_, std::move(startup_activation));
    detail::InternalAccess::InitializeWindow(runtime_, *application_runtime_);
  } catch (...) {
    detail::InternalAccess::RetireWindow(runtime_);
    detail::InternalAccess::RetireRuntime(*application_runtime_);
    throw;
  }
}

UiWindow::UiWindow(
    huxerui::Runtime& application,
    huxerui::UiWindow& platform,
    std::optional<ResourceConfiguration> configuration,
    WindowLifecycleState lifecycle
)
    : application_runtime_(&application), runtime_(platform) {
  detail::InternalAccess::InitializeWindow(runtime_, application, std::move(configuration), lifecycle);
}

UiWindow::~UiWindow() {
  detail::InternalAccess::RetireWindow(runtime_);
  if (application_) {
    detail::InternalAccess::RetireRuntime(*application_runtime_);
  }
}

void UiWindow::UpdateWindowLifecycleState(WindowLifecycleState state) {
  runtime_.UpdateWindowLifecycleState(state);
}

void UiWindow::SetWindowMetrics(huxerui::WindowMetrics metrics) {
  runtime_.SetWindowMetrics(metrics);
}

bool UiWindow::IsWindowDragRegion(Point position) const {
  return runtime_.IsWindowDragRegion(position);
}

bool UiWindow::HasContextMenuHandler(Point position) const {
  return runtime_.HasContextMenuHandler(position);
}

void UiWindow::UpdateResourceConfiguration(huxerui::ResourceConfiguration configuration) {
  runtime_.UpdateResourceConfiguration(std::move(configuration));
}

const FlattenedScene& UiWindow::BuildFrame() {
  flattened_scene_.Update(BuildCommit().render_frame);
  return flattened_scene_;
}

const RenderFrame& UiWindow::BuildRenderFrame() {
  return BuildCommit().render_frame;
}

const FrameCommit& UiWindow::BuildCommit() {
  last_commit_ = &runtime_.BuildFrame();
  return *last_commit_;
}

const FrameCommit& UiWindow::LastCommit() const {
  if (last_commit_ == nullptr) {
    throw std::logic_error("HuxerUI test UiWindow has not built a frame");
  }
  return *last_commit_;
}

void UiWindow::HandlePointerEvent(const PointerEvent& event) {
  runtime_.HandlePointerEvent(event);
}

Point UiWindow::HandleScrollInput(const ScrollInputEvent& event) {
  return runtime_.HandleScrollInput(event);
}

bool UiWindow::HandleTransformInput(const TransformInputEvent& event) {
  return runtime_.HandleTransformInput(event);
}

bool UiWindow::HandleKeyEvent(const KeyEvent& event) {
  return runtime_.HandleKeyEvent(event);
}

void UiWindow::HandleApplicationActivation(huxerui::ApplicationActivation activation) {
  application_runtime_->HandleApplicationActivation(std::move(activation));
}

void UiWindow::UpdateApplicationLifecycleState(huxerui::ApplicationLifecycleState lifecycle_state) {
  application_runtime_->UpdateApplicationLifecycleState(lifecycle_state);
}

bool UiWindow::HandleWindowRequest(huxerui::WindowCommand command) {
  return runtime_.HandleWindowRequest(command);
}

bool UiWindow::HandleBack() {
  return runtime_.HandleBack();
}

bool UiWindow::HandleBack(const BackEvent& event) {
  return runtime_.HandleBack(event);
}

bool UiWindow::PerformTextInputAction(TextInputSessionId session_id, huxerui::TextInputAction action) {
  return runtime_.PerformTextInputAction(session_id, action);
}

bool UiWindow::CanPerformTextEditingAction(huxerui::TextEditingAction action) const {
  return runtime_.CanPerformTextEditingAction(action);
}

bool UiWindow::PerformTextEditingAction(huxerui::TextEditingAction action) {
  return runtime_.PerformTextEditingAction(action);
}

TextInputApplyResult UiWindow::HandleTextInputCommands(const TextInputCommandBatch& batch) {
  return runtime_.HandleTextInputCommands(batch);
}

TextInputContext UiWindow::QueryTextInputContext(
    TextInputSessionId session_id,
    TextOffset start,
    TextOffset length
) const {
  return runtime_.QueryTextInputContext(session_id, start, length);
}

TextInputGeometry UiWindow::QueryTextInputGeometry(TextInputSessionId session_id, huxerui::TextRange range) const {
  return runtime_.QueryTextInputGeometry(session_id, range);
}

huxerui::TextInputPositionResult UiWindow::QueryTextInputPosition(TextInputSessionId session_id, Point point) const {
  return runtime_.QueryTextInputPosition(session_id, point);
}

void UiWindow::InvalidateRoot() {
  huxerui::detail::InternalAccess::InvalidateRoot(runtime_);
}

const huxerui::detail::MountedNode* UiWindow::RootNode() const noexcept {
  return huxerui::detail::InternalAccess::RootNode(runtime_);
}

std::optional<std::string> MemoryClipboard::ReadText() {
  return text;
}

bool MemoryClipboard::WriteText(std::string_view value) {
  text = std::string(value);
  return true;
}

bool TestSystemTrayTransport::IsAvailable() const noexcept {
  return available;
}

void TestSystemTrayTransport::SetEventHandler(std::function<void(huxerui::detail::SystemTrayEvent)> handler) {
  event_handler = std::move(handler);
  ++event_handler_updates;
}

void TestSystemTrayTransport::Show(const huxerui::detail::ResolvedSystemTrayPresentation& value) {
  presentation = value;
  ++show_count;
}

void TestSystemTrayTransport::Hide() noexcept {
  presentation.reset();
  ++hide_count;
}

void TestSystemTrayTransport::SetAvailable(bool value) {
  available = value;
  if (event_handler) {
    event_handler({
        .type = huxerui::detail::SystemTrayEventType::AvailabilityChanged,
        .available = value,
    });
  }
}

void TestSystemTrayTransport::Activate() {
  if (event_handler) {
    event_handler({.type = huxerui::detail::SystemTrayEventType::Activate});
  }
}

void TestSystemTrayTransport::Invoke(std::uint64_t generation, std::uint64_t command) {
  if (event_handler) {
    event_handler({
        .type = huxerui::detail::SystemTrayEventType::Command,
        .generation = generation,
        .command = command,
    });
  }
}

std::function<void()> TestPermissionTransport::Check(
    huxerui::Permission permission,
    huxerui::detail::PermissionStatusCompletion completion
) {
  checks.push_back({permission, std::move(completion)});
  const std::size_t index = checks.size() - 1;
  if (immediate_check.has_value()) {
    checks[index].completion(*immediate_check);
  }
  return [this, index] { checks[index].canceled = true; };
}

std::function<void()> TestPermissionTransport::Request(
    huxerui::Permission permission,
    huxerui::detail::PermissionStatusCompletion completion
) {
  requests.push_back({permission, std::move(completion)});
  const std::size_t index = requests.size() - 1;
  if (immediate_request.has_value()) {
    requests[index].completion(*immediate_request);
  }
  if (!request_cancellable) {
    return {};
  }
  return [this, index] { requests[index].canceled = true; };
}

std::function<void()> TestPermissionTransport::OpenSettings(
    huxerui::Permission permission,
    huxerui::PermissionSettingsTarget target,
    huxerui::detail::PermissionSettingsCompletion completion
) {
  settings.push_back({permission, target, std::move(completion)});
  const std::size_t index = settings.size() - 1;
  if (immediate_settings.has_value()) {
    settings[index].completion(*immediate_settings);
  }
  return [this, index] { settings[index].canceled = true; };
}

void TestPermissionTransport::CompleteCheck(std::size_t index, huxerui::PermissionStatus status) {
  checks.at(index).completion(status);
}

void TestPermissionTransport::CompleteRequest(std::size_t index, huxerui::PermissionStatus status) {
  requests.at(index).completion(status);
}

void TestPermissionTransport::CompleteSettings(std::size_t index, bool opened) {
  settings.at(index).completion(opened);
}

TestPlatform::TestPlatform()
    : TestPlatform([this](std::function<void()> task) { platform_module_tasks_.push_back(std::move(task)); }) {}

TestPlatform::TestPlatform(huxerui::PlatformResources* resources) : TestPlatform() {
  platform_resources = resources;
}

TestPlatform::TestPlatform(huxerui::UiThreadDispatcher dispatch_to_ui_thread)
    : Runtime(std::move(dispatch_to_ui_thread)) {}

TestPlatform::~TestPlatform() {
  huxerui::UiWindow::Retire();
  huxerui::Runtime::Retire();
}

void TestPlatform::OnRuntimeStopped() {
  ++application_quit_requests;
}

ThemeBrightness TestPlatform::QuerySystemThemeBrightness() const {
  return system_theme_brightness;
}

std::chrono::steady_clock::time_point TestPlatform::TimerNow() const noexcept {
  return std::chrono::steady_clock::time_point{} +
      std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(current_time));
}

std::function<void()> TestPlatform::ScheduleTimerAt(
    std::chrono::steady_clock::time_point deadline,
    std::function<void()> callback
) {
  auto entry = std::make_shared<std::function<void()>>(std::move(callback));
  application_timers_.emplace(deadline, entry);
  return [entry] { *entry = {}; };
}

void TestPlatform::RunPlatformModuleTasks() {
  std::vector<std::function<void()>> ready_timers;
  while (!application_timers_.empty() && application_timers_.begin()->first <= TimerNow()) {
    auto entry = application_timers_.begin()->second;
    application_timers_.erase(application_timers_.begin());
    if (*entry) {
      ready_timers.push_back(std::move(*entry));
    }
  }
  for (auto& callback : ready_timers) {
    callback();
  }
  while (!platform_module_tasks_.empty()) {
    std::vector<std::function<void()>> tasks = std::move(platform_module_tasks_);
    platform_module_tasks_.clear();
    for (const auto& task : tasks) {
      task();
    }
  }
}

TestPlatform::StubTextLayout::StubTextLayout(
    const huxerui::AttributedText& paragraph, const TextStyle& style, float max_width) {
  const std::string_view text = paragraph.PlainText();
  const auto inline_objects = paragraph.InlineObjects();
  auto object = inline_objects.begin();
  lines_.push_back({});
  offsets_.push_back(0);
  lines_.back().boundaries.push_back({0, 0.0F});
  TextOffset offset = 0;
  for (std::size_t index = 0; index < text.size();) {
    const unsigned char first = static_cast<unsigned char>(text[index]);
    std::uint32_t code_point = first;
    std::size_t length = 1;
    if ((first & 0xE0U) == 0xC0U) {
      code_point = first & 0x1FU;
      length = 2;
    } else if ((first & 0xF0U) == 0xE0U) {
      code_point = first & 0x0FU;
      length = 3;
    } else if ((first & 0xF8U) == 0xF0U) {
      code_point = first & 0x07U;
      length = 4;
    }
    for (std::size_t continuation = 1; continuation < length; ++continuation) {
      code_point = (code_point << 6U) | (static_cast<unsigned char>(text[index + continuation]) & 0x3FU);
    }
    index += length;
    const TextOffset code_units = code_point > 0xFFFFU ? 2 : 1;
    // Mirror native engines: every Unicode mandatory break ends a line, and one CRLF pair is a single break.
    if (huxerui::detail::IsMandatoryLineBreak(code_point)) {
      offset += code_units;
      if (code_point == '\r' && index < text.size() && text[index] == '\n') {
        ++index;
        ++offset;
      }
      offsets_.push_back(offset);
      lines_.back().hard_break = true;
      lines_.push_back({});
      lines_.back().boundaries.push_back({offset, 0.0F});
      continue;
    }

    while (object != inline_objects.end() && object->offset < offset) {
      ++object;
    }
    const huxerui::TextInlineObject* matched_object =
        (object != inline_objects.end() && object->offset == offset) ? &*object : nullptr;
    const bool combining = matched_object == nullptr && code_point >= 0x0300U && code_point <= 0x036FU;
    const float width = matched_object != nullptr ? matched_object->width : (code_point > 0xFFFFU ? 20.0F : 10.0F);
    Line& line = lines_.back();
    const float position = line.boundaries.back().x;
    if (!combining && std::isfinite(max_width) && position > 0.0F && position + width > max_width) {
      lines_.push_back({});
      lines_.back().boundaries.push_back({offset, 0.0F});
    }
    if (matched_object != nullptr) {
      lines_.back().ascent = std::max(lines_.back().ascent, matched_object->ascent);
      lines_.back().descent = std::max(lines_.back().descent, matched_object->descent);
      ++object;
    }
    offset += code_units;
    if (!combining) {
      offsets_.push_back(offset);
      Line& target = lines_.back();
      target.boundaries.push_back({offset, target.boundaries.back().x + width});
    } else if (offsets_.size() > 1) {
      offsets_.back() = offset;
      lines_.back().boundaries.back().offset = offset;
    }
  }
  float current_y = 0.0F;
  for (Line& line : lines_) {
    const auto resolved = detail::ResolveHalfLeading(
        line.ascent + line.descent, line.ascent, style.line_height, style.font.Size());
    line.y = current_y;
    line.height = resolved.height;
    line.baseline = current_y + resolved.baseline_offset;
    current_y += line.height;
  }
  total_height_ = current_y;
}

Size TestPlatform::StubTextLayout::Measure() const {
  float width = 0.0F;
  for (const Line& line : lines_) {
    width = std::max(width, line.boundaries.back().x);
  }
  return {width, total_height_};
}

std::vector<huxerui::TextLineMetrics> TestPlatform::StubTextLayout::LineMetrics() const {
  std::vector<huxerui::TextLineMetrics> result;
  result.reserve(lines_.size());
  for (const Line& line : lines_) {
    result.push_back({{line.boundaries.front().offset, line.boundaries.back().offset},
                      {0.0F, line.y, line.boundaries.back().x, line.height},
                      line.baseline});
  }
  return result;
}

TextPosition TestPlatform::StubTextLayout::HitTest(Point point) const {
  std::size_t line_index = lines_.size() - 1;
  for (std::size_t index = 0; index < lines_.size(); ++index) {
    if (point.y < lines_[index].y + lines_[index].height) {
      line_index = index;
      break;
    }
  }
  const Line& line = lines_[line_index];
  for (std::size_t index = 1; index < line.boundaries.size(); ++index) {
    if (point.x < (line.boundaries[index - 1].x + line.boundaries[index].x) * 0.5F) {
      return {
          line.boundaries[index - 1].offset,
          huxerui::TextAffinity::Downstream,
      };
    }
  }
  return {
      line.boundaries.back().offset,
      line_index + 1 < lines_.size() && !line.hard_break &&
              lines_[line_index + 1].boundaries.front().offset == line.boundaries.back().offset
          ? huxerui::TextAffinity::Upstream
          : huxerui::TextAffinity::Downstream,
  };
}

Rect TestPlatform::StubTextLayout::CaretRect(TextOffset offset, huxerui::TextAffinity affinity) const {
  const std::size_t line_index = LineIndex(offset, affinity);
  const Line& line = lines_[line_index];
  return {Position(line, offset), line.y, 1.0F, line.height};
}

std::vector<Rect> TestPlatform::StubTextLayout::RangeRects(huxerui::TextRange range) const {
  if (range.IsCollapsed()) {
    return {};
  }
  std::vector<Rect> rects;
  for (std::size_t index = 0; index < lines_.size(); ++index) {
    const Line& line = lines_[index];
    const TextOffset line_start = line.boundaries.front().offset;
    const TextOffset line_end = line.boundaries.back().offset;
    const TextOffset start = std::max(range.start, line_start);
    const TextOffset end = std::min(range.end, line_end);
    if (start < end) {
      const float x = Position(line, start);
      rects.push_back({
          x,
          line.y,
          Position(line, end) - x,
          line.height,
      });
    }
  }
  return rects;
}

TextOffset TestPlatform::StubTextLayout::PreviousCaretOffset(TextOffset offset) const {
  const auto found = std::lower_bound(offsets_.begin(), offsets_.end(), offset);
  return found == offsets_.begin() ? 0 : *std::prev(found);
}

TextOffset TestPlatform::StubTextLayout::NextCaretOffset(TextOffset offset) const {
  const auto found = std::upper_bound(offsets_.begin(), offsets_.end(), offset);
  return found == offsets_.end() ? offsets_.back() : *found;
}

std::size_t TestPlatform::StubTextLayout::LineIndex(TextOffset offset, huxerui::TextAffinity affinity) const {
  for (std::size_t index = 0; index < lines_.size(); ++index) {
    const Line& line = lines_[index];
    const TextOffset start = line.boundaries.front().offset;
    const TextOffset end = line.boundaries.back().offset;
    if (offset < end || (offset == end && (affinity == huxerui::TextAffinity::Upstream ||
                                           index + 1 == lines_.size() || line.hard_break))) {
      return index;
    }
    if (offset < start) {
      return index;
    }
  }
  return lines_.size() - 1;
}

float TestPlatform::StubTextLayout::Position(const Line& line, TextOffset offset) {
  const auto found = std::lower_bound(
      line.boundaries.begin(),
      line.boundaries.end(),
      offset,
      [](const Boundary& boundary, TextOffset value) { return boundary.offset < value; }
  );
  return found == line.boundaries.end() ? line.boundaries.back().x : found->x;
}

void TestPlatform::RequestFrameAt(double deadline) {
  ++requested_frames;
  requested_deadlines.push_back(deadline);
}

double TestPlatform::Now() const noexcept {
  return current_time;
}

void TestPlatform::SetPointerCursor(huxerui::PointerCursorKind kind) {
  pointer_cursors.push_back(kind);
}

void TestPlatform::SetSystemBarsContentBrightness(
    huxerui::SystemBarContentBrightness status_bar,
    huxerui::SystemBarContentBrightness navigation_bar
) {
  ++system_bars_updates;
  system_bar_brightness = std::pair{status_bar, navigation_bar};
}

void TestPlatform::AdvanceTime(double seconds) {
  current_time += seconds;
}

FontMetrics TestPlatform::Metrics(const Font&) {
  return {
      .ascent = 15.0F,
      .descent = 5.0F,
      .underline_position = 2.0F,
      .underline_thickness = 1.0F,
      .strike_through_position = 7.0F,
      .strike_through_thickness = 1.0F,
  };
}

TextRunMetrics TestPlatform::MeasureRun(
    std::string_view text,
    const TextStyle& style,
    const TextShapingOptions&
) {
  const float width = static_cast<float>(text.size()) * 10.0F;
  const FontMetrics metrics = Metrics(style.font);
  const Rect bounds{0.0F, -metrics.ascent, width, metrics.LineHeight()};
  return {width, bounds, metrics};
}

TextLayoutMetrics TestPlatform::MeasureText(
    const huxerui::AttributedText& paragraph,
    const TextStyle& style,
    float max_width,
    const TextLayoutOptions& options
) {
  const auto& text = paragraph.PlainText();
  if (max_width <= 0.0F) {
    return {};
  }
  if (!paragraph.InlineObjects().empty()) {
    const StubTextLayout layout(
        paragraph, style, options.wrap == TextWrap::NoWrap ? std::numeric_limits<float>::infinity() : max_width);
    Size size = layout.Measure();
    if (std::isfinite(max_width)) {
      size.width = std::min(size.width, max_width);
    }
    const auto lines = layout.LineMetrics();
    return {size, lines.front().baseline, lines.back().baseline, lines.size()};
  }

  std::vector<std::size_t> hard_lines{0};
  for (char character : text) {
    if (character == '\n') {
      hard_lines.push_back(0);
    } else {
      ++hard_lines.back();
    }
  }
  const auto widest = std::max_element(hard_lines.begin(), hard_lines.end());
  const float natural_width = static_cast<float>(*widest) * 10.0F;
  const bool wraps = std::isfinite(max_width) && options.wrap == TextWrap::Word;
  std::size_t line_count = hard_lines.size();
  if (wraps) {
    line_count = 0;
    for (std::size_t length : hard_lines) {
      const float width = static_cast<float>(length) * 10.0F;
      line_count += static_cast<std::size_t>(std::max(1.0F, std::ceil(width / max_width)));
    }
  }
  const auto resolved_line = detail::ResolveHalfLeading(20.0F, 15.0F, style.line_height, style.font.Size());
  const float measured_width = std::isfinite(max_width) ? std::min(natural_width, max_width) : natural_width;
  const Size size{measured_width, static_cast<float>(line_count) * resolved_line.height};
  const float last_baseline = size.height - resolved_line.height + resolved_line.baseline_offset;
  return {size, resolved_line.baseline_offset, last_baseline, line_count};
}

std::unique_ptr<huxerui::detail::TextLayoutBackend> TestPlatform::CreatePlatformTextLayout(
    const huxerui::AttributedText& paragraph,
    const TextStyle& style,
    float max_width,
    const TextLayoutOptions& options
) {
  return std::make_unique<StubTextLayout>(
      paragraph,
      style,
      options.wrap == TextWrap::NoWrap ? std::numeric_limits<float>::infinity() : max_width
  );
}

huxerui::PlatformTextInput* TestPlatform::TextInput() noexcept {
  return platform_text_input;
}

huxerui::PlatformClipboard* TestPlatform::Clipboard() noexcept {
  return platform_clipboard;
}

huxerui::PlatformResources* TestPlatform::Resources() noexcept {
  return platform_resources;
}

std::optional<huxerui::ProcessMetrics> TestPlatform::QueryProcessMetrics() noexcept {
  return process_metrics;
}

void TestPlatform::RequestWindowCommand(huxerui::WindowCommand command) {
  window_commands.push_back(command);
}

void TestPlatform::RequestFullscreen(bool fullscreen) {
  fullscreen_requests.push_back(fullscreen);
}

GestureSettings TestPlatform::GestureDefaults() const noexcept {
  return gesture_defaults ? *gesture_defaults : huxerui::UiWindow::GestureDefaults();
}

ScrollPhysics TestPlatform::ScrollDefaults() const noexcept {
  return scroll_defaults ? *scroll_defaults : huxerui::UiWindow::ScrollDefaults();
}

std::shared_ptr<huxerui::detail::ExternalOpenTransport> TestPlatform::CreateExternalOpenTransport() {
  return external_open_transport;
}

std::shared_ptr<huxerui::detail::GlobalShortcutTransport> TestPlatform::CreateGlobalShortcutTransport() {
  return global_shortcut_transport;
}

std::shared_ptr<huxerui::detail::SystemTrayTransport> TestPlatform::CreateSystemTrayTransport() {
  return system_tray_transport;
}

std::shared_ptr<huxerui::detail::PermissionTransport> TestPlatform::CreatePermissionTransport() {
  return permission_transport;
}

std::shared_ptr<huxerui::detail::FilePickerTransport> TestPlatform::CreateFilePickerTransport() {
  return file_picker_transport ? file_picker_transport : huxerui::UiWindow::CreateFilePickerTransport();
}

std::shared_ptr<huxerui::detail::HttpTransport> TestPlatform::CreateHttpTransport() {
  return http_transport ? http_transport : huxerui::Runtime::CreateHttpTransport();
}

std::shared_ptr<huxerui::detail::LocalNotificationTransport> TestPlatform::CreateLocalNotificationTransport() {
  return local_notification_transport ? local_notification_transport
                                      : huxerui::Runtime::CreateLocalNotificationTransport();
}

std::shared_ptr<huxerui::detail::SystemTaskTransport> TestPlatform::CreateSystemTaskTransport() {
  return system_task_transport ? system_task_transport : huxerui::Runtime::CreateSystemTaskTransport();
}

void SettlePresentation(TestPlatform& platform, UiWindow& runtime, double duration) {
  platform.AdvanceTime(duration);
  runtime.BuildFrame();
  // Exit completion invalidates the layer stack; the following commit removes the retained entry.
  runtime.BuildFrame();
}

std::string FirstText(const FlattenedScene& scene) {
  for (const auto& command : scene.Commands()) {
    if (const auto* text = std::get_if<DrawTextCommand>(&command)) {
      return text->text.PlainText();
    }
  }
  return {};
}

bool ContainsText(const FlattenedScene& scene, std::string_view expected) {
  for (const auto& command : scene.Commands()) {
    const auto* text = std::get_if<DrawTextCommand>(&command);
    if (text && text->text.PlainText() == expected) {
      return true;
    }
  }
  return false;
}

const DrawTextCommand* FindText(const FlattenedScene& scene, std::string_view expected) {
  for (const auto& command : scene.Commands()) {
    const auto* text = std::get_if<DrawTextCommand>(&command);
    if (text && text->text.PlainText() == expected) {
      return text;
    }
  }
  return nullptr;
}

const DrawRectCommand* FindRect(const FlattenedScene& scene, Rect expected) {
  for (const auto& command : scene.Commands()) {
    const auto* rect = std::get_if<DrawRectCommand>(&command);
    if (rect && rect->rect == expected) {
      return rect;
    }
  }
  return nullptr;
}

std::vector<DrawRectCommand> DrawRectangles(const FlattenedScene& scene) {
  std::vector<DrawRectCommand> result;
  for (const auto& command : scene.Commands()) {
    if (const auto* rectangle = std::get_if<DrawRectCommand>(&command)) {
      result.push_back(*rectangle);
    }
  }
  return result;
}

const Color* SolidBrushColor(const Brush& brush) {
  return std::get_if<Color>(&brush.Get());
}

const Color* SolidFillColor(const huxerui::VisualFill& fill) {
  const auto* brush = std::get_if<Brush>(&fill.Get());
  return brush != nullptr ? SolidBrushColor(*brush) : nullptr;
}

const Color* SolidFillColor(const std::optional<VisualFill>& fill) {
  return fill.has_value() ? SolidFillColor(*fill) : nullptr;
}

const detail::MountedNode* FindMountedKind(const detail::MountedNode& node, detail::NodeKind kind) {
  if (node.kind == kind) {
    return &node;
  }
  for (const auto& child : node.children) {
    if (const detail::MountedNode* found = FindMountedKind(*child, kind)) {
      return found;
    }
  }
  return nullptr;
}

const detail::MountedNode* FindMountedText(const detail::MountedNode& node, std::string_view text) {
  if (node.text.PlainText() == text) {
    return &node;
  }
  for (const auto& child : node.children) {
    if (const detail::MountedNode* found = FindMountedText(*child, text)) {
      return found;
    }
  }
  return nullptr;
}

const Color* LayerFillColor(const std::optional<IndicationLayer>& layer) {
  return layer.has_value() ? SolidFillColor(layer->fill) : nullptr;
}

bool BrushIsColor(const Brush& brush, Color expected) {
  const Color* color = SolidBrushColor(brush);
  return color != nullptr && *color == expected;
}

const DrawRectCommand* FindRectWithColor(const FlattenedScene& scene, Color expected) {
  for (const auto& command : scene.Commands()) {
    const auto* rect = std::get_if<DrawRectCommand>(&command);
    if (rect && BrushIsColor(rect->brush, expected)) {
      return rect;
    }
  }
  return nullptr;
}

const DrawRectCommand* FindRectWithColor(const FlattenedScene& scene, const huxerui::VisualFill& expected) {
  const Color* color = SolidFillColor(expected);
  return color != nullptr ? FindRectWithColor(scene, *color) : nullptr;
}

std::optional<Rect> FindPresentedRectWithColor(
    const FlattenedScene& scene,
    Color expected,
    std::optional<Size> expected_size
) {
  std::vector<Transform2D> transform_stack{Transform2D{}};
  for (const auto& command : scene.Commands()) {
    if (const auto* transform = std::get_if<PushTransformCommand>(&command)) {
      transform_stack.push_back(detail::ComposeTransform(transform_stack.back(), transform->transform));
      continue;
    }
    if (std::holds_alternative<huxerui::PopTransformCommand>(command)) {
      transform_stack.pop_back();
      continue;
    }
    const auto* rect = std::get_if<DrawRectCommand>(&command);
    if (rect && BrushIsColor(rect->brush, expected) &&
        (!expected_size.has_value() || Size{rect->rect.width, rect->rect.height} == *expected_size)) {
      return detail::TransformBounds(transform_stack.back(), rect->rect);
    }
    const auto* path = std::get_if<FillPathCommand>(&command);
    if (path && BrushIsColor(path->brush, expected) &&
        (!expected_size.has_value() || Size{path->path.Bounds().width, path->path.Bounds().height} == *expected_size)) {
      return detail::TransformBounds(transform_stack.back(), path->path.Bounds());
    }
  }
  return std::nullopt;
}

std::optional<Rect> FindPresentedRectWithColor(
    const FlattenedScene& scene,
    const huxerui::VisualFill& expected,
    std::optional<Size> expected_size
) {
  const Color* color = SolidFillColor(expected);
  return color != nullptr ? FindPresentedRectWithColor(scene, *color, expected_size) : std::nullopt;
}

const DrawBorderCommand* FindBorderWithColor(const FlattenedScene& scene, Color expected) {
  for (const auto& command : scene.Commands()) {
    const auto* border = std::get_if<DrawBorderCommand>(&command);
    if (border && border->color == expected) {
      return border;
    }
  }
  return nullptr;
}

bool ContainsRect(const FlattenedScene& scene, Rect expected) {
  for (const auto& command : scene.Commands()) {
    const auto* rect = std::get_if<DrawRectCommand>(&command);
    if (rect && rect->rect == expected) {
      return true;
    }
  }
  return false;
}

std::optional<float> RectAlpha(const FlattenedScene& scene, Rect expected) {
  for (const auto& command : scene.Commands()) {
    const auto* rect = std::get_if<DrawRectCommand>(&command);
    if (rect && rect->rect == expected) {
      if (const Color* color = SolidBrushColor(rect->brush)) {
        return color->alpha;
      }
    }
  }
  return std::nullopt;
}

std::optional<Rect> FindPresentedTextRect(const FlattenedScene& scene, std::string_view expected) {
  std::vector<Transform2D> transform_stack{Transform2D{}};
  for (const PaintCommand& command : scene.Commands()) {
    if (const auto* transform = std::get_if<PushTransformCommand>(&command)) {
      transform_stack.push_back(detail::ComposeTransform(transform_stack.back(), transform->transform));
      continue;
    }
    if (std::holds_alternative<PopTransformCommand>(command)) {
      transform_stack.pop_back();
      continue;
    }
    const auto* text = std::get_if<DrawTextCommand>(&command);
    if (text && text->text.PlainText() == expected) {
      return detail::TransformBounds(transform_stack.back(), text->rect);
    }
  }
  return std::nullopt;
}

std::optional<Rect> FindPresentedStrokePathRect(const FlattenedScene& scene, Color expected) {
  std::vector<Transform2D> transform_stack{Transform2D{}};
  for (const PaintCommand& command : scene.Commands()) {
    if (const auto* transform = std::get_if<PushTransformCommand>(&command)) {
      transform_stack.push_back(detail::ComposeTransform(transform_stack.back(), transform->transform));
      continue;
    }
    if (std::holds_alternative<PopTransformCommand>(command)) {
      transform_stack.pop_back();
      continue;
    }
    const auto* path = std::get_if<StrokePathCommand>(&command);
    if (path && BrushIsColor(path->brush, expected)) {
      return detail::TransformBounds(transform_stack.back(), path->path.Bounds());
    }
  }
  return std::nullopt;
}

const SemanticNode* FindSemanticNode(const SemanticFrame& frame, std::string_view label) {
  const auto found = std::ranges::find(frame.nodes, label, &SemanticNode::label);
  return found == frame.nodes.end() ? nullptr : &*found;
}

const SemanticNode* FindSemanticNode(const SemanticFrame& frame, SemanticRole role) {
  const auto found = std::ranges::find(frame.nodes, role, &SemanticNode::role);
  return found == frame.nodes.end() ? nullptr : &*found;
}

const SemanticNode* FindSemanticNode(const SemanticFrame& frame, SemanticRole role, std::string_view label) {
  const auto found = std::ranges::find_if(frame.nodes, [role, label](const SemanticNode& node) {
    return node.role == role && node.label == label;
  });
  return found == frame.nodes.end() ? nullptr : &*found;
}

bool HasSemanticRole(const SemanticFrame& frame, SemanticRole role) {
  return FindSemanticNode(frame, role) != nullptr;
}

Bytes BytesFromString(std::string_view value) {
  Bytes bytes(value.size());
  for (std::size_t index = 0; index < value.size(); ++index) {
    bytes[index] = static_cast<std::byte>(static_cast<unsigned char>(value[index]));
  }
  return bytes;
}

void InvokeClick(const huxerui::detail::MountedNode& node) {
  REQUIRE(huxerui::detail::EmitEvent<ViewEvents::Click>(node.event_bindings));
}

void ClickAt(UiWindow& runtime, Point position, std::int64_t pointer_id) {
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Down,
          pointer_id,
          position,
      }
  );
  runtime.HandlePointerEvent(
      PointerEvent{
          PointerEventType::Up,
          pointer_id,
          position,
      }
  );
}

} // namespace huxerui::test
