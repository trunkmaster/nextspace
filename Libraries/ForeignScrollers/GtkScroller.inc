/* Share GtkAdjustment binding and NSScroller tracking across GTK3 and GTK4.
 * Each adapter supplies its own drawing and GDK event coordinates.
 * GPL-2.0-or-later. */
typedef struct {
  GtkWidget *widget;
  GtkAdjustment *adjustment;
  NXSScroller *native;
  guint source;
  gboolean tracking, moved, released;
  double down_x, down_y, last_x, last_y;
  unsigned down_modifiers, last_modifiers;
#if GTK_MAJOR_VERSION >= 4
  GdkSurface *surface;
  gulong scale_handler;
#endif
} NativeBar;

static unsigned scroller_modifiers(guint state)
{
#if GTK_MAJOR_VERSION >= 4
  const guint alt = GDK_ALT_MASK;
#else
  const guint alt = GDK_MOD1_MASK;
#endif
  return ((state & alt) ? NXS_ALT : 0) | ((state & GDK_SHIFT_MASK) ? NXS_SHIFT : 0) |
    ((state & GDK_CONTROL_MASK) ? NXS_CONTROL : 0) | ((state & GDK_SUPER_MASK) ? NXS_SUPER : 0);
}

static gboolean scroller_horizontal(GtkWidget *widget)
{
  return gtk_orientable_get_orientation(GTK_ORIENTABLE(widget)) == GTK_ORIENTATION_HORIZONTAL;
}

static void sync_bar(NativeBar *bar)
{
  GtkWidget *widget = bar->widget;
  GtkAdjustment *a = bar->adjustment;
#if GTK_MAJOR_VERSION >= 4
  int length = scroller_horizontal(widget) ? gtk_widget_get_width(widget) : gtk_widget_get_height(widget);
#else
  int length = scroller_horizontal(widget) ? gtk_widget_get_allocated_width(widget) : gtk_widget_get_allocated_height(widget);
#endif
  nxs_scroller_sync(bar->native, length,
    gtk_adjustment_get_lower(a), gtk_adjustment_get_upper(a), gtk_adjustment_get_page_size(a),
    gtk_adjustment_get_step_increment(a), gtk_adjustment_get_page_increment(a),
    gtk_adjustment_get_value(a), gtk_widget_is_sensitive(widget));
}

static void scroller_value(void *context, double value)
{
  NativeBar *bar = context;
  if (!bar->widget) return;
  g_autoptr(GtkAdjustment) adjustment = g_object_ref(bar->adjustment);
  gtk_adjustment_set_value(adjustment, value);
  if (bar->widget) gtk_widget_queue_draw(bar->widget);
}

static void scroller_pump(void *context)
{
  NativeBar *bar = context;
  if (bar->moved) {
    bar->moved = FALSE;
    nxs_scroller_send(bar->native, NXS_MOVE, bar->last_x, bar->last_y, bar->last_modifiers);
  }
  if (bar->released) {
    bar->released = FALSE;
    nxs_scroller_send(bar->native, NXS_RELEASE, bar->last_x, bar->last_y, bar->last_modifiers);
  }
  /* Give AppKit tracking a turn even when the GTK main context stays busy. */
  for (int i = 0; i < 16 && g_main_context_pending(NULL); i++)
    g_main_context_iteration(NULL, FALSE);
}

static void adjustment_changed(GtkAdjustment *adjustment, gpointer data)
{
  NativeBar *bar = data;
  if (bar->widget) gtk_widget_queue_draw(bar->widget);
}

static void clear_adjustment(NativeBar *bar)
{
  if (!bar->adjustment) return;
  g_signal_handlers_disconnect_by_data(bar->adjustment, bar);
  g_clear_object(&bar->adjustment);
}

static void bind_adjustment(GObject *object, GParamSpec *property, gpointer data)
{
  NativeBar *bar = data;
  clear_adjustment(bar);
#if GTK_MAJOR_VERSION >= 4
  GtkAdjustment *adjustment = gtk_scrollbar_get_adjustment(GTK_SCROLLBAR(object));
#else
  GtkAdjustment *adjustment = gtk_range_get_adjustment(GTK_RANGE(object));
#endif
  bar->adjustment = g_object_ref(adjustment);
  g_signal_connect(adjustment, "changed", G_CALLBACK(adjustment_changed), bar);
  g_signal_connect(adjustment, "value-changed", G_CALLBACK(adjustment_changed), bar);
  gtk_widget_queue_draw(bar->widget);
}

static void destroy_bar(NativeBar *bar)
{
  nxs_scroller_destroy(bar->native);
  g_free(bar);
}

static void free_bar(gpointer data)
{
  NativeBar *bar = data;
  bar->widget = NULL;
#if GTK_MAJOR_VERSION >= 4
  if (bar->surface) {
    g_signal_handler_disconnect(bar->surface, bar->scale_handler);
    g_clear_object(&bar->surface);
  }
#endif
  if (bar->source) g_source_remove(bar->source);
  clear_adjustment(bar);
  if (bar->tracking) nxs_scroller_send(bar->native, NXS_RELEASE, 0, 0, 0);
  else destroy_bar(bar);
}

