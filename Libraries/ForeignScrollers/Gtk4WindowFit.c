/* Keep oversized GTK4 window content reachable with the native scroller.
 * GPL-2.0-or-later. */
#include "GtkWorkAreas.h"
#include "../../Protocols/nextspace-geometry.h"

typedef struct {
  GtkWidget *scroller, *body;
  int width_request, height_request;
  int default_width, default_height;
  gboolean queued;
} WindowFit;

static const char fit_key[] = "nextspace-gtk4-window-fit";

static gboolean uses_content_property(GtkWindow *window)
{
  GType app_window = g_type_from_name("AdwApplicationWindow");
  GType adw_window = g_type_from_name("AdwWindow");
  GType type = G_OBJECT_TYPE(window);
  return (app_window && g_type_is_a(type, app_window)) ||
         (adw_window && g_type_is_a(type, adw_window));
}

static GtkWidget *get_content(GtkWindow *window)
{
  GtkWidget *content = NULL;
  if (uses_content_property(window)) g_object_get(window, "content", &content, NULL);
  else {
    content = gtk_window_get_child(window);
    if (content) g_object_ref(content);
  }
  return content;
}

static void set_content(GtkWindow *window, GtkWidget *content)
{
  if (uses_content_property(window)) g_object_set(window, "content", content, NULL);
  else gtk_window_set_child(window, content);
}

static void restore_request(GtkWidget *widget, WindowFit *fit)
{
  int width, height;
  gtk_widget_get_size_request(widget, &width, &height);
  gtk_widget_set_size_request(widget, width < 0 ? fit->width_request : width,
                              height < 0 ? fit->height_request : height);
  if (!gtk_window_get_resizable(GTK_WINDOW(widget)))
    gtk_window_set_default_size(GTK_WINDOW(widget), fit->default_width, fit->default_height);
}

static void switch_viewport(GtkWindow *window, GtkWidget *content, WindowFit *fit, gboolean wrap)
{
  GtkWidget *widget = GTK_WIDGET(window);
  GtkWidget *focus = gtk_window_get_focus(window);
  GtkWidget *default_widget = gtk_window_get_default_widget(window);
  if (focus) g_object_ref(focus);
  if (default_widget) g_object_ref(default_widget);
  if (wrap) {
    gtk_widget_get_size_request(widget, &fit->width_request, &fit->height_request);
    gtk_window_get_default_size(window, &fit->default_width, &fit->default_height);
    fit->scroller = g_object_ref_sink(gtk_scrolled_window_new());
    gtk_scrolled_window_set_overlay_scrolling(GTK_SCROLLED_WINDOW(fit->scroller), FALSE);
    set_content(window, NULL);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(fit->scroller), content);
    fit->body = g_object_ref(content);
    set_content(window, fit->scroller);
  } else {
    GtkWidget *child = gtk_scrolled_window_get_child(GTK_SCROLLED_WINDOW(fit->scroller));
    if (child != content && GTK_IS_VIEWPORT(child)) gtk_viewport_set_child(GTK_VIEWPORT(child), NULL);
    else gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(fit->scroller), NULL);
    set_content(window, content);
    g_clear_object(&fit->scroller);
    g_clear_object(&fit->body);
    restore_request(widget, fit);
  }
  if (focus && gtk_widget_get_root(focus) == GTK_ROOT(window)) gtk_window_set_focus(window, focus);
  if (default_widget && gtk_widget_get_root(default_widget) == GTK_ROOT(window))
    gtk_window_set_default_widget(window, default_widget);
  g_clear_object(&focus);
  g_clear_object(&default_widget);
}

