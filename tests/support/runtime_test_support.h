#pragma once
#include <catch2/catch_amalgamated.hpp>

#include <huxerui/huxerui.h>

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "application/application_internal.h"
#include "application/global_shortcut_internal.h"
#include "application/system_tray_internal.h"
#include "internal_access.h"
#include "runtime/ui_window_internal.h"
#include "text/text_internal.h"

namespace huxerui::test {

class UiWindow;

PlatformResources* BuiltinTestResources();

using huxerui::AnimateTo;
using huxerui::Axis;
using huxerui::BackEvent;
using huxerui::BackPhase;
using huxerui::BottomSheetContext;
using huxerui::BottomSheetHandle;
using huxerui::Button;
using huxerui::ButtonStyle;
using huxerui::IconButton;
using huxerui::IconButtonStyle;
using huxerui::Checkbox;
using huxerui::CheckboxStyle;
using huxerui::Color;
using huxerui::Column;
using huxerui::CrossAxisAlignment;
using huxerui::Dialog;
using huxerui::DialogContext;
using huxerui::DialogHandle;
using huxerui::DrawArcCommand;
using huxerui::DrawBorderCommand;
using huxerui::DrawRectCommand;
using huxerui::DrawTextCommand;
using huxerui::Drawing;
using huxerui::Easing;
using huxerui::Enabled;
using huxerui::Environment;
using huxerui::Event;
using huxerui::EventEmitter;
using huxerui::Focusable;
using huxerui::Font;
using huxerui::FontMetrics;
using huxerui::ForEach;
using huxerui::FrameCommit;
using huxerui::GridColumns;
using huxerui::HorizontalAlignment;
using huxerui::IndexedPages;
using huxerui::Key;
using huxerui::KeyEvent;
using huxerui::KeyEventType;
using huxerui::LayerCancelPolicy;
using huxerui::LayerController;
using huxerui::LayerId;
using huxerui::LayerLevel;
using huxerui::LayerOptions;
using huxerui::LayerPointerPolicy;
using huxerui::Layout;
using huxerui::LayoutContext;
using huxerui::LayoutResult;
using huxerui::MainAxisAlignment;
using huxerui::MenuEntry;
using huxerui::MenuHandle;
using huxerui::MenuItem;
using huxerui::MenuSection;
using huxerui::ViewNode;
using huxerui::NavigationController;
using huxerui::NavigationStack;
using huxerui::NodeExtension;
using huxerui::Offset;
using huxerui::Opacity;
using huxerui::PaintCommand;
using huxerui::PaintContext;
using huxerui::Pager;
using huxerui::Point;
using huxerui::PointerEvent;
using huxerui::PointerEventType;
using huxerui::PopClipCommand;
using huxerui::PopTransformCommand;
using huxerui::PopupContext;
using huxerui::PopupHandle;
using huxerui::PopupStyle;
using huxerui::ProgressBar;
using huxerui::ProgressBarStyle;
using huxerui::ProgressCircle;
using huxerui::ProgressCircleStyle;
using huxerui::PushClipCommand;
using huxerui::PushTransformCommand;
using huxerui::RadioButton;
using huxerui::RadioButtonStyle;
using huxerui::Rect;
using huxerui::RefreshBox;
using huxerui::RenderFrame;
using huxerui::RenderNode;
using huxerui::Rotation;
using huxerui::Row;
using huxerui::Scale;
using huxerui::StrokePathCommand;
using huxerui::ScrollAlignment;
using huxerui::ScrollController;
using huxerui::ScrollInputEvent;
using huxerui::ScrollView;
using huxerui::Select;
using huxerui::SelectStyle;
using huxerui::SelectionArea;
using huxerui::SegmentedButton;
using huxerui::SegmentedButtonEvents;
using huxerui::SegmentedButtonItem;
using huxerui::SegmentedButtonStyle;
using huxerui::Size;
using huxerui::Slider;
using huxerui::SliderStyle;
using huxerui::SnackBarHandle;
using huxerui::SnackBarOptions;
using huxerui::SnackBarStyle;
using huxerui::Spacer;
using huxerui::Stack;
using huxerui::State;
using huxerui::StateList;
using huxerui::StringVariant;
using huxerui::StrokeCap;
using huxerui::Switch;
using huxerui::SwitchStyle;
using huxerui::TabItem;
using huxerui::Tabs;
using huxerui::TabsStyle;
using huxerui::Text;
using huxerui::TextEditingAction;
using huxerui::TextEditingValue;
using huxerui::TextField;
using huxerui::TextFieldStyle;
using huxerui::TextInputApplyResult;
using huxerui::TextInputCommandBatch;
using huxerui::TextInputContext;
using huxerui::TextInputGeometry;
using huxerui::TextInputSessionId;
using huxerui::TextLayoutMetrics;
using huxerui::TextLayoutOptions;
using huxerui::TextOffset;
using huxerui::TextRole;
using huxerui::TextRunMetrics;
using huxerui::TextShapingOptions;
using huxerui::TextStyle;
using huxerui::TextWrap;
using huxerui::Theme;
using huxerui::ThemeDefinition;
using huxerui::ThemeSpec;
using huxerui::ToastHandle;
using huxerui::ToggleEvents;
using huxerui::Transform2D;
using huxerui::TweenSpec;
using huxerui::UseBottomSheet;
using huxerui::UseDialog;
using huxerui::UseEnvironment;
using huxerui::UseEvents;
using huxerui::UseMenu;
using huxerui::UseNavigation;
using huxerui::UsePopup;
using huxerui::UseScrollController;
using huxerui::UseService;
using huxerui::UseSnackBar;
using huxerui::UseState;
using huxerui::UseStateList;
using huxerui::UseTheme;
using huxerui::UseToast;
using huxerui::UseViewportClass;
using huxerui::UseWindow;
using huxerui::VerticalAlignment;
using huxerui::View;
using huxerui::ViewEvents;
using huxerui::ViewportBreakpoints;
using huxerui::ViewportClass;
using huxerui::VirtualGrid;
using huxerui::VirtualLayout;
using huxerui::VirtualLayoutContext;
using huxerui::VirtualLayoutResult;
using huxerui::VirtualList;
using huxerui::WindowChromeMode;
using huxerui::WindowCommand;
using huxerui::WindowHandle;
using huxerui::WindowTitleBar;

template <huxerui::EnvironmentValue Value> Value ThemeDefinitionValue(const ThemeDefinition& definition) {
  Environment environment;
  huxerui::detail::ApplyThemeDefinition(environment, definition);
  const std::any* stored = huxerui::detail::FindLocalEnvironmentValue(environment, typeid(Value));
  const auto* typed = stored ? std::any_cast<Value>(stored) : nullptr;
  if (!typed) {
    throw std::logic_error("HuxerUI test theme definition does not contain the requested value");
  }
  return *typed;
}

class FlattenedScene {
public:
  const std::vector<PaintCommand>& Commands() const noexcept;

private:
  void Append(const Drawing& drawing);

