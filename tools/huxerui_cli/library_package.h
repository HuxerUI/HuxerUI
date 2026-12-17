#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "platform.h"
#include "project.h"

namespace huxerui::cli {

/// Direct HuxerUI library dependency recorded for a packaged library target.
struct ExportedHuxerUILibraryDependency {
  /// Whether headers and compile definitions propagate publicly (`PUBLIC`) rather than link-only (`PRIVATE`).
  bool is_public = false;
  /// Requested CMake target spelling passed to `huxerui_use_library()`, such as `OpenKit::OpenKit`.
  std::string target;
  /// Recorded acquisition origin (`URL:<url>@TAG:<tag>`, `URL:<url>@COMMIT:<sha>`, `PATH:<dir>`, or empty).
  std::string origin;

  bool operator==(const ExportedHuxerUILibraryDependency&) const = default;
};

/// Linkage kind of a non-HuxerUI CMake library target bundled inside a prebuilt library package.
enum class BundledLibraryTargetKind {
  Static,
  Shared,
  Unknown,
};

/// One non-HuxerUI `STATIC` or `SHARED` CMake target discovered in a library's link closure.
struct BundledLibraryTarget {
  /// Static archive or shared library kind.
  BundledLibraryTargetKind kind = BundledLibraryTargetKind::Static;
  /// Resolved CMake target name in the source build.
  std::string target;
  /// Whether the target was `IMPORTED` rather than compiled by the library's CMake build.
  bool imported = false;
  /// Built or imported runtime artifact (`$<TARGET_FILE:...>`).
  std::filesystem::path runtime_file;
  /// Optional ELF/Mach-O SONAME filename (`$<TARGET_SONAME_FILE_NAME:...>`).
  std::string soname;
  /// Linker input file (`$<TARGET_LINKER_FILE:...>`, such as a `.lib` import library on Windows).
  std::filesystem::path linker_file;

  bool operator==(const BundledLibraryTarget&) const = default;
};

/// Build-time target metadata exported by CMake for a compiled HuxerUI library target.
struct BuiltLibraryMetadata {
  /// CMake implementation target name, such as `camerakit` or `scave_camera`.
  std::string target;
  /// Built static library archive path (`$<TARGET_FILE:target>`).
  std::filesystem::path artifact;
  /// Optional compiled HuxerUI resource package directory containing `huxerui/resources.bin`.
  std::filesystem::path resource_package;
  /// Non-HuxerUI system link libraries and frameworks required by consumers of the static archive.
  std::vector<std::string> link_libraries;
  /// Public compile definitions exported on `INTERFACE`.
  std::vector<std::string> compile_definitions;
  /// Public linker options exported on `INTERFACE`.
  std::vector<std::string> link_options;
  /// Direct `HUXERUI_LIBRARY` dependencies declared on the library target.
  std::vector<ExportedHuxerUILibraryDependency> huxerui_libraries;
  /// Non-HuxerUI `STATIC` and `SHARED` CMake targets in the library's link closure.
  std::vector<BundledLibraryTarget> bundled_targets;
};

/// One built static or shared binary slice staged under `lib/<platform>/`.
struct PackagedLibraryArchive {
  /// Built binary on disk.
  std::filesystem::path source;
  /// Path relative to `lib/<platform>/`, such as `arm64/libcamerakit.a` or `x86_64/Release/camerakit.lib`.
  std::filesystem::path relative_destination;
};

/// Staged filenames for one bundled `STATIC` or `SHARED` companion binary under `lib/<platform>/`.
struct PackagedBundledDependency {
  /// Static archive or shared library kind.
  BundledLibraryTargetKind kind = BundledLibraryTargetKind::Static;
  /// Sanitized identifier suffix used to form the internal `IMPORTED` CMake target name.
  std::string id;
  /// Runtime binary filename inside each non-Windows slice (or Windows Release slice), such as `libcodec.1.dylib`.
  std::string runtime_filename;
  /// Linker binary filename inside each non-Windows slice (or Windows Release slice), such as `codec.lib`.
  std::string linker_filename;
  /// Optional ELF/Mach-O SONAME recorded on `IMPORTED_SONAME`.
  std::string soname;
  /// Windows Debug slice runtime binary filename (`x86_64/Debug/<name>`), when packaged.
  std::string debug_runtime_filename;
  /// Windows Debug slice linker binary filename (`x86_64/Debug/<name>`), when packaged.
  std::string debug_linker_filename;

