# CMake Integration

CMake is the first implementation of the [Build System Integration Contract](../specs/build-system-integration.md).

Its implementation lives in the repository root [`cmake/`](../../cmake) directory and root `CMakeLists.txt`, which remain part of the SDK source layout recognized by the CLI and reached by application projects through `HUXERUI_HOME`. This directory holds only the integration's [support declaration](support.json) and [conformance adapter](cts_adapter.py) used by the [conformance suite](../cts/README.md).

See [CMake Build System](../../docs/design/cmake-architecture.md), [SDK, CLI, Platform Shell, and Library](../../docs/design/sdk-cli.md), and [Building](../../docs/development/building.md) for implementation details.
