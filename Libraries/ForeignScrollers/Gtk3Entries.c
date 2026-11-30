/* Render an application-owned GtkEntry with the GNUstep field and field editor.
 * GTK retains the buffer, input method, completion, clipboard and signals.
 * GPL-2.0-or-later. */
#include "GtkEntryModel.h"
#include <gtk/gtk.h>
#include <math.h>
#include "Gtk3Spin.inc"

void nextspace_gtk_attach_entry_frame(GtkWidget *widget);
void nextspace_gtk3_paint_entry_fallback(GtkWidget *widget,cairo_t *cr);

typedef struct {
  GdkWindow *window;
  GdkRectangle original,placed;
} EntryRegion;

typedef struct {
  NXSControl *native;
  int kind;
  SpinView *spin;
  gboolean composing, forwarding;
  GdkRectangle field;
  EntryRegion search[3];
} EntryView;

static void release_search_regions(EntryView *view)
{
  for (guint i=0;i<G_N_ELEMENTS(view->search);i++) {
    EntryRegion *region=&view->search[i];
    if (region->window && !gdk_window_is_destroyed(region->window)) {
      GdkRectangle current=window_bounds(region->window);
      if (gdk_rectangle_equal(&current,&region->placed))
        place_window(region->window,region->original);
    }
    g_clear_object(&region->window);
  }
}

static void free_view(gpointer data)
{
  EntryView *view=data;
  release_search_regions(view);
  if (view->spin) {
    release_spin_windows(view->spin);
    nxs_control_destroy(view->spin->control);
    g_free(view->spin);
  }
  nxs_control_destroy(view->native);
  g_free(view);
}

/* A GtkEntry dispatches icon events by GdkWindow identity. Use its real
 * input windows for the corresponding parts of the GNUstep search cell. */
static void place_search_regions(GtkEntry *entry,EntryView *view)
{
  GtkWidget *widget=GTK_WIDGET(entry);
  GtkAllocation allocation;
  gtk_widget_get_allocation(widget,&allocation);
  for (guint i=0;i<G_N_ELEMENTS(view->search);i++) {
    int part=NXS_SEARCH_BUTTON+i;
    GdkRectangle original;
    if (part==NXS_SEARCH_TEXT) gtk_entry_get_text_area(entry,&original);
    else gtk_entry_get_icon_area(entry,part==NXS_SEARCH_BUTTON?
                                 GTK_ENTRY_ICON_PRIMARY:GTK_ENTRY_ICON_SECONDARY,&original);
    if (!original.width || !original.height) continue;
    original.x+=allocation.x;
    original.y+=allocation.y;
    EntryRegion *region=&view->search[i];
    if (region->window && gdk_window_is_destroyed(region->window)) g_clear_object(&region->window);
    if (!region->window) {
      for (GList *it=gdk_window_peek_children(gtk_widget_get_window(widget));it;it=it->next) {
        GdkWindow *child=it->data;
        gpointer owner=NULL;
        gdk_window_get_user_data(child,&owner);
        if (owner!=widget || !gdk_window_is_input_only(child)) continue;
        GdkRectangle bounds=window_bounds(child);
        if (gdk_rectangle_equal(&bounds,&original)) {
          region->window=g_object_ref(child);
          break;
        }
      }
    }
    if (!region->window) continue;
    NXSRect rect=nxs_control_search_part(view->native,part);
    if (rect.width<1 || rect.height<1) continue;
    region->original=original;
    region->placed=(GdkRectangle){allocation.x+view->field.x+rect.x,
        allocation.y+view->field.y+rect.y,rect.width,rect.height};
    place_window(region->window,region->placed);
  }
}

static gboolean standard_icon(GtkEntry *entry,GtkEntryIconPosition position,const char *name)
{
  GtkImageType type=gtk_entry_get_icon_storage_type(entry,position);
  return type==GTK_IMAGE_EMPTY || (GTK_IS_SEARCH_ENTRY(entry) && type==GTK_IMAGE_ICON_NAME &&
         g_strcmp0(gtk_entry_get_icon_name(entry,position),name)==0);
}

