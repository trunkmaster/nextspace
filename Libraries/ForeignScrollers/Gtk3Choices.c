/* GtkComboBox supplies the live cell model, selection and accessibility.
 * NSPopUpButton and the existing NSMenu host supply the presentation. */
#include "../NativeUI/NativeUI.h"
#include <gtk/gtk.h>
#include <gdk/gdkwayland.h>
#include <string.h>

void nextspace_gtk3_menu_popup_at_rect(void *,void *,const void *,int,int,const void *);
void nextspace_gtk3_menu_popdown(void *);

/* Model menu items may pack an empty icon slot beside the accelerator label. */
GtkWidget *nextspace_gtk3_menu_row_label(GtkWidget *child)
{
  if (GTK_IS_LABEL(child)) return child;
  if (!GTK_IS_BOX(child)) return NULL;
  GList *children=gtk_container_get_children(GTK_CONTAINER(child));
  GtkWidget *label=NULL;
  for (GList *item=children;item;item=item->next) {
    GtkWidget *part=item->data;
    if (!gtk_widget_get_visible(part) ||
        (GTK_IS_IMAGE(part) && gtk_image_get_storage_type(GTK_IMAGE(part))==GTK_IMAGE_EMPTY))
      continue;
    if (label || !GTK_IS_LABEL(part)) {
      label=NULL;
      break;
    }
    label=part;
  }
  g_list_free(children);
  return label;
}

/* A GtkModelMenuItem publishes the accelerator GTK actually displays. Plain
 * menu items can expose the same binding through their child GtkAccelLabel. */
void nextspace_gtk3_menu_item_binding(void *source,NXSMenuItem *item)
{
  GtkWidget *widget=GTK_WIDGET(source);
  guint key=0;
  GdkModifierType modifiers=0;
  GParamSpec *spec=g_object_class_find_property(G_OBJECT_GET_CLASS(widget),"accel");
  if (spec && G_PARAM_SPEC_VALUE_TYPE(spec)==G_TYPE_STRING) {
    g_autofree char *accel=NULL;
    g_object_get(widget,"accel",&accel,NULL);
    if (accel) gtk_accelerator_parse(accel,&key,&modifiers);
  }
  GtkWidget *label=nextspace_gtk3_menu_row_label(gtk_bin_get_child(GTK_BIN(widget)));
  if (!key && GTK_IS_ACCEL_LABEL(label))
    gtk_accel_label_get_accel(GTK_ACCEL_LABEL(label),&key,&modifiers);
  if (!key || (modifiers & ~(GDK_SHIFT_MASK|GDK_CONTROL_MASK|GDK_MOD1_MASK|GDK_SUPER_MASK|GDK_MOD4_MASK))) return;
  gunichar ch=gdk_keyval_to_unicode((modifiers&GDK_SHIFT_MASK)?gdk_keyval_to_upper(key):gdk_keyval_to_lower(key));
  if (!ch || !g_unichar_validate(ch)) return;
  unsigned physical=((modifiers&GDK_CONTROL_MASK)?NXS_CONTROL:0)|
                    ((modifiers&GDK_MOD1_MASK)?NXS_ALT:0)|
                    ((modifiers&(GDK_SUPER_MASK|GDK_MOD4_MASK))?NXS_SUPER:0);
  unsigned flags=(modifiers&GDK_SHIFT_MASK)?NXS_MENU_SHIFT:0;
  const unsigned roles[]={NXS_MENU_CONTROL,NXS_MENU_COMMAND,NXS_MENU_ALTERNATE};
  for (size_t i=0;i<G_N_ELEMENTS(roles) && physical;i++) {
    unsigned mask=nxs_physical_modifier(roles[i]);
    if (mask & physical) {flags|=roles[i];physical&=~mask;}
  }
  if (physical) return;
  char text[8]={0};
  g_unichar_to_utf8(ch,text);
  item->key_equivalent=strdup(text);
  item->modifiers=flags;
}

