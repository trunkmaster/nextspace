/* Draw the editable content of ordinary GTK4 fields with GNUstep.
 * GTK retains the delegate, its input method, accessibility and signals.
 * GPL-2.0-or-later. */
#include "GtkEntryModel.h"
#include <math.h>

typedef struct {
  NXSControl *native;
  int kind;
  gboolean composing;
  gboolean painting_parent;
  GdkSurface *surface;
  gulong scale_changed;
} EntryContent;

static void (*toolkit_snapshot)(GtkWidget *,GtkSnapshot *);
static void (*toolkit_entry_snapshot)(GtkWidget *,GtkSnapshot *);

static void free_content(gpointer data)
{
  EntryContent *content=data;
  if (content->surface) {
    g_signal_handler_disconnect(content->surface,content->scale_changed);
    g_object_unref(content->surface);
  }
  if (content->native) nxs_control_destroy(content->native);
  g_free(content);
}

static gboolean standard_field(GtkWidget *entry)
{
  return GTK_IS_ENTRY(entry) || GTK_IS_SEARCH_ENTRY(entry) || GTK_IS_PASSWORD_ENTRY(entry);
}

static gboolean supported(GtkWidget *entry,GtkText *text,EntryContent *content)
{
  if (nextspace_gtk4_entry_delegate(entry)!=GTK_WIDGET(text) ||
      content->composing || gtk_text_get_attributes(text) || gtk_text_get_overwrite_mode(text) ||
      (!gtk_text_get_visibility(text) && !gtk_text_get_invisible_char(text)) ||
      g_object_get_data(G_OBJECT(entry),"nextspace-original-control")) return FALSE;
  if (GTK_IS_ENTRY(entry)) {
    GtkEntry *field=GTK_ENTRY(entry);
    if (gtk_entry_get_icon_storage_type(field,GTK_ENTRY_ICON_PRIMARY)!=GTK_IMAGE_EMPTY ||
        gtk_entry_get_icon_storage_type(field,GTK_ENTRY_ICON_SECONDARY)!=GTK_IMAGE_EMPTY ||
        gtk_entry_get_progress_fraction(field)>0) return FALSE;
  }
  if (GTK_IS_PASSWORD_ENTRY(entry) &&
      gtk_password_entry_get_show_peek_icon(GTK_PASSWORD_ENTRY(entry))) return FALSE;
  return TRUE;
}

static void update_parent_frame(GtkWidget *text)
{
  GtkWidget *entry=gtk_widget_get_parent(text);
  if (!GTK_IS_ENTRY(entry) || !g_object_get_data(G_OBJECT(entry),"nextspace-parent-snapshot")) return;
  EntryContent *content=g_object_get_data(G_OBJECT(text),"nextspace-entry-content");
  gboolean standalone=content && supported(entry,GTK_TEXT(text),content);
  float alignment=gtk_editable_get_alignment(GTK_EDITABLE(entry));
  standalone=standalone && (alignment==0 || alignment==.5f || alignment==1);
  for (GtkWidget *child=gtk_widget_get_first_child(entry);standalone && child;child=gtk_widget_get_next_sibling(child))
    if (child!=text && gtk_widget_get_mapped(child)) standalone=FALSE;
  if (standalone) gtk_widget_add_css_class(entry,"nextspace-native-parent");
  else gtk_widget_remove_css_class(entry,"nextspace-native-parent");
}