static gboolean supported(GtkEntry *entry,EntryView *view)
{
  GtkWidget *widget=GTK_WIDGET(entry);
  float alignment=gtk_entry_get_alignment(entry);
  return !view->composing && !g_object_get_data(G_OBJECT(widget),"nextspace-original-control") &&
         (gtk_entry_get_visibility(entry) || gtk_entry_get_invisible_char(entry)!=0) &&
         (alignment==0 || alignment==0.5f || alignment==1) &&
         gtk_entry_get_progress_fraction(entry)==0 && !gtk_entry_get_attributes(entry) &&
         standard_icon(entry,GTK_ENTRY_ICON_PRIMARY,"edit-find-symbolic") &&
         standard_icon(entry,GTK_ENTRY_ICON_SECONDARY,"edit-clear-symbolic");
}

static int field_kind(GtkEntry *entry)
{
  if (!gtk_entry_get_visibility(entry)) return NXS_PASSWORD;
  return GTK_IS_SEARCH_ENTRY(entry)?NXS_SEARCHFIELD:NXS_TEXTFIELD;
}

static gboolean sync_entry(GtkEntry *entry,EntryView *view)
{
  GtkWidget *widget=GTK_WIDGET(entry);
  if (!supported(entry,view)) {
    release_spin_windows(view->spin);
    return FALSE;
  }
  int kind=field_kind(entry);
  if (kind!=view->kind) {
    NXSControl *replacement=nxs_control_create(kind,NULL,NULL,NULL);
    if (!replacement) return FALSE;
    nxs_control_destroy(view->native);
    view->native=replacement;
    view->kind=kind;
  }
  int width=gtk_widget_get_allocated_width(widget),height=gtk_widget_get_allocated_height(widget);
  int requested_height;
  gtk_widget_get_size_request(widget,NULL,&requested_height);
  int field_height=height;
  if (requested_height<0 && !gtk_widget_get_vexpand(widget)) {
    int preferred=(int)ceil(nxs_control_size(view->native).height);
    if (preferred>0) field_height=MIN(height,preferred);
  }
  view->field=(GdkRectangle){0,(height-field_height)/2,width,field_height};
  if (view->spin) {
    if (!layout_spin(entry,view->spin,&view->field)) {
      release_spin_windows(view->spin);
      return FALSE;
    }
    view->field.width=view->spin->face.x;
  }
  gboolean rtl=gtk_widget_get_direction(widget)==GTK_TEXT_DIR_RTL;
  float alignment=gtk_entry_get_alignment(entry);
  if (rtl) alignment=1-alignment;
  NXSControlConfig config={.size=sizeof(config),
                           .width=view->field.width,.height=view->field.height,.enabled=gtk_widget_is_sensitive(widget),
                           .flags=NXS_CONTROL_EXTERNAL_SELECTION};
  if (rtl) config.flags|=NXS_CONTROL_TEXT_RTL;
  if (alignment==1) config.flags|=NXS_CONTROL_TEXT_RIGHT;
  if (alignment==0.5f) config.flags|=NXS_CONTROL_TEXT_CENTER;
  if (!gtk_entry_get_has_frame(entry)) config.flags|=NXS_CONTROL_TEXT_FRAMELESS;
  if (!nxs_control_sync(view->native,&config)) return FALSE;
  GtkEditable *editable=GTK_EDITABLE(entry);
  /* The native secure editor needs only the number of displayed characters.
     The application remains the sole owner of the password string. */
  g_autofree char *masked=kind==NXS_PASSWORD?g_strnfill(gtk_entry_get_text_length(entry),'*'):NULL;
  const char *text=masked?masked:gtk_entry_get_text(entry);
  return nextspace_gtk_sync_entry_text(view->native,editable,text,gtk_entry_get_placeholder_text(entry),
                                       gtk_widget_has_focus(widget));
}

