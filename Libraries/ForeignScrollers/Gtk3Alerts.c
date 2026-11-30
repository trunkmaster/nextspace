/* Use the original GNUstep alert for simple modal GtkMessageDialog windows.
 * GTK retains each source button and its response connections.
 * GPL-2.0-or-later. */
#include "../NativeUI/NativeUI.h"
#include <gtk/gtk.h>
#include <gdk/gdkwayland.h>
#include <string.h>

const char *nextspace_gtk3_foreign_parent(uintptr_t surface);
char *nextspace_gtk3_foreign_activation(void *window);

static const char binding_key[]="nextspace-native-message-alert";

typedef struct {
  GtkWidget *dialog, *parent;
  GtkWidget *buttons[3];
  unsigned count;
  NXSAlert *native;
  gulong destroy_handler, unmap_handler, response_handler;
} AlertBinding;

static void close_binding(AlertBinding *binding)
{
  if (!binding->native) return;
  NXSAlert *alert=binding->native;
  binding->native=NULL;
  g_object_set_data(G_OBJECT(binding->dialog),binding_key,NULL);
  if (gtk_widget_has_grab(binding->dialog)) gtk_grab_remove(binding->dialog);
  nxs_alert_destroy(alert);
}

static void close_when_unavailable(GtkWidget *widget,AlertBinding *binding)
{
  close_binding(binding);
}

static void release_binding(gpointer data)
{
  AlertBinding *binding=data;
  close_binding(binding);
  if (g_signal_handler_is_connected(binding->dialog,binding->destroy_handler))
    g_signal_handler_disconnect(binding->dialog,binding->destroy_handler);
  if (g_signal_handler_is_connected(binding->parent,binding->unmap_handler))
    g_signal_handler_disconnect(binding->parent,binding->unmap_handler);
  if (g_signal_handler_is_connected(binding->dialog,binding->response_handler))
    g_signal_handler_disconnect(binding->dialog,binding->response_handler);
  for (unsigned i=0; i<binding->count; i++) g_object_unref(binding->buttons[i]);
  g_object_unref(binding->dialog);
  g_object_unref(binding->parent);
  g_free(binding);
}

static void response(GtkDialog *dialog,int id,AlertBinding *binding)
{
  close_binding(binding);
}