  void Append(const RenderNode& node);

  void Update(const RenderFrame& frame);

  std::vector<PaintCommand> commands_;

  friend class UiWindow;
};

class RuntimeLifetime final {
public:
  RuntimeLifetime(
      const Application& application,
      huxerui::Runtime& runtime,
      std::optional<ApplicationActivation> startup = LaunchActivation{},
      ApplicationLifecycleState lifecycle = ApplicationLifecycleState::Background
  );
  ~RuntimeLifetime();

  operator huxerui::Runtime&() const { return runtime_; }

  huxerui::Runtime& Get() const { return runtime_; }

  void RequestShutdown();

  void HandleApplicationActivation(ApplicationActivation activation);

  void UpdateApplicationLifecycleState(ApplicationLifecycleState state);

private:
  huxerui::Runtime& runtime_;
};

class UiWindow final {
public:
  UiWindow(
      huxerui::RootFactory root_factory,
      huxerui::UiWindow& platform,
      huxerui::AppOptions options = {.show_debug_overlay = false},
      huxerui::ApplicationActivation startup_activation = huxerui::LaunchActivation{}
  );
  UiWindow(
      huxerui::Runtime& application,
      huxerui::UiWindow& platform,
      std::optional<ResourceConfiguration> configuration = std::nullopt,
      WindowLifecycleState lifecycle = WindowLifecycleState::Background
  );
  ~UiWindow();

  operator huxerui::UiWindow&() const { return runtime_; }

  void UpdateWindowLifecycleState(WindowLifecycleState state);

  void SetWindowMetrics(huxerui::WindowMetrics metrics);

  bool IsWindowDragRegion(Point position) const;

  bool HasContextMenuHandler(Point position) const;

  void UpdateResourceConfiguration(huxerui::ResourceConfiguration configuration);

  const FlattenedScene& BuildFrame();

  const RenderFrame& BuildRenderFrame();

  const FrameCommit& BuildCommit();

  const FrameCommit& LastCommit() const;

