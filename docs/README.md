# HuxerUI Documentation

## User guide

- [Installation](guide/installation.md): install the SDK and switch versions.
- [Getting Started](guide/getting-started.md): create a project, prepare its toolchain, and run it.
- [C++ Modules and mcpp](guide/cpp-modules.md): `import huxerui;`, `import std;`, module units, and building with mcpp.
- [Platform Support](guide/platforms.md): host requirements and backend capabilities.
- [Packaging Applications](guide/packaging.md): target ABIs, distributable artifacts, signing, and runtime dependencies.
- [Core Concepts](guide/core-concepts.md): Views, composition, state, identity, events, and Environment.
- [Layout and Scrolling](guide/layout.md): constraints, responsive layout, scrolling, and virtualization.
- [Components and Input](guide/components.md): controls, navigation, gestures, and text editing.
- [Themes and Presentation](guide/themes-and-presentation.md): themes, indication, animation, and layers.
- [Resources and Images](guide/resources.md): packaged assets, localized strings, and image editing.
- [Files and Storage](guide/files.md): application storage, external files, and pickers.
- [HTTP Client](guide/http.md): buffered and streaming responses, transfer progress, Tasks, and errors.
- [System Tasks](guide/system-tasks.md): task selection, control, UI observation, and platform setup.
- [Extending HuxerUI](guide/extending.md): custom components, layouts, modifiers, and platform services.
- [Windowless UI Testing](guide/testing.md): real-Runtime queries, input, virtual frames, and structural captures.

## Framework development

- [Building HuxerUI](development/building.md): configure the source tree, run tests, and build examples.
- [SDK Packaging](development/sdk-packaging.md): assemble, validate, and publish SDK archives and maintain host tools.
- [Security Policy](../SECURITY.md): private vulnerability reporting channel and scope.

## Design reference

[Architecture](design/architecture.md) describes the application, window, and host boundaries. [Layout and Virtualization](design/layout.md) defines measurement, placement, and virtual item lifetime. [Paint Interception](design/paint-interception.md) explains how retained modifiers can inspect and replace drawings across a subtree. [Design Documents](design/README.md) indexes all owning contracts.