static gboolean snapshot_content(GtkWidget *widget,GtkWidget *target,GtkSnapshot *snapshot,EntryContent *content)
{
  GtkWidget *entry=gtk_widget_get_parent(widget);
  if (!entry || !supported(entry,GTK_TEXT(widget),content)) return FALSE;
  /* Composite editables lay out their own accessories. Their outer bezel
   * comes from the shared frame provider, and text stays in its allocation. */
  gboolean composite=!standard_field(entry);
  if (composite && !gtk_widget_has_css_class(entry,"nextspace-entry-frame")) return FALSE;
  GtkWidget *field=composite?widget:entry;
  GtkEditable *editable=GTK_EDITABLE(entry);
  gboolean rtl=gtk_widget_get_direction(entry)==GTK_TEXT_DIR_RTL;
  float alignment=gtk_editable_get_alignment(editable);
  if (rtl) alignment=1-alignment;
  if (alignment!=0 && alignment!=.5f && alignment!=1) return FALSE;
  gboolean secure=!gtk_text_get_visibility(GTK_TEXT(widget));
  int kind=secure?NXS_PASSWORD:GTK_IS_SEARCH_ENTRY(entry)?NXS_SEARCHFIELD:NXS_TEXTFIELD;
  if (!content->native || content->kind!=kind) {
    NXSControl *native=nxs_control_create(kind,NULL,NULL,NULL);
    if (!native) return FALSE;
    if (content->native) nxs_control_destroy(content->native);
    content->native=native;
    content->kind=kind;
  }
  graphene_rect_t bounds,clip;
  if (!gtk_widget_compute_bounds(field,target,&bounds) ||
      !gtk_widget_compute_bounds(target,target,&clip) ||
      bounds.size.width<=0 || bounds.size.height<=0) return FALSE;
  NXSControlConfig config={.size=sizeof(config),.width=bounds.size.width,.height=bounds.size.height,
      .enabled=gtk_widget_is_sensitive(entry),.flags=NXS_CONTROL_EXTERNAL_SELECTION};
  if (rtl) config.flags|=NXS_CONTROL_TEXT_RTL;
  if (alignment==1) config.flags|=NXS_CONTROL_TEXT_RIGHT;
  if (alignment==.5f) config.flags|=NXS_CONTROL_TEXT_CENTER;
  if (composite || gtk_widget_has_css_class(entry,"flat")) config.flags|=NXS_CONTROL_TEXT_FRAMELESS;
  if (!nxs_control_sync(content->native,&config)) return FALSE;
  g_autofree char *mask=secure?g_strnfill(gtk_text_get_text_length(GTK_TEXT(widget)),'*'):NULL;
  if (!nextspace_gtk_sync_entry_text(content->native,editable,mask?mask:gtk_editable_get_text(editable),
          gtk_text_get_placeholder_text(GTK_TEXT(widget)),gtk_widget_has_focus(widget))) return FALSE;
  GtkNative *native=gtk_widget_get_native(widget);
  GdkSurface *surface=native?gtk_native_get_surface(native):NULL;
  if (content->surface!=surface) {
    if (content->surface)
      g_signal_handler_disconnect(content->surface,content->scale_changed);
    g_set_object(&content->surface,surface);
    if (surface)
      content->scale_changed=g_signal_connect_swapped(surface,"notify::scale",
          G_CALLBACK(gtk_widget_queue_draw),widget);
  }
  double scale=surface?gdk_surface_get_scale(surface):gtk_widget_get_scale_factor(widget);
  NXSPoint offset={0,0};
  graphene_rect_t allocation;
  NXSBitmap bitmap;
  if (surface && gtk_widget_compute_bounds(field,GTK_WIDGET(native),&allocation)) {
    double sx,sy;
    gtk_native_get_surface_transform(native,&sx,&sy);
    NXSPoint origin={allocation.origin.x-sx,allocation.origin.y-sy};
    bitmap=nxs_control_draw_placed(content->native,scale,origin,
        (NXSSize){gdk_surface_get_width(surface),gdk_surface_get_height(surface)},&offset);
    if (target==entry) {
      /* AppKit has already antialiased the edge on this device grid. */
      double left=floor(origin.x*scale),top=floor(origin.y*scale);
      clip=GRAPHENE_RECT_INIT(bounds.origin.x+left/scale-origin.x,
          bounds.origin.y+top/scale-origin.y,
          (ceil((origin.x+bounds.size.width)*scale)-left)/scale,
          (ceil((origin.y+bounds.size.height)*scale)-top)/scale);
    }
  } else bitmap=nxs_control_draw(content->native,scale);
  if (!bitmap.pixels) return FALSE;
  /* GTK retains render nodes after snapshot returns. The provider reuses its
   * bitmap on the next draw, so the texture must own its pixels. */
  g_autoptr(GBytes) pixels=g_bytes_new(bitmap.pixels,(gsize)bitmap.stride*bitmap.height);
  g_autoptr(GdkTexture) texture=gdk_memory_texture_new(bitmap.width,bitmap.height,
      GDK_MEMORY_DEFAULT,pixels,bitmap.stride);
  graphene_rect_t pixels_at=GRAPHENE_RECT_INIT(bounds.origin.x+offset.x,bounds.origin.y+offset.y,
      bitmap.width/scale,bitmap.height/scale);
  gtk_snapshot_push_clip(snapshot,&clip);
  gtk_snapshot_append_texture(snapshot,texture,&pixels_at);
  gtk_snapshot_pop(snapshot);
  return TRUE;
}

