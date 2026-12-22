#pragma once

#include <filesystem>
#include <string>
#include <variant>
#include <vector>

namespace huxerui::resource_compiler {

struct CompileOptions {
  std::filesystem::path root;
  std::filesystem::path output;
  std::string resource_namespace;
  std::string header_name{};
};

struct ResourceRoot {
  std::filesystem::path path;
  std::string resource_namespace;
};

struct MergeOptions {
  // Paths name complete packages. Source roots may supply only translations.
  // Later inputs replace matching variants before the merged defaults are validated.
  std::vector<std::variant<std::filesystem::path, ResourceRoot>> inputs;
  std::filesystem::path output;
};

void Compile(const CompileOptions& options);

void Merge(const MergeOptions& options);

} // namespace huxerui::resource_compiler
