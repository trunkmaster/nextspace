/* Keep GTK3 dialogs usable on a small logical work area.
 * GPL-2.0-or-later. */
#include <gtk/gtk.h>
#include <gdk/gdkwayland.h>
#include "GtkWorkAreas.h"
#include "../../Protocols/nextspace-geometry.h"

static const char viewport_key[] = "nextspace-dialog-scroll-wrapper";
static const char compact_navigation_key[] = "nextspace-compact-dialog-navigation";
static const char active_page_height_key[] = "nextspace-dialog-active-page-height";
static const char chooser_window_key[] = "nextspace-file-chooser-window";

typedef GtkViewport NXSDialogViewport;
typedef GtkViewportClass NXSDialogViewportClass;
G_GNUC_INTERNAL GType nxs_dialog_viewport_get_type(void);
G_DEFINE_TYPE(NXSDialogViewport,nxs_dialog_viewport,GTK_TYPE_VIEWPORT)

static GtkWidget *focused_descendant(GtkWidget *child)
{
  GtkWidget *next;
  while (GTK_IS_CONTAINER(child) &&
         (next=gtk_container_get_focus_child(GTK_CONTAINER(child)))) child=next;
  return child;
}

static gboolean pointer_focused_child(GtkWidget *child)
{
  if (!child) return FALSE;
  GdkEvent *event=gtk_get_current_event();
  if (!event) return FALSE;
  GdkEventType type=gdk_event_get_event_type(event);
  GtkWidget *source=gtk_get_event_widget(event);
  gdk_event_free(event);
  if (!source || !(type==GDK_BUTTON_PRESS || type==GDK_BUTTON_RELEASE ||
                   type==GDK_2BUTTON_PRESS || type==GDK_3BUTTON_PRESS ||
                   type==GDK_TOUCH_BEGIN || type==GDK_TOUCH_END)) return FALSE;

  return source==child || gtk_widget_is_ancestor(source,child) ||
         gtk_widget_is_ancestor(child,source);
}

static gboolean tree_cursor_in_view(GtkWidget *widget,GtkViewport *viewport)
{
  if (!GTK_IS_TREE_VIEW(widget) || !gtk_widget_get_mapped(widget)) return FALSE;
  GdkWindow *view=gtk_viewport_get_view_window(viewport);
  if (!view) return FALSE;
  GtkTreeView *tree=GTK_TREE_VIEW(widget);
  g_autoptr(GtkTreePath) path=NULL;
  gtk_tree_view_get_cursor(tree,&path,NULL);
  if (!path) return FALSE;

  GdkRectangle row;
  gtk_tree_view_get_background_area(tree,path,NULL,&row);
  int y;
  gtk_tree_view_convert_bin_window_to_widget_coords(tree,0,row.y,NULL,&y);
  return row.height>0 && gtk_widget_translate_coordinates(widget,GTK_WIDGET(viewport),0,y,NULL,&y) &&
         y>=0 && y+row.height<=gdk_window_get_height(view);
}

static void dialog_viewport_set_focus_child(GtkContainer *container,GtkWidget *child)
{
  GtkContainerClass *parent=GTK_CONTAINER_CLASS(nxs_dialog_viewport_parent_class);
  GtkWidget *focus=focused_descendant(child);
  gboolean direct_click=pointer_focused_child(focus);
  gboolean keep_vertical=direct_click || tree_cursor_in_view(focus,GTK_VIEWPORT(container));
  if (!keep_vertical) {
    parent->set_focus_child(container,child);
    return;
  }

  /* A direct click has already reached its target. Revealing the whole
     focused child can shift rows underneath the second click or after a
     cell editor returns keyboard focus to its visible row. */
  GtkAdjustment *horizontal=direct_click?gtk_container_get_focus_hadjustment(container):NULL;
  GtkAdjustment *vertical=gtk_container_get_focus_vadjustment(container);
  g_autoptr(GtkAdjustment) saved_horizontal=horizontal?g_object_ref(horizontal):NULL;
  g_autoptr(GtkAdjustment) saved_vertical=vertical?g_object_ref(vertical):NULL;
  if (saved_horizontal) gtk_container_set_focus_hadjustment(container,NULL);
  gtk_container_set_focus_vadjustment(container,NULL);
  parent->set_focus_child(container,child);
  if (saved_horizontal) gtk_container_set_focus_hadjustment(container,saved_horizontal);
  gtk_container_set_focus_vadjustment(container,saved_vertical);
}

static void nxs_dialog_viewport_class_init(NXSDialogViewportClass *klass)
{ GTK_CONTAINER_CLASS(klass)->set_focus_child=dialog_viewport_set_focus_child; }

static void nxs_dialog_viewport_init(NXSDialogViewport *viewport)
{ (void)viewport; }

GtkWidget *nextspace_gtk3_dialog_viewport(GtkWidget *child)
{
  for (GtkWidget *p=gtk_widget_get_parent(child);p;p=gtk_widget_get_parent(p))
    if (g_object_get_data(G_OBJECT(p),viewport_key)) return gtk_bin_get_child(GTK_BIN(p));
  return NULL;
}

/* A fixed preferences window can have its own scrolling sidebar and footer
 * actions. Give its page stack the viewport so both remain accessible. */
