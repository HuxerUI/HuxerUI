#include "library_package.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace huxerui::cli {
namespace {

std::string LowercaseIdentifier(std::string_view text) {
  std::string lowered;
  lowered.reserve(text.size());
  for (const char character : text) {
    lowered.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(character))));
  }
  return lowered;
}

std::vector<std::string> SplitCMakeList(std::string_view value) {
  std::vector<std::string> items;
  std::string current;
  bool escaped = false;
  for (const char character : value) {
    if (escaped) {
      current.push_back(character);
      escaped = false;
    } else if (character == '\\') {
      escaped = true;
    } else if (character == ';') {
      if (!current.empty()) {
        items.push_back(std::move(current));
        current.clear();
      }
    } else {
      current.push_back(character);
    }
  }
  if (escaped) {
    current.push_back('\\');
  }
  if (!current.empty()) {
    items.push_back(std::move(current));
  }
  return items;
}

std::string EscapeCMakeString(std::string_view value) {
  std::string escaped;
  escaped.reserve(value.size() + 8);
  for (const char character : value) {
    if (character == '\\' || character == '"') {
      escaped.push_back('\\');
    }
    escaped.push_back(character);
  }
  return escaped;
}

void AppendInterfaceList(std::ostringstream& cmake, std::string_view command, std::string_view target,
                         std::span<const std::string> values) {
  if (values.empty()) {
    return;
  }
  cmake << '\n' << command << '(' << target << " INTERFACE";
  for (const std::string& value : values) {
    cmake << "\n        \"" << EscapeCMakeString(value) << '"';
  }
  cmake << "\n)\n";
}

void WriteTextFile(const std::filesystem::path& path, std::string_view content) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  if (!stream || !stream.write(content.data(), static_cast<std::streamsize>(content.size()))) {
    throw std::runtime_error("cannot write packaged library file: " + path.string());
  }
}

} // namespace

std::string LibraryImplementationTargetName(const LibraryTemplateContext& library) {
  const std::size_t separator = library.public_target.find("::");
  if (separator == std::string::npos) {
    return library.public_target;
  }
  const std::string prefix = LowercaseIdentifier(std::string_view(library.public_target).substr(0, separator));
  const std::string suffix = LowercaseIdentifier(std::string_view(library.public_target).substr(separator + 2));
  return prefix == suffix ? prefix : prefix + "_" + suffix;
}

BuiltLibraryMetadata ParseBuiltLibraryMetadata(std::string_view content) {
  std::string normalized(content);
  std::erase(normalized, '\r');
  std::istringstream stream(normalized);
  std::string schema;
  BuiltLibraryMetadata metadata;
  for (std::string line; std::getline(stream, line);) {
    if (line.empty()) {
      continue;
    }
    const std::size_t equals = line.find('=');
    if (equals == std::string::npos) {
      throw std::runtime_error("invalid HuxerUI library metadata line: " + line);
    }
    const std::string_view key = std::string_view(line).substr(0, equals);
    const std::string_view value = std::string_view(line).substr(equals + 1);
    if (key == "schema") {
      schema = std::string(value);
    } else if (key == "target") {
      metadata.target = std::string(value);
    } else if (key == "artifact") {
      metadata.artifact = std::filesystem::path(value);
    } else if (key == "resource_package") {
      metadata.resource_package = value.empty() ? std::filesystem::path{} : std::filesystem::path(value);
    } else if (key == "link_libraries") {
      metadata.link_libraries = SplitCMakeList(value);
    } else if (key == "compile_definitions") {
      metadata.compile_definitions = SplitCMakeList(value);
    } else if (key == "link_options") {
      metadata.link_options = SplitCMakeList(value);
    }
  }
  if (schema != "1" || metadata.target.empty() || metadata.artifact.empty()) {
    throw std::runtime_error("HuxerUI library integration metadata is incomplete");
  }
  return metadata;
}

