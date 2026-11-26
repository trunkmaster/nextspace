/* GTK menu models and ownership for Wayland. GPL-2.0-or-later. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <gtk/gtk.h>
#include <gdk/gdkwayland.h>
#include <libdbusmenu-gtk/parser.h>
#include <libdbusmenu-gtk/menuitem.h>
#include <libdbusmenu-glib/server.h>
#include "GtkAppMenu.h"

typedef struct {
  GtkWidget *bar;
  GtkWidget *window;
  GtkApplication *application;
  GtkSettings *settings;
  DbusmenuServer *server;
  struct org_kde_kwin_appmenu *surface_menu;
  char *path;
  gboolean detached;
  gboolean no_show_all;
} AppMenu;

static GList *menus;
static unsigned next_menu;

static AppMenu *menu_for_window(GtkWidget *window)
{
  for (GList *entry = menus; entry; entry = entry->next) {
    AppMenu *menu = entry->data;
    if (menu->window == window)
      return menu;
  }
  return NULL;
}

gboolean nextspace_gtk3_has_detached_menu(GtkWindow *window)
{
  AppMenu *menu = menu_for_window(GTK_WIDGET(window));
  return menu && menu->detached;
}

/* GtkHeaderBar provides the GtkApplication app menu when the shell cannot.
 * Leave that fallback available until a mapped window has published it. */
static gboolean update_shell_app_menu(gpointer data)
{
  GtkSettings *settings = data;
  g_object_set_data(G_OBJECT(settings), "nextspace-shell-app-menu-pending", NULL);
  const char *key = "nextspace-shell-app-menu-previous";
  int previous = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(settings), key));
  for (GList *entry = menus; entry; entry = entry->next) {
    AppMenu *menu = entry->data;
    if (menu->settings == settings && menu->detached) {
      if (!previous) {
        gboolean shown;
        g_object_get(settings, "gtk-shell-shows-app-menu", &shown, NULL);
        g_object_set_data(G_OBJECT(settings), key, GINT_TO_POINTER(1 + shown));
        if (!shown)
          g_object_set(settings, "gtk-shell-shows-app-menu", TRUE, NULL);
      }
      return G_SOURCE_REMOVE;
    }
  }
  if (previous) {
    g_object_set_data(G_OBJECT(settings), key, NULL);
    g_object_set(settings, "gtk-shell-shows-app-menu", previous - 1, NULL);
  }
  return G_SOURCE_REMOVE;
}

static void queue_shell_app_menu_update(GtkSettings *settings)
{
  const char *pending = "nextspace-shell-app-menu-pending";
  if (g_object_get_data(G_OBJECT(settings), pending))
    return;
  /* GTK rebuilds header bars when this setting changes. Wait until the
   * window finishes mapping or disposing of its application menu. */
  g_object_set_data(G_OBJECT(settings), pending, GINT_TO_POINTER(1));
  g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, update_shell_app_menu,
                  g_object_ref(settings), g_object_unref);
}

static void update_shortcut(GtkWidget *widget, GParamSpec *property, DbusmenuMenuitem *item)
{
  g_autofree char *accelerator = NULL;
  g_object_get(widget, "accel", &accelerator, NULL);
  if (accelerator && *accelerator)
    dbusmenu_menuitem_property_set_shortcut_string(item, accelerator);
  else
    dbusmenu_menuitem_property_remove(item, DBUSMENU_MENUITEM_PROP_SHORTCUT);
}

static void export_shortcuts(GtkWidget *widget, gpointer unused)
{
  if (GTK_IS_MENU_ITEM(widget)) {
    GParamSpec *accel = g_object_class_find_property(G_OBJECT_GET_CLASS(widget), "accel");
    DbusmenuMenuitem *item = dbusmenu_gtk_parse_get_cached_item(widget);
    if (item && accel && G_PARAM_SPEC_VALUE_TYPE(accel) == G_TYPE_STRING) {
      update_shortcut(widget, accel, item);
      g_signal_connect_object(widget, "notify::accel", G_CALLBACK(update_shortcut), item, 0);
    }
    GtkWidget *submenu = gtk_menu_item_get_submenu(GTK_MENU_ITEM(widget));
    if (submenu)
      export_shortcuts(submenu, NULL);
  } else if (GTK_IS_MENU_SHELL(widget)) {
    gtk_container_foreach(GTK_CONTAINER(widget), export_shortcuts, NULL);
  }
}