static GtkWidget *navigation_sidebar(GtkWidget *widget)
{
  while (widget) {
    if (GTK_IS_STACK_SIDEBAR(widget) || GTK_IS_LIST_BOX(widget) || GTK_IS_TREE_VIEW(widget)) return widget;
    widget=GTK_IS_BIN(widget)?gtk_bin_get_child(GTK_BIN(widget)):NULL;
  }
  return NULL;
}

static gboolean reveal_sidebar_selection(gpointer data)
{
  GtkListBox *list=GTK_LIST_BOX(data);
  g_object_set_data(G_OBJECT(list),"nextspace-sidebar-reveal",NULL);
  GtkListBoxRow *row=gtk_list_box_get_selected_row(list);
  GtkWidget *viewport=gtk_widget_get_ancestor(GTK_WIDGET(list),GTK_TYPE_VIEWPORT);
  if (!row || !viewport || !gtk_widget_get_mapped(GTK_WIDGET(row))) return G_SOURCE_REMOVE;
  GtkWidget *body=gtk_bin_get_child(GTK_BIN(viewport));
  int x,y;
  if (body && gtk_widget_translate_coordinates(GTK_WIDGET(row),body,0,0,&x,&y)) {
    GtkAllocation allocation;
    gtk_widget_get_allocation(body,&allocation);
    y+=allocation.y;
    gtk_adjustment_clamp_page(gtk_scrollable_get_vadjustment(GTK_SCROLLABLE(viewport)),
                              y,y+gtk_widget_get_allocated_height(GTK_WIDGET(row)));
  }
  return G_SOURCE_REMOVE;
}

static gboolean sidebar_scrolled(GtkWidget *sidebar,GdkEventScroll *event,GtkWidget *scroll)
{
  g_object_set_data(G_OBJECT(scroll),"nextspace-sidebar-scrolled",GINT_TO_POINTER(1));
  return FALSE;
}

static void queue_sidebar_selection(GtkListBox *list)
{
  if (g_object_get_data(G_OBJECT(list),"nextspace-sidebar-reveal")) return;
  g_object_set_data(G_OBJECT(list),"nextspace-sidebar-reveal",GINT_TO_POINTER(1));
  g_idle_add_full(G_PRIORITY_DEFAULT_IDLE,reveal_sidebar_selection,g_object_ref(list),g_object_unref);
}

static void sidebar_page_size_changed(GtkAdjustment *adjustment,GParamSpec *property,GtkListBox *list)
{
  /* GtkViewport may notify again with the same pixel height while scrolling. */
  int height=gtk_adjustment_get_page_size(adjustment);
  if (GPOINTER_TO_INT(g_object_get_data(G_OBJECT(list),"nextspace-sidebar-page-height"))==height) return;
  g_object_set_data(G_OBJECT(list),"nextspace-sidebar-page-height",GINT_TO_POINTER(height));
  queue_sidebar_selection(list);
}

static void selection_changed(GtkListBox *list,GtkListBoxRow *row,GtkWidget *scroll)
{
  if (!row || !gtk_widget_get_visible(scroll)) return;
  if (g_object_steal_data(G_OBJECT(scroll),"nextspace-sidebar-scrolled")) {
    GtkWidget *owner=gtk_widget_get_ancestor(GTK_WIDGET(list),GTK_TYPE_SCROLLED_WINDOW);
    if (owner && gtk_scrolled_window_get_kinetic_scrolling(GTK_SCROLLED_WINDOW(owner))) {
      /* GTK's overshoot animation can write the old scroll position on the
       * next frame. End that gesture when navigation selects another row. */
      g_object_freeze_notify(G_OBJECT(owner));
      gtk_scrolled_window_set_kinetic_scrolling(GTK_SCROLLED_WINDOW(owner),FALSE);
      gtk_scrolled_window_set_kinetic_scrolling(GTK_SCROLLED_WINDOW(owner),TRUE);
      g_object_thaw_notify(G_OBJECT(owner));
    }
  }
  queue_sidebar_selection(list);
}

static GtkWidget *split_content(GtkWidget *box, GtkWidget **sidebar)
{
  if (!GTK_IS_BOX(box) ||
      (gtk_orientable_get_orientation(GTK_ORIENTABLE(box))!=GTK_ORIENTATION_HORIZONTAL &&
       !g_object_get_data(G_OBJECT(box),compact_navigation_key)))
    return NULL;
  GList *children=gtk_container_get_children(GTK_CONTAINER(box));
  GtkWidget *content=NULL;
  if (g_list_length(children)==2) {
    GtkWidget *a=children->data,*b=children->next->data;
    GtkWidget *navigation=NULL;
    if (navigation_sidebar(a)) { content=b; navigation=a; }
    else if (navigation_sidebar(b)) { content=a; navigation=b; }
    if (content && (GTK_IS_STACK(content) || g_object_get_data(G_OBJECT(content),viewport_key)))
      *sidebar=navigation;
    else
      content=NULL;
  }
  g_list_free(children);
  return content;
}