BuiltLibraryMetadata ReadBuiltLibraryMetadata(const std::filesystem::path& build_directory,
                                              std::string_view configuration,
                                              std::string_view preferred_target) {
  // Inspect only direct children of <build_directory>/huxerui-integration; transitive huxerui_use_library()
  // dependencies build under <build_directory>/huxerui-libs/<hash>/, so non-recursive lookup isolates the root target.
  const std::filesystem::path integration_root = build_directory / "huxerui-integration";
  std::vector<std::filesystem::path> candidates;
  if (std::filesystem::is_directory(integration_root)) {
    for (const std::filesystem::directory_entry& target_entry :
         std::filesystem::directory_iterator(integration_root)) {
      if (!target_entry.is_directory()) {
        continue;
      }
      const std::filesystem::path exact = target_entry.path() / configuration / "library.txt";
      if (std::filesystem::is_regular_file(exact)) {
        candidates.push_back(exact);
        continue;
      }
      for (const std::filesystem::directory_entry& config_entry :
           std::filesystem::directory_iterator(target_entry.path())) {
        const std::filesystem::path fallback = config_entry.path() / "library.txt";
        if (config_entry.is_directory() && std::filesystem::is_regular_file(fallback)) {
          candidates.push_back(fallback);
        }
      }
    }
  }
  if (candidates.empty()) {
    throw std::runtime_error("HuxerUI library integration metadata was not generated under " +
                             integration_root.string());
  }
  std::ranges::sort(candidates);
  std::vector<BuiltLibraryMetadata> parsed;
  parsed.reserve(candidates.size());
  for (const std::filesystem::path& candidate : candidates) {
    parsed.push_back(ParseBuiltLibraryMetadata(detail::ReadFile(candidate)));
  }
  if (!preferred_target.empty()) {
    const auto matched = std::ranges::find_if(parsed, [preferred_target](const BuiltLibraryMetadata& entry) {
      return entry.target == preferred_target;
    });
    if (matched != parsed.end()) {
      return *matched;
    }
  }
  if (parsed.size() != 1) {
    throw std::runtime_error("build produced multiple HuxerUI library targets; expected " +
                             std::string(preferred_target.empty() ? "one target" : preferred_target));
  }
  return std::move(parsed.front());
}

std::string RenderPrebuiltLibraryRootCMake(std::string_view implementation_target, std::string_view public_target) {
  std::ostringstream cmake;
  cmake << "cmake_minimum_required(VERSION 3.20)\n\n"
        << "if (NOT COMMAND huxerui_configure_library)\n"
        << "    find_package(HuxerUI CONFIG REQUIRED)\n"
        << "endif ()\n\n"
        << "add_library(" << implementation_target << " STATIC IMPORTED GLOBAL)\n";
  if (!public_target.empty() && public_target != implementation_target) {
    cmake << "add_library(" << public_target << " ALIAS " << implementation_target << ")\n";
  }
  cmake << "\nif (EXISTS \"${CMAKE_CURRENT_SOURCE_DIR}/include\")\n"
        << "    target_include_directories(" << implementation_target << " INTERFACE\n"
        << "            \"${CMAKE_CURRENT_SOURCE_DIR}/include\"\n"
        << "    )\n"
        << "endif ()\n\n"
        << "if (NOT HUXERUI_LIBRARY_GRAPH_ONLY)\n"
        << "    if (ANDROID)\n"
        << "        set(_huxerui_prebuilt_platform \"android\")\n"
        << "    elseif (IOS)\n"
        << "        set(_huxerui_prebuilt_platform \"ios\")\n"
        << "    elseif (WIN32)\n"
        << "        set(_huxerui_prebuilt_platform \"windows\")\n"
        << "    elseif (APPLE)\n"
        << "        set(_huxerui_prebuilt_platform \"macos\")\n"
        << "    elseif (CMAKE_SYSTEM_NAME STREQUAL \"Linux\")\n"
        << "        set(_huxerui_prebuilt_platform \"linux\")\n"
        << "    elseif (EMSCRIPTEN)\n"
        << "        set(_huxerui_prebuilt_platform \"web\")\n"
        << "    else ()\n"
        << "        message(FATAL_ERROR \"HuxerUI prebuilt library " << EscapeCMakeString(public_target)
        << " does not support platform '${CMAKE_SYSTEM_NAME}'\")\n"
        << "    endif ()\n"
        << "    set(_huxerui_prebuilt_target_cmake "
           "\"${CMAKE_CURRENT_SOURCE_DIR}/lib/${_huxerui_prebuilt_platform}/target.cmake\")\n"
        << "    if (NOT EXISTS \"${_huxerui_prebuilt_target_cmake}\")\n"
        << "        message(FATAL_ERROR \"HuxerUI prebuilt library " << EscapeCMakeString(public_target)
        << " does not contain binaries for '${_huxerui_prebuilt_platform}'\")\n"
        << "    endif ()\n"
        << "    include(\"${_huxerui_prebuilt_target_cmake}\")\n"
        << "    unset(_huxerui_prebuilt_platform)\n"
        << "    unset(_huxerui_prebuilt_target_cmake)\n"
        << "endif ()\n\n"
        << "huxerui_configure_library(" << implementation_target << ")\n\n"
        << "if (EXISTS \"${CMAKE_CURRENT_SOURCE_DIR}/resources/huxerui/resources.bin\")\n"
        << "    huxerui_add_resources(" << implementation_target << "\n"
        << "            PACKAGE \"${CMAKE_CURRENT_SOURCE_DIR}/resources\"\n"
        << "    )\n"
        << "endif ()\n";
  return cmake.str();
}

