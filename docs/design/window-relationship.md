# Window Relationships

This document defines top-level window ownership and modality on top of [Architecture](architecture.md) and [Multiple windows](../guide/core-concepts.md#multiple-windows): which window owns another, which windows have user input blocked, and how retirement cascades when an owner closes.
It does not change in-window presentation layers or dialogs; presentation inside one window stays on the existing `LayerController`, focus-trap, and semantic-modal machinery.

## Goals

- Allow an application to declare that one top-level window is owned by another so the owned window stays ordered above its owner, follows owner minimization, and retires deepest-first when the owner retires.
- Allow an application to declare a top-level window modal so user input to covered windows is rejected without introducing a nested event loop.
- Support application-modal windows: a modal window with no owner blocks every other window of the application.
- Allow relationships to change dynamically at runtime, including reparenting, detaching, and promoting or demoting modality.

## Non-goals

- Cross-process ownership or modality.
- System-modal windows that block other applications.
- Nested event loops or additional UI threads; the single application thread keeps dispatching every window.
- Explicit window placement, geometry, or arbitrary z-order APIs beyond ownership ordering.
- Docking, tabbing, or merging top-level windows.

## Relationship model

One value type in `<huxerui/window.h>` describes both ownership and modality:

```cpp
struct WindowRelationship {
  std::optional<WindowHandle> owner{};
  bool modal = false;

  bool operator==(const WindowRelationship&) const noexcept = default;
};
```

An owned non-modal window acts as a transient helper such as an inspector or tool window: it stays above its owner, minimizes with the owner, and closes when the owner closes without blocking user input.
A modal window with an owner blocks user input to its owner's owned subtree except the modal window itself and windows owned by that modal; unrelated top-level windows stay interactive.
A modal window with no owner is application-modal and blocks every other window of the application except windows owned by that modal.

`ApplicationHandle::OpenWindow(content, options, relationship)` establishes a relationship atomically when creating a window, and `WindowHandle::SetRelationship(relationship)` updates a live window's relationship later.
Validation runs before any native change: self-ownership and owner cycles throw `std::invalid_argument`, while a retired target, retired owner, or handle from another `Runtime` throws `std::logic_error`.

## Ownership registry and cascade retirement

`Runtime` owns the relationship graph beside its window ownership table: an owner-to-children edge list, per-window relationship records with monotonic ordering sequences, and the last applied modal/blocked state per window.
The graph mutates only on the application thread through `OpenWindow`, `SetRelationship`, and window retirement.

Closing or retiring a window retires its owned descendants deepest-first before retiring the owner itself.
`Runtime` marks the owner and its owned subtree for retirement together, then window maintenance retires and destroys framework-owned attachments deepest-first once active UI callbacks return.
Application shutdown uses the same descendant-before-owner ordering.
Reparenting a live window updates the edge list and recomputes blocking; retiring a window removes it from every edge that names it.

## Modality without a nested event loop

Modality is a state of the live window set rather than a nested message loop.
While a modal window is alive, platforms reject user input to every blocked window while the single application thread continues driving frames, timers, animations, and asynchronous tasks for all windows.

Each relationship change assigns a monotonic sequence number so overlapping or sibling modals stack deterministically newest-on-top: a covering modal blocks a window only when it is newer than every modal whose owned chain contains that window.
Re-affirming an unchanged relationship preserves its existing sequence.
Newly opened windows join the active blocking set during creation.
When a modal window retires, `Runtime` recomputes the blocked set and requests `WindowCommand::Activate` on its former owner only if that owner is still live and no longer blocked by another active modal.

## Platform mapping

- Windows binds ownership through `GWLP_HWNDPARENT` and blocks input by disabling covered `HWND`s with `EnableWindow`, preserving each window's prior enabled state and canceling active pointer capture when blocking begins.
- Linux sets `GtkWindow` transient ownership via `gtk_window_set_transient_for`, applies `gtk_window_set_modal` on modal windows, cancels active pointer state on block, and guards pointer, key, scroll, drag, and custom window-move handlers while blocked.
- macOS attaches owned windows with `addChildWindow:ordered:NSWindowAbove` (detaching any previous parent when reparenting), blocks mouse events in composition with `SetPointerPassThrough`, refuses key/main status and event/drop delivery on blocked `NSWindow` attachments, cancels active pointer state, and pauses text input while blocked.
- Android, iOS, and Web do not support framework-owned multi-window creation, so top-level relationships remain unused there.

## Interaction with existing contracts

- Last-window shutdown evaluates `AppOptions::quit_on_last_window_closed` after owned-window cascade retirement completes.
- `WindowHandle` commands remain available on blocked windows; modality blocks user input, not programmatic control.
- `WindowHandle::SetPointerPassThrough(false)` never re-enables mouse delivery on a window that is still blocked by an active modal relationship.
- In-window layers and dialogs remain independent; a window-level modal governs cross-window input while in-window focus traps govern input inside each active window.
