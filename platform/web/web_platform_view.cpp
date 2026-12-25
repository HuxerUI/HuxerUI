#include "web_platform_view.h"
#include "internal_access.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>
#include <ranges>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#include <emscripten.h>

#include <huxerui/web/platform_registry.h>

#include "runtime/ui_window_internal.h"
#include "web_renderer.h"
#include "macros_internal.h"

namespace huxerui::detail {

namespace {

using emscripten::val;

// clang-format off
EM_JS(bool, IsDetachedWebPlatformElement, (emscripten::EM_VAL handle), {
  const element = Emval.toValue(handle);
  return element instanceof HTMLElement && element.parentNode === null;
});

EM_JS(bool, FocusWebPlatformElement, (emscripten::EM_VAL handle), {
  const element = Emval.toValue(handle);
  if (!(element instanceof HTMLElement) || !element.isConnected) {
    return false;
  }
  const candidates = Module.huxerUIWebPlatformViewFocusables
      ? Module.huxerUIWebPlatformViewFocusables(element)
      : [];
  const target = candidates[0];
  if (!(target instanceof HTMLElement)) {
    return false;
  }
  target.focus({preventScroll : true});
  return element.contains(document.activeElement);
});

EM_JS(bool, WebPlatformElementContainsFocus, (emscripten::EM_VAL handle), {
  const element = Emval.toValue(handle);
  return element instanceof HTMLElement && element.contains(document.activeElement);
});
// clang-format on

struct SliceKey {
  std::optional<std::uint64_t> preceding;
  std::optional<std::uint64_t> following;

  bool operator==(const SliceKey&) const = default;
};

struct SliceKeyHash {
  std::size_t operator()(const SliceKey& key) const noexcept {
    const std::size_t preceding = key.preceding.has_value() ? std::hash<std::uint64_t>{}(*key.preceding) : 0;
    const std::size_t following = key.following.has_value() ? std::hash<std::uint64_t>{}(*key.following) : 0;
    return preceding ^ (following + 0x9e3779b9U + (preceding << 6U) + (preceding >> 2U));
  }
};

using LayerKey = std::variant<SliceKey, std::uint64_t>;

struct EventRoute {
  UiWindow* ui_window = nullptr;
  // Value-returning events are synchronous, so a route may enter UiWindow only from its owning UI thread.
  std::thread::id ui_thread;
  std::uint64_t identity = 0;
  bool active = false;
};

void SetStyle(const val& element, const char* name, std::string value) {
  element["style"].set(name, std::move(value));
}

std::string CssPixels(float value) {
  return std::to_string(value) + "px";
}

Rect VisibleBounds(const PlatformViewPlacement& placement) {
  return placement.clip.has_value() ? placement.world_bounds.Intersection(*placement.clip) : placement.world_bounds;
}

void ConfigureCanvas(val& canvas, std::uint32_t pixel_width, std::uint32_t pixel_height) {
  canvas.set("width", pixel_width);
  canvas.set("height", pixel_height);
  canvas.call<void>("setAttribute", std::string("aria-hidden"), std::string("true"));
  SetStyle(canvas, "position", "absolute");
  SetStyle(canvas, "inset", "0");
  SetStyle(canvas, "width", "100%");
  SetStyle(canvas, "height", "100%");
  SetStyle(canvas, "pointerEvents", "none");
  SetStyle(canvas, "zIndex", "0");
}

struct CanvasSlice {
  explicit CanvasSlice(val canvas_value) : canvas(std::move(canvas_value)) {}

  val canvas;
  RenderSlice range;
};

struct CommittedPlacement {
  Rect world_bounds;
  Rect visible_bounds;
  bool hidden = false;

  bool operator==(const CommittedPlacement&) const = default;
};

struct HostedPlatformView {
  std::uint64_t properties_revision = 0;
  std::uint64_t controller_revision = 0;
  std::uint32_t token = 0;
  std::string type;
  std::shared_ptr<EventRoute> event_route;
  std::shared_ptr<const web::detail::WebElementFactory> factory;
  std::shared_ptr<void> instance;
  PlatformValue controller;
  bool controller_connected = false;
  val element = val::undefined();
  val container = val::undefined();
  std::optional<CommittedPlacement> placement;

