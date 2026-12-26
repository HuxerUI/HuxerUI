# Developing HuxerUI and Applications with mcpp

HuxerUI supports both CMake and mcpp. Both build and package the framework and applications for Linux, Windows, macOS, Web, Android, and iOS; CMake also builds the release SDK and drives the Gradle and Xcode shells. Neither build system reads the other's files, so removing this directory together with root `mcpp.toml` and `build.mcpp` leaves a CMake-only repository.

See [`docs/design/mcpp-build-system.md`](../../docs/design/mcpp-build-system.md) for architecture and known gaps, and [`examples/`](examples/) for four worked applications.

## Building

```bash
mcpp build                                           # build the framework
cd buildtools/mcpp/examples/01-import && mcpp build  # build an application
```

By default, mcpp provisions GTK 4 and `xim:graphics` on demand on Linux. GPU acceleration depends on the available drivers. Run `GSK_DEBUG=renderer mcpp run` from an application directory to check which renderer GTK selected.

To build against the distribution's installed GTK 4 development packages instead (for example, when producing lightweight `.deb` or `.rpm` packages), select the host sysroot:

```bash
mcpp build --sysroot path:/
```

On native Linux builds, `--sysroot path:/` and `--sysroot glibc@system` select the distribution's GTK packages; see [Linux system packages](../../docs/guide/packaging.md#linux-system-packages-with-mcpp) for DEB and RPM examples.

## Layout

| Path | Contents |
| --- | --- |
| `huxerui-build-rules/` | `huxerui.rules`, the module a consumer's `build.mcpp` imports. |
| `huxerui-build-support/` | Shared source selection, composable detection and module scanning. |
| `huxerui-tools/` | `huxerui-build-check` (CMake/mcpp parity checker) and `huxerui-module-gen` (generates the interfaces in `modules/`). |
| `testing-consumer/` | Windowless UI test using `import huxerui.testing;` and `mcpp test --features huxerui/testing`. |

Outside this directory, `../../modules/huxerui.cppm` is the generated C++20 module interface, `../../tools/{codegen,resource_compiler}/mcpp.toml` expose `hcg` and `hrc` as mcpp packages, and root `mcpp.toml` and `build.mcpp` define the framework package, Linux dependencies, and built-in resource header generation.

## Writing an application

Declare `huxerui` in `mcpp.toml` and call `huxerui::rules::configure()` from `build.mcpp`:

```toml
[package.metadata.huxerui]
resources = "resources"

[dependencies]
huxerui = { path = "../../.." }     # or a published version

[build]
sources = []
```

```cpp
import mcpp;
import huxerui.rules;
int main() { return huxerui::rules::configure() ? 0 : 1; }
```

`configure()` registers the composable transform (`hcg`) and resource compiler (`hrc`) as build-graph edges. Platform libraries, HuxerUI linkage, and include paths propagate automatically through the dependency edge, so applications never restate them. See [`examples/`](examples/) for four worked applications.

On Windows with the MSVC ABI, application templates and examples keep `main()` and place GUI subsystem and CRT entry linker directives in that entry source so launching the executable does not open a console window. Keep these directives in the application entry rather than package-wide link flags so tests and library consumers are unaffected. See [Linux dependencies and platform interfaces](../../docs/design/mcpp-build-system.md#linux-dependencies-and-platform-interfaces) for the build-system boundary.

## Key implementation details

**The GTK stack follows the C library sysroot.** By default, mcpp builds with its own toolchain and glibc, so using host `pkg-config` would mix two C libraries and fail to compile against mismatched system headers. The pinned `provision = "on-request"` payloads in root `mcpp.toml` supply the transitive `.pc` closure in that mode, and `build.mcpp` publishes their shared-library directories via `mcpp::runtime_search_dir()` so the private loader resolves both direct and transitive dependencies from the payload store. Only when targeting the host C library (`--sysroot path:/` or `--sysroot glibc@system`) does `build.mcpp` switch to host `pkg-config` without emitting payload runtime search paths. CMake continues using distribution packages as required by `cmake/platform/Linux.cmake` and `AGENTS.md`.

**Host tools are built from source, not taken from `tools/prebuilt/`.** Prebuilt binaries are generated for host C libraries by `.github/workflows/update-host-tools.yml` and are consumed by CMake; the mcpp build compiles `hcg` and `hrc` directly with mcpp's toolchain so local source changes take effect immediately.

**Built-in resources are compiled twice.** The framework compiles them into the header included by its own translation units, and each application compiles them again when merging its final resource package. Because mcpp exposes only a dependency's source root (`dep_dir()`) rather than build outputs, each application caches this small step incrementally.

## Packaging

Package an application with `mcpp pack --pkg-format <format>` or `huxerui package <platform>`, which chooses the platform's default format; see [Packaging](../../docs/design/mcpp-build-system.md#packaging) for formats and inputs supplied by `huxerui.rules`.

Package the framework itself with `mcpp pack`, which writes `target/dist/huxerui-<version>-<compatibility tag>.tar.gz` containing `include/huxerui/**`, `interface/huxerui.cppm`, and `lib/<triple>/libhuxerui.a`. Each runner packs its own platform leg, and `mcpp pack` reports any platform listed in `[package] platforms` that was not built. This archive serves mcpp consumers and is separate from the multi-platform release SDK assembled by `cmake/HuxerUISdk.cmake` and `scripts/package_sdk.sh`.

## Parity

Keeping source selection, defines, and link dependencies aligned between CMake and mcpp is enforced by `huxerui-build-check`, which runs first in `.github/workflows/mcpp-build.yml`:

```bash
cd buildtools/mcpp/huxerui-tools && mcpp run huxerui-build-check
```