  void HandlePointerEvent(const PointerEvent& event);

  Point HandleScrollInput(const ScrollInputEvent& event);

  bool HandleTransformInput(const TransformInputEvent& event);

  bool HandleKeyEvent(const KeyEvent& event);

  void HandleApplicationActivation(huxerui::ApplicationActivation activation);

  void UpdateApplicationLifecycleState(huxerui::ApplicationLifecycleState lifecycle_state);

  bool HandleWindowRequest(huxerui::WindowCommand command);

  bool HandleBack();

  bool HandleBack(const BackEvent& event);

  bool PerformTextInputAction(TextInputSessionId session_id, huxerui::TextInputAction action);

  bool CanPerformTextEditingAction(huxerui::TextEditingAction action) const;

  bool PerformTextEditingAction(huxerui::TextEditingAction action);

  TextInputApplyResult HandleTextInputCommands(const TextInputCommandBatch& batch);

  TextInputContext QueryTextInputContext(TextInputSessionId session_id, TextOffset start, TextOffset length) const;

  TextInputGeometry QueryTextInputGeometry(TextInputSessionId session_id, huxerui::TextRange range) const;

  huxerui::TextInputPositionResult QueryTextInputPosition(TextInputSessionId session_id, Point point) const;

  huxerui::UiWindow& CoreRuntime() noexcept { return runtime_; }

  void InvalidateRoot();

  const huxerui::detail::MountedNode* RootNode() const noexcept;

private:
  std::unique_ptr<huxerui::Application> application_;
  huxerui::Runtime* application_runtime_;
  huxerui::UiWindow& runtime_;
  FlattenedScene flattened_scene_;
  const FrameCommit* last_commit_ = nullptr;
};

class MemoryClipboard final : public PlatformClipboard {
public:
  MemoryClipboard() = default;
  explicit MemoryClipboard(std::string initial_text) : text(std::move(initial_text)) {}

  std::optional<std::string> ReadText() override;

  bool WriteText(std::string_view value) override;

  std::optional<std::string> text;
};

class TestSystemTrayTransport : public huxerui::detail::SystemTrayTransport {
public:
  bool IsAvailable() const noexcept override;

  void SetEventHandler(std::function<void(huxerui::detail::SystemTrayEvent)> handler) override;

  void Show(const huxerui::detail::ResolvedSystemTrayPresentation& value) override;

  void Hide() noexcept override;

  void SetAvailable(bool value);

  void Activate();

  void Invoke(std::uint64_t generation, std::uint64_t command);

  bool available = false;
  int show_count = 0;
  int hide_count = 0;
  int event_handler_updates = 0;
  std::optional<huxerui::detail::ResolvedSystemTrayPresentation> presentation;
  std::function<void(huxerui::detail::SystemTrayEvent)> event_handler;
};

class TestPermissionTransport : public huxerui::detail::PermissionTransport {
public:
  struct StatusRequest {
    huxerui::Permission permission = huxerui::Permission::Camera;
    huxerui::detail::PermissionStatusCompletion completion;
    bool canceled = false;
  };

  struct SettingsRequest {
    huxerui::Permission permission = huxerui::Permission::Camera;
    huxerui::PermissionSettingsTarget target = huxerui::PermissionSettingsTarget::Application;
    huxerui::detail::PermissionSettingsCompletion completion;
    bool canceled = false;
  };

  std::function<void()> Check(
      huxerui::Permission permission,
      huxerui::detail::PermissionStatusCompletion completion
  ) override;

  std::function<void()> Request(
      huxerui::Permission permission,
      huxerui::detail::PermissionStatusCompletion completion
  ) override;

  std::function<void()> OpenSettings(
      huxerui::Permission permission,
      huxerui::PermissionSettingsTarget target,
      huxerui::detail::PermissionSettingsCompletion completion
  ) override;

  void CompleteCheck(std::size_t index, huxerui::PermissionStatus status);

  void CompleteRequest(std::size_t index, huxerui::PermissionStatus status);

  void CompleteSettings(std::size_t index, bool opened);

  std::vector<StatusRequest> checks;
  std::vector<StatusRequest> requests;
  std::vector<SettingsRequest> settings;
  std::optional<huxerui::PermissionStatus> immediate_check;
  std::optional<huxerui::PermissionStatus> immediate_request;
  std::optional<bool> immediate_settings;
  bool request_cancellable = true;
};

class TestPlatform : public huxerui::UiWindow, public huxerui::Runtime {
public:
  TestPlatform();
  explicit TestPlatform(huxerui::PlatformResources* resources);
  explicit TestPlatform(huxerui::UiThreadDispatcher dispatch_to_ui_thread);
  ~TestPlatform() override;

