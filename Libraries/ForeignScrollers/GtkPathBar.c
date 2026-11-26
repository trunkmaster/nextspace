/* GNUstep path components inside GTK's standard file chooser.
 * GTK owns the directory, accessibility objects and input. GPL-2.0-or-later. */
#include "../NativeUI/NativeUI.h"
#include <gtk/gtk.h>
#include <math.h>

#define PATH_CONTROL "nextspace-path-control"

static GtkWidget *button_child(GtkWidget *button)
{
#if GTK_MAJOR_VERSION >= 4
  return gtk_button_get_child(GTK_BUTTON(button));
#else
  return gtk_bin_get_child(GTK_BIN(button));
#endif
}

static GtkLabel *directory_label(GtkWidget *button)
{
  GtkWidget *child=button_child(button);
  if (GTK_IS_LABEL(child)) return GTK_LABEL(child);
  if (!GTK_IS_BOX(child)) return NULL;
#if GTK_MAJOR_VERSION >= 4
  for (GtkWidget *item=gtk_widget_get_first_child(child);item;item=gtk_widget_get_next_sibling(item))
    if (GTK_IS_LABEL(item)) return GTK_LABEL(item);
#else
  g_autoptr(GList) children=gtk_container_get_children(GTK_CONTAINER(child));
  for (GList *item=children;item;item=item->next)
    if (GTK_IS_LABEL(item->data)) return GTK_LABEL(item->data);
#endif
  return NULL;
}

static gboolean last_component(GtkWidget *button)
{
#if GTK_MAJOR_VERSION >= 4
  for (GtkWidget *s=gtk_widget_get_next_sibling(button);s;s=gtk_widget_get_next_sibling(s))
    if (GTK_IS_TOGGLE_BUTTON(s) && gtk_widget_get_visible(s) && gtk_widget_get_child_visible(s)) return FALSE;
#else
  GtkAllocation here,there;
  gtk_widget_get_allocation(button,&here);
  g_autoptr(GList) children=gtk_container_get_children(GTK_CONTAINER(gtk_widget_get_parent(button)));
  for (GList *item=children;item;item=item->next) {
    GtkWidget *s=item->data;
    if (s==button || !GTK_IS_TOGGLE_BUTTON(s) || !gtk_widget_get_child_visible(s)) continue;
    gtk_widget_get_allocation(s,&there);
    if (there.x>here.x) return FALSE;
  }
#endif
  return TRUE;
}

static gboolean configure(GtkWidget *button,NXSControl *native,int width,int height)
{
  GtkLabel *label=directory_label(button);
  if (!label && !GTK_IS_IMAGE(button_child(button))) return FALSE;
  NXSControlConfig cfg={.size=sizeof(cfg),.width=width,.height=height,
    .title=label?gtk_label_get_text(label):"/",.image_name=label?"common_Folder":"common_Root_PC",
    .enabled=gtk_widget_is_sensitive(button),.state=gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(button)),
    .press=(gtk_widget_get_state_flags(button)&GTK_STATE_FLAG_ACTIVE)?NXS_PRESS_HELD:NXS_PRESS_RELEASED};
  if (last_component(button)) cfg.flags|=NXS_CONTROL_PATH_LAST;
  if (gtk_widget_has_visible_focus(button)) cfg.flags|=NXS_CONTROL_PATH_FOCUS;
  return nxs_control_sync(native,&cfg);
}

static void measure(GtkWidget *button)
{
  NXSControl *native=g_object_get_data(G_OBJECT(button),PATH_CONTROL);
  if (native && configure(button,native,100,22)) {
    NXSSize size=nxs_control_size(native);
    gtk_widget_set_size_request(button,(int)ceil(size.width),(int)ceil(size.height));
  }
}

static void release_control(gpointer data) { nxs_control_destroy(data); }

#if GTK_MAJOR_VERSION >= 4
static void (*original_snapshot)(GtkWidget *,GtkSnapshot *);

static void watch_scale(GtkWidget *button)
{
  GSignalGroup *signals=g_object_get_data(G_OBJECT(button),"nextspace-path-scale");
  if (!signals) {
    signals=g_signal_group_new(GDK_TYPE_SURFACE);
    g_signal_group_connect_object(signals,"notify::scale",G_CALLBACK(gtk_widget_queue_draw),
                                  button,G_CONNECT_SWAPPED);
    g_object_set_data_full(G_OBJECT(button),"nextspace-path-scale",signals,g_object_unref);
  }
  GtkNative *native=gtk_widget_get_native(button);
  g_signal_group_set_target(signals,native?gtk_native_get_surface(native):NULL);
}

static void redraw_path_state(GtkWidget *button,GtkStateFlags previous,gpointer data)
{
  /* Removing GTK's own bezel makes checked and released CSS styles
   * identical. Its render-node cache still needs to see the native change. */
  gtk_widget_queue_draw(button);
}