  bool operator==(const PackagedBundledDependency&) const = default;
};

/// Complete packaged payload produced for one target platform of a library.
struct PackagedPlatformLibrary {
  /// Canonical HuxerUI platform identifier (`windows`, `macos`, `linux`, `android`, `ios`, or `web`).
  std::string platform_id;
  /// Target metadata from the platform's primary build configuration.
  BuiltLibraryMetadata metadata;
  /// Primary and companion binary slices built for this platform.
  std::vector<PackagedLibraryArchive> archives;
  /// Optional staged `platform/<id>` directory (such as Android Maven/AAR or iOS binary Swift package).
  std::optional<std::filesystem::path> staged_platform_directory;
  /// Bundled `STATIC` and `SHARED` companion dependencies wired in `target.cmake`.
  std::vector<PackagedBundledDependency> bundled_dependencies = {};
  /// Primary archive filename for non-Windows or Windows Release slices (inferred from `archives.front()` if empty).
  std::string archive_filename = {};
  /// Primary archive filename for Windows Debug slices (falls back to `archive_filename` if empty).
  std::string debug_archive_filename = {};
};

/// Derives the expected CMake implementation target name from a library template identity.
/// @param library Resolved library template context.
/// @return Lowercase CMake implementation target name, such as `camerakit` or `scave_camera`.
std::string LibraryImplementationTargetName(const LibraryTemplateContext& library);

/// Parses the `library.txt` integration metadata file generated by `huxerui_configure_library()`.
/// @param content Raw UTF-8 text of `library.txt`.
/// @return Parsed target, archive, resource package, transitive HuxerUI libraries, and link metadata.
/// @throws std::runtime_error if any line is malformed or required schema fields are missing.
BuiltLibraryMetadata ParseBuiltLibraryMetadata(std::string_view content);

/// Reads the `library.txt` integration metadata emitted in a CMake build directory.
/// @param build_directory Root CMake build directory of the library slice.
/// @param configuration Requested CMake configuration name, such as `Release` or `Debug`.
/// @param preferred_target Optional implementation target name used to disambiguate multi-target builds.
/// @return Parsed metadata for the library's root target.
/// @throws std::runtime_error if no metadata exists or multiple targets remain ambiguous.
BuiltLibraryMetadata ReadBuiltLibraryMetadata(const std::filesystem::path& build_directory,
                                              std::string_view configuration,
                                              std::string_view preferred_target = {});

/// Validates link dependencies for one built slice and appends the primary archive plus any project-owned bundled
/// `STATIC` or `SHARED` binaries into `packaged`.
/// @param packaged Destination platform payload accumulating slices across ABIs or configurations.
/// @param project_root Library project root used to enforce ownership of `IMPORTED` companion binaries.
/// @param slice_directory Relative slice directory under `lib/<platform>/`, such as `arm64` or `x86_64/Release`.
/// @param metadata Parsed build metadata for the current slice.
/// @param windows_debug_slice Whether `slice_directory` represents the Windows `Debug` configuration slice.
/// @throws std::runtime_error if an external binary path, unsupported platform shared library, or missing Windows
/// import library is encountered.
void StageLibrarySliceBinaries(PackagedPlatformLibrary& packaged, const std::filesystem::path& project_root,
                               const std::filesystem::path& slice_directory, const BuiltLibraryMetadata& metadata,
                               bool windows_debug_slice = false);

/// Renders the root `CMakeLists.txt` distributed inside a closed-source prebuilt HuxerUI library package.
/// @param implementation_target Concrete `STATIC IMPORTED GLOBAL` target name.
/// @param public_target Namespaced `ALIAS` target name (or equal to `implementation_target` when unnamespaced).
/// @param huxerui_libraries Direct HuxerUI library dependencies re-declared via `huxerui_use_library()`.
/// @return Complete `CMakeLists.txt` source compatible with `huxerui_use_library()`.
std::string RenderPrebuiltLibraryRootCMake(
    std::string_view implementation_target, std::string_view public_target,
    std::span<const ExportedHuxerUILibraryDependency> huxerui_libraries = {});

/// Renders `lib/<platform>/target.cmake` for one platform of a prebuilt HuxerUI library package.
/// @param platform_id Canonical HuxerUI platform identifier.
/// @param implementation_target Concrete `STATIC IMPORTED GLOBAL` target name.
/// @param public_target Public target spelling used in diagnostic messages.
/// @param archive_filename Static library filename relative to each slice directory (Release on Windows).
/// @param metadata Exported link libraries, compile definitions, and link options for this platform.
/// @param bundled_dependencies Optional bundled `STATIC` and `SHARED` companion targets staged alongside the archive.
/// @param debug_archive_filename Optional Windows Debug archive filename when distinct from `archive_filename`.
/// @return Platform `target.cmake` source binding `IMPORTED_LOCATION` and `INTERFACE` link properties.
/// @throws std::invalid_argument if `platform_id` is not a supported library packaging platform.
std::string RenderPrebuiltPlatformTargetCMake(
    std::string_view platform_id, std::string_view implementation_target, std::string_view public_target,
    std::string_view archive_filename, const BuiltLibraryMetadata& metadata,
    std::span<const PackagedBundledDependency> bundled_dependencies = {},
    std::string_view debug_archive_filename = {});

/// Derives the iOS Swift product name from a library's public CMake target name.
/// @param public_target Public CMake target spelling, such as `CameraKit::CameraKit` or `Scave::Camera`.
/// @return Swift package product name, such as `CameraKit` or `Camera`.
std::string LibrarySwiftProductName(std::string_view public_target);

/// Checks whether an iOS library Swift package directory contains real Swift sources or external dependencies rather
/// than an empty scaffold placeholder.
/// @param package_directory Root directory containing `Package.swift`.
/// @return `true` when packaging should compile and ship an `.xcframework` companion package.
bool HasPackagableIosSwiftSources(const std::filesystem::path& package_directory);

/// Extracts the Swift package `name:` from `Package.swift`, returning `fallback` when absent.
/// @param manifest Raw `Package.swift` contents.
/// @param fallback Default Xcode scheme name when `name:` cannot be parsed.
/// @return Swift package name used as the `xcodebuild -scheme` identifier.
std::string ParseIosSwiftPackageName(std::string_view manifest, std::string_view fallback);

/// Renders a binary `Package.swift` manifest wrapping `<product_name>.xcframework`.
/// @param package_name Swift package `name:` value.
/// @param product_name Library product and `.binaryTarget` name.
/// @return Complete binary `Package.swift` manifest.
std::string RenderBinaryIosPackageSwift(std::string_view package_name, std::string_view product_name);

/// Renders the `Info.plist` required inside a static `.framework` slice before `xcodebuild -create-xcframework`.
/// @param product_name Framework executable and bundle name.
/// @param bundle_identifier Base reverse-domain library identifier.
/// @return XML property list contents for `<product_name>.framework/Info.plist`.
std::string RenderIosFrameworkInfoPlist(std::string_view product_name, std::string_view bundle_identifier);

/// Atomically merges packaged platform slices, headers, resources, and generated CMake files into `dist/<name>/` and
/// creates `dist/<name>.zip`, preserving previously packaged `lib/<other-platform>` and `platform/<other-platform>`
/// trees across incremental platform builds.
/// @param project_root Library project root directory.
/// @param library Resolved library template identity.
/// @param platforms Packaged payloads for the platforms built in the current invocation.
/// @param cmake_environment Process environment used to invoke `cmake -E tar` for zip creation.
/// @return Published `{directory_path, zip_path}`.
/// @throws std::invalid_argument if `platforms` is empty.
/// @throws std::runtime_error if staging, atomic replacement, or zip creation fails.
std::pair<std::filesystem::path, std::filesystem::path>
PublishPrebuiltLibraryPackage(const std::filesystem::path& project_root, const LibraryTemplateContext& library,
                              std::span<const PackagedPlatformLibrary> platforms,
                              const ProcessEnvironment& cmake_environment);

} // namespace huxerui::cli