static gboolean plain_text_layout(GtkCellLayout *layout)
{
  GList *cells = gtk_cell_layout_get_cells(layout);
  gboolean plain = cells && !cells->next && GTK_IS_CELL_RENDERER_TEXT(cells->data);
  g_list_free(cells);
  return plain;
}

static char *row_title(GtkCellLayout *layout, GtkTreeModel *model, GtkTreeIter *iter)
{
  if (!model || !plain_text_layout(layout)) return NULL;
  gtk_cell_area_apply_attributes(gtk_cell_layout_get_area(layout),model,iter,FALSE,FALSE);
  GList *cells = gtk_cell_layout_get_cells(layout);
  char *text = NULL;
  g_object_get(cells->data,"text",&text,NULL);
  g_list_free(cells);
  return text;
}

/* GtkTreeMenu places its actual displayed row in a GtkCellView. Its original
 * menu items already own separators, child menus, sensitivity and activation. */
char *nextspace_gtk3_menu_child_title(void *child)
{
  GtkWidget *label=nextspace_gtk3_menu_row_label(child);
  if (label) return g_strdup(gtk_label_get_text(GTK_LABEL(label)));
  if (!GTK_IS_CELL_VIEW(child)) return NULL;
  GtkCellView *cell = GTK_CELL_VIEW(child);
  GtkTreeModel *model = gtk_cell_view_get_model(cell);
  GtkTreePath *path = gtk_cell_view_get_displayed_row(cell);
  GtkTreeIter iter;
  char *title = model && path && gtk_tree_model_get_iter(model,&iter,path)
      ? row_title(GTK_CELL_LAYOUT(cell),model,&iter) : NULL;
  if (path) gtk_tree_path_free(path);
  return title;
}

static NXSControl *choice_control(GtkWidget *widget,int kind)
{
  NXSControl *control = g_object_get_data(G_OBJECT(widget),"nextspace-choice-control");
  if (!control) {
    control = nxs_control_create(kind,NULL,NULL,NULL);
    if (control) g_object_set_data_full(G_OBJECT(widget),"nextspace-choice-control",control,
                                        (GDestroyNotify)nxs_control_destroy);
  }
  return control;
}

GtkWidget *nextspace_gtk3_dialog_viewport(GtkWidget *);

/* A fixed form may request a wider field than its scrolling page can show.
 * Keep the native caption and popup indicator together in the visible field. */
static GdkRectangle choice_face(GtkWidget *widget)
{
  GdkRectangle face={0,0,gtk_widget_get_allocated_width(widget),gtk_widget_get_allocated_height(widget)};
  GtkWidget *viewport=nextspace_gtk3_dialog_viewport(widget);
  GtkAdjustment *adjustment=viewport?gtk_scrollable_get_hadjustment(GTK_SCROLLABLE(viewport)):NULL;
  GtkAdjustment *previous=g_object_get_data(G_OBJECT(widget),"nextspace-choice-viewport");
  if (previous!=adjustment) {
    if (previous) g_signal_handlers_disconnect_by_func(previous,gtk_widget_queue_draw,widget);
    if (adjustment) {
      g_object_ref(adjustment);
      g_signal_connect_object(adjustment,"value-changed",G_CALLBACK(gtk_widget_queue_draw),widget,G_CONNECT_SWAPPED);
      g_signal_connect_object(adjustment,"changed",G_CALLBACK(gtk_widget_queue_draw),widget,G_CONNECT_SWAPPED);
    }
    g_object_set_data_full(G_OBJECT(widget),"nextspace-choice-viewport",adjustment,g_object_unref);
  }
  int x,y;
  if (GTK_IS_VIEWPORT(viewport) && gtk_widget_translate_coordinates(viewport,widget,0,0,&x,&y)) {
    GdkWindow *window=gtk_viewport_get_view_window(GTK_VIEWPORT(viewport));
    if (window) {
      int left=MAX(0,x),right=MIN(face.width,x+gdk_window_get_width(window));
      if (right>left) {face.x=left;face.width=right-left;}
    }
  }
  return face;
}

static GtkWidget *combo_button(GtkWidget *widget)
{
  GObject *button=gtk_widget_get_template_child(widget,GTK_TYPE_COMBO_BOX,"button");
  return GTK_IS_TOGGLE_BUTTON(button) ? GTK_WIDGET(button) : NULL;
}

