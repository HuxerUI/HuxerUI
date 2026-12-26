import std;

#include "../src/metadata.h"

namespace {

int failures = 0;

void check(bool condition, std::string_view what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << "\n";
        ++failures;
    }
}

using namespace huxerui::rules::detail;

void test_upgrade_code() {
    check(is_upgrade_code("6F2B4C1E-9A3D-4F58-8B27-1D0E5A7C93B4"), "a GUID is accepted");
    check(is_upgrade_code("6f2b4c1e-9a3d-4f58-8b27-1d0e5a7c93b4"), "lower case is a GUID too");
    check(!is_upgrade_code(""), "empty is not a GUID");
    check(!is_upgrade_code("not-a-guid"), "a word is not a GUID");
    // The failure this guards is silent: WiX takes a malformed code literally
    // and the MSI then never upgrades in place.
    check(!is_upgrade_code("6F2B4C1E9A3D4F588B271D0E5A7C93B4"), "dashes are required");
    check(!is_upgrade_code("6F2B4C1E-9A3D-4F58-8B27-1D0E5A7C93B"), "35 characters is not a GUID");
    check(!is_upgrade_code("6F2B4C1E-9A3D-4F58-8B27-1D0E5A7C93BG"), "G is not a hex digit");
}

void test_name_uuid() {
    // CMake: string(UUID ... NAMESPACE 6ba7b810-9dad-11d1-80b4-00c04fd430c8
    //        NAME "org.huxerui.cts.appminimal.msi" TYPE SHA1 UPPER)
    check(name_uuid("6ba7b810-9dad-11d1-80b4-00c04fd430c8", "org.huxerui.cts.appminimal.msi") ==
              "73C5E7BA-5A00-5AC0-9A06-590CFDEBBE4D",
          "the upgrade code CMake derives from the same name");
    check(name_uuid("not a uuid", "x").empty(), "a namespace that is not a UUID gives nothing");
}

void test_render_at_tokens() {
    std::string error;
    const std::string out = render_at_tokens("<a href=\"./@FILE@\">x@y.z @NAME@</a>",
                                             {{"FILE", "favicon.svg"}, {"NAME", "App"}}, error);
    check(error.empty(), "a complete token set renders");
    check(out == "<a href=\"./favicon.svg\">x@y.z App</a>", "tokens replaced, a lone @ kept");

    error.clear();
    render_at_tokens("@NOPE@", {{"FILE", "f"}}, error);
    check(error.find("NOPE") != std::string::npos, "an unknown token is named, not copied");
}

void library_resource_namespaces_stay_consistent_with_consumers() {
    check(library_namespace("CameraKit::CameraKit") == "camerakit", "matching segments fold once");
    check(library_namespace("HuxerUI::Charts") == "huxerui_charts", "distinct segments join with underscore");
    check(library_namespace("scave") == "scave", "single segment lowers in place");

    check(is_resource_namespace("charts"), "plain identifier is valid");
    check(is_resource_namespace("_huxerui_charts_2"), "leading underscore and digits are valid");
    check(!is_resource_namespace(""), "empty namespace is rejected");
    check(!is_resource_namespace("2charts"), "leading digit is rejected");
    check(!is_resource_namespace("huxerui-charts"), "hyphen is rejected");
    check(!is_resource_namespace("huxerui::charts"), "scope separator is rejected");

    check(resource_namespace("HuxerUI::Charts", "") == "huxerui_charts",
          "omitted library resource_namespace projects the public identity");
    check(resource_namespace("HuxerUI::Charts", "charts") == "charts",
          "explicit library resource_namespace overrides the projection");
    check(resource_namespace("", "") == "app", "application resources default to app");
}

} // namespace

int main() {
    test_upgrade_code();
    test_name_uuid();
    test_render_at_tokens();
    library_resource_namespaces_stay_consistent_with_consumers();
    return failures == 0 ? 0 : 1;
}
