import std;

#include "../src/cmake_list.h"

namespace {

int failures = 0;

void check(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << "\n";
        ++failures;
    }
}

void cmake_lists_keep_quoted_tokens_whole() {
    // `"-framework AppKit"` is ONE token; splitting on whitespace made every
    // macOS framework look unmatched.
    const auto frameworks = cmake_list(
        "set(HUXERUI_PLATFORM_LINK_LIBRARIES\n"
        "        \"-framework AppKit\"\n"
        "        \"-weak_framework UniformTypeIdentifiers\"\n"
        ")\n",
        "HUXERUI_PLATFORM_LINK_LIBRARIES");
    check(frameworks.size() == 2 && frameworks[0] == "-framework AppKit",
          "a quoted token stays whole");

    const auto libraries = cmake_list(
        "set(HUXERUI_PLATFORM_LINK_LIBRARIES\n"
        "        advapi32  # the registry\n"
        "        d2d1\n"
        ")\n",
        "HUXERUI_PLATFORM_LINK_LIBRARIES");
    check(libraries.size() == 2 && libraries[0] == "advapi32" && libraries[1] == "d2d1",
          "bare tokens and comments");

    check(cmake_list("set(OTHER a)\n", "HUXERUI_PLATFORM_LINK_LIBRARIES").empty(),
          "a missing variable is empty rather than an error");
}

} // namespace

int main() {
    cmake_lists_keep_quoted_tokens_whole();
    return failures == 0 ? 0 : 1;
}