static gboolean poll_alert(gpointer data)
{
  AlertBinding *binding=data;
  if (!binding->native) return G_SOURCE_REMOVE;
  for (unsigned i=0; i<binding->count; i++)
    nxs_alert_enable_button(binding->native,i,gtk_widget_is_sensitive(binding->buttons[i]));
  nxs_native_ui_dispatch_events(0);
  if (!binding->native) return G_SOURCE_REMOVE;
  int action=nxs_alert_take_response(binding->native);
  if (action==NXS_ALERT_CLOSED)
    gtk_dialog_response(GTK_DIALOG(binding->dialog),GTK_RESPONSE_DELETE_EVENT);
  else if (action>=0 && action<(int)binding->count &&
           gtk_widget_is_sensitive(binding->buttons[action]))
    gtk_button_clicked(GTK_BUTTON(binding->buttons[action]));
  return binding->native ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

/* Limit conversion to the standard message body. Embedded widgets and
 * interactive message labels retain the original dialog and their behavior. */
static gboolean standard_body(GtkWidget *widget,GtkWidget *message,GtkWidget *actions)
{
  if (!gtk_widget_get_visible(widget) || widget==message || widget==actions) return TRUE;
  if (GTK_IS_IMAGE(widget)) {
    const char *name=NULL;
    if (gtk_image_get_storage_type(GTK_IMAGE(widget))==GTK_IMAGE_EMPTY) return TRUE;
    if (gtk_image_get_storage_type(GTK_IMAGE(widget))!=GTK_IMAGE_ICON_NAME) return FALSE;
    gtk_image_get_icon_name(GTK_IMAGE(widget),&name,NULL);
    return name && (g_str_has_prefix(name,"dialog-") || g_str_has_prefix(name,"gtk-dialog-"));
  }
  if (!GTK_IS_BOX(widget)) return FALSE;
  g_autoptr(GList) children=gtk_container_get_children(GTK_CONTAINER(widget));
  for (GList *child=children; child; child=child->next)
    if (!standard_body(child->data,message,actions)) return FALSE;
  return TRUE;
}

static gboolean message_text(GtkWidget *area,const char **headline,const char **detail)
{
  g_autoptr(GList) children=gtk_container_get_children(GTK_CONTAINER(area));
  if (g_list_length(children)!=2) return FALSE;
  for (GList *child=children; child; child=child->next) {
    if (!GTK_IS_LABEL(child->data) || gtk_label_get_selectable(GTK_LABEL(child->data)))
      return FALSE;
    GtkLabel *label=GTK_LABEL(child->data);
    if (gtk_label_get_use_markup(label) && strstr(gtk_label_get_label(label),"<a"))
      return FALSE;
  }
  *headline=gtk_label_get_text(GTK_LABEL(children->data));
  if (gtk_widget_get_visible(children->next->data))
    *detail=gtk_label_get_text(GTK_LABEL(children->next->data));
  return **headline!='\0';
}

static const char *button_title(GtkButton *button)
{
  GtkWidget *child=gtk_bin_get_child(GTK_BIN(button));
  if (GTK_IS_LABEL(child)) return gtk_label_get_text(GTK_LABEL(child));
  if (gtk_button_get_use_stock(button)) {
    GtkStockItem item;
    if (gtk_stock_lookup(gtk_button_get_label(button),&item)) return item.label;
  }
  return NULL;
}

void nextspace_gtk3_alert_dismiss(GtkWidget *dialog)
{
  if (!GTK_IS_MESSAGE_DIALOG(dialog)) return;
  AlertBinding *binding=g_object_get_data(G_OBJECT(dialog),binding_key);
  if (binding) close_binding(binding);
}

int nextspace_gtk3_alert_present(GtkWindow *window)
{
  if (!GTK_IS_MESSAGE_DIALOG(window) || !gtk_window_get_modal(window) ||
      gtk_widget_get_visible(GTK_WIDGET(window)) ||
      g_strcmp0(g_getenv("NEXTSPACE_NATIVE_CONTROLS"),"off")==0 ||
      g_object_get_data(G_OBJECT(window),"nextspace-original-control")) return FALSE;
  GtkWindow *owner=gtk_window_get_transient_for(window);
  if (!owner || !gtk_widget_get_mapped(GTK_WIDGET(owner))) return FALSE;
  GdkWindow *parent=gtk_widget_get_window(GTK_WIDGET(owner));
  if (!parent || !GDK_IS_WAYLAND_WINDOW(parent)) return FALSE;

  g_autofree char *token=nextspace_gtk3_foreign_activation(parent);
  AlertBinding *existing=g_object_get_data(G_OBJECT(window),binding_key);
  if (existing) {
    if (token) nxs_alert_activate(existing->native,token);
    return TRUE;
  }
  const char *handle=nextspace_gtk3_foreign_parent((uintptr_t)gdk_wayland_window_get_wl_surface(parent));
  if (!handle) return FALSE;
  g_autofree char *parent_handle=g_strdup(handle);
  GtkDialog *dialog=GTK_DIALOG(window);
  GtkWidget *area=gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(window));
  GtkWidget *actions=gtk_dialog_get_action_area(dialog);
  if (!standard_body(gtk_dialog_get_content_area(dialog),area,actions)) return FALSE;
  const char *headline=NULL, *detail=NULL;
  if (!message_text(area,&headline,&detail)) return FALSE;

  GtkWidget *sources[3];
  const char *labels[3];
  int default_button=-1,cancel_button=-1;
  unsigned count=0;
  g_autoptr(GList) buttons=gtk_container_get_children(GTK_CONTAINER(actions));
  for (GList *child=buttons; child; child=child->next) {
    GtkWidget *button=child->data;
    if (!gtk_widget_get_visible(button)) continue;
    if (count>=G_N_ELEMENTS(sources) || !GTK_IS_BUTTON(button) || GTK_IS_TOGGLE_BUTTON(button) ||
        gtk_dialog_get_response_for_widget(dialog,button)==GTK_RESPONSE_NONE) return FALSE;
    const char *label=button_title(GTK_BUTTON(button));
    if (!label || !*label) return FALSE;
    labels[count]=label;
    sources[count]=button;
    if (gtk_window_get_default_widget(window)==button) default_button=(int)count;
    if (gtk_dialog_get_response_for_widget(dialog,button)==GTK_RESPONSE_CANCEL)
      cancel_button=(int)count;
    count++;
  }
  if (!count) return FALSE;
  GtkMessageType type;
  g_object_get(window,"message-type",&type,NULL);
  NXSAlertConfig config={
    .size=sizeof(config),.parent=parent_handle,.message=headline,.detail=detail,
    .title=gtk_window_get_title(window),.buttons=labels,.count=count,
    .default_button=default_button,.cancel_button=cancel_button,
    .style=type==GTK_MESSAGE_ERROR ? NXS_ALERT_ERROR :
        type==GTK_MESSAGE_WARNING || type==GTK_MESSAGE_QUESTION ? NXS_ALERT_WARNING : NXS_ALERT_INFORMATION
  };
  NXSAlert *alert=nxs_alert_open(&config);
  if (!alert) return FALSE;

  AlertBinding *binding=g_new0(AlertBinding,1);
  binding->dialog=g_object_ref(GTK_WIDGET(window));
  binding->parent=g_object_ref(GTK_WIDGET(owner));
  binding->native=alert;
  binding->count=count;
  for (unsigned i=0; i<count; i++) {
    binding->buttons[i]=g_object_ref(sources[i]);
    nxs_alert_enable_button(alert,i,gtk_widget_is_sensitive(sources[i]));
  }
  g_object_set_data(G_OBJECT(dialog),binding_key,binding);
  binding->destroy_handler=g_signal_connect(dialog,"destroy",G_CALLBACK(close_when_unavailable),binding);
  binding->unmap_handler=g_signal_connect(owner,"unmap",G_CALLBACK(close_when_unavailable),binding);
  binding->response_handler=g_signal_connect(dialog,"response",G_CALLBACK(response),binding);
  gtk_grab_add(GTK_WIDGET(dialog));
  if (token) nxs_alert_activate(alert,token);
  g_timeout_add_full(G_PRIORITY_DEFAULT,12,poll_alert,binding,release_binding);
  return TRUE;
}