gboolean nextspace_gtk3_paint_field(GtkWidget *widget,NXSControl *control,cairo_t *cr,GdkRectangle face)
{
  GdkDrawingContext *drawing=gdk_cairo_get_drawing_context(cr);
  if (drawing && gdk_drawing_context_is_valid(drawing)) {
    GdkWindow *window=gdk_drawing_context_get_window(drawing);
    if (window && gdk_window_get_window_type(window)==GDK_WINDOW_TOPLEVEL &&
        !g_object_get_data(G_OBJECT(window),"nextspace-native-cairo-surface")) {
      g_object_set_data(G_OBJECT(window),"nextspace-native-cairo-surface",GINT_TO_POINTER(1));
      gtk_widget_queue_draw(widget);
    }
  }
  double scale,vertical;
  cairo_surface_get_device_scale(cairo_get_target(cr),&scale,&vertical);
  if (scale<=0 || scale!=vertical) scale=gtk_widget_get_scale_factor(widget);
  GtkWidget *top=gtk_widget_get_toplevel(widget);
  int x,y;
  NXSPoint offset={0,0};
  NXSBitmap bitmap;
  double left=face.x,top_edge=face.y,width=face.width,height=face.height;
  if (scale!=round(scale) && gtk_widget_translate_coordinates(widget,top,face.x,face.y,&x,&y)) {
    bitmap=nxs_control_draw_placed(control,scale,(NXSPoint){x,y},
        (NXSSize){gtk_widget_get_allocated_width(top),gtk_widget_get_allocated_height(top)},&offset);
    /* Preserve the edge pixels already painted by AppKit. Clipping at a
       fractional device coordinate applies antialiasing to them twice. */
    left+=(floor(x*scale)/scale-x);
    top_edge+=(floor(y*scale)/scale-y);
    width=(ceil((x+face.width)*scale)-floor(x*scale))/scale;
    height=(ceil((y+face.height)*scale)-floor(y*scale))/scale;
  } else bitmap=nxs_control_draw(control,scale);
  if (!bitmap.pixels) return FALSE;
  cairo_surface_t *image=cairo_image_surface_create_for_data((unsigned char *)bitmap.pixels,
      CAIRO_FORMAT_ARGB32,bitmap.width,bitmap.height,bitmap.stride);
  cairo_surface_set_device_scale(image,scale,scale);
  cairo_save(cr);
  cairo_rectangle(cr,left,top_edge,width,height);
  cairo_clip(cr);
  cairo_set_source_surface(cr,image,face.x+offset.x,face.y+offset.y);
  /* The bitmap already contains AppKit's antialiased device pixels. Avoid
     filtering them a second time at fractional widget origins. */
  cairo_pattern_set_filter(cairo_get_source(cr),CAIRO_FILTER_NEAREST);
  cairo_paint(cr);
  cairo_restore(cr);
  cairo_surface_destroy(image);
  return TRUE;
}

static gboolean draw(GtkEntry *entry,cairo_t *cr,gpointer unused)
{
  GtkWidget *widget=GTK_WIDGET(entry);
  EntryView *view=g_object_get_data(G_OBJECT(entry),"nextspace-native-entry");
  if (view) {
    if (sync_entry(entry,view) && nextspace_gtk3_paint_field(widget,view->native,cr,view->field) &&
        (!view->spin || nextspace_gtk3_paint_field(widget,view->spin->control,cr,view->spin->face))) {
      if (view->kind==NXS_SEARCHFIELD) place_search_regions(entry,view);
      else if (GTK_IS_SEARCH_ENTRY(entry)) release_search_regions(view);
      return TRUE;
    }
    if (GTK_IS_SEARCH_ENTRY(entry)) release_search_regions(view);
    release_spin_windows(view->spin);
  }
  /* Preserve GTK's text, icons and IME when the full native field cannot draw. */
  nextspace_gtk3_paint_entry_fallback(widget,cr);
  return FALSE;
}