std::string RenderPrebuiltPlatformTargetCMake(std::string_view platform_id, std::string_view implementation_target,
                                              std::string_view public_target, std::string_view archive_filename,
                                              const BuiltLibraryMetadata& metadata) {
  const std::string escaped_public = EscapeCMakeString(public_target);
  const std::string escaped_archive = EscapeCMakeString(archive_filename);
  std::ostringstream cmake;

  if (platform_id == "android") {
    cmake << "set(_huxerui_lib_file \"${CMAKE_CURRENT_LIST_DIR}/${ANDROID_ABI}/" << escaped_archive << "\")\n"
          << "if (NOT ANDROID_ABI OR NOT EXISTS \"${_huxerui_lib_file}\")\n"
          << "    message(FATAL_ERROR \"HuxerUI prebuilt library " << escaped_public
          << " has no Android binary for ABI '${ANDROID_ABI}'\")\n"
          << "endif ()\n"
          << "set_target_properties(" << implementation_target
          << " PROPERTIES IMPORTED_LOCATION \"${_huxerui_lib_file}\")\n"
          << "unset(_huxerui_lib_file)\n";
  } else if (platform_id == "ios") {
    cmake << "string(TOLOWER \"${CMAKE_OSX_SYSROOT}\" _huxerui_ios_sysroot)\n"
          << "if (_huxerui_ios_sysroot MATCHES \"simulator\")\n"
          << "    set(_huxerui_ios_sdk \"iphonesimulator\")\n"
          << "else ()\n"
          << "    set(_huxerui_ios_sdk \"iphoneos\")\n"
          << "endif ()\n"
          << "set(_huxerui_lib_file \"${CMAKE_CURRENT_LIST_DIR}/${_huxerui_ios_sdk}/" << escaped_archive << "\")\n"
          << "if (NOT EXISTS \"${_huxerui_lib_file}\")\n"
          << "    message(FATAL_ERROR \"HuxerUI prebuilt library " << escaped_public
          << " has no iOS binary for '${_huxerui_ios_sdk}'\")\n"
          << "endif ()\n"
          << "set_target_properties(" << implementation_target
          << " PROPERTIES IMPORTED_LOCATION \"${_huxerui_lib_file}\")\n"
          << "unset(_huxerui_ios_sysroot)\n"
          << "unset(_huxerui_ios_sdk)\n"
          << "unset(_huxerui_lib_file)\n";
  } else if (platform_id == "windows") {
    cmake << "set(_huxerui_win_debug \"${CMAKE_CURRENT_LIST_DIR}/x86_64/Debug/" << escaped_archive << "\")\n"
          << "set(_huxerui_win_release \"${CMAKE_CURRENT_LIST_DIR}/x86_64/Release/" << escaped_archive << "\")\n"
          << "if (EXISTS \"${_huxerui_win_release}\" AND EXISTS \"${_huxerui_win_debug}\")\n"
          << "    set_target_properties(" << implementation_target << " PROPERTIES\n"
          << "            IMPORTED_CONFIGURATIONS \"DEBUG;RELEASE\"\n"
          << "            IMPORTED_LOCATION \"${_huxerui_win_release}\"\n"
          << "            IMPORTED_LOCATION_DEBUG \"${_huxerui_win_debug}\"\n"
          << "            IMPORTED_LOCATION_RELEASE \"${_huxerui_win_release}\"\n"
          << "            MAP_IMPORTED_CONFIG_RELWITHDEBINFO RELEASE\n"
          << "            MAP_IMPORTED_CONFIG_MINSIZEREL RELEASE\n"
          << "    )\n"
          << "elseif (EXISTS \"${_huxerui_win_release}\")\n"
          << "    set_target_properties(" << implementation_target
          << " PROPERTIES IMPORTED_LOCATION \"${_huxerui_win_release}\")\n"
          << "elseif (EXISTS \"${_huxerui_win_debug}\")\n"
          << "    set_target_properties(" << implementation_target
          << " PROPERTIES IMPORTED_LOCATION \"${_huxerui_win_debug}\")\n"
          << "else ()\n"
          << "    message(FATAL_ERROR \"HuxerUI prebuilt library " << escaped_public
          << " has no Windows binary under '${CMAKE_CURRENT_LIST_DIR}/x86_64'\")\n"
          << "endif ()\n"
          << "unset(_huxerui_win_debug)\n"
          << "unset(_huxerui_win_release)\n";
  } else if (platform_id == "macos") {
    cmake << "set(_huxerui_lib_file \"${CMAKE_CURRENT_LIST_DIR}/universal/" << escaped_archive << "\")\n"
          << "if (NOT EXISTS \"${_huxerui_lib_file}\")\n"
          << "    set(_huxerui_macos_archs ${CMAKE_OSX_ARCHITECTURES})\n"
          << "    list(LENGTH _huxerui_macos_archs _huxerui_macos_arch_count)\n"
          << "    if (_huxerui_macos_arch_count GREATER 1)\n"
          << "        message(FATAL_ERROR \"HuxerUI prebuilt library " << escaped_public
          << " has no universal macOS binary for '${CMAKE_OSX_ARCHITECTURES}'\")\n"
          << "    elseif (_huxerui_macos_arch_count EQUAL 1)\n"
          << "        list(GET _huxerui_macos_archs 0 _huxerui_macos_arch)\n"
          << "    else ()\n"
          << "        set(_huxerui_macos_arch \"${CMAKE_SYSTEM_PROCESSOR}\")\n"
          << "    endif ()\n"
          << "    if (_huxerui_macos_arch STREQUAL \"aarch64\")\n"
          << "        set(_huxerui_macos_arch \"arm64\")\n"
          << "    elseif (_huxerui_macos_arch STREQUAL \"amd64\")\n"
          << "        set(_huxerui_macos_arch \"x86_64\")\n"
          << "    endif ()\n"
          << "    set(_huxerui_lib_file \"${CMAKE_CURRENT_LIST_DIR}/${_huxerui_macos_arch}/" << escaped_archive
          << "\")\n"
          << "    unset(_huxerui_macos_archs)\n"
          << "    unset(_huxerui_macos_arch_count)\n"
          << "    unset(_huxerui_macos_arch)\n"
          << "endif ()\n"
          << "if (NOT EXISTS \"${_huxerui_lib_file}\")\n"
          << "    message(FATAL_ERROR \"HuxerUI prebuilt library " << escaped_public
          << " has no macOS binary at '${_huxerui_lib_file}'\")\n"
          << "endif ()\n"
          << "set_target_properties(" << implementation_target
          << " PROPERTIES IMPORTED_LOCATION \"${_huxerui_lib_file}\")\n"
          << "unset(_huxerui_lib_file)\n";
  } else if (platform_id == "linux") {
    cmake << "set(_huxerui_linux_arch \"${CMAKE_SYSTEM_PROCESSOR}\")\n"
          << "if (_huxerui_linux_arch STREQUAL \"arm64\")\n"
          << "    set(_huxerui_linux_arch \"aarch64\")\n"
          << "elseif (_huxerui_linux_arch STREQUAL \"amd64\")\n"
          << "    set(_huxerui_linux_arch \"x86_64\")\n"
          << "endif ()\n"
          << "set(_huxerui_lib_file \"${CMAKE_CURRENT_LIST_DIR}/${_huxerui_linux_arch}/" << escaped_archive << "\")\n"
          << "if (NOT EXISTS \"${_huxerui_lib_file}\")\n"
          << "    message(FATAL_ERROR \"HuxerUI prebuilt library " << escaped_public
          << " has no Linux binary for '${_huxerui_linux_arch}'\")\n"
          << "endif ()\n"
          << "set_target_properties(" << implementation_target
          << " PROPERTIES IMPORTED_LOCATION \"${_huxerui_lib_file}\")\n"
          << "unset(_huxerui_linux_arch)\n"
          << "unset(_huxerui_lib_file)\n";
  } else if (platform_id == "web") {
    cmake << "set(_huxerui_lib_file \"${CMAKE_CURRENT_LIST_DIR}/wasm32/" << escaped_archive << "\")\n"
          << "if (NOT EXISTS \"${_huxerui_lib_file}\")\n"
          << "    message(FATAL_ERROR \"HuxerUI prebuilt library " << escaped_public
          << " has no Web binary at '${_huxerui_lib_file}'\")\n"
          << "endif ()\n"
          << "set_target_properties(" << implementation_target
          << " PROPERTIES IMPORTED_LOCATION \"${_huxerui_lib_file}\")\n"
          << "unset(_huxerui_lib_file)\n";
  } else {
    throw std::invalid_argument("unsupported library packaging platform: " + std::string(platform_id));
  }

  AppendInterfaceList(cmake, "target_link_libraries", implementation_target, metadata.link_libraries);
  AppendInterfaceList(cmake, "target_compile_definitions", implementation_target, metadata.compile_definitions);
  AppendInterfaceList(cmake, "target_link_options", implementation_target, metadata.link_options);
  return cmake.str();
}

