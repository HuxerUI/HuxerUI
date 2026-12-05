#include <catch2/catch_amalgamated.hpp>

#include <algorithm>
#include <ranges>
#include <vector>

#include <huxerui/modifier.h>

namespace huxerui::test {

namespace {

ModifierDescriptor g_descriptor_a{};
ModifierDescriptor g_descriptor_b{};

NodeExtensionHandle Handle(std::uint64_t identity, std::size_t index, const ModifierDescriptor* descriptor) {
  return NodeExtensionHandle{identity, index, descriptor};
}

}  // namespace

// A defaulted operator== makes NodeExtensionHandle trivially equality
// comparable, which lets MSVC STL route std::ranges::find on a vector of these
// through its vectorized path. That path static_asserts on element sizes other
// than 1, 2, 4 and 8, and this type is 24 bytes on x64, so the whole library
// failed to build on Windows. The user-provided operator== below keeps the
// semantics while keeping this search off that path; these cases pin the
// semantics so a later "simplification" back to `= default` is caught on every
// platform, not only on Windows.
TEST_CASE("NodeExtensionHandleComparesAllThreeFields") {
  const NodeExtensionHandle base = Handle(7, 1, &g_descriptor_a);

  REQUIRE(base == Handle(7, 1, &g_descriptor_a));
  REQUIRE_FALSE(base == Handle(8, 1, &g_descriptor_a));
  REQUIRE_FALSE(base == Handle(7, 2, &g_descriptor_a));
  REQUIRE_FALSE(base == Handle(7, 1, &g_descriptor_b));
}

TEST_CASE("NodeExtensionHandleSearchFindsExactMatchOnly") {
  const std::vector<NodeExtensionHandle> extensions{
      Handle(1, 0, &g_descriptor_a),
      Handle(1, 1, &g_descriptor_a),
      Handle(1, 0, &g_descriptor_b),
  };

  const auto found = std::ranges::find(extensions, Handle(1, 1, &g_descriptor_a));
  REQUIRE(found != extensions.end());
  REQUIRE(found->extension_index == 1);

  // Same node and index, different descriptor: a distinct extension on the
  // same node, so it must not match.
  REQUIRE(std::ranges::find(extensions, Handle(1, 0, &g_descriptor_a)) != extensions.end());
  REQUIRE(std::ranges::find(extensions, Handle(1, 0, &g_descriptor_b)) != extensions.end());
  REQUIRE(std::ranges::find(extensions, Handle(2, 0, &g_descriptor_a)) == extensions.end());
}

}  // namespace huxerui::test
