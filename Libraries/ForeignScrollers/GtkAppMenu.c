/* Associate a GTK window's real surface with its D-Bus menu. GPL-2.0-or-later. */
#include "GtkAppMenu.h"
#if GTK_MAJOR_VERSION >= 4
#include <gdk/wayland/gdkwayland.h>
#else
#include <gdk/gdkwayland.h>
#endif
#include "appmenu-client-protocol.h"

static struct org_kde_kwin_appmenu_manager *manager;
static guint32 manager_name;
static GDBusConnection *bus;
static gboolean requested;
static void (*availability_changed)(void);

static void registry_global(void *unused, struct wl_registry *registry, uint32_t name,
                            const char *interface, uint32_t version)
{
  if (!manager && version >= 2 && g_str_equal(interface, org_kde_kwin_appmenu_manager_interface.name)) {
    manager = wl_registry_bind(registry, name, &org_kde_kwin_appmenu_manager_interface, 2);
    manager_name = name;
    availability_changed();
  }
}

static void registry_removed(void *unused, struct wl_registry *registry, uint32_t name)
{
  if (manager && manager_name == name) {
    org_kde_kwin_appmenu_manager_release(manager);
    manager = NULL;
    availability_changed();
  }
}

static const struct wl_registry_listener registry_listener = { registry_global, registry_removed };

static void registrar_arrived(GDBusConnection *connection, const char *name,
                              const char *owner, gpointer unused)
{
  g_set_object(&bus, connection);
  availability_changed();
}

static void registrar_left(GDBusConnection *connection, const char *name, gpointer unused)
{
  g_clear_object(&bus);
  availability_changed();
}

gboolean nextspace_gtk_app_menu_watch(GdkDisplay *display, void (*changed)(void))
{
  if (display != gdk_display_get_default() || !GDK_IS_WAYLAND_DISPLAY(display))
    return FALSE;
  if (requested)
    return TRUE;
  struct wl_display *wayland = gdk_wayland_display_get_wl_display(display);
  struct wl_registry *registry = wl_display_get_registry(wayland);
  if (!registry)
    return FALSE;
  availability_changed = changed;
  wl_registry_add_listener(registry, &registry_listener, NULL);
  wl_display_flush(wayland);
  g_bus_watch_name(G_BUS_TYPE_SESSION, "com.canonical.AppMenu.Registrar",
      G_BUS_NAME_WATCHER_FLAGS_NONE, registrar_arrived, registrar_left, NULL, NULL);
  requested = TRUE;
  return TRUE;
}

gboolean nextspace_gtk_app_menu_available(void)
{
  return manager && bus;
}

struct org_kde_kwin_appmenu *nextspace_gtk_app_menu_bind(GtkWidget *window, const char *path)
{
  if (!nextspace_gtk_app_menu_available() || !gtk_widget_get_mapped(window))
    return NULL;
#if GTK_MAJOR_VERSION >= 4
  GdkSurface *native = gtk_native_get_surface(GTK_NATIVE(window));
  struct wl_surface *surface = GDK_IS_WAYLAND_SURFACE(native) ? gdk_wayland_surface_get_wl_surface(native) : NULL;
#else
  GdkWindow *native = gtk_widget_get_window(window);
  struct wl_surface *surface = GDK_IS_WAYLAND_WINDOW(native) ? gdk_wayland_window_get_wl_surface(native) : NULL;
#endif
  if (!surface)
    return NULL;
  struct org_kde_kwin_appmenu *menu = org_kde_kwin_appmenu_manager_create(manager, surface);
  if (menu) {
    org_kde_kwin_appmenu_set_address(menu, g_dbus_connection_get_unique_name(bus), path);
    wl_display_flush(gdk_wayland_display_get_wl_display(gtk_widget_get_display(window)));
  }
  return menu;
}

void nextspace_gtk_app_menu_unbind(struct org_kde_kwin_appmenu **menu)
{
  if (*menu) {
    org_kde_kwin_appmenu_release(*menu);
    *menu = NULL;
  }
}