std::string LibrarySwiftProductName(std::string_view public_target) {
  const std::size_t separator = public_target.find("::");
  return std::string(separator == std::string_view::npos ? public_target : public_target.substr(separator + 2));
}

bool HasPackagableIosSwiftSources(const std::filesystem::path& package_directory) {
  const std::filesystem::path manifest_path = package_directory / "Package.swift";
  if (!std::filesystem::is_regular_file(manifest_path)) {
    return false;
  }
  const std::string manifest = detail::ReadFile(manifest_path);
  if (manifest.find(".package(") != std::string::npos || manifest.find(".binaryTarget(") != std::string::npos) {
    return true;
  }
  const std::filesystem::path sources_root = package_directory / "Sources";
  if (!std::filesystem::is_directory(sources_root)) {
    return false;
  }
  for (const std::filesystem::directory_entry& entry :
       std::filesystem::recursive_directory_iterator(sources_root)) {
    if (!entry.is_regular_file() || entry.path().extension() != ".swift") {
      continue;
    }
    const std::string source = detail::ReadFile(entry.path());
    if (std::ranges::any_of(source, [](unsigned char ch) { return !std::isspace(ch); })) {
      return true;
    }
  }
  return false;
}

std::string ParseIosSwiftPackageName(std::string_view manifest, std::string_view fallback) {
  const std::size_t name_key = manifest.find("name:");
  if (name_key == std::string_view::npos) {
    return std::string(fallback);
  }
  const std::size_t first_quote = manifest.find('"', name_key + 5);
  const std::size_t second_quote =
      first_quote == std::string_view::npos ? std::string_view::npos : manifest.find('"', first_quote + 1);
  if (second_quote == std::string_view::npos || second_quote == first_quote + 1) {
    return std::string(fallback);
  }
  return std::string(manifest.substr(first_quote + 1, second_quote - first_quote - 1));
}