static gboolean fit_window(gpointer data)
{
  GtkWindow *window = data;
  GtkWidget *widget = GTK_WIDGET(window);
  WindowFit *fit = g_object_get_data(G_OBJECT(window), fit_key);
  fit->queued = FALSE;
  if (!gtk_widget_get_mapped(widget) || gtk_window_is_fullscreen(window)) return G_SOURCE_REMOVE;
  GdkSurface *surface = gtk_native_get_surface(GTK_NATIVE(window));
  GdkDisplay *display = gtk_widget_get_display(widget);
  GdkMonitor *monitor = surface ? gdk_display_get_monitor_at_surface(display, surface) : NULL;
  GdkRectangle area;
  gboolean have_area = nxs_gtk_monitor_work_area(monitor, &area);
  if (!have_area && !fit->scroller) return G_SOURCE_REMOVE;

  g_autoptr(GtkWidget) content = get_content(window);
  if (fit->scroller && content != fit->scroller) {
    g_clear_object(&fit->scroller);
    g_clear_object(&fit->body);
    restore_request(widget, fit);
  }
  if (!content) return G_SOURCE_REMOVE;

  const gboolean wrapped = fit->scroller != NULL;
  GtkWidget *body = wrapped ? fit->body : content;
  int available_width = 0, available_height = 0;
  gboolean scroll_width = FALSE, scroll_height = FALSE;
  if (have_area) {
    gboolean has_frame = gtk_widget_has_css_class(widget, "nextspace-server-frame");
    available_width = MAX(1, area.width - (has_frame ? 2 * NS_FRAME_BORDER_WIDTH : 0));
    available_height = MAX(1, area.height - (has_frame ? NS_FRAME_TITLE_HEIGHT + NS_FRAME_RESIZE_HEIGHT : 0));
    GtkWidget *measured = wrapped ? body : widget;
    int minimum_width, minimum_height;
    gtk_widget_measure(measured, GTK_ORIENTATION_HORIZONTAL, -1, &minimum_width, NULL, NULL, NULL);
    int width = MIN(available_width, gtk_widget_get_width(widget));
    gtk_widget_measure(measured, GTK_ORIENTATION_VERTICAL, MAX(minimum_width, width),
                       &minimum_height, NULL, NULL, NULL);
    GtkWidget *titlebar = gtk_window_get_titlebar(window);
    if (wrapped && titlebar && gtk_widget_get_visible(titlebar)) {
      int title_height;
      gtk_widget_measure(titlebar, GTK_ORIENTATION_VERTICAL, width, &title_height, NULL, NULL, NULL);
      minimum_height += title_height;
    }
    scroll_width = MAX(minimum_width, wrapped ? fit->width_request : 0) > available_width;
    scroll_height = MAX(minimum_height, wrapped ? fit->height_request : 0) > available_height;
  }
  gboolean needs_viewport = scroll_width || scroll_height;
  if (needs_viewport != wrapped) {
    g_object_ref(body);
    switch_viewport(window, body, fit, needs_viewport);
    g_object_unref(body);
  }
  if (needs_viewport) {
    GtkPolicyType horizontal = scroll_width ? GTK_POLICY_AUTOMATIC : GTK_POLICY_NEVER;
    GtkPolicyType vertical = scroll_height ? GTK_POLICY_AUTOMATIC : GTK_POLICY_NEVER;
    /* Either scrollbar can use the remaining space on the other axis. */
    if (scroll_width) vertical = GTK_POLICY_AUTOMATIC;
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(fit->scroller), horizontal, vertical);
    gtk_widget_set_size_request(widget, scroll_width ? -1 : fit->width_request,
                                scroll_height ? -1 : fit->height_request);
    if (!gtk_window_get_resizable(window)) {
      int width, height;
      gtk_window_get_default_size(window, &width, &height);
      int fitted_width = scroll_width ? available_width : fit->default_width;
      int fitted_height = scroll_height ? available_height : fit->default_height;
      if (width != fitted_width || height != fitted_height)
        gtk_window_set_default_size(window, fitted_width, fitted_height);
    }
  }
  return G_SOURCE_REMOVE;
}

static void queue_fit(GtkWindow *window)
{
  WindowFit *fit = g_object_get_data(G_OBJECT(window), fit_key);
  if (!fit || fit->queued) return;
  fit->queued = TRUE;
  g_idle_add_full(G_PRIORITY_HIGH_IDLE, fit_window, g_object_ref(window), g_object_unref);
}

static void window_layout(GdkSurface *surface, int width, int height, GtkWindow *window)
{ queue_fit(window); }

static void update_windows(GdkDisplay *display)
{
  GListModel *windows = gtk_window_get_toplevels();
  for (guint i = 0; i < g_list_model_get_n_items(windows); i++) {
    g_autoptr(GtkWindow) window = g_list_model_get_item(windows, i);
    if (gtk_widget_get_display(GTK_WIDGET(window)) == display) queue_fit(window);
  }
}

static void free_fit(gpointer data)
{
  WindowFit *fit = data;
  g_clear_object(&fit->scroller);
  g_clear_object(&fit->body);
  g_free(fit);
}

void nextspace_gtk4_observe_window(GtkWindow *window)
{
  if (g_strcmp0(g_getenv("NEXTSPACE_NATIVE_CONTROLS"), "off") == 0) return;
  GdkSurface *surface = gtk_native_get_surface(GTK_NATIVE(window));
  if (!surface) return;
  nxs_gtk_observe_work_areas(gdk_surface_get_display(surface), update_windows);
  if (!g_object_get_data(G_OBJECT(window), fit_key))
    g_object_set_data_full(G_OBJECT(window), fit_key, g_new0(WindowFit, 1), free_fit);
  g_signal_handlers_disconnect_by_func(surface, window_layout, window);
  g_signal_connect_object(surface, "layout", G_CALLBACK(window_layout), window, 0);
  queue_fit(window);
}