static void restore(AppMenu *menu)
{
  nextspace_gtk_app_menu_unbind(&menu->surface_menu);
  if (menu->detached) {
    menu->detached = FALSE;
    if (menu->application)
      queue_shell_app_menu_update(menu->settings);
    else {
      gtk_widget_set_no_show_all(menu->bar, menu->no_show_all);
      gtk_widget_show(menu->bar);
    }
  }
}

static void publish(AppMenu *menu)
{
  if (menu->surface_menu || !nextspace_gtk_app_menu_available() || !menu->window ||
      !gtk_widget_get_mapped(menu->window) ||
      (menu->application ? !gtk_application_get_app_menu(menu->application) :
                           !gtk_widget_get_visible(menu->bar)))
    return;
  if (!menu->server) {
    DbusmenuMenuitem *root = dbusmenu_gtk_parse_menu_structure(menu->bar);
    if (!root)
      return;
    const char *policy = g_getenv("NEXTSPACE_SHORTCUTS");
    if (!policy || g_str_equal(policy, "native"))
      dbusmenu_menuitem_property_set_bool(root, "x-nextspace-primary-control", TRUE);
    export_shortcuts(menu->bar, NULL);
    menu->server = dbusmenu_server_new(menu->path);
    dbusmenu_server_set_root(menu->server, root);
    g_object_unref(root);
  }
  menu->surface_menu = nextspace_gtk_app_menu_bind(menu->window, menu->path);
  if (!menu->surface_menu)
    return;
  menu->detached = TRUE;
  if (menu->application) {
    queue_shell_app_menu_update(menu->settings);
    return;
  }
  menu->no_show_all = gtk_widget_get_no_show_all(menu->bar);
  gtk_widget_set_no_show_all(menu->bar, TRUE);
  gtk_widget_hide(menu->bar);
}

static void update_menus(void)
{
  for (GList *entry = menus; entry; entry = entry->next)
    if (nextspace_gtk_app_menu_available())
      publish(entry->data);
    else
      restore(entry->data);
}

static void window_mapped(GtkWidget *window, AppMenu *menu)
{
  publish(menu);
}

static void window_unmapped(GtkWidget *window, AppMenu *menu)
{
  restore(menu);
}

static void bar_visibility_changed(GtkWidget *bar, GParamSpec *property, AppMenu *menu)
{
  if (menu->detached && gtk_widget_get_visible(bar))
    gtk_widget_hide(bar);
}

static void remove_menu(GtkWidget *bar, AppMenu *menu)
{
  menus = g_list_remove(menus, menu);
  /* The bar is being destroyed, so only release its export. */
  if (!menu->application)
    menu->detached = FALSE;
  restore(menu);
  if (menu->window) {
    g_signal_handlers_disconnect_by_data(menu->window, menu);
    g_object_remove_weak_pointer(G_OBJECT(menu->window), (gpointer *)&menu->window);
  }
  g_signal_handlers_disconnect_by_data(bar, menu);
  g_clear_object(&menu->server);
  if (menu->application) {
    g_signal_handlers_disconnect_by_data(menu->application, menu);
    g_object_unref(menu->application);
    g_object_unref(menu->settings);
    gtk_widget_destroy(bar);
    g_object_unref(bar);
  }
  g_free(menu->path);
  g_free(menu);
}

static gboolean can_export(GtkWidget *window)
{
  GdkDisplay *display = gtk_widget_get_display(window);
  if (!GTK_IS_WINDOW(window) || gtk_window_get_window_type(GTK_WINDOW(window)) != GTK_WINDOW_TOPLEVEL ||
      display != gdk_display_get_default() || !GDK_IS_WAYLAND_DISPLAY(display))
    return FALSE;
  return nextspace_gtk_app_menu_watch(display, update_menus);
}

static AppMenu *register_menu(GtkWidget *window, GtkWidget *bar)
{
  AppMenu *menu = g_new0(AppMenu, 1);
  menu->bar = bar;
  menu->window = window;
  g_object_add_weak_pointer(G_OBJECT(window), (gpointer *)&menu->window);
  menu->path = g_strdup_printf("/org/nextspace/GtkMenu/%u", ++next_menu);
  menus = g_list_prepend(menus, menu);
  g_signal_connect(window, "map", G_CALLBACK(window_mapped), menu);
  g_signal_connect(window, "unmap", G_CALLBACK(window_unmapped), menu);
  return menu;
}