static gboolean inside(NXSRect rect,double x,double y)
{
  return x>=rect.x && x<rect.x+rect.width && y>=rect.y && y<rect.y+rect.height;
}

/* Translate the native target to the same character in the GtkEntry layout.
 * GTK's original gestures retain mouse grabs, word selection and drag-and-drop. */
static gboolean translate_event(GtkWidget *widget,GdkEvent *event,EntryView *view)
{
  GtkEntry *entry=GTK_ENTRY(widget);
  if (view->spin && !view->forwarding && spin_arrow_event(widget,event,view->spin))
    return FALSE;
  if (GTK_IS_SEARCH_ENTRY(entry) && event->any.window &&
      (event->any.window==view->search[0].window || event->any.window==view->search[1].window))
    return FALSE;
  gboolean motion=event->type==GDK_MOTION_NOTIFY;
  if (view->forwarding || (motion ? !(event->motion.state&GDK_BUTTON1_MASK) :
      ((event->type!=GDK_BUTTON_PRESS && event->type!=GDK_2BUTTON_PRESS &&
        event->type!=GDK_3BUTTON_PRESS && event->type!=GDK_BUTTON_RELEASE) ||
       event->button.button!=GDK_BUTTON_PRIMARY)) || !supported(entry,view)) return FALSE;
  GtkWidget *top=gtk_widget_get_toplevel(widget);
  int wx,wy,ex,ey,tx,ty;
  if (!gtk_widget_translate_coordinates(widget,top,0,0,&wx,&wy) ||
      !gdk_window_get_origin(event->any.window,&ex,&ey) ||
      !gdk_window_get_origin(gtk_widget_get_window(top),&tx,&ty)) return FALSE;
  double x,y;
  if (!gdk_event_get_coords(event,&x,&y)) return FALSE;
  x+=ex-tx-wx;
  y+=ey-ty-wy;
  if (!gtk_widget_has_focus(widget) && gtk_widget_get_focus_on_click(widget))
    gtk_widget_grab_focus(widget);
  if (!sync_entry(entry,view)) return FALSE;
  y-=view->field.y;
  double target;
  if (GTK_IS_SEARCH_ENTRY(entry) && (inside(nxs_control_search_part(view->native,NXS_SEARCH_BUTTON),x,y) ||
                                    inside(nxs_control_search_part(view->native,NXS_SEARCH_CANCEL),x,y))) {
    GtkEntryIconPosition pos=inside(nxs_control_search_part(view->native,NXS_SEARCH_BUTTON),x,y)
        ? GTK_ENTRY_ICON_PRIMARY : GTK_ENTRY_ICON_SECONDARY;
    GdkRectangle area;
    gtk_entry_get_icon_area(entry,pos,&area);
    if (!area.width) return FALSE;
    target=area.x+area.width/2.;
  } else {
    guint64 position;
    if (!nxs_control_text_index_at_point(view->native,x,y,&position)) return FALSE;
    const char *text=gtk_entry_get_text(entry),*cursor=text;
    while (*cursor && position) {
      guint units=view->kind!=NXS_PASSWORD && g_utf8_get_char(cursor)>0xffff ? 2 : 1;
      if (position<units) break;
      position-=units;cursor=g_utf8_next_char(cursor);
    }
    PangoRectangle caret;
    int lx,ly;
    gtk_entry_get_layout_offsets(entry,&lx,&ly);
    pango_layout_get_cursor_pos(gtk_entry_get_layout(entry),
        gtk_entry_text_index_to_layout_index(entry,cursor-text),&caret,NULL);
    target=lx+(double)caret.x/PANGO_SCALE;
  }
  GdkEvent *copy=gdk_event_copy(event);
  if (motion) {copy->motion.x+=target-x;copy->motion.x_root+=target-x;}
  else {copy->button.x+=target-x;copy->button.x_root+=target-x;}
  view->forwarding=TRUE;
  gtk_widget_event(widget,copy);
  view->forwarding=FALSE;
  gdk_event_free(copy);
  return TRUE;
}

