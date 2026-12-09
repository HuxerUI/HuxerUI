#include "linux_internal.h"
#include "runtime_test_support.h"

#include <gtk/gtk.h>

#include <exception>
#include <optional>

#include <huxerui/linux/platform_registry.h>

namespace huxerui::test {
namespace {

struct RelationshipFixture {
  std::optional<WindowHandle> primary;
  std::optional<WindowHandle> secondary;
  std::optional<WindowHandle> child;
  std::exception_ptr error;
  guint callback = 0;
  int phase = 0;
  bool verified = false;
};

RelationshipFixture* relationship_fixture = nullptr;

View PrimaryApp() {
  relationship_fixture->primary = UseWindow();
  return Spacer();
}

} // namespace

TEST_CASE("Linux window relationships synchronize GTK transient ownership and modal state") {
  if (gdk_display_get_default() == nullptr) {
    SKIP("GTK display unavailable");
  }

  RelationshipFixture test;
  relationship_fixture = &test;
  const auto application = Application(PrimaryApp, {
      .window = {.title = "Primary", .initial_size = {240.0F, 160.0F}},
      .show_debug_overlay = false,
      .application_hooks = {[](ApplicationContext&) {
        relationship_fixture->callback = g_idle_add(+[](gpointer data) -> gboolean {
          auto& fixture = *static_cast<RelationshipFixture*>(data);
          try {
            if (!fixture.primary.has_value()) {
              return G_SOURCE_CONTINUE;
            }
            if (fixture.phase == 0) {
              GtkWindow* primary_gtk = linux::GetPlatformWindow(*fixture.primary);
              REQUIRE(primary_gtk != nullptr);

              fixture.secondary = UseApplication().OpenWindow(
                  [] { return Spacer(); },
                  {.title = "Secondary", .initial_size = {200.0F, 140.0F}}
              );
              GtkWindow* secondary_gtk = linux::GetPlatformWindow(*fixture.secondary);
              REQUIRE(secondary_gtk != nullptr);

              fixture.child = UseApplication().OpenWindow(
                  [] { return Spacer(); },
                  {.title = "ModalChild", .initial_size = {180.0F, 120.0F}},
                  {.owner = *fixture.primary, .modal = true}
              );
              GtkWindow* child_gtk = linux::GetPlatformWindow(*fixture.child);
              REQUIRE(child_gtk != nullptr);
              REQUIRE(gtk_window_get_transient_for(child_gtk) == primary_gtk);
              REQUIRE(gtk_window_get_modal(child_gtk) == TRUE);

              fixture.child->SetRelationship({.owner = *fixture.secondary, .modal = false});
              REQUIRE(gtk_window_get_transient_for(child_gtk) == secondary_gtk);
              REQUIRE(gtk_window_get_modal(child_gtk) == FALSE);

              fixture.secondary->Close();
              fixture.phase = 1;
              return G_SOURCE_CONTINUE;
            }

            if (fixture.secondary->IsOpen() || fixture.child->IsOpen()) {
              return G_SOURCE_CONTINUE;
            }
            REQUIRE(fixture.primary->IsOpen());
            fixture.verified = true;
            fixture.callback = 0;
            UseApplication().Quit();
            return G_SOURCE_REMOVE;
          } catch (...) {
            fixture.error = std::current_exception();
            fixture.callback = 0;
            UseApplication().Quit();
            return G_SOURCE_REMOVE;
          }
        }, relationship_fixture);
      }},
  });

  int result = 0;
  try {
    result = detail::RunPlatformApplication(application);
  } catch (...) {
    if (!test.error) {
      test.error = std::current_exception();
    }
  }
  if (test.callback != 0) {
    g_source_remove(test.callback);
  }
  relationship_fixture = nullptr;
  REQUIRE(result == 0);
  if (test.error) {
    std::rethrow_exception(test.error);
  }
  REQUIRE(test.verified);
}

} // namespace huxerui::test
