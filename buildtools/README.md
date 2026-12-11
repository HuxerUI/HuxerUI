# Build Tools

This directory holds what makes HuxerUI buildable by multiple build systems: the shared integration contract, each integration's entry points, and the conformance suite. It is distinct from `tools/`, which holds the host programs invoked during a build (`hcg`, `hrc`, and the CLI).

| Path | Content |
| --- | --- |
| [`specs/`](specs/build-system-integration.md) | Build System Integration Contract: project model, CLI intent, platform shells, libraries, generated records, and conformance. |
| [`cmake/`](cmake/README.md) | CMake integration's support declaration and conformance adapter. Its implementation stays in the repository root `cmake/` directory as part of the SDK source layout. |
| [`mcpp/`](mcpp/README.md) | mcpp integration: rule package, shared source selection, tools, unit-test package, examples, support declaration, and conformance adapter. |
| [`cts/`](cts/README.md) | Conformance test suite: shared projects built by every integration, expected facts, and the runner. |

`CMakeLists.txt`, `mcpp.toml`, and `build.mcpp` remain at the repository root where each build system expects them.

## Adding a build system

1. Add `buildtools/<name>/support.json` declaring supported platforms, hosts, and capabilities.
2. Add the build system's native declaration to every project under `cts/projects/` and their libraries.
3. Add `buildtools/<name>/cts_adapter.py` implementing [`cts/adapter_api.py`](cts/adapter_api.py) to build a project once and translate native outputs into the contract's record. The runner discovers integrations from `support.json`, so `cts/cts.py` does not change.
4. Add its job to `.github/workflows/build-system-conformance.yml`.

A project's `expected.json` does not change when an integration is added: expected facts belong to the project, not to an integration.