typedef struct {
  GtkWidget *window;
  GtkWidget *bar;
  int y;
} MenuBarSearch;

static void find_primary_menu_bar(GtkWidget *widget, gpointer data)
{
  MenuBarSearch *search = data;
  if (!gtk_widget_get_mapped(widget))
    return;
  if (GTK_IS_MENU_BAR(widget)) {
    int y;
    if (!g_object_get_data(G_OBJECT(widget), "nextspace-original-menu") &&
        gtk_widget_translate_coordinates(widget, search->window, 0, 0, NULL, &y) &&
        (!search->bar || y < search->y)) {
      search->bar = widget;
      search->y = y;
    }
  } else if (GTK_IS_CONTAINER(widget)) {
    gtk_container_forall(GTK_CONTAINER(widget), find_primary_menu_bar, search);
  }
}

static gboolean attach_menu(gpointer data)
{
  GtkWidget *window = data;
  g_object_set_data(G_OBJECT(window), "nextspace-menu-bar-queued", NULL);
  if (!gtk_widget_get_mapped(window) || !can_export(window))
    return G_SOURCE_REMOVE;
  AppMenu *existing = menu_for_window(window);
  if (existing && !existing->application)
    return G_SOURCE_REMOVE;
  /* Bars can map in a different order from their visual position. Export
   * the topmost bar, leaving lower menus in the app's own content. */
  MenuBarSearch search = { .window = window };
  find_primary_menu_bar(window, &search);
  GtkWidget *bar = search.bar;
  if (!bar)
    return G_SOURCE_REMOVE;
  if (existing)
    remove_menu(existing->bar, existing);
  AppMenu *menu = register_menu(window, bar);
  g_signal_connect(bar, "notify::visible", G_CALLBACK(bar_visibility_changed), menu);
  g_signal_connect(bar, "destroy", G_CALLBACK(remove_menu), menu);
  publish(menu);
  return G_SOURCE_REMOVE;
}

static void application_menu_changed(GtkApplication *app, GParamSpec *property, AppMenu *menu)
{
  GMenuModel *model = gtk_application_get_app_menu(app);
  gtk_menu_shell_bind_model(GTK_MENU_SHELL(menu->bar), model, NULL, TRUE);
  if (model)
    publish(menu);
  else
    restore(menu);
}

static void application_window_destroyed(GtkWidget *window, AppMenu *menu)
{
  remove_menu(menu->bar, menu);
}

static gboolean attach_application_menu(gpointer data)
{
  GtkWidget *window = data;
  g_object_set_data(G_OBJECT(window), "nextspace-app-menu-queued", NULL);
  if (!gtk_widget_get_mapped(window) || gtk_window_get_transient_for(GTK_WINDOW(window)) ||
      gtk_window_get_modal(GTK_WINDOW(window)) || menu_for_window(window) || !can_export(window))
    return G_SOURCE_REMOVE;
  GtkApplication *app = gtk_window_get_application(GTK_WINDOW(window));
  if (!app || !gtk_application_get_app_menu(app))
    return G_SOURCE_REMOVE;
  /* GTK owns model tracking, action namespaces and command state. Export the
   * same GtkMenuShell that GTK uses to present a GMenuModel. */
  GtkWidget *popup = g_object_ref_sink(gtk_menu_new());
  gtk_menu_attach_to_widget(GTK_MENU(popup), window, NULL);
  AppMenu *menu = register_menu(window, popup);
  menu->application = g_object_ref(app);
  menu->settings = g_object_ref(gtk_widget_get_settings(window));
  g_signal_connect(window, "destroy", G_CALLBACK(application_window_destroyed), menu);
  g_signal_connect(app, "notify::app-menu", G_CALLBACK(application_menu_changed), menu);
  application_menu_changed(app, NULL, menu);
  return G_SOURCE_REMOVE;
}

void nextspace_gtk3_present_mapped_context(void *,void *,const void *);
GtkWidget *nextspace_gtk3_menu_row_label(GtkWidget *);