static gboolean paint_combo(GtkWidget *widget,cairo_t *cr,GdkRectangle face,GtkWidget *button)
{
  GtkComboBox *combo=GTK_COMBO_BOX(widget);
  NXSControl *control = choice_control(widget,NXS_POPUP);
  NXSControlConfig config = {.size=sizeof(config),.width=face.width,
      .height=face.height,.enabled=gtk_widget_is_sensitive(button),
      .value=-1,
      .press=(gtk_widget_get_state_flags(button)&GTK_STATE_FLAG_ACTIVE) ?
          NXS_PRESS_HELD : NXS_PRESS_RELEASED};
  if (!control || !nxs_control_sync(control,&config)) return FALSE;
  /* The existing GtkMenu supplies the live choices and their actions.
   * The closed face only needs the active caption, as in the Qt adapter. */
  GtkTreeIter active;
  g_autofree char *title = !gtk_combo_box_get_has_entry(combo) &&
      gtk_combo_box_get_active_iter(combo,&active) ?
      row_title(GTK_CELL_LAYOUT(combo),gtk_combo_box_get_model(combo),&active) : NULL;
  if (!nxs_control_popup_title(control,title ? title : "")) return FALSE;
  nxs_control_focus(control,gtk_widget_has_visible_focus(button));
  double scale = gtk_widget_get_scale_factor(widget);
  NXSBitmap bitmap = nxs_control_draw(control,scale);
  if (!bitmap.pixels) return FALSE;
  cairo_surface_t *surface = cairo_image_surface_create_for_data((unsigned char *)bitmap.pixels,
      CAIRO_FORMAT_ARGB32,bitmap.width,bitmap.height,bitmap.stride);
  cairo_surface_set_device_scale(surface,scale,scale);
  cairo_save(cr);
  cairo_set_source_surface(cr,surface,face.x,face.y);
  cairo_paint(cr);
  cairo_restore(cr);
  cairo_surface_destroy(surface);
  return TRUE;
}

static gboolean combo_draw(GtkWidget *widget,cairo_t *cr,gpointer unused)
{
  if (g_object_get_data(G_OBJECT(widget),"nextspace-original-control") ||
      !plain_text_layout(GTK_CELL_LAYOUT(widget))) return FALSE;
  if (!gtk_combo_box_get_has_entry(GTK_COMBO_BOX(widget)))
    return paint_combo(widget,cr,choice_face(widget),widget);

  /* GTK lays out and paints the embedded GtkEntry through the shared field
   * adapter. Replace only the dropdown face at GTK's allocated coordinates. */
  GtkWidget *button=combo_button(widget);
  GdkRectangle face={0};
  if (button && gtk_widget_is_drawable(button) &&
      gtk_widget_translate_coordinates(button,widget,0,0,&face.x,&face.y)) {
    face.width=gtk_widget_get_allocated_width(button);
    face.height=gtk_widget_get_allocated_height(button);
    paint_combo(widget,cr,face,button);
  }
  return FALSE;
}

static GtkWidget *combo_menu(GtkComboBox *combo)
{
  AtkObject *popup = gtk_combo_box_get_popup_accessible(combo);
  if (!GTK_IS_ACCESSIBLE(popup)) return NULL;
  GtkWidget *menu = gtk_accessible_get_widget(GTK_ACCESSIBLE(popup));
  return GTK_IS_MENU(menu) ? menu : NULL;
}

static void free_choice_source(gpointer data)
{
  g_weak_ref_clear(data);
  g_free(data);
}

void nextspace_gtk3_choice_source_press(void *menu)
{
  /* The host dismisses on an ordinary press delivered back to GTK. If GTK
   * delivers that very press to the opening control after the close receipt,
   * it has already acted as a dismissal and must not activate it again. */
  GWeakRef *ref=g_object_get_data(G_OBJECT(menu),"nextspace-choice-source");
  if (!ref) return;
  GObject *source=g_weak_ref_get(ref);
  if (source) {
    g_object_set_data(source,"nextspace-choice-dismiss-event",GUINT_TO_POINTER(gtk_get_current_event_time()));
    g_object_unref(source);
  }
}

