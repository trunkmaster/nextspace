/* GTK3 host adapter; rendering and tracking remain in NSScroller.
 * GPL-2.0-or-later. */
#include "NativeScroller.h"
#include <gtk/gtk.h>
#include <gdk/gdkwayland.h>
#include <math.h>
#include <string.h>
void nextspace_gtk3_attach_control(GtkWidget *);
void nextspace_gtk3_init_color_buttons(void);
void nextspace_gtk3_init_font_buttons(void);
void nextspace_gtk3_init_choices(void);
void nextspace_gtk3_init_accel_editors(void);
void nextspace_gtk3_attach_menu(GtkWidget *);
void nextspace_gtk_attach_editing(GtkWidget *);
void nextspace_gtk3_observe_context_parent(void *);
void nextspace_gtk3_observe_dialog(GtkWindow *);
#include "GtkScroller.inc"

static gboolean (*original_draw)(GtkWidget *, cairo_t *);

static gboolean draw(GtkWidget *widget,cairo_t *cr) {
  NativeBar *bar=g_object_get_data(G_OBJECT(widget),"nextspace-native-scroller");
  if(!bar) return original_draw(widget,cr);
  sync_bar(bar);
  const double scale = gtk_widget_get_scale_factor(widget);
  NXSBitmap bitmap = nxs_scroller_draw(bar->native, scale);
  if (!bitmap.pixels) return original_draw(widget, cr);
  cairo_surface_t *image = cairo_image_surface_create_for_data((unsigned char *)bitmap.pixels,
      CAIRO_FORMAT_ARGB32, bitmap.width, bitmap.height, bitmap.stride);
  cairo_surface_set_device_scale(image, scale, scale);
  cairo_save(cr);
  cairo_set_source_surface(cr, image, 0, 0);
  cairo_paint(cr);
  cairo_restore(cr);
  cairo_surface_destroy(image);
  return TRUE;
}
static gboolean input(GtkWidget *widget, GdkEvent *event, gpointer data)
{
  double x, y;
  guint state = 0, button = 0;
  if (event->type == GDK_2BUTTON_PRESS || event->type == GDK_3BUTTON_PRESS) return TRUE;
  if (!gdk_event_get_coords(event, &x, &y)) return FALSE;
  gdk_event_get_state(event, &state);
  gdk_event_get_button(event, &button);
  /* GtkRange's input window already reports widget-local coordinates. */
  return scroller_input(data, event->type, button, x, y, state);
}

/* Custom GTK scroll containers also consult the display's placement setting.
 * Publish it before their first style update, alongside GtkScrolledWindow's
 * per-widget placement. GTK keeps the application's text direction. */
static void set_display_controls(GdkDisplayManager *manager, GdkDisplay *display, gpointer data)
{
  GtkSettings *settings = gtk_settings_get_for_screen(gdk_display_get_default_screen(display));
  if (GDK_IS_WAYLAND_DISPLAY(display) && g_strcmp0(g_getenv("GTK_CSD"), "0") == 0 &&
      g_strcmp0(g_getenv("NEXTSPACE_NATIVE_CONTROLS"), "off") != 0)
    g_object_set(settings, "gtk-dialogs-use-header", FALSE, NULL);
  if (g_strcmp0(g_getenv("NEXTSPACE_SCROLLBARS"), "off") == 0) return;
  GtkCornerType corner = gtk_widget_get_default_direction() == GTK_TEXT_DIR_RTL
      ? GTK_CORNER_TOP_LEFT : GTK_CORNER_TOP_RIGHT;
  g_object_set(settings, "gtk-scrolled-window-placement", corner, NULL);
}
static void update_header_caption(GtkHeaderBar *header,GParamSpec *property,gpointer unused)
{
  GtkStyleContext *style=gtk_widget_get_style_context(GTK_WIDGET(header));
  if (gtk_header_bar_get_custom_title(header))
    gtk_style_context_remove_class(style,"nextspace-default-heading");
  else
    gtk_style_context_add_class(style,"nextspace-default-heading");
}