void nextspace_gtk3_select_menu_item(void *item)
{
  GtkWidget *row=GTK_WIDGET(item);
  GtkWidget *parent=gtk_widget_get_parent(row);
  if (!GTK_IS_MENU(parent)) return;
  GList *children=gtk_container_get_children(GTK_CONTAINER(parent));
  gint index=g_list_index(children,row);
  g_list_free(children);
  /* GTK normally records the selected row as it dismisses its own menu.
   * Some activation handlers read that selection from the owning menu. */
  if (index>=0) gtk_menu_set_active(GTK_MENU(parent),index);
}

void nextspace_gtk3_context_parent(GdkWindow *popup,GdkWindow *parent)
{
  if (!GDK_IS_WAYLAND_WINDOW(popup)) return;
  GdkWindowTypeHint hint=gdk_window_get_type_hint(popup);
  if (hint!=GDK_WINDOW_TYPE_HINT_POPUP_MENU &&
      hint!=GDK_WINDOW_TYPE_HINT_DROPDOWN_MENU) return;
  g_object_set_data_full(G_OBJECT(popup),"nextspace-context-parent",
                         parent?g_object_ref(parent):NULL,g_object_unref);
}

/* Keep GTK's original rows and actions. Leave custom content and visible
 * artwork with GTK when the native menu cannot represent them. */
static gboolean standard_context_items(GtkMenuShell *shell)
{
  GList *children=gtk_container_get_children(GTK_CONTAINER(shell));
  gboolean supported=children!=NULL;
  for (GList *item=children; supported && item; item=item->next) {
    GtkWidget *row=item->data;
    if (!gtk_widget_get_visible(row) || GTK_IS_SEPARATOR_MENU_ITEM(row)) continue;
    GtkWidget *image=GTK_IS_IMAGE_MENU_ITEM(row)?
      gtk_image_menu_item_get_image(GTK_IMAGE_MENU_ITEM(row)):NULL;
    if (!GTK_IS_MENU_ITEM(row) || !nextspace_gtk3_menu_row_label(gtk_bin_get_child(GTK_BIN(row))) ||
        (image && gtk_widget_get_visible(image))) {
      supported=FALSE;
      break;
    }
    GtkWidget *sub=gtk_menu_item_get_submenu(GTK_MENU_ITEM(row));
    if (sub) supported=standard_context_items(GTK_MENU_SHELL(sub));
  }
  g_list_free(children);
  return supported;
}

static void context_positioned(GtkMenu *menu,const GdkRectangle *flipped,const GdkRectangle *position,
                               gboolean flipped_x,gboolean flipped_y,gpointer data)
{
  GtkWidget *source=gtk_menu_get_attach_widget(menu);
  if (!position || !source || !gtk_widget_get_mapped(source) ||
      GTK_IS_MENU_ITEM(source) ||
      !gtk_widget_get_mapped(GTK_WIDGET(menu)) || !standard_context_items(GTK_MENU_SHELL(menu))) return;
  GdkWindow *popup=gtk_widget_get_window(gtk_widget_get_toplevel(GTK_WIDGET(menu)));
  GdkWindow *window=popup?g_object_get_data(G_OBJECT(popup),"nextspace-context-parent"):NULL;
  if (!window || gdk_window_is_destroyed(window)) return;
  GdkWindow *top=gdk_window_get_toplevel(window);
  if (gdk_window_get_window_type(top)==GDK_WINDOW_TOPLEVEL) {
    nextspace_gtk3_present_mapped_context(menu,window,position);
  } else if (gdk_window_get_window_type(top)==GDK_WINDOW_SUBSURFACE) {
    /* GTK popovers get a separate Wayland subsurface. GDK expresses its
     * child-window origins in the owning toplevel's coordinate space. */
    GdkWindow *owner=gtk_widget_get_window(gtk_widget_get_toplevel(source));
    gint x,y,owner_x,owner_y;
    if (!owner || !gdk_window_get_origin(window,&x,&y) ||
        !gdk_window_get_origin(owner,&owner_x,&owner_y)) return;
    GdkRectangle rect=*position;
    rect.x+=x-owner_x;
    rect.y+=y-owner_y;
    nextspace_gtk3_present_mapped_context(menu,owner,&rect);
  }
}