static gboolean dismissing_press(GtkWidget *source,GdkEvent *event,gpointer data)
{
  if (event->type!=GDK_BUTTON_PRESS || event->button.button!=1) return FALSE;
  guint32 stamp=GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(data),"nextspace-choice-dismiss-event"));
  g_object_set_data(G_OBJECT(data),"nextspace-choice-dismiss-event",NULL);
  return stamp && stamp==event->button.time;
}

void nextspace_gtk3_button_face(GtkWidget *,GdkRectangle *);

static gboolean present_choice(GtkWidget *widget,GtkWidget *menu,int selected,const GdkEvent *event)
{
  GtkWidget *top=gtk_widget_get_toplevel(widget);
  GdkWindow *window=gtk_widget_get_window(top);
  GdkRectangle anchor={.width=gtk_widget_get_allocated_width(widget),
                       .height=gtk_widget_get_allocated_height(widget)};
  if (GTK_IS_MENU_BUTTON(widget)) nextspace_gtk3_button_face(widget,&anchor);
  else if (GTK_IS_COMBO_BOX(widget)) anchor=choice_face(widget);
  if (!menu || !GDK_IS_WAYLAND_WINDOW(window) ||
      !gtk_widget_translate_coordinates(widget,top,anchor.x,anchor.y,&anchor.x,&anchor.y)) return FALSE;
  if (gtk_widget_get_mapped(menu)) {
    nextspace_gtk3_menu_popdown(menu);
    return TRUE;
  }
  GWeakRef *ref=g_object_get_data(G_OBJECT(menu),"nextspace-choice-source");
  if (!ref) {
    ref=g_new0(GWeakRef,1);
    g_weak_ref_init(ref,widget);
    g_object_set_data_full(G_OBJECT(menu),"nextspace-choice-source",ref,free_choice_source);
  } else g_weak_ref_set(ref,widget);
  if (GTK_IS_MENU_BUTTON(widget) && !g_object_get_data(G_OBJECT(widget),"nextspace-choice-pointer")) {
    g_signal_connect(widget,"event",G_CALLBACK(dismissing_press),widget);
    g_object_set_data(G_OBJECT(widget),"nextspace-choice-pointer",GINT_TO_POINTER(1));
  }
  g_object_set_data(G_OBJECT(menu),"nextspace-popup-choice",GINT_TO_POINTER(2+selected));
  nextspace_gtk3_menu_popup_at_rect(menu,window,&anchor,GDK_GRAVITY_SOUTH_WEST,
                                   GDK_GRAVITY_NORTH_WEST,event);
  return TRUE;
}

static gboolean present_combo(GtkComboBox *combo,const GdkEvent *event)
{
  GtkWidget *widget=GTK_WIDGET(combo);
  GtkWidget *menu=combo_menu(combo);
  if (!menu || !gtk_widget_is_sensitive(widget) ||
      g_object_get_data(G_OBJECT(widget),"nextspace-original-control") ||
      !plain_text_layout(GTK_CELL_LAYOUT(combo))) return FALSE;
  GtkWidget *source = gtk_combo_box_get_has_entry(combo) ? combo_button(widget) : widget;
  if (!source || !gtk_widget_is_sensitive(source)) return FALSE;
  if (event && event->type==GDK_BUTTON_PRESS && gtk_widget_get_focus_on_click(widget))
    gtk_widget_grab_focus(source);
  return present_choice(widget,menu,gtk_combo_box_get_active(combo),event);
}

static gboolean combo_event(GtkWidget *source,GdkEvent *event,gpointer data)
{
  if (dismissing_press(source,event,data)) return TRUE;
  if (event->type == GDK_BUTTON_PRESS && event->button.button == 1)
    return present_combo(GTK_COMBO_BOX(data),event);
  if (event->type == GDK_KEY_PRESS && (event->key.keyval == GDK_KEY_space ||
      event->key.keyval == GDK_KEY_Return || event->key.keyval == GDK_KEY_KP_Enter ||
      (event->key.keyval == GDK_KEY_Down && (event->key.state & GDK_MOD1_MASK))))
    return present_combo(GTK_COMBO_BOX(data),event);
  return FALSE;
}