static void frame_titlebar_child(GtkWidget *widget,gpointer found)
{
  if (!GTK_IS_HEADER_BAR(widget)) {
    if (GTK_IS_CONTAINER(widget))
      gtk_container_foreach(GTK_CONTAINER(widget),frame_titlebar_child,found);
    return;
  }

  *(gboolean *)found=TRUE;
  GtkHeaderBar *header=GTK_HEADER_BAR(widget);
  gtk_header_bar_set_show_close_button(header,FALSE);
  GtkStyleContext *style=gtk_widget_get_style_context(widget);
  if (!gtk_style_context_has_class(style,"nextspace-framed-toolbar")) {
    gtk_style_context_add_class(style,"nextspace-framed-toolbar");
    g_signal_connect(header,"notify::custom-title",G_CALLBACK(update_header_caption),NULL);
  }
  update_header_caption(header,NULL,NULL);
}

static void request_server_frame(GtkWindow *window)
{
  GtkWidget *widget=GTK_WIDGET(window);
  GtkWidget *header=gtk_window_get_titlebar(window);
  GdkWindow *surface=gtk_widget_get_window(widget);
  if (!header || !gtk_window_get_decorated(window) ||
      !surface || !GDK_IS_WAYLAND_WINDOW(surface) ||
      g_strcmp0(g_getenv("GTK_CSD"), "0") != 0 ||
      g_strcmp0(g_getenv("NEXTSPACE_NATIVE_CONTROLS"), "off") == 0 ||
      g_object_get_data(G_OBJECT(window), "nextspace-original-control")) return;
  GdkDisplay *display=gdk_window_get_display(surface);
  if (!gdk_wayland_display_query_registry(display,"org_kde_kwin_server_decoration_manager")) return;

  /* Windows can combine several header bars inside the designated titlebar.
   * Keep their controls and layout while giving the frame to the compositor. */
  gboolean found=FALSE;
  frame_titlebar_child(header,&found);
  if (!found) return;
  gdk_wayland_window_announce_ssd(surface);
  if (!gtk_window_get_title(window) || !*gtk_window_get_title(window))
    gtk_window_set_title(window,g_get_application_name());
  GdkScreen *screen=gtk_widget_get_screen(widget);
  if (!g_object_get_data(G_OBJECT(screen),"nextspace-framed-toolbar")) {
    GtkCssProvider *css=gtk_css_provider_new();
    gtk_css_provider_load_from_data(css,
      "window.nextspace-server-frame decoration { box-shadow: none; border-radius: 0; }"
      "headerbar.nextspace-framed-toolbar { background-image: none;"
      " background-color: @theme_bg_color; color: inherit;"
      " border: none; box-shadow: none; border-radius: 0; min-height: 0; }"
      "headerbar.nextspace-default-heading .title { font-size: 0; opacity: 0; }"
      "headerbar.nextspace-framed-toolbar .title { color: @theme_fg_color; }"
      "headerbar.nextspace-framed-toolbar button:not(:disabled) { color: @theme_fg_color; }",
      -1,NULL);
    gtk_style_context_add_provider_for_screen(screen,GTK_STYLE_PROVIDER(css),GTK_STYLE_PROVIDER_PRIORITY_SETTINGS+1);
    g_object_set_data_full(G_OBJECT(screen),"nextspace-framed-toolbar",css,g_object_unref);
  }
  gtk_style_context_add_class(gtk_widget_get_style_context(widget),"nextspace-server-frame");
}

static gboolean realized(GSignalInvocationHint *hint,guint count,const GValue *values,gpointer unused)
{
  GtkWidget *widget=g_value_get_object(values);
  if (GTK_IS_WINDOW(widget)) request_server_frame(GTK_WINDOW(widget));
  return TRUE;
}