static void snapshot(GtkWidget *button,GtkSnapshot *scene)
{
  NXSControl *native=g_object_get_data(G_OBJECT(button),PATH_CONTROL);
  int width=gtk_widget_get_width(button),height=MIN(22,gtk_widget_get_height(button));
  if (native && width>0 && height>0 && configure(button,native,width,height)) {
    GdkSurface *surface=gtk_native_get_surface(gtk_widget_get_native(button));
    double scale=surface?gdk_surface_get_scale(surface):gtk_widget_get_scale_factor(button);
    NXSBitmap image=nxs_control_draw(native,scale);
    if (image.pixels) {
      g_autoptr(GBytes) bytes=g_bytes_new(image.pixels,(gsize)image.stride*image.height);
      g_autoptr(GdkTexture) texture=gdk_memory_texture_new(image.width,image.height,GDK_MEMORY_DEFAULT,bytes,image.stride);
      graphene_rect_t rect=GRAPHENE_RECT_INIT(0,(gtk_widget_get_height(button)-height)/2,width,height);
      gtk_snapshot_append_texture(scene,texture,&rect);
      return;
    }
  }
  original_snapshot(button,scene);
}
#else
static gboolean draw(GtkWidget *button,cairo_t *cr,NXSControl *native)
{
  int width=gtk_widget_get_allocated_width(button),allocated=gtk_widget_get_allocated_height(button);
  int height=MIN(22,allocated);
  if (!configure(button,native,width,height)) return FALSE;
  /* The Wayland Cairo target carries the real output scale, including 125%. */
  double sx,sy;
  cairo_surface_get_device_scale(cairo_get_target(cr),&sx,&sy);
  NXSBitmap image=nxs_control_draw(native,sx);
  if (!image.pixels) return FALSE;
  cairo_surface_t *surface=cairo_image_surface_create_for_data((unsigned char *)image.pixels,
      CAIRO_FORMAT_ARGB32,image.width,image.height,image.stride);
  cairo_surface_set_device_scale(surface,sx,sx);
  cairo_set_source_surface(cr,surface,0,(allocated-height)/2);
  cairo_paint(cr);
  cairo_surface_destroy(surface);
  return TRUE;
}

static gboolean draw_overflow(GtkWidget *button,cairo_t *cr,gpointer unused)
{
  /* Insensitive sliders have no hidden components in their direction. Keep
   * GTK's allocation and held-button scrolling when overflow is present. */
  return !gtk_widget_is_sensitive(button);
}
#endif

gboolean nextspace_gtk_attach_path_button(GtkWidget *button)
{
  if (!GTK_IS_BUTTON(button) || gtk_widget_get_direction(button)==GTK_TEXT_DIR_RTL ||
      g_object_get_data(G_OBJECT(button),"nextspace-original-control") ||
      !g_strcmp0(g_getenv("NEXTSPACE_NATIVE_CONTROLS"),"off")) return FALSE;
  GType type=g_type_from_name("GtkPathBar");
  if (!type || !gtk_widget_get_ancestor(button,type)) return FALSE;
  if (g_object_get_data(G_OBJECT(button),PATH_CONTROL)) {
#if GTK_MAJOR_VERSION >= 4
    watch_scale(button);
#endif
    return TRUE;
  }
#if GTK_MAJOR_VERSION < 4
  if (!G_TYPE_CHECK_INSTANCE_TYPE(gtk_widget_get_parent(button),type)) return FALSE;
  if (!GTK_IS_TOGGLE_BUTTON(button)) {
    if (!g_object_get_data(G_OBJECT(button),"nextspace-path-overflow")) {
      g_signal_connect(button,"draw",G_CALLBACK(draw_overflow),NULL);
      g_object_set_data(G_OBJECT(button),"nextspace-path-overflow",GINT_TO_POINTER(1));
    }
    return FALSE;
  }
#endif
  if (G_OBJECT_TYPE(button)!=GTK_TYPE_TOGGLE_BUTTON) return FALSE;
  NXSControl *native=nxs_control_create(NXS_PATH_COMPONENT,NULL,NULL,NULL);
  if (!native) return FALSE;
  g_object_set_data_full(G_OBJECT(button),PATH_CONTROL,native,release_control);
  GtkLabel *label=directory_label(button);
  if (label) g_signal_connect_object(label,"notify::label",G_CALLBACK(measure),button,G_CONNECT_SWAPPED);
  measure(button);
#if GTK_MAJOR_VERSION >= 4
  GtkWidgetClass *klass=GTK_WIDGET_GET_CLASS(button);
  if (!original_snapshot) { original_snapshot=klass->snapshot; klass->snapshot=snapshot; }
  /* The GTK4 style layer paints its box before the widget snapshot. */
  static GtkCssProvider *provider;
  if (!provider) {
    provider=gtk_css_provider_new();
    gtk_css_provider_load_from_string(provider,"button.nextspace-path-component { background:none; box-shadow:none; border:0; outline:0; padding:0; margin:0; }");
  }
  gtk_widget_add_css_class(button,"nextspace-path-component");
  gtk_style_context_add_provider(gtk_widget_get_style_context(button),GTK_STYLE_PROVIDER(provider),
                                 GTK_STYLE_PROVIDER_PRIORITY_USER+1);
  g_signal_connect(button,"state-flags-changed",G_CALLBACK(redraw_path_state),NULL);
  watch_scale(button);
#else
  g_signal_connect(button,"draw",G_CALLBACK(draw),native);
#endif
  return TRUE;
}
