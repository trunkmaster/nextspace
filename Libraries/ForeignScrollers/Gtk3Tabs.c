/* Draw the notebook header with GNUstep's NSTabView. GTK retains the pages,
 * tab hit regions, custom children, keyboard navigation and reorder gestures. */
#include "../NativeUI/NativeUI.h"
#include <gtk/gtk.h>
#include <math.h>

typedef struct {
  GtkWidget *label, *title;
  int x,y,width,height;
  NXSRect native;
} TabSlot;

GtkWidget *nextspace_gtk3_dialog_viewport(GtkWidget *child);

/* Match GTK's hit regions to the original AppKit lettering and junctions.
 * GTK's theme otherwise adds another pair of horizontal insets to every tab. */
static void set_plain_tab_inset(GtkWidget *book,int inset)
{
  GtkStyleContext *context=gtk_widget_get_style_context(book);
  const char *previous=g_object_get_data(G_OBJECT(book),"nextspace-tab-inset");
  g_autofree char *name=inset<0?NULL:g_strdup_printf("nextspace-native-tab-inset-%d",inset);
  if (!g_strcmp0(previous,name)) return;
  if (previous) gtk_style_context_remove_class(context,previous);
  if (name) {
    GdkScreen *screen=gtk_widget_get_screen(book);
    if (!g_object_get_data(G_OBJECT(screen),name)) {
      GtkCssProvider *provider=gtk_css_provider_new();
      g_autofree char *rule=g_strdup_printf("notebook.%s > header > tabs > tab { min-width: 0;"
        " margin-left: 0; margin-right: 0; border-left-width: 0; border-right-width: 0;"
        " padding-left: %dpx; padding-right: %dpx; }",name,inset,inset);
      gtk_css_provider_load_from_data(provider,rule,-1,NULL);
      gtk_style_context_add_provider_for_screen(screen,GTK_STYLE_PROVIDER(provider),GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
      g_object_set_data(G_OBJECT(screen),name,GINT_TO_POINTER(1));
      g_object_unref(provider);
    }
    gtk_style_context_add_class(context,name);
  }
  g_object_set_data_full(G_OBJECT(book),"nextspace-tab-inset",g_steal_pointer(&name),g_free);
}

typedef struct {
  GtkAdjustment *adjustment;
  double page_size, start, end;
  int page;
  guint pending;
} TabReveal;

static void release_reveal(gpointer data)
{
  TabReveal *reveal=data;
  if (reveal->pending) g_source_remove(reveal->pending);
  g_clear_object(&reveal->adjustment);
  g_free(reveal);
}

static gboolean reveal_selected_tab(gpointer data)
{
  GtkWidget *book=data;
  TabReveal *reveal=g_object_get_data(G_OBJECT(book),"nextspace-tab-reveal");
  reveal->pending=0;
  GtkWidget *viewport=nextspace_gtk3_dialog_viewport(book);
  if (gtk_widget_get_mapped(book) && GTK_IS_VIEWPORT(viewport) &&
      gtk_scrollable_get_hadjustment(GTK_SCROLLABLE(viewport))==reveal->adjustment &&
      gtk_notebook_get_current_page(GTK_NOTEBOOK(book))==reveal->page)
    gtk_adjustment_clamp_page(reveal->adjustment,reveal->start,reveal->end);
  return G_SOURCE_REMOVE;
}

/* Reveal the complete selected tab when the dialog narrows or the page changes.
 * Scrolling the dialog by hand leaves the selected page and its bounds alone. */
static void queue_tab_reveal(GtkWidget *book,int page,double start,double end)
{
  GtkWidget *viewport=nextspace_gtk3_dialog_viewport(book);
  if (!GTK_IS_VIEWPORT(viewport)) return;
  GtkAdjustment *adjustment=gtk_scrollable_get_hadjustment(GTK_SCROLLABLE(viewport));
  double page_size=gtk_adjustment_get_page_size(adjustment);
  GtkWidget *body=gtk_bin_get_child(GTK_BIN(viewport));
  int x,y;
  if (page_size<=0 || !body || !gtk_widget_translate_coordinates(book,body,0,0,&x,&y)) return;
  TabReveal *reveal=g_object_get_data(G_OBJECT(book),"nextspace-tab-reveal");
  if (!reveal) {
    reveal=g_new0(TabReveal,1);
    g_object_set_data_full(G_OBJECT(book),"nextspace-tab-reveal",reveal,release_reveal);
  }
  /* The adjustment starts at the viewport's bin origin. The dialog body
   * can have its own layout margin within that bin. */
  GtkAllocation allocation;
  gtk_widget_get_allocation(body,&allocation);
  start+=allocation.x+x;
  end+=allocation.x+x;
  if (reveal->adjustment==adjustment && reveal->page==page && reveal->page_size==page_size &&
      reveal->start==start && reveal->end==end) return;
  g_set_object(&reveal->adjustment,adjustment);
  reveal->page=page;
  reveal->page_size=page_size;
  reveal->start=start;
  reveal->end=end;
  if (!reveal->pending) reveal->pending=g_idle_add(reveal_selected_tab,book);
}

static gboolean visible_tab(GtkWidget *label)
{
  return label && gtk_widget_get_visible(label) && gtk_widget_get_child_visible(label);
}

/* Rich tab labels can contain close buttons and activity icons. Keep their
 * GTK event areas and redraw those accessories over the native item. */
static void find_title(GtkWidget *widget,gpointer data)
{
  GPtrArray *labels=data;
  if (!gtk_widget_get_visible(widget)) return;
  if (GTK_IS_LABEL(widget)) g_ptr_array_add(labels,widget);
  else if (GTK_IS_CONTAINER(widget) && !GTK_IS_BUTTON(widget))
    gtk_container_foreach(GTK_CONTAINER(widget),find_title,data);
}

static gboolean skip_native_title(GtkWidget *label,cairo_t *cr,gpointer data)
{
  return TRUE;
}

/* GtkLabel's layout retains the full accessible name. Its ellipsis run
 * describes exactly which UTF-8 characters were hidden to fit the tab. */
static char *tab_caption(GtkWidget *title,const char *gutter)
{
  if (!title) return g_strdup("  ");
  PangoLayout *layout=gtk_label_get_layout(GTK_LABEL(title));
  const char *text=pango_layout_get_text(layout);
  if (pango_layout_is_ellipsized(layout) && pango_layout_get_line_count(layout)==1) {
    PangoLayoutLine *line=pango_layout_get_line_readonly(layout,0);
    for (GSList *node=line->runs;node;node=node->next) {
      PangoGlyphItem *run=node->data;
      PangoItem *item=run->item;
      if (item->analysis.flags&PANGO_ANALYSIS_FLAG_IS_ELLIPSIS)
        return g_strdup_printf("%s%.*s…%s%s",gutter,item->offset,text,text+item->offset+item->length,gutter);
    }
  }
  return g_strdup_printf("%s%s%s",gutter,text,gutter);
}

static void paint(cairo_t *cr,cairo_surface_t *image,double sx,double sy,double sw,double sh,
                  double dx,double dy,double dw,double dh)
{
  if (sw<=0 || sh<=0 || dw<=0 || dh<=0) return;
  cairo_save(cr);
  cairo_rectangle(cr,dx,dy,dw,dh);
  cairo_clip(cr);
  cairo_translate(cr,dx,dy);
  cairo_scale(cr,dw/sw,dh/sh);
  cairo_set_source_surface(cr,image,-sx,-sy);
  cairo_pattern_set_filter(cairo_get_source(cr),CAIRO_FILTER_NEAREST);
  cairo_paint(cr);
  cairo_restore(cr);
}

static void draw_overflow_arrow(GtkWidget *widget,cairo_t *cr,gboolean forward,double x,double width,
                                double height,double scale,gboolean enabled)
{
  if (width<1) return;
  const char *key=forward?"nextspace-tabs-next":"nextspace-tabs-previous";
  NXSControl *control=g_object_get_data(G_OBJECT(widget),key);
  if (!control) {
    control=nxs_control_create(NXS_BUTTON,NULL,NULL,NULL);
    if (!control) return;
    g_object_set_data_full(G_OBJECT(widget),key,control,(GDestroyNotify)nxs_control_destroy);
  }
  int px=0,py=0;
  GdkModifierType buttons=0;
  GdkSeat *seat=gdk_display_get_default_seat(gtk_widget_get_display(widget));
  if (seat && gdk_seat_get_pointer(seat)) {
    gdk_window_get_device_position(gtk_widget_get_window(widget),gdk_seat_get_pointer(seat),NULL,NULL,&buttons);
    gtk_widget_get_pointer(widget,&px,&py);
  }
  double side=MIN(width,height);
  gboolean held=(buttons&GDK_BUTTON1_MASK) && px>=x && px<x+width && py>=0 && py<height;
  NXSControlConfig cfg={.size=sizeof(cfg),.width=side,.height=side,
    .enabled=enabled && gtk_widget_is_sensitive(widget),.press=held?NXS_PRESS_HELD:NXS_PRESS_RELEASED,
    .image_name=forward?"common_ArrowRight":"common_ArrowLeft"};
  if (!nxs_control_sync(control,&cfg)) return;
  NXSBitmap bitmap=nxs_control_draw(control,scale);
  if (!bitmap.pixels) return;
  cairo_surface_t *image=cairo_image_surface_create_for_data((unsigned char *)bitmap.pixels,
      CAIRO_FORMAT_ARGB32,bitmap.width,bitmap.height,bitmap.stride);
  cairo_surface_set_device_scale(image,scale,scale);
  paint(cr,image,0,0,side,side,x+floor((width-side)/2),floor((height-side)/2),side,side);
  cairo_surface_destroy(image);
}

static gboolean tab_draw(GtkWidget *widget,cairo_t *cr,gpointer unused)
{
  GtkNotebook *book=GTK_NOTEBOOK(widget);
  if (!gtk_notebook_get_show_tabs(book) || gtk_notebook_get_tab_pos(book)!=GTK_POS_TOP ||
      gtk_widget_get_direction(widget)==GTK_TEXT_DIR_RTL) return FALSE;
  int selected=gtk_notebook_get_current_page(book);
  GtkWidget *active=gtk_notebook_get_nth_page(book,selected);
  int count=gtk_notebook_get_n_pages(book), width=gtk_widget_get_allocated_width(widget);
  if (!active || count<1 || count>4096 || width<2) return FALSE;
  g_autoptr(GPtrArray) titles=g_ptr_array_new_with_free_func(g_free);
  g_autofree NXSTabItem *items=g_new0(NXSTabItem,count);
  g_autofree TabSlot *slots=g_new0(TabSlot,count);
  int shown=0,visible_pages=0;
  gboolean plain=TRUE;
  for (int i=0;i<count;i++) {
    GtkWidget *page=gtk_notebook_get_nth_page(book,i);
    GtkWidget *label=gtk_notebook_get_tab_label(book,page);
    if (!gtk_widget_get_visible(page) || !label || !gtk_widget_get_visible(label)) continue;
    visible_pages++;
    gboolean plain_title=GTK_IS_LABEL(label);
    plain=plain && plain_title;
    if (!visible_tab(label)) continue;
    int x,y;
    if (!gtk_widget_translate_coordinates(label,widget,0,0,&x,&y)) return FALSE;
    g_autoptr(GPtrArray) labels=g_ptr_array_new();
    find_title(label,labels);
    GtkWidget *title=labels->len==1 ? g_ptr_array_index(labels,0) : NULL;
    /* A hair space supplies a clean fill sample beside a plain native label.
     * Rich tab labels also need room for their separately tracked children. */
    char *caption=tab_caption(title,plain_title?"\u200a":" ");
    g_ptr_array_add(titles,caption);
    slots[shown]=(TabSlot){.label=label,.title=title,.x=x,.y=y,.width=gtk_widget_get_allocated_width(label),
                           .height=gtk_widget_get_allocated_height(label)};
    items[shown++]=(NXSTabItem){.size=sizeof(NXSTabItem),.identifier=(uintptr_t)page,
      .title=caption};
  }
  if (!shown) return FALSE;
  NXSControl *control=g_object_get_data(G_OBJECT(book),"nextspace-native-tabs");
  if (!control) {
    control=nxs_control_create(NXS_TABVIEW,NULL,NULL,NULL);
    if (!control) return FALSE;
    g_object_set_data_full(G_OBJECT(book),"nextspace-native-tabs",control,(GDestroyNotify)nxs_control_destroy);
  }
  int pageX,pageY;
  if (!gtk_widget_translate_coordinates(active,widget,0,0,&pageX,&pageY)) return FALSE;
  int header=MIN(pageY,2*slots[0].y+slots[0].height+2);
  if (header<2) return FALSE;
  NXSControlConfig cfg={.size=sizeof(cfg),.width=width,.height=header+32,.enabled=gtk_widget_is_sensitive(widget)};
  if (!nxs_control_sync(control,&cfg) || !nxs_control_tab_items(control,items,shown,(uintptr_t)active)) return FALSE;
  double scale=gtk_widget_get_scale_factor(widget);
  NXSBitmap bitmap=nxs_control_draw(control,scale);
  if (!bitmap.pixels) return FALSE;
  for (int i=0;i<shown;i++) {
    slots[i].native=nxs_control_tab_item_rect(control,items[i].identifier);
    if (slots[i].native.width<=0 || slots[i].native.height<=0) return FALSE;
  }
  /* Native tab geometry can exceed a narrow host even after GTK ellipsizes
   * its labels. Back every source tab and its trailing cap with real pixels. */
  NXSRect last=slots[shown-1].native;
  double needed=ceil(last.x+last.width+slots[0].native.x);
  if (!plain) {
    set_plain_tab_inset(widget,-1);
  } else if (shown==visible_pages) {
    /* Keep the measured padding when a scrollable header temporarily hides
     * some labels. Removing it there can make the arrows appear and disappear. */
    int inset=0;
    for (int i=0;i<shown;i++) {
      NXSRect rect=slots[i].native;
      double start=i?(slots[i-1].native.x+slots[i-1].native.width+rect.x)/2:0;
      double end=i+1<shown?(rect.x+rect.width+slots[i+1].native.x)/2:needed;
      int natural=0;
      gtk_widget_get_preferred_width(slots[i].label,NULL,&natural);
      inset=MAX(inset,(int)ceil((end-start-natural)/2));
    }
    set_plain_tab_inset(widget,inset);
  }
  if (needed>cfg.width) {
    cfg.width=needed;
    if (!nxs_control_sync(control,&cfg)) return FALSE;
  }
  /* The host bitmap is borrowed. Draw GTK's children before acquiring it
   * again because nested native controls use the same drawing service. */
  GTK_WIDGET_GET_CLASS(widget)->draw(widget,cr);
  bitmap=nxs_control_draw(control,scale);
  if (!bitmap.pixels) return TRUE;
  cairo_surface_t *image=cairo_image_surface_create_for_data((unsigned char *)bitmap.pixels,
      CAIRO_FORMAT_ARGB32,bitmap.width,bitmap.height,bitmap.stride);
  cairo_surface_set_device_scale(image,scale,scale);
  double height=ceil(slots[0].native.y+slots[0].native.height);
  double dy=MAX(0,floor((header-height)/2)),cap=slots[0].native.x;
  /* Outside the tabs, repeat the native view's own empty margin. Keep the
   * real GTK overflow arrows and action widgets on either side accessible. */
  double firstPad=shown>1 ? MAX(0,(slots[1].x-slots[0].x-slots[0].width)/2) : slots[0].x;
  double lastPad=shown>1 ? MAX(0,(slots[shown-1].x-slots[shown-2].x-slots[shown-2].width)/2) : firstPad;
  double left=MAX(0,slots[0].x-firstPad),right=MIN(width,slots[shown-1].x+slots[shown-1].width+lastPad);
  double backLeft=0,backRight=width;
  for (int i=0;i<2;i++) {
    GtkWidget *action=gtk_notebook_get_action_widget(book,i?GTK_PACK_END:GTK_PACK_START);
    int x,y;
    if (visible_tab(action) && gtk_widget_translate_coordinates(action,widget,0,0,&x,&y)) {
      if (i) backRight=x;
      else backLeft=x+gtk_widget_get_allocated_width(action);
    }
  }
  gboolean back=FALSE,next=FALSE,secondBack=FALSE,secondNext=FALSE;
  if (shown<count) gtk_widget_style_get(widget,"has-backward-stepper",&back,"has-forward-stepper",&next,
        "has-secondary-backward-stepper",&secondBack,"has-secondary-forward-stepper",&secondNext,NULL);
  gboolean arrows=shown<count && back && next && !secondBack && !secondNext;
  if (shown<count && !arrows) { backLeft=left; backRight=right; }
  paint(cr,image,width/2,header+20,1,1,backLeft,0,backRight-backLeft,header);
  for (int i=0;i<shown;i++) {
    TabSlot *slot=&slots[i];
    double start=i?(slots[i-1].x+slots[i-1].width+slot->x)/2:left;
    double end=i+1<shown?(slot->x+slot->width+slots[i+1].x)/2:right;
    if (items[i].identifier==(uintptr_t)active) queue_tab_reveal(widget,selected,start,end);
    double x=slot->native.x,mid=slot->native.width;
    double sl=i?(slots[i-1].native.x+slots[i-1].native.width+x)/2:0;
    double sr=i+1<shown?(x+mid+slots[i+1].native.x)/2:MIN(cfg.width,x+mid+cap);
    double dl=x-sl,dr=sr-x-mid,interior=MAX(0,end-start-dl-dr);
    /* Extend only the native fill at the two sides of the label. The native
     * junctions, lettering and outer caps keep their original pixel size. */
    paint(cr,image,sl,0,dl,height,start,dy,dl,height);
    paint(cr,image,x+mid,0,dr,height,end-dr,dy,dr,height);
    double inset=MAX(0,(interior-mid)/2);
    int tx,ty;
    if (slot->title && slot->title!=slot->label &&
        gtk_widget_translate_coordinates(slot->title,widget,0,0,&tx,&ty)) {
      double center=tx+gtk_widget_get_allocated_width(slot->title)/2;
      inset=CLAMP(center-start-dl-mid/2,0,MAX(0,interior-mid));
    }
    paint(cr,image,x,0,1,height,start+dl,dy,inset,height);
    paint(cr,image,x+mid-1,0,1,height,start+dl+inset+MIN(interior,mid),dy,MAX(0,interior-inset-MIN(interior,mid)),height);
    double visible=MIN(interior,mid);
    paint(cr,image,x,0,visible,height,start+dl+inset,dy,visible,height);
  }
  cairo_surface_destroy(image);
  if (arrows) {
    draw_overflow_arrow(widget,cr,FALSE,backLeft,left-backLeft,header,scale,selected>0);
    draw_overflow_arrow(widget,cr,TRUE,right,backRight-right,header,scale,selected<count-1);
  }
  for (int i=0;i<shown;i++) {
    GtkWidget *label=slots[i].label;
    if (!GTK_IS_LABEL(label) && gtk_widget_get_parent(label)==widget) {
      GtkWidget *title=slots[i].title;
      gulong skip=title?g_signal_connect(title,"draw",G_CALLBACK(skip_native_title),NULL):0;
      gtk_container_propagate_draw(GTK_CONTAINER(widget),label,cr);
      if (skip) g_signal_handler_disconnect(title,skip);
    }
  }
  return TRUE;
}

void nextspace_gtk3_attach_tabs(GtkWidget *widget)
{
  if (g_object_get_data(G_OBJECT(widget),"nextspace-tabs-attached")) return;
  g_object_set_data(G_OBJECT(widget),"nextspace-tabs-attached",GINT_TO_POINTER(1));
  g_signal_connect(widget,"draw",G_CALLBACK(tab_draw),NULL);
}
