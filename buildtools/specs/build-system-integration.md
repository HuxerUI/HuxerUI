# Build System Integration Contract

> Status: Draft for review. This contract defines common observable behavior for HuxerUI build-system integrations; individual workflows may still be converging on it.

CMake is the first integration implementing this contract; mcpp, xmake, and other build systems may implement the same observable contract through their own project formats, dependency resolution, and target APIs. Conformance applies to each integration's declared host/target combinations and capabilities, judged against this contract rather than against another integration. Current implementations are documented in [SDK, CLI, Platform Shell, and Library](../../docs/design/sdk-cli.md) and [mcpp Build System](../../docs/design/mcpp-build-system.md).

## Responsibilities

| Owner | Responsibility |
| --- | --- |
| HuxerUI CLI | Select the project, build system, platform, SDK/source, and device; pass explicit options; orchestrate build, launch, and package publication. |
| Build-system integration | Resolve project settings, dependencies, and tools; generate code and resources; compile and link targets; report effective settings and actual artifacts. |
| Platform shell and tools | Own application lifecycle, platform metadata, permissions, signing, installation, launch, and distribution containers. |

Projects keep their build system's native configuration as the source of truth. A project built with defaults follows this contract; any departure must be explicitly chosen in native project configuration or on the command line and reported in effective settings. Detailed or non-standard configuration may use native files and commands directly, and direct native builds must use the same target, code-generation, resource, and dependency rules as CLI-driven builds. Shared request and result records are generated metadata, never user-maintained manifests.

## CLI build intent

`build` produces application artifacts, `run` builds and launches on the selected destination, and `package` builds and publishes the platform's distributable output. The default logical profile is `debug` for `build` and `run`, and `release` for `package`. The CLI exits `0` on success, `2` on invalid usage, and `1` on an operation failure, preserving the failing step and underlying tool diagnostics.

### Build-system selection and dispatch

A project's build system is identified by the native build file at its root. The CLI exposes one build-system-agnostic set of verbs and dispatches to the project's integration. An application root declaring multiple build systems defaults to CMake unless explicitly overridden, and platform shells apply the same default. A library is built by its consuming application's build system, so a library root may carry multiple native declarations without ambiguity.

Inapplicable options are never ignored silently: options that would change the product (ABI, optimization, LTO, package format) fail as invalid usage with a reason, while driver-steering options (native generator, tool location) emit a warning, are not applied, and let the operation continue. `huxerui doctor` checks only the host requirements of the build system an operation dispatches to by default, reporting ready whenever that operation can succeed.

`huxerui create` composes a project from one source style (headers or C++ modules) and the native declaration of each selected build system. Source style follows the selected build systems: C++ modules when every selected integration declares the `modules` capability, and headers otherwise.