static void preedit(GtkEntry *entry,const char *text,EntryView *view)
{
  view->composing=text && *text;
  gtk_widget_queue_draw(GTK_WIDGET(entry));
}

/* GTK3 can schedule inline completion even for the zero-length insertion
   made by Clear. Respect a search's minimum key length when it has no query. */
static gboolean keep_empty_search(GtkEntryCompletion *completion,const char *prefix,gpointer unused)
{
  GtkWidget *entry=gtk_entry_completion_get_entry(completion);
  return GTK_IS_SEARCH_ENTRY(entry) && g_object_get_data(G_OBJECT(entry),"nextspace-native-entry") &&
         !g_object_get_data(G_OBJECT(entry),"nextspace-original-control") &&
         gtk_entry_get_text_length(GTK_ENTRY(entry))==0 &&
         gtk_entry_completion_get_minimum_key_length(completion)>0;
}

static void watch_search_completion(GtkEntry *entry,GParamSpec *property,gpointer unused)
{
  GtkEntryCompletion *completion=gtk_entry_get_completion(entry);
  if (!completion || g_object_get_data(G_OBJECT(completion),"nextspace-search-completion")) return;
  g_signal_connect(completion,"insert-prefix",G_CALLBACK(keep_empty_search),NULL);
  g_object_set_data(G_OBJECT(completion),"nextspace-search-completion",GINT_TO_POINTER(1));
}

static void allocate_field_clip(GtkWidget *widget,GtkAllocation *allocation,gpointer unused)
{
  /* GTK clips the Cairo context before emitting draw. Keep both physical
     edge pixels available when the logical allocation lands between pixels. */
  GdkRectangle clip,paint={allocation->x-1,allocation->y-1,
                           allocation->width+2,allocation->height+2};
  gtk_widget_get_clip(widget,&clip);
  gdk_rectangle_union(&clip,&paint,&clip);
  gtk_widget_set_clip(widget,&clip);
}

static void destroy_accel_field(gpointer control)
{
  nxs_control_destroy(control);
}

static gboolean draw_accel_field(GtkWidget *editor,cairo_t *cr,gpointer unused)
{
  GtkWidget *prompt=gtk_bin_get_child(GTK_BIN(editor));
  if (!GTK_IS_LABEL(prompt) || gtk_widget_get_app_paintable(editor)) return FALSE;
  for (GtkWidget *parent=editor;parent;parent=gtk_widget_get_parent(parent))
    if (g_object_get_data(G_OBJECT(parent),"nextspace-original-control")) return FALSE;

  NXSControl *field=g_object_get_data(G_OBJECT(editor),"nextspace-accel-field");
  if (!field) {
    field=nxs_control_create(NXS_TEXTFIELD,NULL,NULL,NULL);
    if (!field) return FALSE;
    g_object_set_data_full(G_OBJECT(editor),"nextspace-accel-field",field,destroy_accel_field);
  }

  GdkRectangle face={0,0,gtk_widget_get_allocated_width(editor),gtk_widget_get_allocated_height(editor)};
  NXSControlConfig config={.size=sizeof(config),.width=face.width,.height=face.height,
                          .enabled=gtk_widget_is_sensitive(editor),.flags=NXS_CONTROL_EXTERNAL_SELECTION};
  if (gtk_widget_get_direction(editor)==GTK_TEXT_DIR_RTL)
    config.flags|=NXS_CONTROL_TEXT_RIGHT|NXS_CONTROL_TEXT_RTL;
  NXSTextModel text={.size=sizeof(text),.text=gtk_label_get_text(GTK_LABEL(prompt))};
  /* The prompt describes key capture. GTK still owns the grab, accelerator
     validation and the editable's cancellation and commit signals. */
  return nxs_control_sync(field,&config) && nxs_control_text_sync(field,&text) &&
         nextspace_gtk3_paint_field(editor,field,cr,face);
}