  class StubTextLayout final : public huxerui::detail::TextLayoutBackend {
  public:
    StubTextLayout(const huxerui::AttributedText& paragraph, const TextStyle& style, float max_width);

    Size Measure() const override;

    std::vector<huxerui::TextLineMetrics> LineMetrics() const override;

    TextPosition HitTest(Point point) const override;

    Rect CaretRect(TextOffset offset, huxerui::TextAffinity affinity) const override;

    std::vector<Rect> RangeRects(huxerui::TextRange range) const override;

    TextOffset PreviousCaretOffset(TextOffset offset) const override;

    TextOffset NextCaretOffset(TextOffset offset) const override;

  private:
    struct Boundary {
      TextOffset offset = 0;
      float x = 0.0F;
    };

    struct Line {
      std::vector<Boundary> boundaries;
      float ascent = 15.0F;
      float descent = 5.0F;
      float y = 0.0F;
      float height = 20.0F;
      float baseline = 15.0F;
      bool hard_break = false;
    };

    std::size_t LineIndex(TextOffset offset, huxerui::TextAffinity affinity) const;

    static float Position(const Line& line, TextOffset offset);

    std::vector<TextOffset> offsets_;
    std::vector<Line> lines_;
    float total_height_ = 20.0F;
  };

  using huxerui::UiWindow::UpdateFullscreen;
  using huxerui::UiWindow::UpdateSystemThemeBrightness;
  using huxerui::UiWindow::BuildFrameOrErrorPage;
  using TextMeasurer::MeasureText;
  using UiWindow::CreatePlatformTextLayout;

  void OnRuntimeStopped() override;

  ThemeBrightness QuerySystemThemeBrightness() const override;

  std::chrono::steady_clock::time_point TimerNow() const noexcept override;

  std::function<void()> ScheduleTimerAt(
      std::chrono::steady_clock::time_point deadline,
      std::function<void()> callback
  ) override;

  void RunPlatformModuleTasks();

  void RequestFrameAt(double deadline) override;

  double Now() const noexcept override;

  void SetPointerCursor(huxerui::PointerCursorKind kind) override;

  void SetSystemBarsContentBrightness(
      huxerui::SystemBarContentBrightness status_bar,
      huxerui::SystemBarContentBrightness navigation_bar
  ) override;

  void AdvanceTime(double seconds);

  FontMetrics Metrics(const Font&) override;

  TextRunMetrics MeasureRun(
      std::string_view text,
      const TextStyle& style,
      const TextShapingOptions&
  ) override;

  TextLayoutMetrics MeasureText(
      const huxerui::AttributedText& paragraph,
      const TextStyle&,
      float max_width,
      const TextLayoutOptions& options
  ) override;

  std::unique_ptr<huxerui::detail::TextLayoutBackend> CreatePlatformTextLayout(
      const huxerui::AttributedText& paragraph,
      const TextStyle&,
      float max_width,
      const TextLayoutOptions& options
  ) override;

  huxerui::PlatformTextInput* TextInput() noexcept override;

  huxerui::PlatformClipboard* Clipboard() noexcept override;

  huxerui::PlatformResources* Resources() noexcept override;

  std::optional<huxerui::ProcessMetrics> QueryProcessMetrics() noexcept override;

  void RequestWindowCommand(huxerui::WindowCommand command) override;

  void RequestFullscreen(bool fullscreen) override;

  GestureSettings GestureDefaults() const noexcept override;

  ScrollPhysics ScrollDefaults() const noexcept override;

  std::shared_ptr<huxerui::detail::ExternalOpenTransport> CreateExternalOpenTransport() override;

  std::shared_ptr<huxerui::detail::GlobalShortcutTransport> CreateGlobalShortcutTransport() override;

  std::shared_ptr<huxerui::detail::SystemTrayTransport> CreateSystemTrayTransport() override;

  std::shared_ptr<huxerui::detail::PermissionTransport> CreatePermissionTransport() override;

  std::shared_ptr<huxerui::detail::FilePickerTransport> CreateFilePickerTransport() override;

  std::shared_ptr<huxerui::detail::HttpTransport> CreateHttpTransport() override;

  std::shared_ptr<huxerui::detail::LocalNotificationTransport> CreateLocalNotificationTransport() override;

  std::shared_ptr<huxerui::detail::SystemTaskTransport> CreateSystemTaskTransport() override;