static GtkWidget *dialog_body(GtkWindow *window, GtkWidget *root)
{
  if (GTK_IS_SHORTCUTS_WINDOW(window)) {
    /* GtkShortcutsWindow only accepts shortcut sections through its add
     * method. Fit the page stack inside its existing box, below search. */
    if (!GTK_IS_BOX(root)) return NULL;
    g_autoptr(GList) children = gtk_container_get_children(GTK_CONTAINER(root));
    for (GList *entry = children; entry; entry = entry->next) {
      GtkWidget *child = entry->data;
      if (g_object_get_data(G_OBJECT(child), viewport_key)) return child;
      if (GTK_IS_STACK(child)) {
        GtkStack *stack = GTK_STACK(child);
        if (gtk_stack_get_transition_type(stack) == GTK_STACK_TRANSITION_TYPE_CROSSFADE)
          gtk_stack_set_transition_type(stack, GTK_STACK_TRANSITION_TYPE_NONE);
        return child;
      }
    }
    return NULL;
  }
  if (!GTK_IS_DIALOG(window) || !GTK_IS_BOX(root)) return root;

  /* Keep the original action area outside the scrolling viewport when GTK
   * packs the dialog body and its footer as separate siblings. */
  G_GNUC_BEGIN_IGNORE_DEPRECATIONS
  GtkWidget *actions = gtk_dialog_get_action_area(GTK_DIALOG(window));
  G_GNUC_END_IGNORE_DEPRECATIONS
  if (!actions || !gtk_widget_is_ancestor(actions, root)) return root;

  GtkWidget *body = NULL;
  GList *children = gtk_container_get_children(GTK_CONTAINER(root));
  for (GList *entry = children; entry; entry = entry->next) {
    GtkWidget *child = entry->data;
    if (child == actions || gtk_widget_is_ancestor(actions, child)) continue;
    if (body) {
      body = NULL;
      break;
    }
    body = child;
  }
  g_list_free(children);
  return body ? body : root;
}

static GtkWidget *dialog_content(GtkWidget *root, GtkWidget **sidebar)
{
  GtkWidget *content=split_content(root,sidebar);
  if (!content && GTK_IS_BOX(root)) {
    GList *children=gtk_container_get_children(GTK_CONTAINER(root));
    for (GList *p=children;!content && p;p=p->next) content=split_content(p->data,sidebar);
    g_list_free(children);
  }
  return content?content:root;
}

static void use_active_page_height(GtkWidget *body,gboolean enabled)
{
  if (!GTK_IS_STACK(body)) return;
  GtkStack *stack=GTK_STACK(body);
  if (enabled && gtk_stack_get_vhomogeneous(stack)) {
    g_object_set_data(G_OBJECT(stack),active_page_height_key,GINT_TO_POINTER(1));
    gtk_stack_set_vhomogeneous(stack,FALSE);
  } else if (!enabled && g_object_steal_data(G_OBJECT(stack),active_page_height_key)) {
    gtk_stack_set_vhomogeneous(stack,TRUE);
  }
}

static void preferred_dialog_body(GtkWidget *body,GtkRequisition *natural)
{
  gtk_widget_get_preferred_size(body,NULL,natural);
  if (!g_object_get_data(G_OBJECT(body),active_page_height_key)) return;

  /* Keep the outer frame sized for the whole stack. Its viewport lays out
     only the active page, so an existing table scroller can fit the view. */
  GtkWidget *active=gtk_stack_get_visible_child(GTK_STACK(body));
  if (!active) return;
  int active_height;
  gtk_widget_get_preferred_height(active,NULL,&active_height);
  int tallest=active_height;
  GList *pages=gtk_container_get_children(GTK_CONTAINER(body));
  for (GList *p=pages;p;p=p->next) {
    if (!gtk_widget_get_visible(p->data)) continue;
    int height;
    gtk_widget_get_preferred_height(p->data,NULL,&height);
    tallest=MAX(tallest,height);
  }
  g_list_free(pages);
  natural->height+=tallest-active_height;
}

typedef struct {
  int height_request;
  gboolean expand;
} CompactNavigation;

/* On a narrow work area, use the full width for the settings page when its
 * navigation already has a scroller. Keep the existing controls and packing
 * so a larger work area can restore the original layout. */
static void fit_navigation(GtkWidget *window, GtkWidget *split, GtkWidget *sidebar,
                           const GtkRequisition *page, int width, int height)
{
  GtkWidget *navigation=navigation_sidebar(sidebar);
  if (!navigation || !gtk_widget_get_ancestor(navigation,GTK_TYPE_SCROLLED_WINDOW)) return;

  GtkRequisition split_size, window_size, side_size;
  gtk_widget_get_preferred_size(split,NULL,&split_size);
  gtk_widget_get_preferred_size(window,NULL,&window_size);
  gtk_widget_get_preferred_size(sidebar,NULL,&side_size);
  width-=MAX(0,window_size.width-split_size.width);
  height-=MAX(0,window_size.height-split_size.height);
  int side_by_side=side_size.width+gtk_box_get_spacing(GTK_BOX(split))+page->width;
  gboolean compact=width>=page->width && width<side_by_side && height>0;
  CompactNavigation *state=g_object_get_data(G_OBJECT(split),compact_navigation_key);

  int request_width,request_height;
  gtk_widget_get_size_request(sidebar,&request_width,&request_height);
  if (!compact) {
    if (!state) return;
    gtk_orientable_set_orientation(GTK_ORIENTABLE(split),GTK_ORIENTATION_HORIZONTAL);
    gtk_container_child_set(GTK_CONTAINER(split),sidebar,"expand",state->expand,NULL);
    gtk_widget_set_size_request(sidebar,request_width,state->height_request);
    g_object_set_data(G_OBJECT(split),compact_navigation_key,NULL);
    return;
  }

  if (!state) {
    state=g_new(CompactNavigation,1);
    state->height_request=request_height;
    gtk_container_child_get(GTK_CONTAINER(split),sidebar,"expand",&state->expand,NULL);
    g_object_set_data_full(G_OBJECT(split),compact_navigation_key,state,g_free);
    gtk_container_child_set(GTK_CONTAINER(split),sidebar,"expand",FALSE,NULL);
    gtk_orientable_set_orientation(GTK_ORIENTABLE(split),GTK_ORIENTATION_VERTICAL);
  }
  int navigation_height;
  gtk_widget_get_preferred_height(navigation,NULL,&navigation_height);
  int compact_height=MAX(1,MIN(navigation_height,height/3));
  if (request_height!=compact_height)
    gtk_widget_set_size_request(sidebar,request_width,compact_height);
}

