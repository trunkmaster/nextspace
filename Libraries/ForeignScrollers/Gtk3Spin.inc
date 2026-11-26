/* A GtkSpinButton registers three input windows for its field and two arrows.
 * Place those same windows over NSTextField and the theme's NSStepper parts.
 * GTK keeps its adjustment, parser, repeating press, touch and accessibility. */
enum { SPIN_TEXT, SPIN_DOWN, SPIN_UP, SPIN_PARTS };
typedef struct {
  NXSControl *control;
  GdkWindow *windows[SPIN_PARTS];
  GdkRectangle original[SPIN_PARTS], placed[SPIN_PARTS];
  GdkRectangle face;
  int pressed;
} SpinView;

static GdkRectangle window_bounds(GdkWindow *window)
{
  GdkRectangle rect;
  gdk_window_get_geometry(window,&rect.x,&rect.y,&rect.width,&rect.height);
  return rect;
}

static void place_window(GdkWindow *window,GdkRectangle rect)
{
  GdkRectangle before=window_bounds(window);
  if (!gdk_rectangle_equal(&before,&rect))
    gdk_window_move_resize(window,rect.x,rect.y,rect.width,rect.height);
}

static void unbind_spin_windows(SpinView *spin)
{
  if (!spin) return;
  for (int i=0;i<SPIN_PARTS;i++) {
    GdkWindow *window=spin->windows[i];
    if (window && !gdk_window_is_destroyed(window)) {
      GdkRectangle current=window_bounds(window);
      /* GTK may have allocated its new layout before this signal. */
      if (gdk_rectangle_equal(&current,&spin->placed[i]))
        place_window(window,spin->original[i]);
    }
    g_clear_object(&spin->windows[i]);
  }
}

static void release_spin_windows(SpinView *spin)
{
  if (!spin) return;
  unbind_spin_windows(spin);
  spin->pressed=0;
}

static gboolean bind_spin_windows(GtkWidget *widget,SpinView *spin)
{
  if (spin->windows[SPIN_TEXT]) return TRUE;
  GdkWindow *parts[SPIN_PARTS];
  int count=0;
  GList *children=gdk_window_peek_children(gtk_widget_get_window(widget));
  for (GList *node=children;node;node=node->next) {
    GdkWindow *window=node->data;
    gpointer owner=NULL;
    gdk_window_get_user_data(window,&owner);
    if (owner!=widget || !gdk_window_is_input_only(window)) continue;
    if (count==SPIN_PARTS) return FALSE;
    GdkRectangle rect=window_bounds(window);
    int pos=count;
    while (pos>0 && window_bounds(parts[pos-1]).x>rect.x) {
      parts[pos]=parts[pos-1];
      pos--;
    }
    parts[pos]=window;
    count++;
  }
  if (count!=SPIN_PARTS) return FALSE;
  for (int i=0;i<SPIN_PARTS;i++) {
    spin->original[i]=window_bounds(parts[i]);
    if (!spin->original[i].width || (i && spin->original[i].x <
        spin->original[i-1].x+spin->original[i-1].width)) return FALSE;
  }
  GtkAllocation allocation;
  GdkRectangle text;
  gtk_widget_get_allocation(widget,&allocation);
  gtk_entry_get_text_area(GTK_ENTRY(widget),&text);
  text.x+=allocation.x;
  text.y+=allocation.y;
  if (!gdk_rectangle_equal(&text,&spin->original[SPIN_TEXT])) return FALSE;
  for (int i=0;i<SPIN_PARTS;i++) spin->windows[i]=g_object_ref(parts[i]);
  return TRUE;
}

static gboolean layout_spin(GtkEntry *entry,SpinView *spin,const GdkRectangle *field)
{
  GtkWidget *widget=GTK_WIDGET(entry);
  if (gtk_orientable_get_orientation(GTK_ORIENTABLE(entry))!=GTK_ORIENTATION_HORIZONTAL)
    return FALSE;
  int width=gtk_widget_get_allocated_width(widget),height=gtk_widget_get_allocated_height(widget);
  NXSSize size=nxs_control_size(spin->control);
  int sw=(int)ceil(size.width),sh=MIN(height,(int)ceil(size.height));
  if (sw<1 || sh<1 || width<=sw || !bind_spin_windows(widget,spin)) return FALSE;
  spin->face=(GdkRectangle){width-sw,(height-sh)/2,sw,sh};
  GtkSpinButton *button=GTK_SPIN_BUTTON(entry);
  GtkAdjustment *adjustment=gtk_spin_button_get_adjustment(button);
  NXSControlConfig config={.size=sizeof(config),.width=sw,.height=sh,
    .enabled=gtk_widget_is_sensitive(widget) && gtk_editable_get_editable(GTK_EDITABLE(entry)),
    .minimum=gtk_adjustment_get_lower(adjustment),.maximum=gtk_adjustment_get_upper(adjustment),
    .value=gtk_adjustment_get_value(adjustment),.state=spin->pressed,
    .press=spin->pressed ? NXS_PRESS_HELD : NXS_PRESS_RELEASED};
  if (!nxs_control_sync(spin->control,&config)) return FALSE;
  GtkAllocation allocation;
  gtk_widget_get_allocation(widget,&allocation);
  int wx=gtk_widget_get_has_window(widget)?0:allocation.x;
  int wy=gtk_widget_get_has_window(widget)?0:allocation.y;
  GdkRectangle rects[SPIN_PARTS];
  /* The original text window starts at GTK's text padding. A drag beginning
   * on the first native glyph must reach the same GtkEntry gesture as a click
   * in the middle. Keep the arrow windows on their independent native parts. */
  rects[SPIN_TEXT]=(GdkRectangle){wx+field->x,wy+field->y,spin->face.x,field->height};
  for (int i=SPIN_DOWN;i<=SPIN_UP;i++) {
    NXSRect part=nxs_control_stepper_part(spin->control,i==SPIN_UP?1:-1);
    if (part.width<1 || part.height<1) return FALSE;
    rects[i]=(GdkRectangle){wx+spin->face.x+(int)floor(part.x),
        wy+spin->face.y+(int)floor(part.y),(int)ceil(part.width),(int)ceil(part.height)};
  }
  for (int i=0;i<SPIN_PARTS;i++) {
    place_window(spin->windows[i],rects[i]);
    spin->placed[i]=rects[i];
  }
  return TRUE;
}

static gboolean spin_arrow_event(GtkWidget *widget,GdkEvent *event,SpinView *spin)
{
  if (event->type==GDK_GRAB_BROKEN ||
      (event->type==GDK_BUTTON_RELEASE && event->button.button==GDK_BUTTON_PRIMARY)) {
    if (spin->pressed) {
      spin->pressed=0;
      gtk_widget_queue_draw(widget);
    }
  }
  if (!spin->windows[SPIN_TEXT] || !event->any.window) return FALSE;
  int direction=0;
  if (event->any.window==spin->windows[SPIN_UP]) direction=1;
  else if (event->any.window==spin->windows[SPIN_DOWN]) direction=-1;
  if (event->type==GDK_BUTTON_PRESS && event->button.button==GDK_BUTTON_PRIMARY && direction) {
    spin->pressed=direction;
    gtk_widget_queue_draw(widget);
  }
  return direction!=0;
}

static void spin_allocated(GtkWidget *widget,GtkAllocation *allocation,SpinView *spin)
{
  /* GTK reallocates the input windows as the value repeats under the pointer.
   * Keep that button held until the release or a broken grab. */
  unbind_spin_windows(spin);
}