static void bind_combo_input(GtkWidget *child,gpointer combo)
{
  if (!g_object_get_data(G_OBJECT(child),"nextspace-combo-input")) {
    g_object_set_data(G_OBJECT(child),"nextspace-combo-input",GINT_TO_POINTER(1));
    g_signal_connect_object(child,"event",G_CALLBACK(combo_event),combo,0);
  }
  if (GTK_IS_CONTAINER(child)) gtk_container_forall(GTK_CONTAINER(child),bind_combo_input,combo);
}

static void combo_popup(GtkComboBox *combo,gpointer unused)
{
  GdkEvent *event = gtk_get_current_event();
  if (present_combo(combo,event)) g_signal_stop_emission_by_name(combo,"popup");
  if (event) gdk_event_free(event);
}

static void (*original_menu_toggled)(GtkToggleButton *);

static void menu_finished(GtkMenuShell *menu,GtkMenuButton *button)
{
  gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(button),FALSE);
}

/* Builder-created GtkPopoverMenus can contain application-owned model
 * buttons without exposing a GMenuModel. Keep those buttons as the action
 * targets so accelerators, action namespaces and sensitivity stay with GTK. */
static gboolean append_popover_rows(GtkMenuShell *menu,GtkWidget *widget)
{
  GtkWidget *row;
  if (GTK_IS_STACK(widget)) {
    GtkWidget *page=gtk_stack_get_visible_child(GTK_STACK(widget));
    return page && append_popover_rows(menu,page);
  }
  if (GTK_IS_BOX(widget)) {
    GList *children=gtk_container_get_children(GTK_CONTAINER(widget));
    gboolean supported=TRUE;
    for (GList *item=children;item && supported;item=item->next)
      if (gtk_widget_get_visible(item->data))
        supported=append_popover_rows(menu,item->data);
    g_list_free(children);
    return supported;
  }
  if (GTK_IS_SEPARATOR(widget)) row=gtk_separator_menu_item_new();
  else if (GTK_IS_MODEL_BUTTON(widget)) {
    g_autofree char *title=NULL,*submenu=NULL;
    GtkButtonRole role;
    gboolean iconic;
    g_object_get(widget,"text",&title,"menu-name",&submenu,"role",&role,"iconic",&iconic,NULL);
    if (!title || !*title || submenu || iconic) return FALSE;
    row=role==GTK_BUTTON_ROLE_NORMAL ? gtk_menu_item_new_with_mnemonic(title) :
                                       gtk_check_menu_item_new_with_mnemonic(title);
    if (GTK_IS_CHECK_MENU_ITEM(row)) {
      gtk_check_menu_item_set_draw_as_radio(GTK_CHECK_MENU_ITEM(row),role==GTK_BUTTON_ROLE_RADIO);
      g_object_bind_property(widget,"active",row,"active",G_BINDING_SYNC_CREATE);
    }
    g_object_bind_property(widget,"sensitive",row,"sensitive",G_BINDING_SYNC_CREATE);
    g_signal_connect_object(row,"activate",G_CALLBACK(gtk_button_clicked),widget,G_CONNECT_SWAPPED);
  } else return FALSE;
  gtk_menu_shell_append(menu,row);
  gtk_widget_show(row);
  return TRUE;
}

static GtkMenu *popover_actions(GtkMenuButton *button)
{
  GtkPopover *popover=gtk_menu_button_get_popover(button);
  if (!GTK_IS_POPOVER_MENU(popover)) return NULL;
  GMenuModel *model=gtk_menu_button_get_menu_model(button);
  GtkWidget *menu=model ? gtk_menu_new_from_model(model) : gtk_menu_new();
  g_object_ref_sink(menu);
  GtkWidget *child=gtk_bin_get_child(GTK_BIN(popover));
  if (!model && (!child || !append_popover_rows(GTK_MENU_SHELL(menu),child))) {
    g_object_unref(menu);
    return NULL;
  }
  gtk_menu_attach_to_widget(GTK_MENU(menu),GTK_WIDGET(button),NULL);
  g_object_set_data_full(G_OBJECT(button),"nextspace-popover-actions",menu,g_object_unref);
  return GTK_MENU(menu);
}