static void replace_content(GtkContainer *parent,GtkWidget *old,GtkWidget *replacement)
{
  if (GTK_IS_BOX(parent)) {
    GtkBox *box=GTK_BOX(parent);
    gboolean expand,fill;
    guint padding;
    int position;
    GtkPackType pack;
    gtk_box_query_child_packing(box,old,&expand,&fill,&padding,&pack);
    gtk_container_child_get(parent,old,"position",&position,NULL);
    gtk_container_remove(parent,old);
    gtk_container_add(parent,replacement);
    gtk_box_set_child_packing(box,replacement,expand,fill,padding,pack);
    gtk_box_reorder_child(box,replacement,position);
  } else {
    gtk_container_remove(parent,old);
    gtk_container_add(parent,replacement);
  }
}

static gboolean dialog_window(GtkWindow *window)
{
  return gtk_window_get_modal(window) || gtk_window_get_transient_for(window) ||
    gtk_window_get_type_hint(window) == GDK_WINDOW_TYPE_HINT_DIALOG;
}

static gboolean fixed_dialog(GtkWindow *window)
{
  return !gtk_window_get_resizable(window) && dialog_window(window);
}

typedef struct {
  GtkRequisition original, fitted;
} DialogSizeRequest;

static void fit_dialog_request(GtkWidget *widget, const GdkRectangle *area,
                               int frame_width, int frame_height)
{
  const char *key = "nextspace-dialog-size-request";
  GtkRequisition current;
  gtk_widget_get_size_request(widget, &current.width, &current.height);
  DialogSizeRequest *saved = g_object_get_data(G_OBJECT(widget), key);
  GtkRequisition original = current;
  if (saved) {
    if (current.width == saved->fitted.width) original.width = saved->original.width;
    if (current.height == saved->fitted.height) original.height = saved->original.height;
  }

  GtkRequisition fitted = original;
  if (area) {
    fitted.width = MIN(fitted.width, MAX(1, area->width - frame_width));
    fitted.height = MIN(fitted.height, MAX(1, area->height - frame_height));
  }
  if (fitted.width == original.width && fitted.height == original.height) {
    g_object_set_data(G_OBJECT(widget), key, NULL);
  } else {
    if (!saved) {
      saved = g_new(DialogSizeRequest, 1);
      g_object_set_data_full(G_OBJECT(widget), key, saved, g_free);
    }
    *saved = (DialogSizeRequest){ original, fitted };
  }
  if (fitted.width != current.width || fitted.height != current.height)
    gtk_widget_set_size_request(widget, fitted.width, fitted.height);
}

static gboolean cancel_chooser(GtkWindow *window, GdkEventKey *event, gpointer unused)
{
  if (event->keyval != GDK_KEY_Escape || (event->state & gtk_accelerator_get_default_mod_mask()) ||
      g_strcmp0(g_getenv("NEXTSPACE_NATIVE_CONTROLS"), "off") == 0 ||
      g_object_get_data(G_OBJECT(window), "nextspace-original-control")) return FALSE;

  /* Escape normally emits GtkDialog::close. Some choosers connect that
   * signal to confirmation even though they provide a Cancel action. */
  guint close = g_signal_lookup("close", GTK_TYPE_DIALOG);
  if (!g_signal_has_handler_pending(window, close, 0, FALSE)) return FALSE;
  GtkWidget *button = gtk_dialog_get_widget_for_response(GTK_DIALOG(window), GTK_RESPONSE_CANCEL);
  if (!GTK_IS_BUTTON(button) || !gtk_widget_get_mapped(button) || !gtk_widget_is_sensitive(button)) return FALSE;

  /* Give the focused child, including search, the opportunity to dismiss
   * its own interaction before closing the chooser. */
  g_autoptr(GtkWidget) cancel = g_object_ref(button);
  if (!gtk_window_propagate_key_event(window, event) &&
      gtk_widget_get_mapped(cancel) && gtk_widget_is_sensitive(cancel))
    gtk_button_clicked(GTK_BUTTON(cancel));
  return TRUE;
}