static gboolean begin_tracking(gpointer data)
{
  NativeBar *bar = data;
  bar->source = 0;
  bar->tracking = TRUE;
  sync_bar(bar);
  nxs_scroller_track(bar->native, bar->down_x, bar->down_y, bar->down_modifiers);
  if (bar->widget) {
#if GTK_MAJOR_VERSION < 4
    gtk_grab_remove(bar->widget);
#endif
    if (bar->widget) gtk_widget_queue_draw(bar->widget);
  }
  bar->tracking = FALSE;
  if (!bar->widget) destroy_bar(bar);
  return G_SOURCE_REMOVE;
}

static void unmapped(GtkWidget *widget, gpointer data)
{
  NativeBar *bar = data;
  if (bar->source) {
    g_source_remove(bar->source);
    bar->source = 0;
  }
  nxs_scroller_send(bar->native, NXS_RELEASE, 0, 0, 0);
#if GTK_MAJOR_VERSION < 4
  gtk_grab_remove(widget);
#endif
}

static gboolean scroller_input(NativeBar *bar, GdkEventType type, guint button,
                               double x, double y, guint state)
{
  const unsigned flags = scroller_modifiers(state);
  if (bar->source || bar->tracking) {
    if (type != GDK_MOTION_NOTIFY && !(type == GDK_BUTTON_RELEASE && button == GDK_BUTTON_PRIMARY))
      return FALSE;
    if (bar->source) {
      if (!bar->released) {
        bar->last_x = x;
        bar->last_y = y;
        bar->last_modifiers = flags;
        if (type == GDK_BUTTON_RELEASE) bar->released = TRUE;
        else bar->moved = TRUE;
      }
    } else {
      nxs_scroller_send(bar->native, type == GDK_BUTTON_RELEASE ? NXS_RELEASE : NXS_MOVE, x, y, flags);
    }
    return TRUE;
  }
  if (type != GDK_BUTTON_PRESS || button != GDK_BUTTON_PRIMARY) return FALSE;
  /* Let GDK finish input dispatch before entering AppKit's tracking loop. */
  bar->down_x = x;
  bar->down_y = y;
  bar->down_modifiers = flags;
  bar->moved = bar->released = FALSE;
  bar->source = g_idle_add(begin_tracking, bar);
#if GTK_MAJOR_VERSION < 4
  gtk_grab_add(bar->widget);
#endif
  return TRUE;
}

static NativeBar *attach_scroller(GtkWidget *widget)
{
  NativeBar *bar = g_new0(NativeBar, 1);
  bar->widget = widget;
  gboolean horizontal = scroller_horizontal(widget);
  bar->native = nxs_scroller_create(horizontal, scroller_value, scroller_pump, bar);
  if (!bar->native) {
    g_free(bar);
    return NULL;
  }
  g_object_set_data_full(G_OBJECT(widget), "nextspace-native-scroller", bar, free_bar);
  bind_adjustment(G_OBJECT(widget), NULL, bar);
  g_signal_connect(widget, "notify::adjustment", G_CALLBACK(bind_adjustment), bar);
  g_signal_connect(widget, "unmap", G_CALLBACK(unmapped), bar);
  int width = (int)lround(nxs_scroller_width());
  gtk_widget_set_size_request(widget, horizontal ? -1 : width, horizontal ? width : -1);
  return bar;
}

static void placement(GtkScrolledWindow *window)
{
  GtkCornerType corner = gtk_widget_get_direction(GTK_WIDGET(window)) == GTK_TEXT_DIR_RTL ?
    GTK_CORNER_TOP_LEFT : GTK_CORNER_TOP_RIGHT;
  if (gtk_scrolled_window_get_placement(window) != corner) gtk_scrolled_window_set_placement(window, corner);
  if (gtk_scrolled_window_get_overlay_scrolling(window)) gtk_scrolled_window_set_overlay_scrolling(window, FALSE);
}

static void placement_changed(GObject *object, GParamSpec *property, gpointer data)
{
  placement(GTK_SCROLLED_WINDOW(object));
}

static void direction_changed(GtkWidget *widget, GtkTextDirection previous, gpointer data)
{
  placement(GTK_SCROLLED_WINDOW(widget));
}

static void attach_placement(GtkWidget *widget)
{
  placement(GTK_SCROLLED_WINDOW(widget));
  if (g_object_get_data(G_OBJECT(widget), "nextspace-scroller-placement")) return;
  g_object_set_data(G_OBJECT(widget), "nextspace-scroller-placement", GINT_TO_POINTER(1));
  g_signal_connect(widget, "notify::window-placement", G_CALLBACK(placement_changed), NULL);
  g_signal_connect(widget, "notify::overlay-scrolling", G_CALLBACK(placement_changed), NULL);
  g_signal_connect(widget, "direction-changed", G_CALLBACK(direction_changed), NULL);
}