static gboolean observe_context(gpointer data)
{
  GtkWidget *widget=data;
  if (gtk_widget_get_mapped(widget))
    nextspace_gtk3_observe_context_parent(gtk_widget_get_window(widget));
  return G_SOURCE_REMOVE;
}
static void attach_widget(GtkWidget *widget) {
  nextspace_gtk3_attach_control(widget);
  nextspace_gtk3_attach_menu(widget);
  nextspace_gtk_attach_editing(widget);
  if (GTK_IS_WINDOW(widget) && gtk_window_get_window_type(GTK_WINDOW(widget)) == GTK_WINDOW_TOPLEVEL) {
    if (!gtk_style_context_has_class(gtk_widget_get_style_context(widget),"nextspace-server-frame"))
      request_server_frame(GTK_WINDOW(widget));
    nextspace_gtk3_observe_dialog(GTK_WINDOW(widget));
    g_idle_add_full(G_PRIORITY_DEFAULT_IDLE, observe_context, g_object_ref(widget), g_object_unref);
  }
  if(g_strcmp0(g_getenv("NEXTSPACE_SCROLLBARS"),"off")==0) return;
  if(g_object_get_data(G_OBJECT(widget),"nextspace-original-control")) return;
  if (GTK_IS_SCROLLED_WINDOW(widget)) attach_placement(widget);
  if (GTK_IS_SCROLLBAR(widget) && !g_object_get_data(G_OBJECT(widget), "nextspace-native-scroller")) {
    NativeBar *bar = attach_scroller(widget);
    if (!bar) return;
    GtkCssProvider *css=gtk_css_provider_new();
    gtk_css_provider_load_from_data(css,"* { min-width: 0; min-height: 0; padding: 0; margin: 0; border: 0; }",-1,NULL);
    gtk_style_context_add_provider(gtk_widget_get_style_context(widget),GTK_STYLE_PROVIDER(css),GTK_STYLE_PROVIDER_PRIORITY_USER);
    g_object_unref(css);
    gtk_widget_add_events(widget,GDK_BUTTON_PRESS_MASK|GDK_BUTTON_RELEASE_MASK|GDK_POINTER_MOTION_MASK);
    g_signal_connect(widget,"button-press-event",G_CALLBACK(input),bar);
    g_signal_connect(widget,"button-release-event",G_CALLBACK(input),bar);
    g_signal_connect(widget,"motion-notify-event",G_CALLBACK(input),bar);
  }
}
static gboolean mapped(GSignalInvocationHint *hint,guint count,const GValue *values,gpointer unused) {
  attach_widget(g_value_get_object(values));
  return TRUE;
}
static void attach_mapped_tree(GtkWidget *widget,gpointer unused)
{
  if (!gtk_widget_get_mapped(widget)) return;
  attach_widget(widget);
  gtk_widget_queue_draw(widget);
  if (GTK_IS_CONTAINER(widget))
    gtk_container_forall(GTK_CONTAINER(widget),attach_mapped_tree,NULL);
}
void nextspace_gtk3_scrollbars_init(void) {
  static gboolean initialized;
  if(initialized) return;
  initialized=TRUE;
  if (g_strcmp0(g_getenv("NEXTSPACE_NATIVE_CONTROLS"),"off") != 0) {
    nextspace_gtk3_init_color_buttons();
    nextspace_gtk3_init_font_buttons();
    nextspace_gtk3_init_choices();
    nextspace_gtk3_init_accel_editors();
  }
  if (g_strcmp0(g_getenv("NEXTSPACE_SCROLLBARS"), "off") != 0 ||
      g_strcmp0(g_getenv("NEXTSPACE_NATIVE_CONTROLS"), "off") != 0) {
    GdkDisplayManager *manager = gdk_display_manager_get();
    g_signal_connect(manager, "display-opened", G_CALLBACK(set_display_controls), NULL);
    GSList *displays = gdk_display_manager_list_displays(manager);
    for (GSList *item = displays; item; item = item->next)
      set_display_controls(manager, item->data, NULL);
    g_slist_free(displays);
  }
  GtkWidgetClass *klass=g_type_class_ref(GTK_TYPE_SCROLLBAR);
  original_draw=klass->draw;klass->draw=draw;
  g_signal_add_emission_hook(g_signal_lookup("realize",GTK_TYPE_WIDGET),0,realized,NULL,NULL);
  g_signal_add_emission_hook(g_signal_lookup("map",GTK_TYPE_WIDGET),0,mapped,NULL,NULL);
  /* GI can initialize the bridge after the application's first window maps. */
  GList *windows=gtk_window_list_toplevels();
  for (GList *item=windows;item;item=item->next)
    g_object_ref(item->data);
  for (GList *item=windows;item;item=item->next)
    attach_mapped_tree(item->data,NULL);
  g_list_free_full(windows,g_object_unref);
}
/* GTK3's normal module loader also supports the adapter without LD_PRELOAD. */
void gtk_module_init(gint *argc,gchar ***argv) {nextspace_gtk3_scrollbars_init();}