static void find_file_chooser(GtkWidget *widget, gpointer data)
{
  GtkWidget **found = data;
  if (*found || !gtk_widget_get_visible(widget) || !gtk_widget_get_child_visible(widget)) return;
  if (GTK_IS_FILE_CHOOSER_WIDGET(widget)) *found = widget;
  else if (GTK_IS_CONTAINER(widget))
    gtk_container_foreach(GTK_CONTAINER(widget), find_file_chooser, found);
}

static void release_dialog_owner(GtkWindow *window, GtkWindow *owner)
{
  g_signal_handlers_disconnect_by_func(window, release_dialog_owner, owner);
  if (gtk_window_get_transient_for(window) == owner)
    gtk_window_set_transient_for(window, NULL);
}

/* Give a parentless dialog or embedded file chooser an owner for this
 * presentation so the compositor can retain the application menu. */
static void attach_dialog_owner(GtkWindow *window)
{
  if (gtk_window_get_transient_for(window)) return;
  GtkWindowGroup *group = gtk_window_get_group(window);
  GtkApplication *app = gtk_window_get_application(window);
  GdkDisplay *display = gtk_widget_get_display(GTK_WIDGET(window));
  g_autoptr(GdkEvent) event = gtk_get_current_event();
  GtkWidget *source = event ? gtk_get_event_widget(event) : NULL;
  GtkWidget *origin = source ? gtk_widget_get_toplevel(source) : NULL;
  /* The default group's explicit member list omits ungrouped windows. */
  g_autoptr(GList) windows = gtk_window_list_toplevels();
  GtkWindow *owner = NULL;
  gboolean ambiguous = FALSE;
  for (GList *item = windows; item; item = item->next) {
    GtkWindow *candidate = item->data;
    if (candidate == window || gtk_window_get_group(candidate) != group ||
        !gtk_widget_get_mapped(GTK_WIDGET(candidate)) ||
        gtk_window_get_application(candidate) != app ||
        gtk_widget_get_display(GTK_WIDGET(candidate)) != display) continue;
    if (GTK_WIDGET(candidate) == origin) {
      owner = candidate;
      ambiguous = FALSE;
      break;
    }
    if (gtk_window_is_active(candidate)) {
      ambiguous = owner != NULL;
      owner = candidate;
    }
  }
  if (!owner || ambiguous) return;
  gtk_window_set_transient_for(window, owner);
  g_signal_connect_object(window, "unmap", G_CALLBACK(release_dialog_owner), owner, 0);
}

static void find_places_sidebar(GtkWidget *child, gpointer data)
{
  GtkWidget **found = data;
  if (*found) return;
  if (GTK_IS_PLACES_SIDEBAR(child)) *found = child;
  else if (GTK_IS_CONTAINER(child))
    gtk_container_foreach(GTK_CONTAINER(child), find_places_sidebar, found);
}

static void fit_file_chooser(GtkWindow *window, int available_width, int available_height)
{
  typedef struct { int original, applied; } SidebarHeight;
  GtkWidget *widget = GTK_WIDGET(window);
  GtkWidget *sidebar = g_object_get_data(G_OBJECT(window), "nextspace-chooser-sidebar");
  if (!sidebar || gtk_widget_get_toplevel(sidebar) != widget) {
    sidebar = NULL;
    find_places_sidebar(widget, &sidebar);
    g_object_set_data_full(G_OBJECT(window), "nextspace-chooser-sidebar",
                           sidebar ? g_object_ref(sidebar) : NULL, g_object_unref);
  }
  int width = gtk_widget_get_allocated_width(widget);
  int height = gtk_widget_get_allocated_height(widget);
  if (sidebar && gtk_widget_get_mapped(sidebar)) {
    /* The places list already scrolls. Its requested height can otherwise
       force the name field and action buttons outside the work area. */
    int request_width, request_height;
    gtk_widget_get_size_request(sidebar, &request_width, &request_height);
    SidebarHeight *request = g_object_get_data(G_OBJECT(sidebar), "nextspace-chooser-height");
    if (!request) {
      request = g_new(SidebarHeight, 1);
      request->original = request->applied = request_height;
      g_object_set_data_full(G_OBJECT(sidebar), "nextspace-chooser-height", request, g_free);
    }
    if (request_height != request->applied) request->original = request_height;
    int other_height = MAX(0, height - gtk_widget_get_allocated_height(sidebar));
    int target = MIN(request->original, MAX(1, available_height - other_height));
    if (request_height != target)
      gtk_widget_set_size_request(sidebar, request_width, target);
    request->applied = target;
  }
  if (width > available_width || height > available_height)
    gtk_window_resize(window, MIN(width, available_width), MIN(height, available_height));
}

static void size_dialog_viewport(GtkWidget *viewport, gboolean resizable, int width, int height)
{
  if (resizable) {
    GtkScrolledWindow *scroll=GTK_SCROLLED_WINDOW(viewport);
    gtk_scrolled_window_set_max_content_width(scroll,width);
    gtk_scrolled_window_set_max_content_height(scroll,height);
    gtk_scrolled_window_set_propagate_natural_width(scroll,TRUE);
    gtk_scrolled_window_set_propagate_natural_height(scroll,TRUE);
  } else {
    int old_width,old_height;
    gtk_widget_get_size_request(viewport,&old_width,&old_height);
    if (width!=old_width || height!=old_height)
      gtk_widget_set_size_request(viewport,width,height);
  }
}