static gboolean accel_editing_started(GSignalInvocationHint *hint,guint count,
                                      const GValue *values,gpointer unused)
{
  if (!GTK_IS_CELL_RENDERER_ACCEL(g_value_get_object(values))) return TRUE;
  GtkWidget *editor=g_value_get_object(values+1);
  if (GTK_IS_BIN(editor) && GTK_IS_LABEL(gtk_bin_get_child(GTK_BIN(editor))) &&
      !g_object_get_data(G_OBJECT(editor),"nextspace-accel-editor")) {
    g_object_set_data(G_OBJECT(editor),"nextspace-accel-editor",GINT_TO_POINTER(1));
    g_signal_connect_after(editor,"size-allocate",G_CALLBACK(allocate_field_clip),NULL);
    g_signal_connect(editor,"draw",G_CALLBACK(draw_accel_field),NULL);
  }
  return TRUE;
}

void nextspace_gtk3_init_accel_editors(void)
{
  gpointer klass=g_type_class_ref(GTK_TYPE_CELL_RENDERER);
  g_signal_add_emission_hook(g_signal_lookup("editing-started",GTK_TYPE_CELL_RENDERER),
                             0,accel_editing_started,NULL,NULL);
  g_type_class_unref(klass);
}

void nextspace_gtk3_attach_entry(GtkWidget *widget)
{
  if (!GTK_IS_ENTRY(widget) || g_object_get_data(G_OBJECT(widget),"nextspace-native-entry")) return;
  if (!g_object_get_data(G_OBJECT(widget),"nextspace-entry-clip")) {
    g_signal_connect_after(widget,"size-allocate",G_CALLBACK(allocate_field_clip),NULL);
    g_signal_connect(widget,"draw",G_CALLBACK(draw),NULL);
    g_object_set_data(G_OBJECT(widget),"nextspace-entry-clip",GINT_TO_POINTER(1));
    gtk_widget_queue_resize(widget);
  }
  nextspace_gtk_attach_entry_frame(widget);
  /* Subclasses that override drawing can add application-specific content.
     Keep their draw implementation and use the shared field frame. */
  GtkWidgetClass *base=g_type_class_peek(GTK_IS_SPIN_BUTTON(widget)?GTK_TYPE_SPIN_BUTTON:
                                        GTK_IS_SEARCH_ENTRY(widget)?GTK_TYPE_SEARCH_ENTRY:GTK_TYPE_ENTRY);
  if (GTK_WIDGET_GET_CLASS(widget)->draw!=base->draw) return;
  int kind=field_kind(GTK_ENTRY(widget));
  NXSControl *control=nxs_control_create(kind,NULL,NULL,NULL);
  if (!control) return;
  EntryView *view=g_new0(EntryView,1);
  view->kind=kind;
  view->native=control;
  if (GTK_IS_SEARCH_ENTRY(widget))
    g_signal_connect_swapped(widget,"unrealize",G_CALLBACK(release_search_regions),view);
  if (GTK_IS_SPIN_BUTTON(widget)) {
    NXSControl *stepper=nxs_control_create(NXS_STEPPER,NULL,NULL,NULL);
    if (!stepper) {free_view(view);return;}
    view->spin=g_new0(SpinView,1);
    view->spin->control=stepper;
    g_signal_connect_after(widget,"size-allocate",G_CALLBACK(spin_allocated),view->spin);
    g_signal_connect_swapped(widget,"unrealize",G_CALLBACK(release_spin_windows),view->spin);
  }
  g_object_set_data_full(G_OBJECT(widget),"nextspace-native-entry",view,free_view);
  if (GTK_IS_SEARCH_ENTRY(widget)) {
    g_signal_connect(widget,"notify::completion",G_CALLBACK(watch_search_completion),NULL);
    watch_search_completion(GTK_ENTRY(widget),NULL,NULL);
  }
  g_signal_connect(widget,"preedit-changed",G_CALLBACK(preedit),view);
  g_signal_connect(widget,"event",G_CALLBACK(translate_event),view);
}
