# SDK Packaging

Build a redistributable SDK archive from a HuxerUI source checkout. To consume a released SDK, see [Installation](../guide/installation.md); to package an application, see [Packaging Applications](../guide/packaging.md).

## Native installation and SDK assembly

`cmake/HuxerUIBuild.cmake` defines the `HuxerUILibraries` install component, and `cmake/HuxerUISdk.cmake` assembles the [installed SDK layout](../design/sdk-cli.md#sdk-discovery-distribution-and-cmake-sdk) from native installs, headers, CMake metadata, host tools, resources, and platform artifacts. Profiling must be `OFF` (see [Runtime profiling](building.md#runtime-profiling)); published archives use `HUXERUI_OPTIMIZATION=default` and `HUXERUI_ENABLE_LTO=OFF`.

Desktop archive scripts package their host libraries plus Android, HarmonyOS, and Web artifacts (macOS also includes the device + Simulator iOS XCFramework). Release CI additionally produces an Android arm64-v8a host SDK for Termux reusing the Android target libraries.

### Android artifacts

Packaging runs `:HuxerUI:assembleRelease -PhuxeruiBuildNative=false` (or Debug) and verifies the resulting AAR is Java-only, then builds and installs `HuxerUILibraries` (static framework + testing library, CLI off) per ABI using the NDK, minSdk, STL, and ABI settings in `platform/android/gradle.properties`. Set `ANDROID_HOME` or `ANDROID_SDK_ROOT` to an SDK containing that NDK.

### HarmonyOS artifacts

Release CI runs `huxerui setup ohos --sdk <source-root> --yes` with the Linux x86_64 host CLI before assembling the desktop SDKs. The CLI uses the [community version index](https://github.com/hhtczengjing/ohos_command_line_tools) to resolve Huawei's download URL for DevEco Command Line Tools `26.0.0.865` (NDK `26.0.0.105`). It downloads [OpenHarmony Clang `19.1.4` (`79830f`) and NDK libc++](https://repo.huaweicloud.com/openharmony/compiler/clang/19.1.4-79830f/) from Huawei Cloud with [openharmony-rs](https://github.com/openharmony-rs/ohos-llvm-toolchains/releases/tag/toolchain-19.1.4-79830f) as a fallback. Each archive must match the SHA-256 digest pinned in the CLI.

For local packaging on Linux x86_64 or Windows x64, run the following commands in PowerShell from the source root with the host CLI on `PATH`. The SDK packager builds the HAR and both `libhuxerui_static.a` and `libhuxerui_testing.a` for `arm64-v8a` and `x86_64`.

```powershell
huxerui setup ohos --sdk .
$checks = (huxerui doctor ohos --sdk . --json | ConvertFrom-Json).checks
$bin = Split-Path ($checks | Where-Object id -eq 'ohos.ohpm').path
$env:OHOS_NATIVE_SDK = ($checks | Where-Object id -eq 'ohos.ohos_ndk').path
$env:DEVECO_SDK_HOME = (Resolve-Path "$bin/../sdk").Path
$env:PATH = $bin + [IO.Path]::PathSeparator + $env:PATH
./scripts/package_sdk.ps1 -OhosArtifactsOnly -BuildDirectory ./build/sdk
```

Use a separate build directory for each HarmonyOS toolchain, or clear the corresponding CMake cache under `build/sdk/ohos` before selecting a different toolchain.

Copy `build/sdk/platform-artifacts/ohos` from the same source revision to a directory outside the Unix packager's build staging directory, then set `HUXERUI_OHOS_ARTIFACTS` to the copied directory before running `package_sdk.sh`. Release CI builds these inputs once on Linux and includes them in all desktop archives.

For a [manual installation](../../platform/ohos/README.md#requirements), replace `sdk/default/openharmony/native/llvm` in a separate copy of the tools with the Clang distribution. Copy `__config_site`, `libc++.a`, and `libc++experimental.a` from the matching NDK libc++ distribution into their corresponding paths under `native/llvm` for both target ABIs.

Release CI checks the HAR package name, SDK version, minimum API 22, declarations, and bytecode. Native libraries must stay outside the HAR. Each desktop archive must provide the core and testing libraries for both ABIs.

The HarmonyOS build uses a standalone CLI to build the HAR and native libraries in parallel with the desktop SDKs. A separate job reuses the toolchain cache and combines the Linux x86_64 SDK with the HarmonyOS artifacts from the same run. It links the testing consumer for each ABI and packages a new CMake application with `huxerui package ohos --abi arm64,x64`. The unsigned HAP must contain the resource index and one application shared library per ABI. Verify installation and launch separately with a signed HAP on an arm64 device.

## Requirements

Install the host compiler/SDK, CMake, Ninja (for Android) and the host generator, Android SDK/NDK/Java (for the Gradle wrapper), Emscripten 4.0.19 or later (local packaging records the active `emcc` version, while release CI uses the default `HUXERUI_WEB_EMSCRIPTEN_VERSION` in `cmake/HuxerUISdk.cmake`), and Xcode on macOS. Packaging scripts validate all required outputs and abort instead of producing a partial SDK.

## Build an archive

Write output into a build directory, never into the source tree.

```powershell
# Windows
.\scripts\package_sdk.ps1
.\scripts\package_sdk.ps1 -BuildDirectory .\build\sdk -OutputDirectory .\build\sdk\packages
```

The standard Windows SDK keeps its default CRT configuration and includes a separate Release `/MT` build of `huxerui_static` under `lib/mt` for single-file applications. The Windows 7 SDK already uses the static runtime.

```bash
# macOS and Linux
sh scripts/package_sdk.sh
sh scripts/package_sdk.sh --build-dir ./build/sdk --output-dir ./build/sdk/packages
```

## Validate an archive

Verify checksums and compare extracted files against the [SDK layout and platform release forms](../design/sdk-cli.md#sdk-discovery-distribution-and-cmake-sdk). On macOS, verify the AppKit `HuxerUIPlatform` module, both iOS XCFramework slices, Objective-C/Swift import-and-link fixtures, and minimum deployment versions (macOS 12 for libraries/tools, iOS 15 for XCFramework slices).

Extract into a temporary prefix and test discovery both with `HUXERUI_HOME` set and with it unset (invoking the CLI from the prefix), then build a smoke app in a scratch directory:

```bash
huxerui doctor
huxerui create app sdk_smoke
cd sdk_smoke
huxerui build
```

Confirm `.agents/skills/huxerui-app-development/SKILL.md` and `.agents/skills/huxerui-rewrite/SKILL.md` are copied into the smoke project. On macOS, also create an iOS-only smoke project and run `huxerui build ios --config release` to validate Simulator linking against the XCFramework. Run `HuxerUISdkUpdateTests` to verify local SDK update/rollback/checksum flows without touching public releases or user installs. CMake packaging edits require both an incremental build and a separate clean configure and build.

## Publish a release

Tag with `v<version>` matching the CMake project version. Release CI rebuilds host tools from source, validates all six archives (Windows x86_64, macOS arm64/x86_64, Linux aarch64/x86_64, Android arm64-v8a) and checksums, and uploads them to a GitHub release (creating a draft if absent; reruns replace assets while keeping existing notes and publish state). Linux release CI rejects symbols newer than GLIBC 2.38, GLIBCXX 3.4.32, or CXXABI 1.3.15, while distributed Linux host tools build against GLIBC 2.28 with a statically linked GNU C++ runtime. Summarize changes manually in the draft release notes before publishing.

## Host-tool updates

The `Update Host Tools` workflow maintains the checked-in `hcg` and `hrc` packages on `main` independently of SDK releases. Path filters trigger a change-selection job: changes under `tools/codegen/` or `tools/resource_compiler/` (excluding Markdown), `src/resources/resource_format.h`, `src/resources/vector_format.h`, `scripts/build_tools.{sh,ps1}`, the workflow, or `host_tools.py` trigger rebuild + writeback; tool/script test changes run validation only; ordinary framework/CLI/docs/prebuilt commits are skipped (Android NDK version is pinned in the workflow, not read from `gradle.properties`).

Trigger manually from **Actions > Update Host Tools > Run workflow** on `main` (`update_prebuilts` controls writeback vs validation-only—use this if GitHub's [path-filter diff limits](https://docs.github.com/en/actions/reference/workflows-and-actions/workflow-syntax#git-diff-comparisons) skip an unusually large push). Writeback requires the `HOST_TOOLS_PUSH_TOKEN` Actions secret (fine-grained PAT with **Contents: Read and write** on an account permitted by the `main` ruleset; rotate before expiration).

All six host-tool packages build from the triggering commit into fresh directories via the shared build scripts: desktop jobs run codegen, resource-compile, and resource-merge smoke tests, Linux checks GLIBC 2.28 + static libstdc++, macOS checks macOS 12 deployment, and Android checks ELF architecture, interpreter, and static C++ runtime. Artifacts with commit + SHA-256 metadata are retained for 7 days and must form a complete set before publication.

Publication creates one `build(tools): refresh prebuilt host tools` commit containing only the twelve executables (with Unix executable bits restored and source commit in the body), skipping empty commits or obsolete builds if newer tool inputs landed and retrying fast-forward pushes up to three times without rebasing or force-pushing. SDK release jobs rebuild host tools from source and never rely on checked-in prebuilts.

For local rebuilds, run `scripts/build_tools.sh` or `scripts/build_tools.ps1` (defaults to the current host; options `-p` platform, `-a` architecture, `-t` CMake toolchain, `-n` Android NDK, `-b` build dir, `-o` output dir). Android auto-resolves the NDK; other cross-compiles require an explicit CMake toolchain.
