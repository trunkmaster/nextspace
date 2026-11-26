/* Host NSScroller in GTK's existing adjustment/accessibility boundary.
 * GPL-2.0-or-later. */
#include "NativeScroller.h"
#include <gtk/gtk.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "GtkScroller.inc"

static void (*original_snapshot)(GtkWidget *, GtkSnapshot *);
static void (*original_allocate)(GtkWidget *, int, int, int);

static void allocate(GtkWidget *widget, int width, int height, int baseline)
{
  original_allocate(widget,width,height,baseline);
  if (!g_object_get_data(G_OBJECT(widget),"nextspace-scroller-placement")) return;
  GtkScrolledWindow *window=GTK_SCROLLED_WINDOW(widget);
  GtkWidget *child=gtk_scrolled_window_get_child(window);
  GtkWidget *vertical=gtk_scrolled_window_get_vscrollbar(window);
  GtkWidget *horizontal=gtk_scrolled_window_get_hscrollbar(window);
  if (!child || !gtk_widget_get_child_visible(vertical)) return;
  GtkAllocation content, bar; GtkBorder border={0};
  gtk_widget_get_allocation(child,&content);
  if (GTK_IS_SCROLLABLE(child)) gtk_scrollable_get_border(GTK_SCROLLABLE(child),&border);
  gtk_widget_get_allocation(vertical,&bar);
  /* GTK4.18's non-overlay TOP_RIGHT path drops the content's X origin when
   * allocating scrollbars. Keep its content layout and repair that offset. */
  int left=content.x+border.left-bar.width;
  if (bar.x!=left) {bar.x=left;gtk_widget_size_allocate(vertical,&bar,-1);}
  if (gtk_widget_get_child_visible(horizontal)) {
    gtk_widget_get_allocation(horizontal,&bar);
    if (bar.x!=content.x+border.left) {bar.x=content.x+border.left;gtk_widget_size_allocate(horizontal,&bar,-1);}
  }
}

static void scale_changed(GObject *surface,GParamSpec *property,gpointer data)
{
  NativeBar *bar=data;if(bar->widget) gtk_widget_queue_draw(bar->widget);
}
static void watch_surface(NativeBar *bar)
{
  GtkNative *native=gtk_widget_get_native(bar->widget);
  GdkSurface *surface=native?gtk_native_get_surface(native):NULL;
  if(bar->surface==surface) return;
  if(bar->surface) {g_signal_handler_disconnect(bar->surface,bar->scale_handler);g_clear_object(&bar->surface);}
  if(surface) {
    bar->surface=g_object_ref(surface);
    /* A fractional scale change can leave GTK's integer scale-factor intact.
     * Our native bitmap must be regenerated at the new physical density. */
    bar->scale_handler=g_signal_connect(surface,"notify::scale",G_CALLBACK(scale_changed),bar);
  }
}
static void snapshot(GtkWidget *widget, GtkSnapshot *snapshot)
{
  NativeBar *bar = g_object_get_data(G_OBJECT(widget), "nextspace-native-scroller");
  if (!bar) { original_snapshot(widget, snapshot); return; }
  sync_bar(bar);
  GtkNative *native = gtk_widget_get_native(widget);
  GdkSurface *surface = native ? gtk_native_get_surface(native) : NULL;
  double scale = surface ? gdk_surface_get_scale(surface) : gtk_widget_get_scale_factor(widget);
  NXSBitmap bitmap = nxs_scroller_draw(bar->native, scale);
  if (!bitmap.pixels) return;
  graphene_rect_t bounds = GRAPHENE_RECT_INIT(0, 0, gtk_widget_get_width(widget), gtk_widget_get_height(widget));
  cairo_t *cr = gtk_snapshot_append_cairo(snapshot, &bounds);
  cairo_surface_t *image = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, bitmap.width, bitmap.height);
  for (int y=0; y<bitmap.height; y++) memcpy(cairo_image_surface_get_data(image)+y*cairo_image_surface_get_stride(image),
    bitmap.pixels+y*bitmap.stride, bitmap.stride);
  cairo_surface_mark_dirty(image);
  cairo_scale(cr, 1/scale, 1/scale);
  cairo_set_source_surface(cr, image, 0, 0); cairo_paint(cr);
  cairo_surface_destroy(image); cairo_destroy(cr);
}
static gboolean input(GtkEventControllerLegacy *controller, GdkEvent *event, gpointer data)
{
  NativeBar *bar = data;
  GdkEventType type = gdk_event_get_event_type(event);
  double x, y;
  if (!gdk_event_get_position(event, &x, &y)) return FALSE;
  GtkNative *native = gtk_widget_get_native(bar->widget);
  if (!native) return FALSE;
  double tx, ty;
  gtk_native_get_surface_transform(native, &tx, &ty);
  graphene_point_t source = GRAPHENE_POINT_INIT(x - tx, y - ty), destination;
  if (!gtk_widget_compute_point(GTK_WIDGET(native), bar->widget, &source, &destination)) return FALSE;
  guint button = (type == GDK_BUTTON_PRESS || type == GDK_BUTTON_RELEASE) ?
    gdk_button_event_get_button(event) : 0;
  return scroller_input(bar, type, button, destination.x, destination.y,
                         gdk_event_get_modifier_state(event));
}
void nextspace_gtk_attach_editing(GtkWidget *);
void nextspace_gtk_attach_entry_frame(GtkWidget *);
void nextspace_gtk_attach_list_rows(GtkWidget *);
gboolean nextspace_gtk_attach_path_button(GtkWidget *);
void nextspace_gtk4_attach_entry_content(GtkWidget *);
void nextspace_gtk4_attach_menu(GtkWidget *);
void nextspace_gtk4_attach_decoration(GtkWidget *);
void nextspace_gtk4_decorations_init(void);
void nextspace_gtk4_observe_window(GtkWindow *);