static void menu_toggled(GtkToggleButton *toggle)
{
  GtkMenuButton *button=GTK_MENU_BUTTON(toggle);
  GtkMenu *menu=gtk_menu_button_get_popup(button);
  if (!menu && !g_object_get_data(G_OBJECT(button),"nextspace-original-control"))
    menu=gtk_toggle_button_get_active(toggle) ? popover_actions(button) :
      g_object_get_data(G_OBJECT(button),"nextspace-popover-actions");
  if (menu && gtk_toggle_button_get_active(toggle) &&
      !g_object_get_data(G_OBJECT(button),"nextspace-original-control")) {
    GList *rows=gtk_container_get_children(GTK_CONTAINER(menu));
    gboolean populated=rows!=NULL;
    g_list_free(rows);
    GdkEvent *event=gtk_get_current_event();
    /* GTK has already applied the button's focus-on-click policy. Keep the
     * current responder so cancellation returns to the invoking control. */
    /* A checked action belongs to the menu. The button remains available
     * to dismiss it, regardless of which action has the checkmark. */
    gboolean shown=populated && present_choice(GTK_WIDGET(button),GTK_WIDGET(menu),-1,event);
    if (event) gdk_event_free(event);
    if (shown) {
      g_signal_handlers_disconnect_by_func(menu,menu_finished,button);
      g_signal_connect_object(menu,"selection-done",G_CALLBACK(menu_finished),button,0);
      return;
    }
    if (menu==g_object_get_data(G_OBJECT(button),"nextspace-popover-actions")) {
      gtk_menu_detach(menu);
      g_object_set_data(G_OBJECT(button),"nextspace-popover-actions",NULL);
      menu=NULL;
    }
  }
  if (menu && !gtk_toggle_button_get_active(toggle) &&
      g_object_get_data(G_OBJECT(menu),"nextspace-popup-choice")) {
    nextspace_gtk3_menu_popdown(menu);
    if (menu==g_object_get_data(G_OBJECT(button),"nextspace-popover-actions")) {
      gtk_menu_detach(menu);
      g_object_set_data(G_OBJECT(button),"nextspace-popover-actions",NULL);
      return;
    }
  }
  if (original_menu_toggled) original_menu_toggled(toggle);
}

void nextspace_gtk3_init_choices(void)
{
  GtkToggleButtonClass *klass=g_type_class_ref(GTK_TYPE_MENU_BUTTON);
  original_menu_toggled=klass->toggled;
  klass->toggled=menu_toggled;
}

void nextspace_gtk3_attach_choice(GtkWidget *widget)
{
  if (!GTK_IS_COMBO_BOX(widget) ||
      g_object_get_data(G_OBJECT(widget),"nextspace-original-control") ||
      g_object_get_data(G_OBJECT(widget),"nextspace-combo-attached")) return;
  gboolean editable=gtk_combo_box_get_has_entry(GTK_COMBO_BOX(widget));
  GtkWidget *child=gtk_bin_get_child(GTK_BIN(widget));
  GtkWidget *button=editable ? combo_button(widget) : NULL;
  if (editable ? !GTK_IS_ENTRY(child) || !button : !GTK_IS_CELL_VIEW(child)) return;
  g_object_set_data(G_OBJECT(widget),"nextspace-combo-attached",GINT_TO_POINTER(1));
  if (editable) {
    bind_combo_input(button,widget);
    g_signal_connect_after(widget,"draw",G_CALLBACK(combo_draw),NULL);
  } else {
    bind_combo_input(widget,widget);
    g_signal_connect(widget,"draw",G_CALLBACK(combo_draw),NULL);
  }
  g_signal_connect(widget,"popup",G_CALLBACK(combo_popup),NULL);
}