std::string RenderBinaryIosPackageSwift(std::string_view package_name, std::string_view product_name) {
  std::ostringstream out;
  out << "// swift-tools-version: 5.9\n\n"
      << "import PackageDescription\n\n"
      << "let package = Package(\n"
      << "    name: \"" << EscapeCMakeString(package_name) << "\",\n"
      << "    platforms: [\n"
      << "        .iOS(.v15),\n"
      << "    ],\n"
      << "    products: [\n"
      << "        .library(\n"
      << "            name: \"" << EscapeCMakeString(product_name) << "\",\n"
      << "            targets: [\"" << EscapeCMakeString(product_name) << "\"]\n"
      << "        ),\n"
      << "    ],\n"
      << "    targets: [\n"
      << "        .binaryTarget(\n"
      << "            name: \"" << EscapeCMakeString(product_name) << "\",\n"
      << "            path: \"" << EscapeCMakeString(product_name) << ".xcframework\"\n"
      << "        ),\n"
      << "    ]\n"
      << ")\n";
  return out.str();
}

std::string RenderIosFrameworkInfoPlist(std::string_view product_name, std::string_view bundle_identifier) {
  std::ostringstream out;
  out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      << "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
         "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
      << "<plist version=\"1.0\">\n"
      << "<dict>\n"
      << "  <key>CFBundleExecutable</key>\n"
      << "  <string>" << product_name << "</string>\n"
      << "  <key>CFBundleIdentifier</key>\n"
      << "  <string>" << bundle_identifier << ".swift</string>\n"
      << "  <key>CFBundleName</key>\n"
      << "  <string>" << product_name << "</string>\n"
      << "  <key>CFBundlePackageType</key>\n"
      << "  <string>FMWK</string>\n"
      << "  <key>CFBundleShortVersionString</key>\n"
      << "  <string>0.1.0</string>\n"
      << "  <key>CFBundleVersion</key>\n"
      << "  <string>0.1.0</string>\n"
      << "</dict>\n"
      << "</plist>\n";
  return out.str();
}