static gboolean fit_dialog(gpointer data)
{
  GtkWidget *widget = data;
  GtkWindow *window = GTK_WINDOW(widget);
  g_object_set_data(G_OBJECT(window), "nextspace-dialog-fit-pending", NULL);
  if (!gtk_widget_get_mapped(widget) || gtk_widget_in_destruction(widget)) return G_SOURCE_REMOVE;
  GdkDisplay *display = gtk_widget_get_display(widget);
  GdkMonitor *monitor = gdk_display_get_monitor_at_window(display, gtk_widget_get_window(widget));
  GdkRectangle bounds;
  const GdkRectangle *area = nxs_gtk_monitor_work_area(monitor, &bounds) ? &bounds : NULL;
  GtkStyleContext *style = gtk_widget_get_style_context(widget);
  gboolean server_frame = gtk_window_get_decorated(window) &&
    (gtk_style_context_has_class(style, "nextspace-server-frame") ||
     !gtk_style_context_has_class(style, GTK_STYLE_CLASS_CSD));
  int frame_width = server_frame ? 2 * NS_FRAME_BORDER_WIDTH : 0;
  int frame_height = server_frame ? NS_FRAME_TITLE_HEIGHT + NS_FRAME_RESIZE_HEIGHT : 0;
  gboolean resizable=gtk_window_get_resizable(window);
  fit_dialog_request(widget, fixed_dialog(window) ? area : NULL, frame_width, frame_height);
  if (g_object_get_data(G_OBJECT(window), chooser_window_key) && resizable) {
    if (area)
      fit_file_chooser(window, MAX(1, area->width - frame_width), MAX(1, area->height - frame_height));
    return G_SOURCE_REMOVE;
  }
  GtkWidget *root = gtk_bin_get_child(GTK_BIN(window));
  if (!root || !gtk_widget_get_visible(root)) return G_SOURCE_REMOVE;
  root = dialog_body(window, root);
  if (!root) return G_SOURCE_REMOVE;
  GtkWidget *sidebar = NULL;
  root = dialog_content(root, &sidebar);
  GtkContainer *parent = GTK_CONTAINER(gtk_widget_get_parent(root));
  gboolean wrapped = g_object_get_data(G_OBJECT(root), viewport_key) != NULL;
  GtkWidget *body = root;
  if (wrapped) {
    GtkWidget *viewport = gtk_bin_get_child(GTK_BIN(root));
    GtkWidget *canvas = viewport ? gtk_bin_get_child(GTK_BIN(viewport)) : NULL;
    g_autoptr(GList) children = canvas ? gtk_container_get_children(GTK_CONTAINER(canvas)) : NULL;
    body = children ? children->data : NULL;
    if (!body) return G_SOURCE_REMOVE;
  }
  GtkRequisition natural, root_size, window_size;
  if (resizable)
    gtk_widget_get_preferred_size(body,&natural,NULL);
  else
    preferred_dialog_body(body,&natural);
  if (sidebar)
    fit_navigation(widget,GTK_WIDGET(parent),sidebar,&natural,
                   area && fixed_dialog(window) ? area->width-frame_width : 0,
                   area && fixed_dialog(window) ? area->height-frame_height : 0);
  gtk_widget_get_preferred_size(root, NULL, &root_size);
  gtk_widget_get_preferred_size(widget, NULL, &window_size);
  int width = natural.width, height = natural.height;
  if (area && dialog_window(window)) {
    /* Retain title bars, container borders and other fixed window chrome. */
    int chrome_x = MAX(0, window_size.width - root_size.width);
    int chrome_y = MAX(0, window_size.height - root_size.height);
    chrome_x += frame_width;
    chrome_y += frame_height;
    int available_width = MAX(1, area->width - chrome_x);
    int available_height = MAX(1, area->height - chrome_y);
    if (wrapped) {
      /* When one axis overflows, allow room for its scrollbar before
         introducing a second one. Use this theme's actual requisition. */
      GtkScrolledWindow *scroll = GTK_SCROLLED_WINDOW(root);
      int spacing = GTK_SCROLLED_WINDOW_GET_CLASS(scroll)->scrollbar_spacing;
      if (spacing < 0) gtk_widget_style_get(root,"scrollbar-spacing",&spacing,NULL);
      if (height > available_height && width <= available_width) {
        int bar_width;
        gtk_widget_get_preferred_width(gtk_scrolled_window_get_vscrollbar(scroll),&bar_width,NULL);
        width += bar_width + spacing;
      } else if (width > available_width && height <= available_height) {
        int bar_height;
        gtk_widget_get_preferred_height(gtk_scrolled_window_get_hscrollbar(scroll),&bar_height,NULL);
        height += bar_height + spacing;
      }
    }
    width = MIN(width, available_width);
    height = MIN(height, available_height);
    if (resizable) {
      int current_width=gtk_widget_get_allocated_width(widget);
      int current_height=gtk_widget_get_allocated_height(widget);
      int fit_width=MIN(current_width,MAX(1,area->width-frame_width));
      int fit_height=MIN(current_height,MAX(1,area->height-frame_height));
      if (fit_width!=current_width || fit_height!=current_height)
        gtk_window_resize(window,fit_width,fit_height);
    }
  }
  gboolean overflow = width < natural.width || height < natural.height;
  if (overflow == wrapped) {
    if (wrapped) size_dialog_viewport(root,resizable,width,height);
    return G_SOURCE_REMOVE;
  }
  GtkWidget *focus = gtk_window_get_focus(window);
  if (focus) g_object_ref(focus);
  g_object_ref(body);
  if (overflow) {
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    GtkWidget *viewport = g_object_new(nxs_dialog_viewport_get_type(),NULL);
    /* Give GTK's viewport cache a transparent child. An opaque notebook
       can leave its outer margins undrawn when the cache scrolls. */
    GtkWidget *canvas = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(viewport), GTK_STYLE_CLASS_BACKGROUND);
    gtk_viewport_set_shadow_type(GTK_VIEWPORT(viewport), GTK_SHADOW_NONE);
    size_dialog_viewport(scroll,resizable,width,height);
    g_object_set_data(G_OBJECT(scroll), viewport_key, GINT_TO_POINTER(1));
    if (sidebar && !resizable) use_active_page_height(body,TRUE);
    replace_content(parent,body,scroll);
    gtk_box_pack_start(GTK_BOX(canvas), body, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(viewport), canvas);
    gtk_container_add(GTK_CONTAINER(scroll), viewport);
    gtk_container_set_focus_hadjustment(GTK_CONTAINER(viewport),
                                      gtk_scrolled_window_get_hadjustment(GTK_SCROLLED_WINDOW(scroll)));
    gtk_container_set_focus_vadjustment(GTK_CONTAINER(viewport),
                                      gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(scroll)));
    gtk_widget_show(canvas);
    gtk_widget_show(viewport);
    gtk_widget_show(scroll);
    if (GTK_IS_BOX(parent)) {
      GList *children=gtk_container_get_children(parent);
      for (GList *p=children;p;p=p->next) {
        GtkWidget *sidebar=navigation_sidebar(p->data);
        if (GTK_IS_LIST_BOX(sidebar)) {
          GtkWidget *owner=gtk_widget_get_ancestor(sidebar,GTK_TYPE_SCROLLED_WINDOW);
          if (owner) {
            g_signal_connect_object(owner,"scroll-event",G_CALLBACK(sidebar_scrolled),scroll,0);
            GtkAdjustment *adjustment=gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(owner));
            if (!g_signal_handler_find(adjustment,G_SIGNAL_MATCH_FUNC|G_SIGNAL_MATCH_DATA,0,0,NULL,
                                       sidebar_page_size_changed,sidebar))
              g_signal_connect_object(adjustment,"notify::page-size",G_CALLBACK(sidebar_page_size_changed),sidebar,0);
          }
          g_signal_connect_object(sidebar,"row-selected",G_CALLBACK(selection_changed),scroll,0);
          selection_changed(GTK_LIST_BOX(sidebar),gtk_list_box_get_selected_row(GTK_LIST_BOX(sidebar)),scroll);
        }
      }
      g_list_free(children);
    }
  } else {
    gtk_container_remove(GTK_CONTAINER(gtk_widget_get_parent(body)), body);
    use_active_page_height(body,FALSE);
    replace_content(parent,root,body);
  }
  if (focus && gtk_widget_get_toplevel(focus) == widget) gtk_widget_grab_focus(focus);
  g_clear_object(&focus);
  g_object_unref(body);
  return G_SOURCE_REMOVE;
}