Common sources, `resources/`, and `platform/<platform-id>` shells share one layout and meaning across integrations, so creating projects, adding platforms, running CLI build/run/package/test commands, editing common sources/resources, and editing shell metadata (identity, permissions, icons, signing) require no build-system-specific knowledge. Declaring a library dependency is one statement in the native build file (the CLI may delegate to a build system's own dependency command but never rewrites native build scripts as text). Build-system-exclusive capabilities stay in native configuration rather than CLI wrappers.

The CLI dispatches `build`, `run`, and `package` to the CMake and mcpp integrations. Where applicable, the shared request carries:

| Information | Meaning |
| --- | --- |
| Operation and project | Build, run, or package; project root, application identity, and selected build system. |
| Host and target | Host OS and architecture for host tools; target platform, optional canonical ABI list, platform SDK, and deployment minimum. |
| Framework selection | Selected HuxerUI SDK/package or source checkout and its resolved version. |
| Settings | Logical profile and explicit optimization, LTO, and framework-linkage choices. |
| Destination and output | Selected device or simulator, incremental build location, and requested publication location. |

Integrations map this intent to native commands and settings; compiler flags and native configuration names (such as Android Release using CMake `RelWithDebInfo`) are implementation details.

The CLI's `--abi` option selects one or more ABIs for a single target platform, normalizing aliases into a deduplicated canonical list (omission preserves native defaults). Integrations must satisfy explicit selections in full or reject unsupported choices, keep incremental outputs distinct per ABI where native tools require it, and report which ABIs each produced artifact contains (whether in one multi-ABI artifact or unambiguously located per-ABI artifacts).

## Common settings

Explicit CLI values override project options, which override integration defaults. Omission preserves project configuration and remains distinct from explicit `off` or `default`. A framework version pinned by native configuration or a lock file remains project policy, and any conflicting CLI selection is rejected. These settings govern integration-managed targets and build steps; independent toolchain customization remains project-owned.

| Setting | Values and default | Required meaning |
| --- | --- | --- |
| Profile | `debug`, `release` (operation-dependent default) | Select development or optimized application configuration independently of the options below. |
| Optimization | `default`, `size`, `minsize` (default: `default`) | Keep the native profile's optimization level, prefer code size, or select a stronger toolchain-supported size mode. |
| LTO | `on`, `off` (default: `off`) | Enable or disable integration-managed link-time optimization in release configurations. |
| Framework linkage | `static`, `shared` (applications default to `static` everywhere) | Select HuxerUI framework linkage independently of system and third-party dependency linkage. |

Optimization and LTO apply only to release configurations and never enable release optimization in Debug. Integrations must diagnose unsupported explicit choices rather than silently substituting another mode, and report effective settings with their scope (prebuilt libraries retain published settings while source targets rebuild with overrides). Size optimization must preserve required exception, RTTI, threading, ownership, and lifecycle behavior.

In CMake, these map to `HUXERUI_OPTIMIZATION`, `HUXERUI_ENABLE_LTO`, `HUXERUI_BUILD_SHARED`, and `HUXERUI_BUILD_STATIC` (the consuming target selects its link form; uniform CLI linkage control is proposed by this draft).

## Linkage and artifact names

Applications link HuxerUI statically by default on every platform and integration. Shared framework linkage requires explicit selection and declared platform support, diagnosing unavailable forms. SDKs and framework source builds may supply both forms; system and third-party dependencies keep their own linkage rules.

Published framework artifact basenames are fixed across integrations (before any configuration postfix):

| Framework artifact | Basename | Platform filenames |
| --- | --- | --- |
| Static library | `huxerui_static` | `huxerui_static.lib` on Windows; `libhuxerui_static.a` on other platforms. |
| Shared library (where supported) | `huxerui` | `huxerui.dll` (and `huxerui.lib` import library) on Windows; `libhuxerui.so` on Linux/Android; `libhuxerui.dylib` on macOS. |

The iOS static XCFramework contains `libhuxerui_static.a` per slice. The current Web SDK archive uses `libhuxerui.a` and must migrate to `libhuxerui_static.a` together with its packaging and consumers. These names apply to published SDK/package artifacts; an integration building the framework from source inside an application build owns its intermediate filename.

An application's binary or compiled-module basename defaults to its declared target name with standard platform prefixes, extensions, and bundle formats (for `gallery`: `gallery.exe`, `gallery`, `gallery.app`, `libgallery.so`, `gallery.js`, `gallery.wasm`). Android static linkage embeds HuxerUI in `lib<application-target>.so`, and the shell loads the library name reported by the build. Bundle display names, application IDs, and distribution container filenames remain platform-owned.

For identical target, platform, configuration, and naming settings, all integrations must produce the same default application and published framework filenames. Explicit output-basename overrides and configuration postfixes must be reflected in generated artifact metadata so shells never need duplicate manual settings.

## Platform shells and the application core

Platform shells are checked-in parts of the standard project model, owning platform metadata, signing, and extension points across build-system changes. Each integration produces the application core consumed by its shell:

| Platform | Shell | Application core produced by the integration |
| --- | --- | --- |
| Android | Gradle app project (app ID, SDK levels, ABIs, manifest, Java/Kotlin sources, dependencies, signing, APK). | `lib<application-target>.so` per requested ABI with HuxerUI linked in, final resource package, and one application-integration record per ABI naming the library. |
| HarmonyOS | Hvigor project (bundle identity, API level, ABIs, ArkTS entry ability, HAR dependencies, signing, HAP). | `lib<application-target>.so` per requested ABI with HuxerUI linked statically and the Node-API entry registered under the target basename, plus the final resource package. |
| iOS | Xcode app project (process entry, Info.plist, launch screen, asset catalog, capabilities, signing, bundle). | Application-core static archive, linker inputs, and final resource package at a stable destination path. |
| Windows, macOS, Linux | Source inputs under `platform/<platform-id>` (process entry, manifest/bundle metadata). | Executable or bundle, final resource package at its runtime location, and installation content for distribution packaging. |
| Web | HTML entry and host-element mount code. | Application ES module and WebAssembly module with the final resource package available to the Runtime. |

A platform build-project shell invokes the integration to build the application core and consumes only generated records and the artifacts they name; that invocation is the only integration-specific part of the shell. Shells never hardcode artifact filenames, and integrations never read or duplicate shell metadata.

Packaging Android or iOS without the standard shell is an optional integration capability selected explicitly via `--no-shell`; default `build`, `run`, and `package` always go through the standard shell. Because Gradle's `externalNativeBuild` supports only CMake and ndk-build, Android shells invoke other integrations through a per-variant Gradle task that builds each ABI core, supplies generated native libraries to the variant, and writes the same integration record and resource package location.

The [HarmonyOS shell](../../platform/ohos/README.md) consumes `huxerui.har` from the same framework build as the C++ libraries and includes optional library HARs from the ordered dependency graph. Hvigor assembles one HAP containing the application library under `libs/<abi>/` for each selected ABI (`arm64-v8a`, `x86_64`, or both). Each ABI build stages resources separately. The shell packages one ABI-independent copy under `resources/rawfile/huxerui/`.

## Targets and dependencies

The framework dependency communicates its public includes, minimum C++20 requirement, and compile/link usage requirements. Higher language modes are permitted when supported by the toolchain, while C++ module support is declared separately. HuxerUI-managed C++ targets compile in standard mode with extensions disabled, and consumers use only public headers and APIs without private include paths.

Integrations must propagate the complete dependency closure (static libraries, system frameworks, runtime libraries, configuration-dependent link requirements); archive merging does not replace dependency propagation. Artifacts must match the selected ABI, toolchain runtime, and deployment minimums. Compilers, linkers, and dependency acquisition (including native package managers) are integration-owned within those bounds.

Platform-discovered entry points must survive archive extraction, dead stripping, and LTO. On Android, static framework linkage retains required named JNI entries and loads the actual application shared library before Java services run; libraries retain initialization ownership and linking never combines multiple `JNI_OnLoad` implementations.

## Libraries

One library source tree serves every build-system integration it declares:

- Public headers under `include/`, implementation under `src/`, optional `resources/`, and optional platform packages under `platform/<platform-id>`.
- One public identity whose implementation name, resource namespace, and primary header follow the deterministic projection in [SDK, CLI, Platform Shell, and Library](../../docs/design/sdk-cli.md#libraries-and-platform-integration), mapped from each integration's native package identity.
- One native declaration per supported build system stating public identity, sources, public interface, resource root, library dependencies, and external link requirements without duplicating platform configuration.
- Shared platform packages attached by the consuming application's platform shell from the library graph, independently of the integration that built the C++ sources.

Applications declare each library dependency in one native statement naming a local path or pinned source revision. Every integration generates the same ordered library-graph record (public identity and resolved source root for each source-backed library, depth-first in declaration order, each library once). Platform shells attach platform packages from this record, and the final resource package merges library and transitive resources in the same order. A multi-system library projecting different identities, resource namespaces, or dependencies across integrations is a defect caught by cross-integration record comparison.

## Code generation and resources

`hcg` and `hrc` run on the host and must match the selected HuxerUI distribution. Every source requiring composable transformation compiles through its transformed output exactly once with its original include context preserved. Generated files live in build-owned directories, and changes to sources, resources, tools, or relevant options invalidate dependent outputs.

Built-in, library, and application resources follow the [resource ordering, namespace, and package contract](../../docs/design/resources.md). Each integration produces one final resource package in the current `hrc` format, while platform integration handles embedding, staging, and runtime discovery. Framework libraries, resources, headers, and host tools resolve consistently across SDK and source-checkout workflows.

## Generated results

Reuse the existing project, ordered library-graph, and application-integration records where applicable. Shared machine-readable JSON records carry an explicit schema version and describe:

- Project and application identity, plus ordered library identities and source roots for platform integration.
- Requested and effective configuration, target ABI, framework selection, and applicable common settings.
- Actual artifact paths and kinds, resource locations, and platform-specific bundle or library-loading metadata.

Artifact paths come from configured targets or versioned machine-readable native tool outputs (never guessed filenames or parsed human text). Unsupported schema versions or missing required artifacts must produce a diagnostic. Changes to target, toolchain, framework selection, profile, or effective options trigger appropriate reconfiguration or rebuilds while cache layout remains integration-owned. Package publication validates staged output before replacing previously published artifacts.

## Conformance

Integrations declare supported hosts, targets, distribution forms, and capabilities in their [support declarations](../README.md) and are validated against this contract by the [conformance test suite](../cts/README.md).

**Record equivalence.** For identical project content, every capable integration generates equal project and library-graph records.

**Default model.** A default build (a `huxerui create` project built, run, or packaged with no option beyond platform and destination) must satisfy:

- Profile is `debug` for `build`/`run` and `release` for `package`, with effective settings reporting no optimization override, no LTO, and no departure from defaults.
- HuxerUI links statically (on Android, inside `lib<application-target>.so`, loaded via the generated record).
- One final resource package contains built-in, library, and application resources in contract order and namespaces at the platform runtime location.
- Application binaries or modules carry the declared target's default basename.
- `package` produces the standard distributable kind under `dist/<platform>`.

Differences are permitted only when justified in the suite's allowed-differences list (currently empty).

**Minimum acceptance.** Declared support is verified across:

- Equivalent CLI and direct native builds.
- Clean and incremental builds in declared SDK/source modes and Debug/Release configurations.
- Optimization, LTO, and linkage selections, including explicit `off`, defaults, and unsupported-option diagnostics.
- Library dependencies with external link requirements, platform entry points, and merged resources.
- Source/resource edits, default and overridden artifact names, configuration postfixes, paths with spaces, and multi-configuration or multi-ABI builds where supported.
- Relocation, startup, resource loading, and native artifact validation on available target environments.

Unavailable hosts or devices are reported separately from passes; acceptance evaluates observable outcomes rather than internal target names or compiler flag sequences.

### Clauses

Each checkable requirement has a stable identifier tracked by the conformance suite's [coverage table](../cts/README.md#coverage).

| Clause | Requirement | Section |
| --- | --- | --- |
| `DEFAULT-PROFILE` | The default profile is `debug` for `build` and `run`, and `release` for `package`. | [CLI build intent](#cli-build-intent) |
| `EXIT-CODES` | The CLI exits with `0` for success, `2` for invalid usage, and `1` for an operation failure. | [CLI build intent](#cli-build-intent) |
| `ABI-SELECT` | An explicit ABI selection is satisfied in full or rejected, and the ABIs of each produced artifact are reported. | [CLI build intent](#cli-build-intent) |
| `DISPATCH-ROOT` | The native build file at the project root identifies its build system, and the CLI dispatches one set of verbs to it. | [Build-system selection and dispatch](#build-system-selection-and-dispatch) |
| `DISPATCH-DEFAULT` | An application root that declares several build systems builds with CMake unless an explicit selection names another. | [Build-system selection and dispatch](#build-system-selection-and-dispatch) |
| `DOCTOR-DISPATCH` | `huxerui doctor` diagnoses the requirements of the build system an operation dispatches to, and reports ready an environment in which that operation succeeds. | [Build-system selection and dispatch](#build-system-selection-and-dispatch) |
| `OPTION-INAPPLICABLE` | An inapplicable option is never silent: a product option is invalid usage, a driver option is reported and not applied. | [Build-system selection and dispatch](#build-system-selection-and-dispatch) |
| `CREATE-SELECT` | `huxerui create` generates the native declaration of each selected build system around the common layout. | [Build-system selection and dispatch](#build-system-selection-and-dispatch) |
| `LAYOUT-COMMON` | Common sources, `resources/`, and the `platform/<platform-id>` shells have the same layout and meaning under every integration. | [Build-system selection and dispatch](#build-system-selection-and-dispatch) |
| `SETTINGS-PRECEDENCE` | Explicit CLI values take precedence over project options, which take precedence over integration defaults; omission is distinct from explicit `off` and `default`. | [Common settings](#common-settings) |
| `SETTINGS-DIAGNOSE` | An unsupported explicit choice is diagnosed and never replaced by another mode. | [Common settings](#common-settings) |
| `SETTINGS-EFFECTIVE` | Effective settings and their scope are reported; a default build reports no override. | [Common settings](#common-settings) |
| `LINK-STATIC` | Applications link HuxerUI statically by default. | [Linkage and artifact names](#linkage-and-artifact-names) |
| `LINK-SHARED` | Shared framework linkage requires an explicit selection and declared support. | [Linkage and artifact names](#linkage-and-artifact-names) |
| `NAME-FRAMEWORK` | Published framework libraries use the basenames `huxerui_static` and `huxerui`. | [Linkage and artifact names](#linkage-and-artifact-names) |
| `NAME-ARTIFACT` | The application's binary, modules, and bundle take the declared application target's basename. | [Linkage and artifact names](#linkage-and-artifact-names) |
| `CORE-SHELL` | The integration produces the application core each platform shell consumes, with the records naming it. | [Platform shells and the application core](#platform-shells-and-the-application-core) |
| `ENTRY-POINTS` | Entry points the platform discovers by name, such as Android's JNI entries, are exported and survive linking. | [Targets and dependencies](#targets-and-dependencies) |
| `LIB-GRAPH` | The ordered library-graph record lists each source-backed library once, depth-first in declaration order. | [Libraries](#libraries) |
| `LIB-PLATFORM` | Each library's platform package reaches the application's distributable from the library graph, through the standard shell and through an integration's path without it alike. | [Libraries](#libraries) |
| `LIB-IDENTITY` | A library declared for several build systems projects the same identity, resource namespace, and dependencies under each. | [Libraries](#libraries) |
| `RES-PACKAGE` | One final resource package holds built-in, library, and application resources in the contract's order and namespaces. | [Code generation and resources](#code-generation-and-resources) |
| `RES-LOCATION` | The final resource package is at the platform's runtime location. | [Code generation and resources](#code-generation-and-resources) |
| `SOURCE-SDK` | Framework libraries, resources, headers, and host tools resolve consistently from an SDK and from a source checkout. | [Code generation and resources](#code-generation-and-resources) |
| `INCREMENTAL` | A build of unchanged inputs succeeds, and changed sources, resources, tools, or options rebuild what depends on them. | [Generated results](#generated-results) |
| `RECORD-SCHEMA` | Records carry a schema version; an unsupported version or a missing required artifact is diagnosed. | [Generated results](#generated-results) |
| `RECORD-EQUIVALENCE` | For the same project content, every integration generates equal project and library-graph records. | [Conformance](#conformance) |
| `PKG-KIND` | `package` produces the platform's standard distributable kind and publishes it below `dist/<platform>`. | [Conformance](#conformance) |
| `SHELL-EXPLICIT` | Android and iOS are built and packaged through the standard shell by default; packaging without it is an explicit selection the integration offers. | [Platform shells and the application core](#platform-shells-and-the-application-core) |
| `PKG-PUBLISH` | Publication validates the staged result before replacing the previous published output. | [Generated results](#generated-results) |
| `LAUNCH` | A default build starts on an available target environment and resolves its resources at run time. | [Conformance](#conformance) |