  ~HostedPlatformView() {
    if (event_route) {
      event_route->active = false;
    }
    if (!container.isUndefined() && !container.isNull()) {
      try {
        container.call<void>("remove");
      } catch (...) {
      }
    }
    if (instance && controller_connected && factory && factory->disconnect) {
      try {
        factory->disconnect(instance, controller);
      } catch (...) {
      }
    }
    if (instance && factory && factory->dispose) {
      try {
        factory->dispose(instance);
      } catch (...) {
      }
    }
  }

  void Update(const PlacePlatformViewCommand& command) {
    if (properties_revision != command.PropertiesRevision()) {
      if (!factory->update) {
        throw std::logic_error("HuxerUI Web PlatformView factory does not support property updates");
      }
      try {
        factory->update(instance, command.Properties());
      } catch (...) {
        throw std::logic_error("HuxerUI Web PlatformView factory failed while updating");
      }
      properties_revision = command.PropertiesRevision();
    }
    if (controller_revision == command.ControllerRevision()) {
      return;
    }
    if (controller_connected) {
      if (!factory->disconnect) {
        throw std::logic_error("HuxerUI controlled Web PlatformView factory must provide disconnect");
      }
      factory->disconnect(instance, controller);
      controller_connected = false;
    }
    controller = command.Controller();
    if (controller.HasValue()) {
      if (!factory->connect) {
        throw std::logic_error("HuxerUI controlled Web PlatformView factory must provide connect");
      }
      factory->connect(instance, controller);
      controller_connected = true;
    }
    controller_revision = command.ControllerRevision();
  }
};

} // namespace

struct WebPlatformViews::Impl {
  Impl(WebRenderer& renderer_value, PlatformRegistry& registry_value, UiWindow& ui_window_value,
        val root_value, val base_canvas_value)
      : renderer(&renderer_value), registry(&registry_value), ui_window(&ui_window_value),
        root(std::move(root_value)), base_canvas(std::move(base_canvas_value)) {}

  std::uint32_t AllocateToken() {
    for (std::uint64_t attempt = 0; attempt < std::numeric_limits<std::uint32_t>::max(); ++attempt) {
      if (++next_token == 0) {
        ++next_token;
      }
      if (!identities_by_token.contains(next_token)) {
        return next_token;
      }
    }
    throw std::logic_error("HuxerUI Web PlatformView token space is exhausted");
  }

  std::unique_ptr<HostedPlatformView> Create(const PlatformViewPlacement& placement) {
    const PlacePlatformViewCommand& command = *placement.command;
    std::shared_ptr<const web::detail::WebElementFactory> factory = registry->FindView<web::detail::WebElementFactory>(*ui_window,
        command.Type(), command.Properties().Type(), command.Controller().Type());
    if (!factory->create) {
      throw std::logic_error("HuxerUI Web PlatformView factory must provide create");
    }

    auto route =
        std::make_shared<EventRoute>(EventRoute{ui_window, std::this_thread::get_id(), command.Identity(), false});
    const std::weak_ptr<EventRoute> weak_route = route;
    PlatformEventEmitter events = MakePlatformEventEmitter(
        [weak_route](std::type_index key, PlatformValue value) -> std::optional<PlatformValue> {
          const std::shared_ptr<EventRoute> route = weak_route.lock();
          if (!route || route->ui_thread != std::this_thread::get_id() || !route->active ||
              route->ui_window == nullptr) {
            return std::nullopt;
          }
          return InternalAccess::DispatchPlatformViewEvent(*route->ui_window, route->identity, key, value);
        },
        [weak_route](std::string name, PlatformPayload payload) -> std::optional<PlatformPayload> {
          const std::shared_ptr<EventRoute> route = weak_route.lock();
          if (!route || route->ui_thread != std::this_thread::get_id() || !route->active ||
              route->ui_window == nullptr) {
            return std::nullopt;
          }
          return InternalAccess::DispatchPlatformViewEvent(*route->ui_window, route->identity, name, payload);
        });

    auto hosted = std::make_unique<HostedPlatformView>();
    hosted->properties_revision = command.PropertiesRevision();
    hosted->controller_revision = command.ControllerRevision();
    hosted->type = command.Type();
    hosted->event_route = std::move(route);
    hosted->factory = std::move(factory);
    hosted->controller = command.Controller();
    try {
      hosted->instance = hosted->factory->create(command.Properties(), std::move(events));
      if (!hosted->instance || !hosted->factory->view) {
        throw std::logic_error("HuxerUI Web PlatformView factory returned an empty instance");
      }
      hosted->element = hosted->factory->view(hosted->instance);
    } catch (...) {
      throw std::logic_error("HuxerUI Web PlatformView factory failed while creating");
    }
    if (!IsDetachedWebPlatformElement(hosted->element.as_handle())) {
      throw std::logic_error("HuxerUI Web PlatformView factory must return a detached HTMLElement");
    }
    if (hosted->controller.HasValue()) {
      if (!hosted->factory->connect || !hosted->factory->disconnect) {
        throw std::logic_error("HuxerUI controlled Web PlatformView factory must provide connect and disconnect");
      }
      hosted->factory->connect(hosted->instance, hosted->controller);
      hosted->controller_connected = true;
    }

    const std::uint32_t token = AllocateToken();
    hosted->token = token;
    hosted->container = val::global("document").call<val>("createElement", std::string("div"));
    hosted->container["dataset"].set("huxeruiPlatformView", token);
    SetStyle(hosted->container, "position", "absolute");
    SetStyle(hosted->container, "boxSizing", "border-box");
    SetStyle(hosted->container, "overflow", "hidden");
    SetStyle(hosted->container, "isolation", "isolate");
    SetStyle(hosted->container, "contain", "layout paint");
    SetStyle(hosted->container, "pointerEvents", "auto");
    SetStyle(hosted->container, "cursor", "auto");
    SetStyle(hosted->container, "zIndex", "0");
    SetStyle(hosted->element, "position", "absolute");
    SetStyle(hosted->element, "boxSizing", "border-box");
    SetStyle(hosted->element, "margin", "0");
    hosted->container.call<void>("appendChild", hosted->element);
    identities_by_token.emplace(token, command.Identity());
    return hosted;
  }