static void queue_fit(GtkWidget *widget)
{
  if (g_object_get_data(G_OBJECT(widget), "nextspace-dialog-fit-pending")) return;
  g_object_set_data(G_OBJECT(widget), "nextspace-dialog-fit-pending", GINT_TO_POINTER(1));
  /* Apply new work-area bounds before GTK's resize and redraw idles. */
  g_idle_add_full(G_PRIORITY_HIGH_IDLE, fit_dialog, g_object_ref(widget), g_object_unref);
}

static void resized(GtkWidget *widget, GtkAllocation *allocation, gpointer unused)
{ queue_fit(widget); }

static void update_dialogs(GdkDisplay *display)
{
  GList *windows = gtk_window_list_toplevels();
  for (GList *i = windows; i; i = i->next)
    if (gtk_widget_get_display(i->data) == display &&
        g_object_get_data(G_OBJECT(i->data), "nextspace-observed-dialog"))
      queue_fit(i->data);
  g_list_free(windows);
}

static void owner_unmapped(GtkWidget *owner, GtkWidget *alert);

static void release_alert(GtkWidget *alert, GtkWidget *owner)
{
  g_signal_handlers_disconnect_by_func(owner, owner_unmapped, alert);
  g_signal_handlers_disconnect_by_func(alert, release_alert, owner);
  g_object_set_data(G_OBJECT(alert), "nextspace-alert-grab", NULL);
  if (gtk_widget_has_grab(alert) && !gtk_window_get_modal(GTK_WINDOW(alert)))
    gtk_grab_remove(alert);
  if (gtk_window_get_transient_for(GTK_WINDOW(alert)) == GTK_WINDOW(owner))
    gtk_window_set_transient_for(GTK_WINDOW(alert), NULL);
}

static void owner_unmapped(GtkWidget *owner, GtkWidget *alert)
{
  release_alert(alert, owner);
}