  ThemeBrightness system_theme_brightness = ThemeBrightness::Light;
  int requested_frames = 0;
  std::multimap<std::chrono::steady_clock::time_point, std::shared_ptr<std::function<void()>>> application_timers_;
  double current_time = 0.0;
  std::vector<double> requested_deadlines;
  std::vector<huxerui::PointerCursorKind> pointer_cursors;
  int system_bars_updates = 0;
  std::optional<std::pair<huxerui::SystemBarContentBrightness, huxerui::SystemBarContentBrightness>>
      system_bar_brightness;
  std::optional<huxerui::ProcessMetrics> process_metrics;
  std::vector<huxerui::WindowCommand> window_commands;
  std::vector<bool> fullscreen_requests;
  int application_quit_requests = 0;
  std::optional<GestureSettings> gesture_defaults;
  std::optional<ScrollPhysics> scroll_defaults;
  std::shared_ptr<huxerui::detail::ExternalOpenTransport> external_open_transport;
  std::shared_ptr<huxerui::detail::GlobalShortcutTransport> global_shortcut_transport;
  std::shared_ptr<TestSystemTrayTransport> system_tray_transport;
  std::shared_ptr<TestPermissionTransport> permission_transport;
  std::shared_ptr<huxerui::detail::FilePickerTransport> file_picker_transport;
  std::shared_ptr<huxerui::detail::HttpTransport> http_transport;
  std::shared_ptr<huxerui::detail::LocalNotificationTransport> local_notification_transport;
  std::shared_ptr<huxerui::detail::SystemTaskTransport> system_task_transport;
  huxerui::PlatformTextInput* platform_text_input = nullptr;
  huxerui::PlatformClipboard* platform_clipboard = nullptr;
  huxerui::PlatformResources* platform_resources = nullptr;

private:
  std::vector<std::function<void()>> platform_module_tasks_;
};

void SettlePresentation(TestPlatform& platform, UiWindow& runtime, double duration = 0.5);

std::string FirstText(const FlattenedScene& scene);

bool ContainsText(const FlattenedScene& scene, std::string_view expected);

const DrawTextCommand* FindText(const FlattenedScene& scene, std::string_view expected);

const DrawRectCommand* FindRect(const FlattenedScene& scene, Rect expected);

std::vector<DrawRectCommand> DrawRectangles(const FlattenedScene& scene);

const Color* SolidBrushColor(const Brush& brush);

const Color* SolidFillColor(const huxerui::VisualFill& fill);

const Color* SolidFillColor(const std::optional<VisualFill>& fill);

const detail::MountedNode* FindMountedKind(const detail::MountedNode& node, detail::NodeKind kind);

const detail::MountedNode* FindMountedText(const detail::MountedNode& node, std::string_view text);

const Color* LayerFillColor(const std::optional<IndicationLayer>& layer);

bool BrushIsColor(const Brush& brush, Color expected);

const DrawRectCommand* FindRectWithColor(const FlattenedScene& scene, Color expected);

const DrawRectCommand* FindRectWithColor(const FlattenedScene& scene, const huxerui::VisualFill& expected);

std::optional<Rect> FindPresentedRectWithColor(
    const FlattenedScene& scene,
    Color expected,
    std::optional<Size> expected_size = std::nullopt
);

std::optional<Rect> FindPresentedRectWithColor(
    const FlattenedScene& scene,
    const huxerui::VisualFill& expected,
    std::optional<Size> expected_size = std::nullopt
);

const DrawBorderCommand* FindBorderWithColor(const FlattenedScene& scene, Color expected);

bool ContainsRect(const FlattenedScene& scene, Rect expected);

std::optional<float> RectAlpha(const FlattenedScene& scene, Rect expected);

std::optional<Rect> FindPresentedTextRect(const FlattenedScene& scene, std::string_view expected);

std::optional<Rect> FindPresentedStrokePathRect(const FlattenedScene& scene, Color expected);

const SemanticNode* FindSemanticNode(const SemanticFrame& frame, std::string_view label);

const SemanticNode* FindSemanticNode(const SemanticFrame& frame, SemanticRole role);

const SemanticNode* FindSemanticNode(const SemanticFrame& frame, SemanticRole role, std::string_view label);

bool HasSemanticRole(const SemanticFrame& frame, SemanticRole role);

Bytes BytesFromString(std::string_view value);

void InvokeClick(const huxerui::detail::MountedNode& node);

void ClickAt(UiWindow& runtime, Point position, std::int64_t pointer_id = 0);

} // namespace huxerui::test
