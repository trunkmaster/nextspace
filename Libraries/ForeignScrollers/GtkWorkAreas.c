/* Work areas published by the NEXTSPACE compositor. GPL-2.0-or-later. */
#include "GtkWorkAreas.h"
#if GTK_MAJOR_VERSION >= 4
#include <gdk/wayland/gdkwayland.h>
#else
#include <gdk/gdkwayland.h>
#endif
#include "nextspace-application-v1-client-protocol.h"

typedef struct {
  GdkDisplay *display;
  NXSWorkAreasChanged changed;
  struct wl_registry *registry;
  struct nextspace_application_v1 *manager;
  uint32_t manager_name;
  GArray *current, *pending;
} WorkAreas;

static const char display_key[] = "nextspace-work-areas";

static void reset_areas(void *data, struct nextspace_application_v1 *manager)
{ g_array_set_size(((WorkAreas *)data)->pending, 0); }

static void add_area(void *data, struct nextspace_application_v1 *manager, const char *name,
                     int32_t x, int32_t y, int32_t width, int32_t height)
{
  GdkRectangle area = {x, y, width, height};
  if (width > 0 && height > 0) g_array_append_val(((WorkAreas *)data)->pending, area);
}

static void commit_areas(void *data, struct nextspace_application_v1 *manager)
{
  WorkAreas *areas = data;
  GArray *old = areas->current;
  areas->current = areas->pending;
  areas->pending = old;
  areas->changed(areas->display);
}

static const struct nextspace_application_v1_listener listener = {
  reset_areas, add_area, commit_areas
};

static void global(void *data, struct wl_registry *registry, uint32_t name,
                   const char *interface, uint32_t version)
{
  WorkAreas *areas = data;
  if (!areas->manager && version >= 6 && g_str_equal(interface, nextspace_application_v1_interface.name)) {
    areas->manager = wl_registry_bind(registry, name, &nextspace_application_v1_interface, 6);
    if (areas->manager) {
      areas->manager_name = name;
      nextspace_application_v1_add_listener(areas->manager, &listener, areas);
    }
  }
}

static void removed(void *data, struct wl_registry *registry, uint32_t name)
{
  WorkAreas *areas = data;
  if (!areas->manager || areas->manager_name != name) return;
  nextspace_application_v1_destroy(areas->manager);
  areas->manager = NULL;
  g_array_set_size(areas->current, 0);
  areas->changed(areas->display);
}

static const struct wl_registry_listener registry_listener = {global, removed};

static void closed(GdkDisplay *display, gboolean error, WorkAreas *areas)
{
  if (areas->manager) wl_proxy_destroy((struct wl_proxy *)areas->manager);
  if (areas->registry) wl_registry_destroy(areas->registry);
  areas->manager = NULL;
  areas->registry = NULL;
}

static void free_areas(gpointer data)
{
  WorkAreas *areas = data;
  g_array_unref(areas->pending);
  g_array_unref(areas->current);
  g_free(areas);
}

void nxs_gtk_observe_work_areas(GdkDisplay *display, NXSWorkAreasChanged changed)
{
  if (!GDK_IS_WAYLAND_DISPLAY(display) || g_object_get_data(G_OBJECT(display), display_key)) return;
  struct wl_registry *registry = wl_display_get_registry(gdk_wayland_display_get_wl_display(display));
  if (!registry) return;
  WorkAreas *areas = g_new0(WorkAreas, 1);
  areas->display = display;
  areas->changed = changed;
  areas->registry = registry;
  areas->current = g_array_new(FALSE, FALSE, sizeof(GdkRectangle));
  areas->pending = g_array_new(FALSE, FALSE, sizeof(GdkRectangle));
  g_object_set_data_full(G_OBJECT(display), display_key, areas, free_areas);
  g_signal_connect(display, "closed", G_CALLBACK(closed), areas);
  wl_registry_add_listener(registry, &registry_listener, areas);
}

gboolean nxs_gtk_monitor_work_area(GdkMonitor *monitor, GdkRectangle *result)
{
  if (!monitor) return FALSE;
  WorkAreas *areas = g_object_get_data(G_OBJECT(gdk_monitor_get_display(monitor)), display_key);
  if (!areas) return FALSE;
  GdkRectangle bounds;
  gdk_monitor_get_geometry(monitor, &bounds);
  gint64 largest = 0;
  for (guint i = 0; i < areas->current->len; i++) {
    GdkRectangle *area = &g_array_index(areas->current, GdkRectangle, i), overlap;
    if (!gdk_rectangle_intersect(area, &bounds, &overlap)) continue;
    gint64 size = (gint64)overlap.width * overlap.height;
    if (size > largest) { largest = size; *result = *area; }
  }
  return largest != 0;
}