  void Place(HostedPlatformView& hosted, const PlatformViewPlacement& placement) {
    const Rect visible_bounds = VisibleBounds(placement);
    const bool hidden = !placement.visible || visible_bounds.IsEmpty();
    const CommittedPlacement next{placement.world_bounds, visible_bounds, hidden};
    if (hosted.placement == next) {
      return;
    }
    if (!hosted.placement.has_value() || hosted.placement->hidden != hidden) {
      SetStyle(hosted.container, "display", hidden ? "none" : "block");
    }
    if (hidden) {
      hosted.placement = next;
      return;
    }
    SetStyle(hosted.container, "left", CssPixels(visible_bounds.x));
    SetStyle(hosted.container, "top", CssPixels(visible_bounds.y));
    SetStyle(hosted.container, "width", CssPixels(std::max(0.0F, visible_bounds.width)));
    SetStyle(hosted.container, "height", CssPixels(std::max(0.0F, visible_bounds.height)));
    SetStyle(hosted.element, "left", CssPixels(placement.world_bounds.x - visible_bounds.x));
    SetStyle(hosted.element, "top", CssPixels(placement.world_bounds.y - visible_bounds.y));
    SetStyle(hosted.element, "width", CssPixels(std::max(0.0F, placement.world_bounds.width)));
    SetStyle(hosted.element, "height", CssPixels(std::max(0.0F, placement.world_bounds.height)));
    hosted.placement = next;
  }

  CanvasSlice& EnsureSlice(const SliceKey& key, const RenderSlice& range, bool& composition_changed) {
    const auto found = slices.find(key);
    if (found != slices.end()) {
      found->second.range = range;
      return found->second;
    }
    val canvas = val::global("document").call<val>("createElement", std::string("canvas"));
    ConfigureCanvas(canvas, viewport_metrics.pixel_width, viewport_metrics.pixel_height);
    auto [inserted, was_inserted] = slices.emplace(key, CanvasSlice(std::move(canvas)));
    inserted->second.range = range;
    composition_changed = true;
    return inserted->second;
  }

  std::optional<std::uint64_t> IdentityForToken(std::uint32_t token) const {
    const auto found = identities_by_token.find(token);
    return found == identities_by_token.end() ? std::nullopt : std::optional{found->second};
  }

