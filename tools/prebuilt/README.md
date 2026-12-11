# HuxerUI Host Tools

Host tools are distributed by host operating system and architecture:

```text
prebuilt/<windows|macos|linux|android>/<architecture>/<hcg|hrc>[.exe]
```

These executables run on the build host independently of the target platform or Android ABI. CMake selects the matching host binary automatically and fails configuration if the host package is missing.

Current host tools:

- HuxerUI Code Generator (`hcg`): transforms `[[huxerui::composable]]` functions and validates direct composition calls.
- HuxerUI Resource Compiler (`hrc`): generates typed resource key headers, builds resource indexes, merges ordered packages, and stages output.

Each host/architecture directory must contain every tool required by the project configuration. Rebuild prebuilt binaries whenever tool sources change; unit tests compile tool sources directly and do not verify checked-in executables. Checked-in packages bootstrap source builds, while SDK release jobs rebuild each host package from source before packaging. The `Update Host Tools` workflow rebuilds and validates all six host packages when tool inputs change on `main` and writes them back in one commit, with manual validation-only dispatch also supported; see [Host-tool updates](../../docs/development/sdk-packaging.md#host-tool-updates).

Linux `x86_64` and `aarch64` binaries require no GLIBC symbol newer than 2.28 and statically link the GNU C++ runtime. Architecture directory names follow platform conventions: `aarch64` on Linux, `arm64` on Apple platforms, and `arm64-v8a` on Android. Release CI enforces the Linux baseline with `.github/workflows/scripts/check_linux_binary_compatibility.sh`.

Rebuild a native or cross-platform package with the shared scripts:

```bash
sh scripts/build_tools.sh -p android
```

```powershell
.\scripts\build_tools.ps1 -p android
```

Android host tool builds resolve the NDK from `ANDROID_NDK_HOME`, `ANDROID_NDK_ROOT`, `ANDROID_HOME`, or an explicit `--android-ndk` / `-AndroidNdk` argument, targeting Android API 24 for `arm64-v8a` hosts. All builds accept an explicit CMake toolchain and output directory; targeting another OS or non-native Linux architecture requires a matching toolchain rather than relabeling native output. Architecture defaults from the selected platform and CPU (`arm64-v8a` on Android, `x86_64` on Windows) and can be selected explicitly for macOS `arm64`/`x86_64` and cross-architecture Linux builds.

## macOS distribution

Release binaries must be signed with a Developer ID Application certificate, packaged, and notarized with Apple's notarization service (using a staple-compatible format when offline verification is required).

For a trusted local checkout whose downloaded tools carry an archive quarantine attribute, clear it explicitly:

```bash
xattr -dr com.apple.quarantine tools/prebuilt/macos
```

This local command does not replace release signing or notarization and must not run implicitly during CMake configuration.