std::pair<std::filesystem::path, std::filesystem::path>
PublishPrebuiltLibraryPackage(const std::filesystem::path& project_root, const LibraryTemplateContext& library,
                              std::span<const PackagedPlatformLibrary> platforms,
                              const ProcessEnvironment& cmake_environment) {
  if (platforms.empty()) {
    throw std::invalid_argument("at least one packaged platform is required");
  }
  const std::string& package_name = library.project.project_name;
  const std::filesystem::path dist_root = project_root / "dist";
  const std::filesystem::path destination = dist_root / package_name;
  const std::filesystem::path zip_destination = dist_root / (package_name + ".zip");
  const std::filesystem::path staging = dist_root / ("." + package_name + ".publishing");
  const std::filesystem::path previous = dist_root / ("." + package_name + ".previous");
  const std::filesystem::path zip_staging = dist_root / ("." + package_name + ".zip.publishing");

  std::error_code error;
  std::filesystem::create_directories(dist_root, error);
  if (error) {
    throw std::runtime_error("cannot create library dist directory: " + error.message());
  }
  std::filesystem::remove_all(staging, error);
  if (error) {
    throw std::runtime_error("cannot prepare library package staging directory: " + error.message());
  }
  std::filesystem::remove_all(zip_staging, error);
  if (!std::filesystem::exists(destination) && std::filesystem::exists(previous)) {
    std::filesystem::rename(previous, destination, error);
    if (error) {
      throw std::runtime_error("cannot restore previous library package directory: " + error.message());
    }
  }
  std::filesystem::remove_all(previous, error);
  if (error) {
    throw std::runtime_error("cannot clear previous library package backup: " + error.message());
  }

  std::filesystem::create_directories(staging);
  // Preserve previously packaged platform slices when incrementally packaging additional platforms into dist/<name>/.
  for (const std::string_view preserved : {"lib", "platform"}) {
    const std::filesystem::path existing = destination / preserved;
    if (std::filesystem::is_directory(existing)) {
      std::filesystem::copy(existing, staging / preserved,
                            std::filesystem::copy_options::recursive |
                                std::filesystem::copy_options::overwrite_existing);
    }
  }

  const std::filesystem::path include_source = project_root / "include";
  if (std::filesystem::is_directory(include_source)) {
    std::filesystem::copy(include_source, staging / "include",
                          std::filesystem::copy_options::recursive |
                              std::filesystem::copy_options::overwrite_existing);
  }

  std::filesystem::path resource_package;
  for (const PackagedPlatformLibrary& platform : platforms) {
    if (!platform.metadata.resource_package.empty() &&
        std::filesystem::is_regular_file(platform.metadata.resource_package / "huxerui/resources.bin")) {
      resource_package = platform.metadata.resource_package;
      break;
    }
  }
  if (!resource_package.empty()) {
    std::filesystem::copy(resource_package, staging / "resources",
                          std::filesystem::copy_options::recursive |
                              std::filesystem::copy_options::overwrite_existing);
  }

  const std::string& implementation_target = platforms.front().metadata.target;
  const std::string public_target =
      library.public_target.empty() ? implementation_target : library.public_target;
  for (const PackagedPlatformLibrary& platform : platforms) {
    if (platform.archives.empty()) {
      throw std::runtime_error("no static archive was produced for platform " + platform.platform_id);
    }
    const std::filesystem::path platform_lib_root = staging / "lib" / platform.platform_id;
    std::filesystem::create_directories(platform_lib_root);
    for (const PackagedLibraryArchive& archive : platform.archives) {
      if (!std::filesystem::is_regular_file(archive.source)) {
        throw std::runtime_error("built library archive is missing: " + archive.source.string());
      }
      const std::filesystem::path target_file = platform_lib_root / archive.relative_destination;
      std::filesystem::create_directories(target_file.parent_path());
      std::filesystem::copy_file(archive.source, target_file, std::filesystem::copy_options::overwrite_existing);
    }
    const std::string archive_filename = platform.archives.front().relative_destination.filename().string();
    WriteTextFile(platform_lib_root / "target.cmake",
                  RenderPrebuiltPlatformTargetCMake(platform.platform_id, implementation_target, public_target,
                                                    archive_filename, platform.metadata));

    if (platform.platform_id == "android" || platform.platform_id == "ios") {
      const std::filesystem::path platform_dest = staging / "platform" / platform.platform_id;
      std::filesystem::remove_all(platform_dest, error);
      if (platform.staged_platform_directory) {
        std::filesystem::create_directories(platform_dest.parent_path());
        std::filesystem::copy(*platform.staged_platform_directory, platform_dest,
                              std::filesystem::copy_options::recursive |
                                  std::filesystem::copy_options::overwrite_existing);
      }
    }
  }
  // Remove an empty platform/ root when neither Android nor iOS required a native companion package.
  if (std::filesystem::is_directory(staging / "platform") && std::filesystem::is_empty(staging / "platform")) {
    std::filesystem::remove(staging / "platform", error);
  }

  WriteTextFile(staging / "CMakeLists.txt", RenderPrebuiltLibraryRootCMake(implementation_target, public_target));

  const bool had_previous = std::filesystem::exists(destination);
  if (had_previous) {
    std::filesystem::rename(destination, previous, error);
    if (error) {
      std::error_code cleanup_error;
      std::filesystem::remove_all(staging, cleanup_error);
      throw std::runtime_error("cannot preserve existing library package directory: " + error.message());
    }
  }
  std::filesystem::rename(staging, destination, error);
  if (error) {
    std::string message = "cannot publish library package directory: " + error.message();
    if (had_previous) {
      std::error_code restore_error;
      std::filesystem::rename(previous, destination, restore_error);
      if (restore_error) {
        message += "; previous package remains at " + previous.string() + ": " + restore_error.message();
      }
    }
    std::error_code cleanup_error;
    std::filesystem::remove_all(staging, cleanup_error);
    throw std::runtime_error(message);
  }
  if (had_previous) {
    std::filesystem::remove_all(previous, error);
  }

  ProcessCommand zip_command{"cmake", {"-E", "tar", "cf", zip_staging.string(), "--format=zip", package_name},
                             dist_root, cmake_environment};
  const int zip_result = RunProcess(zip_command);
  if (zip_result != 0 || !std::filesystem::is_regular_file(zip_staging)) {
    std::filesystem::remove_all(zip_staging, error);
    throw std::runtime_error("cannot create library package zip archive: " + zip_destination.string());
  }
  std::filesystem::remove(zip_destination, error);
  std::filesystem::rename(zip_staging, zip_destination, error);
  if (error) {
    std::filesystem::remove_all(zip_staging, error);
    throw std::runtime_error("cannot publish library package zip archive: " + error.message());
  }
  return {destination, zip_destination};
}

} // namespace huxerui::cli