void nextspace_gtk3_attach_menu(GtkWidget *widget)
{
  /* GTK can position both text menus and dropdowns inside the toolkit,
   * bypassing the public popup wrappers. Use their completed geometry. */
  if (GTK_IS_MENU(widget) &&
      g_strcmp0(g_getenv("NEXTSPACE_NATIVE_CONTEXT_MENUS"),"off")!=0 &&
      !g_object_get_data(G_OBJECT(widget),"nextspace-original-menu") &&
      !g_object_get_data(G_OBJECT(widget),"nextspace-context-position")) {
    g_signal_connect_after(widget,"popped-up",G_CALLBACK(context_positioned),NULL);
    g_object_set_data(G_OBJECT(widget),"nextspace-context-position",GINT_TO_POINTER(1));
  }
  if (g_strcmp0(g_getenv("NEXTSPACE_NATIVE_MENUS"), "off") == 0 ||
      g_object_get_data(G_OBJECT(widget), "nextspace-original-menu") ||
      g_object_get_data(G_OBJECT(widget), "nextspace-app-menu-queued"))
    return;
  if (GTK_IS_MENU_BAR(widget)) {
    GtkWidget *window = gtk_widget_get_toplevel(widget);
    if (GTK_IS_WINDOW(window) && !g_object_get_data(G_OBJECT(window), "nextspace-menu-bar-queued")) {
      g_object_set_data(G_OBJECT(window), "nextspace-menu-bar-queued", GINT_TO_POINTER(1));
      g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, attach_menu, g_object_ref(window), g_object_unref);
    }
  } else if (GTK_IS_WINDOW(widget) && gtk_window_get_application(GTK_WINDOW(widget))) {
    g_object_set_data(G_OBJECT(widget), "nextspace-app-menu-queued", GINT_TO_POINTER(1));
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE + 1, attach_application_menu,
                    g_object_ref(widget), g_object_unref);
  }
}

void nextspace_gtk3_menu_popup_at_rect(void *, void *, const void *, int, int, const void *);
void *nextspace_gtk3_recent_context_press(void *, uint32_t, int);

static gboolean present_pointer_context_menu(GtkMenu *menu, const GdkEvent *event)
{
  GdkWindow *window = event ? gdk_event_get_window(event) : NULL;
  guint button;
  gdouble x, y;
  if (!window || !GDK_IS_WAYLAND_WINDOW(window) ||
      g_object_get_data(G_OBJECT(menu), "nextspace-original-menu") ||
      !gdk_event_get_button(event, &button) || button != GDK_BUTTON_SECONDARY ||
      !gdk_event_get_coords(event, &x, &y))
    return FALSE;

  GdkRectangle rect = { (int)x, (int)y, 1, 1 };
  nextspace_gtk3_menu_popup_at_rect(menu, window, &rect,
      GDK_GRAVITY_SOUTH_EAST, GDK_GRAVITY_NORTH_WEST, event);
  return TRUE;
}

gboolean nextspace_gtk3_try_legacy_context_menu(GtkMenu *menu, guint button, guint32 time)
{
  if (button != GDK_BUTTON_SECONDARY)
    return FALSE;
  GdkEvent *event = gtk_get_current_event();
  if (event && gdk_event_get_time(event) != time)
    g_clear_pointer(&event, gdk_event_free);
  /* Clipboard and model callbacks can open a menu after the click has
   * returned. Reuse that exact press only for its mapped GTK toplevel. */
  GtkWidget *source = gtk_menu_get_attach_widget(menu);
  if (!event && source && gtk_widget_get_mapped(source)) {
    GtkWidget *top = gtk_widget_get_toplevel(source);
    if (GTK_IS_WINDOW(top) && gtk_window_is_active(GTK_WINDOW(top)))
      event = nextspace_gtk3_recent_context_press(gtk_widget_get_window(top), time, GDK_BUTTON_PRESS);
  }
  gboolean presented = event && present_pointer_context_menu(menu, event);
  g_clear_pointer(&event, gdk_event_free);
  return presented;
}

void nextspace_gtk3_menu_popup_at_pointer(GtkMenu *menu, const GdkEvent *event)
{
  GdkEvent *current = event ? NULL : gtk_get_current_event();
  if (!present_pointer_context_menu(menu, event ? event : current)) {
    void *gtk = dlopen("libgtk-3.so.0", RTLD_NOW | RTLD_NOLOAD);
    void (*original)(GtkMenu *, const GdkEvent *) = gtk ? dlsym(gtk, "gtk_menu_popup_at_pointer") : NULL;
    if (original)
      original(menu, event);
    if (gtk)
      dlclose(gtk);
  }
  if (current)
    gdk_event_free(current);
}