static gboolean preserve_amberol_playback;

void nextspace_gtk4_preserve_amberol_playback(void)
{ preserve_amberol_playback = TRUE; }

static void apply_playback_style(GtkWidget *widget)
{
  if (!preserve_amberol_playback) return;
  GType playback = g_type_from_name("AmberolPlaybackControl");
  if (playback && (GTK_IS_BUTTON(widget) || GTK_IS_SCALE(widget) || GTK_IS_IMAGE(widget)) &&
      gtk_widget_get_ancestor(widget, playback))
    gtk_widget_add_css_class(widget, "nextspace-original-style");
  if (!GTK_IS_WINDOW(widget)) return;
  GdkDisplay *display = gtk_widget_get_display(widget);
  if (g_object_get_data(G_OBJECT(display), "nextspace-theme-overlay")) return;
  GtkCssProvider *provider = gtk_css_provider_new();
  gtk_css_provider_load_named(provider, "OneStepBack", NULL);
  gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(provider),
                                             GTK_STYLE_PROVIDER_PRIORITY_THEME + 1);
  g_object_unref(provider);
  g_object_set_data(G_OBJECT(display), "nextspace-theme-overlay", GINT_TO_POINTER(1));
}

static gboolean mapped(GSignalInvocationHint *hint, guint count, const GValue *values, gpointer unused)
{
  GtkWidget *widget = g_value_get_object(values);
  apply_playback_style(widget);
  nextspace_gtk4_attach_decoration(widget);
  if (GTK_IS_WINDOW(widget)) nextspace_gtk4_observe_window(GTK_WINDOW(widget));
  nextspace_gtk_attach_entry_frame(widget);
  nextspace_gtk4_attach_entry_content(widget);
  nextspace_gtk_attach_path_button(widget);
  nextspace_gtk_attach_list_rows(widget);
  nextspace_gtk_attach_editing(widget);
  nextspace_gtk4_attach_menu(widget);
  if (g_strcmp0(g_getenv("NEXTSPACE_SCROLLBARS"), "off") == 0 ||
      g_object_get_data(G_OBJECT(widget), "nextspace-original-control"))
    return TRUE;
  GdkDisplay *display=gtk_widget_get_display(widget);
  if(!g_object_get_data(G_OBJECT(display),"nextspace-scroller-css")) {
    GtkCssProvider *css=gtk_css_provider_new();
    /* The hidden range still contributes CSS insets to GTK's measurement. */
    gtk_css_provider_load_from_string(css,
      "scrollbar.nextspace-native-scroller,"
      "scrollbar.nextspace-native-scroller > range,"
      "scrollbar.nextspace-native-scroller > range > trough,"
      "scrollbar.nextspace-native-scroller > range > trough > slider {"
      " min-width: 0; min-height: 0; padding: 0; margin: 0; border: 0; background: none; }");
    gtk_style_context_add_provider_for_display(display,GTK_STYLE_PROVIDER(css),GTK_STYLE_PROVIDER_PRIORITY_USER);
    g_object_unref(css);g_object_set_data(G_OBJECT(display),"nextspace-scroller-css",GINT_TO_POINTER(1));
  }
  if (GTK_IS_SCROLLED_WINDOW(widget)) attach_placement(widget);
  if (GTK_IS_SCROLLBAR(widget) && !g_object_get_data(G_OBJECT(widget), "nextspace-native-scroller")) {
    NativeBar *bar = attach_scroller(widget);
    if (!bar) return TRUE;
    /* Keep GTK's adjustment and accessible range; replace its child drawing
     * and input with the real NSScroller. No replacement scrollbar class. */
    GtkWidget *range = gtk_widget_get_first_child(widget);
    if (range) gtk_widget_set_child_visible(range, FALSE);
    gtk_widget_add_css_class(widget, "nextspace-native-scroller");
    GtkEventController *events = gtk_event_controller_legacy_new();
    gtk_event_controller_set_propagation_phase(events, GTK_PHASE_CAPTURE);
    g_signal_connect(events, "event", G_CALLBACK(input), bar);
    gtk_widget_add_controller(widget, events);
  }
  if(GTK_IS_SCROLLBAR(widget)) {
    NativeBar *bar=g_object_get_data(G_OBJECT(widget),"nextspace-native-scroller");
    if(bar) watch_surface(bar);
  }
  return TRUE;
}
static void visit(GtkWidget *widget)
{
  GValue value=G_VALUE_INIT;g_value_init(&value,G_TYPE_OBJECT);g_value_set_object(&value,widget);
  mapped(NULL,1,&value,NULL);g_value_unset(&value);
  for(GtkWidget *child=gtk_widget_get_first_child(widget);child;child=gtk_widget_get_next_sibling(child)) visit(child);
}

void nextspace_gtk4_scrollbars_init(void)
{
  static gboolean initialized;
  if (initialized) return;
  initialized = TRUE;
  if (g_strcmp0(g_getenv("NEXTSPACE_SCROLLBARS"), "off") != 0) {
    GtkWidgetClass *klass = g_type_class_ref(GTK_TYPE_SCROLLBAR);
    original_snapshot = klass->snapshot; klass->snapshot = snapshot;
    GtkWidgetClass *scrolled=g_type_class_ref(GTK_TYPE_SCROLLED_WINDOW);
    original_allocate=scrolled->size_allocate;scrolled->size_allocate=allocate;
  }
  nextspace_gtk4_decorations_init();
  g_signal_add_emission_hook(g_signal_lookup("map", GTK_TYPE_WIDGET), 0, mapped, NULL, NULL);
  /* Late-loaded language bindings may have mapped their initial widgets. */
  GListModel *windows=gtk_window_get_toplevels();
  for(guint i=0;i<g_list_model_get_n_items(windows);i++) {
    GtkWidget *window=g_list_model_get_item(windows,i);visit(window);g_object_unref(window);
  }
}