  WebRenderer* renderer;
  PlatformRegistry* registry;
  UiWindow* ui_window;
  val root;
  val base_canvas;
  WebViewportMetrics viewport_metrics{};
  std::uint32_t next_token = 0;
  std::optional<RenderSlice> base_slice;
  std::unordered_map<std::uint64_t, std::unique_ptr<HostedPlatformView>> hosted;
  std::unordered_map<std::uint32_t, std::uint64_t> identities_by_token;
  std::unordered_map<SliceKey, CanvasSlice, SliceKeyHash> slices;
  std::vector<LayerKey> order;
};

WebPlatformViews::WebPlatformViews(WebRenderer& renderer, PlatformRegistry& registry, UiWindow& ui_window,
                                   val root, val base_canvas)
    : impl_(std::make_unique<Impl>(renderer, registry, ui_window, std::move(root), std::move(base_canvas))) {}

WebPlatformViews::~WebPlatformViews() {
  Shutdown();
}

void WebPlatformViews::SetViewport(Size viewport, float display_scale, std::uint32_t pixel_width,
                                   std::uint32_t pixel_height) {
  // Existing slice canvases resize inside DrawSlice right before painting so ResizeObserver does not clear them early.
  impl_->viewport_metrics = ResolveWebViewportMetrics(viewport, display_scale, pixel_width, pixel_height);
}

void WebPlatformViews::Commit(const RenderFrame& frame) {
  RenderComposition composition = BuildRenderComposition(frame.scene);
  const bool has_platform_views = std::ranges::any_of(composition.layers, [](const RenderCompositionLayer& layer) {
    return std::holds_alternative<PlatformViewPlacement>(layer);
  });
  if (!has_platform_views) {
    const bool composition_changed = !impl_->hosted.empty() || !impl_->slices.empty() || !impl_->order.empty();
    impl_->hosted.clear();
    impl_->identities_by_token.clear();
    impl_->slices.clear();
    impl_->base_slice.reset();
    impl_->order.clear();
    if (composition_changed) {
      impl_->root.call<void>("replaceChildren", impl_->base_canvas);
      impl_->renderer->Invalidate();
    }
    impl_->renderer->Draw(frame);
    return;
  }

  std::unordered_set<std::uint64_t> retained_identities;
  std::vector<std::pair<std::uint64_t, std::unique_ptr<HostedPlatformView>>> pending;
  bool composition_changed = false;
  try {
    for (const RenderCompositionLayer& layer : composition.layers) {
      const auto* placement = std::get_if<PlatformViewPlacement>(&layer);
      if (placement == nullptr) {
        continue;
      }
      const PlacePlatformViewCommand& command = *placement->command;
      retained_identities.insert(command.Identity());
      const auto found = impl_->hosted.find(command.Identity());
      if (found == impl_->hosted.end() || found->second->type != command.Type()) {
        pending.emplace_back(command.Identity(), impl_->Create(*placement));
        composition_changed = true;
        continue;
      }
      found->second->Update(command);
    }
  } catch (...) {
    for (const auto& [identity, hosted] : pending) {
      impl_->identities_by_token.erase(hosted->token);
    }
    throw;
  }

  for (auto& [identity, hosted] : pending) {
    const auto existing = impl_->hosted.find(identity);
    if (existing != impl_->hosted.end()) {
      impl_->identities_by_token.erase(existing->second->token);
      impl_->hosted.erase(existing);
    }
    impl_->hosted.emplace(identity, std::move(hosted));
  }
  std::erase_if(impl_->hosted, [&](const auto& entry) {
    if (retained_identities.contains(entry.first)) {
      return false;
    }
    impl_->identities_by_token.erase(entry.second->token);
    composition_changed = true;
    return true;
  });

  std::unordered_set<SliceKey, SliceKeyHash> retained_slices;
  std::vector<LayerKey> next_order;
  std::vector<val> ordered_elements;
  impl_->base_slice.reset();
  bool passed_platform_view = false;
  for (const RenderCompositionLayer& layer : composition.layers) {
    if (const auto* slice = std::get_if<RenderSlice>(&layer)) {
      if (!passed_platform_view && !impl_->base_slice.has_value()) {
        impl_->base_slice = *slice;
        continue;
      }
      const SliceKey key{slice->preceding_platform_view, slice->following_platform_view};
      retained_slices.insert(key);
      CanvasSlice& retained = impl_->EnsureSlice(key, *slice, composition_changed);
      next_order.emplace_back(key);
      ordered_elements.push_back(retained.canvas);
      continue;
    }

    const auto& placement = std::get<PlatformViewPlacement>(layer);
    passed_platform_view = true;
    HostedPlatformView& hosted = *impl_->hosted.at(placement.command->Identity());
    impl_->Place(hosted, placement);
    next_order.emplace_back(placement.command->Identity());
    ordered_elements.push_back(hosted.container);
  }

  std::erase_if(impl_->slices, [&](const auto& entry) {
    if (retained_slices.contains(entry.first)) {
      return false;
    }
    try {
      entry.second.canvas.template call<void>("remove");
    } catch (...) {
    }
    composition_changed = true;
    return true;
  });
  if (impl_->order != next_order) {
    composition_changed = true;
  }
  if (composition_changed) {
    impl_->root.call<void>("appendChild", impl_->base_canvas);
    for (const val& element : ordered_elements) {
      impl_->root.call<void>("appendChild", element);
    }
  }
  impl_->order = std::move(next_order);
  for (auto& [identity, hosted] : impl_->hosted) {
    hosted->event_route->active = true;
  }

  const std::optional<std::uint64_t> focused_identity = InternalAccess::FocusedPlatformView(*impl_->ui_window);
  if (focused_identity.has_value()) {
    const auto focused = impl_->hosted.find(*focused_identity);
    if (focused == impl_->hosted.end() || !focused->second->placement.has_value() ||
        focused->second->placement->hidden) {
      InternalAccess::SynchronizePlatformViewFocus(*impl_->ui_window, std::nullopt, false);
    } else if (!WebPlatformElementContainsFocus(focused->second->element.as_handle()) &&
               !FocusWebPlatformElement(focused->second->element.as_handle())) {
      InternalAccess::SynchronizePlatformViewFocus(*impl_->ui_window, std::nullopt, false);
    }
  } else {
    const bool platform_view_focused = std::ranges::any_of(impl_->hosted, [](const auto& entry) {
      return WebPlatformElementContainsFocus(entry.second->element.as_handle());
    });
    if (platform_view_focused) {
      impl_->root.call<void>("focus", val::object());
    }
  }

  const bool force_redraw = impl_->renderer->TakeInvalidation() || composition_changed;
  if (impl_->base_slice.has_value()) {
    impl_->renderer->DrawSlice(
        impl_->base_canvas,
        frame,
        impl_->base_slice->first_command,
        impl_->base_slice->command_count,
        true,
        force_redraw
    );
  } else {
    impl_->renderer->DrawSlice(impl_->base_canvas, frame, 0, 0, true, force_redraw);
  }
  for (const auto& [key, slice] : impl_->slices) {
    impl_->renderer
        ->DrawSlice(slice.canvas, frame, slice.range.first_command, slice.range.command_count, false, force_redraw);
  }
}

void WebPlatformViews::SynchronizeFocus(std::uint32_t token, bool focus_visible) {
  if (!impl_ || impl_->ui_window == nullptr) {
    return;
  }
  InternalAccess::SynchronizePlatformViewFocus(*impl_->ui_window, impl_->IdentityForToken(token), focus_visible);
}

bool WebPlatformViews::HitTest(std::uint32_t token, Point point) const {
  if (!impl_ || impl_->ui_window == nullptr) {
    return false;
  }
  const std::optional<std::uint64_t> identity = impl_->IdentityForToken(token);
  return identity.has_value() && InternalAccess::HitTestPlatformView(*impl_->ui_window, point) == identity;
}

void WebPlatformViews::MoveFocus(std::uint32_t token, bool reverse) {
  if (!impl_ || impl_->ui_window == nullptr) {
    return;
  }
  const std::optional<std::uint64_t> identity = impl_->IdentityForToken(token);
  if (identity.has_value()) {
    HUXERUI_DISCARD(InternalAccess::MoveFocusFromPlatformView(*impl_->ui_window, *identity, reverse));
  }
}

void WebPlatformViews::Shutdown() noexcept {
  if (!impl_) {
    return;
  }
  for (auto& [identity, hosted] : impl_->hosted) {
    hosted->event_route->active = false;
    hosted->event_route->ui_window = nullptr;
  }
  impl_->hosted.clear();
  impl_->identities_by_token.clear();
  for (auto& [key, slice] : impl_->slices) {
    try {
      slice.canvas.call<void>("remove");
    } catch (...) {
    }
  }
  impl_->slices.clear();
  impl_->base_slice.reset();
  impl_->order.clear();
  impl_->ui_window = nullptr;
}

} // namespace huxerui::detail