static void snapshot(GtkWidget *widget,GtkSnapshot *scene)
{
  EntryContent *content=g_object_get_data(G_OBJECT(widget),"nextspace-entry-content");
  if (!content || content->painting_parent || !snapshot_content(widget,widget,scene,content))
    toolkit_snapshot(widget,scene);
}

static void entry_snapshot(GtkWidget *entry,GtkSnapshot *scene)
{
  GtkWidget *text=GTK_WIDGET(gtk_editable_get_delegate(GTK_EDITABLE(entry)));
  EntryContent *content=text?g_object_get_data(G_OBJECT(text),"nextspace-entry-content"):NULL;
  if (content) {
    for (GtkWidget *child=gtk_widget_get_first_child(entry);child;child=gtk_widget_get_next_sibling(child))
      if (child!=text && gtk_widget_get_mapped(child)) {
        content=NULL;
        break;
      }
  }
  /* GtkText clips its snapshot to the editable area. Paint a standalone
   * field on its parent after GTK has updated its children's render nodes. */
  if (content) content->painting_parent=TRUE;
  toolkit_entry_snapshot(entry,scene);
  if (content) {
    content->painting_parent=FALSE;
    if (!snapshot_content(text,entry,scene,content))
      gtk_widget_remove_css_class(entry,"nextspace-native-parent");
  }
}

static void preedit(GtkText *text,const char *marked,EntryContent *content)
{
  content->composing=marked && *marked;
  update_parent_frame(GTK_WIDGET(text));
  gtk_widget_queue_draw(GTK_WIDGET(text));
}

void nextspace_gtk4_attach_entry_content(GtkWidget *widget)
{
  if (!GTK_IS_TEXT(widget) || g_object_get_data(G_OBJECT(widget),"nextspace-entry-content") ||
      g_strcmp0(g_getenv("NEXTSPACE_NATIVE_CONTROLS"),"off")==0) return;
  GtkWidget *entry=gtk_widget_get_parent(widget);
  if (nextspace_gtk4_entry_delegate(entry)!=widget ||
      g_object_get_data(G_OBJECT(entry),"nextspace-original-control")) return;
  GtkWidgetClass *klass=GTK_WIDGET_GET_CLASS(widget);
  if (!toolkit_snapshot) {
    GtkWidgetClass *base=g_type_class_ref(GTK_TYPE_TEXT);
    toolkit_snapshot=base->snapshot;
    base->snapshot=snapshot;
  }
  if (klass->snapshot!=snapshot) return;
  if (GTK_IS_ENTRY(entry)) {
    GtkWidgetClass *entry_class=GTK_WIDGET_GET_CLASS(entry);
    if (!toolkit_entry_snapshot) {
      GtkWidgetClass *base=g_type_class_ref(GTK_TYPE_ENTRY);
      toolkit_entry_snapshot=base->snapshot;
      base->snapshot=entry_snapshot;
    }
    if (entry_class->snapshot==toolkit_entry_snapshot) entry_class->snapshot=entry_snapshot;
  }
  EntryContent *content=g_new0(EntryContent,1);
  g_object_set_data_full(G_OBJECT(widget),"nextspace-entry-content",content,free_content);
  g_signal_connect(widget,"preedit-changed",G_CALLBACK(preedit),content);
  if (GTK_IS_ENTRY(entry) && GTK_WIDGET_GET_CLASS(entry)->snapshot==entry_snapshot) {
    g_object_set_data(G_OBJECT(entry),"nextspace-parent-snapshot",GINT_TO_POINTER(1));
    g_signal_connect_object(entry,"notify",G_CALLBACK(update_parent_frame),widget,G_CONNECT_SWAPPED);
    g_signal_connect_swapped(widget,"notify",G_CALLBACK(update_parent_frame),widget);
    update_parent_frame(widget);
  }
}