static void size_collation_preview(GtkWidget *dialog, GtkWidget *preview)
{
  (void)dialog;
  int width, height;
  gtk_widget_get_size_request(preview, &width, &height);
  /* GTK draws the two sheet stacks up to 51 logical pixels from center. */
  if (width < 102) gtk_widget_set_size_request(preview, 102, height);
}

static void attach_collation_preview(GtkWidget *dialog)
{
  if (g_object_get_data(G_OBJECT(dialog), "nextspace-original-control") ||
      g_strcmp0(g_getenv("NEXTSPACE_NATIVE_CONTROLS"), "off") == 0) return;

  GType type = g_type_from_name("GtkPrintUnixDialog");
  if (!type || !g_type_is_a(G_OBJECT_TYPE(dialog), type)) return;
  GObject *preview = gtk_widget_get_template_child(dialog, type, "collate_image");
  if (!GTK_IS_DRAWING_AREA(preview)) return;

  size_collation_preview(dialog, GTK_WIDGET(preview));
  /* GTK recomputes the drawing area's request when its style changes. */
  g_signal_connect_object(dialog, "style-updated", G_CALLBACK(size_collation_preview),
                          preview, G_CONNECT_AFTER);
}

/* GTK routes input to the modal grab even if a parentless message dialog
 * in the same window group has keyboard focus. Give that alert the grab
 * for this presentation and let GTK restore the previous one on dismissal. */
static void attach_blocked_alert(GtkWindow *window)
{
  if (!GTK_IS_MESSAGE_DIALOG(window) || gtk_window_get_transient_for(window) ||
      gtk_window_get_modal(window) || gtk_widget_has_grab(GTK_WIDGET(window)) ||
      g_object_get_data(G_OBJECT(window), "nextspace-original-control") ||
      g_strcmp0(g_getenv("NEXTSPACE_NATIVE_CONTROLS"), "off") == 0) return;
  GtkWindowGroup *group = gtk_window_get_group(window);
  GtkWidget *owner = gtk_window_group_get_current_grab(group);
  if (!GTK_IS_WINDOW(owner) || !gtk_widget_get_mapped(owner) ||
      gtk_widget_get_display(owner) != gtk_widget_get_display(GTK_WIDGET(window)) ||
      (!gtk_window_get_modal(GTK_WINDOW(owner)) &&
       !g_object_get_data(G_OBJECT(owner), "nextspace-alert-grab"))) return;
  gtk_window_set_transient_for(window, GTK_WINDOW(owner));
  gtk_grab_add(GTK_WIDGET(window));
  g_object_set_data(G_OBJECT(window), "nextspace-alert-grab", GINT_TO_POINTER(1));
  g_signal_connect_object(window, "unmap", G_CALLBACK(release_alert), owner, 0);
  g_signal_connect_object(owner, "unmap", G_CALLBACK(owner_unmapped), window, 0);
}

void nextspace_gtk3_observe_dialog(GtkWindow *window)
{
  GtkWidget *widget = GTK_WIDGET(window);
  GdkDisplay *display = gtk_widget_get_display(widget);
  if (!GDK_IS_WAYLAND_DISPLAY(display)) return;
  if (GTK_IS_ABOUT_DIALOG(window) &&
      !g_object_get_data(G_OBJECT(window), "nextspace-original-control") &&
      g_strcmp0(g_getenv("NEXTSPACE_NATIVE_CONTROLS"), "off") != 0) {
    /* The stock About, Credits and License pages have transparent
     * backgrounds. Swap those panels directly so their text never overlaps. */
    GObject *pages = gtk_widget_get_template_child(widget, GTK_TYPE_ABOUT_DIALOG, "stack");
    if (GTK_IS_STACK(pages) &&
        gtk_stack_get_transition_type(GTK_STACK(pages)) == GTK_STACK_TRANSITION_TYPE_OVER_UP_DOWN)
      gtk_stack_set_transition_type(GTK_STACK(pages), GTK_STACK_TRANSITION_TYPE_NONE);
  }
  attach_blocked_alert(window);
  GtkWidget *chooser = GTK_IS_FILE_CHOOSER(widget) ? widget : NULL;
  if (!chooser) find_file_chooser(widget, &chooser);
  g_object_set_data(G_OBJECT(window), chooser_window_key, GINT_TO_POINTER(chooser != NULL));
  if ((chooser && chooser != widget) ||
      (GTK_IS_DIALOG(window) &&
       !g_object_get_data(G_OBJECT(window), "nextspace-original-control") &&
       g_strcmp0(g_getenv("NEXTSPACE_NATIVE_CONTROLS"), "off") != 0))
    attach_dialog_owner(window);
  if (!fixed_dialog(window) && !chooser &&
      !(GTK_IS_DIALOG(window) && dialog_window(window))) return;
  nxs_gtk_observe_work_areas(display, update_dialogs);
  if (!g_object_get_data(G_OBJECT(window), "nextspace-observed-dialog")) {
    g_object_set_data(G_OBJECT(window), "nextspace-observed-dialog", GINT_TO_POINTER(1));
    attach_collation_preview(widget);
    if (GTK_IS_FILE_CHOOSER_DIALOG(window))
      g_signal_connect(window, "key-press-event", G_CALLBACK(cancel_chooser), NULL);
    g_signal_connect(window, "size-allocate", G_CALLBACK(resized), NULL);
  }
  queue_fit(widget);
}
