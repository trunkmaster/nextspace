/* GTK 3 integration of the existing native context menu transport.
 * GPL-2.0-or-later. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/eventfd.h>
#include <glib-unix.h>
#include <glib-object.h>
#include "../NativeUI/Bridge/Gtk3Geometry.h"
#include "../NativeUI/Bridge/Protocol.h"

static int log_fd = -1;
static void note(const char *message)
{
  if (log_fd >= 0)
    dprintf(log_fd, "%d %s\n", getpid(), message);
}
#include "../NativeUI/Bridge/Transport.inc"
#include "../NativeUI/Bridge/AuxiliaryActivation.inc"
#include "../NativeUI/Bridge/Menu.inc"

static int (*gtk_surface_geometry)(void *, NXSGtk3SurfaceGeometry *, NXSGtk3GeometryChanged);
static const char *(*gtk_surface_parent)(uintptr_t);
static char *(*surface_activation_token)(void *);
static void *(*copy_recent_input)(void *,uint32_t,int);
static void *geometry_library;
static int (*gtk_activation_request)(void);
static uint32_t activation_query;
static int activation_descriptor = -1;

static void record_source_press(void);
static void source_pointer(uintptr_t surface, void *unused)
{
  if (channel >= 0) {
    record_source_press();
    native_auxiliary_source_pointer(surface);
  }
}

static void activation_token(uintptr_t surface, const char *token, void *unused)
{
  if (channel < 0) return;
  const char *parent = token && gtk_surface_parent ? gtk_surface_parent(surface) : NULL;
  native_auxiliary_token_publish_query(surface, 0, token, parent, token ? activation_query : 0);
  activation_query = 0;
}

static gboolean activation_ready(gint descriptor, GIOCondition condition, gpointer unused)
{
  if (condition & (G_IO_HUP | G_IO_ERR | G_IO_NVAL)) {
    close(descriptor);
    activation_descriptor = -1;
    activation_query = 0;
    return G_SOURCE_REMOVE;
  }
  uint64_t query;
  while (recv(descriptor, &query, sizeof(query), MSG_DONTWAIT | MSG_TRUNC) == sizeof(query)) {
    if (query && query <= UINT32_MAX) {
      activation_query = query;
      if (!gtk_activation_request())
        activation_query = 0;
    }
  }
  return G_SOURCE_CONTINUE;
}

static int prepare_menu(int (*handler)(const struct NXSNativeMenuCommand *))
{
  static int lifetime = -1;
  if (channel < 0)
    return 0;
  if (lifetime < 0) {
    int descriptor = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (descriptor < 0)
      return 0;
    struct NXSControlRequest request = {
      .magic = NXS_CHROMIUM_CONTROL_MAGIC, .operation = 15, .process = identity()
    };
    struct NXSResponse *response = exchange_bytes_descriptor(&request, sizeof(request), descriptor);
    if (!response || response->parts[3].x != 1) {
      close(descriptor);
      return 0;
    }
    lifetime = descriptor;
  }
  return native_menu_filter_register(handler);
}

static void *gtk_symbol(const char *name)
{
  static void *gtk;
  if (!gtk)
    gtk = dlopen("libgtk-3.so.0", RTLD_NOW | RTLD_NOLOAD);
  return gtk ? dlsym(gtk, name) : NULL;
}

void nextspace_gtk3_observe_context_parent(void *window);

static void gtk3_context_display_label(char *label)
{
  if (!label)
    return;
  /* GMenu labels use one underscore for a mnemonic and two for one literal. */
  char *out = label;
  for (const char *in = label; *in; ++in) {
    if (*in == '_' && *++in == '\0')
      break;
    *out++ = *in;
  }
  *out = '\0';
}

#define NXS_GTK_CONTEXT_SYMBOL(name) gtk_symbol(name)
#define NXS_GTK_CONTEXT_PREPARE(handler) prepare_menu(handler)
#define NXS_GTK_CONTEXT_OBSERVE(window) nextspace_gtk3_observe_context_parent(window)
char *nextspace_gtk3_menu_child_title(void *child);
void nextspace_gtk3_menu_item_binding(void *widget,NXSMenuItem *item);
void nextspace_gtk3_select_menu_item(void *item);
#define NXS_GTK_CONTEXT_BINDING(widget,item) nextspace_gtk3_menu_item_binding(widget,item)
#define NXS_GTK_CONTEXT_SELECT_MENU_ITEM(item) nextspace_gtk3_select_menu_item(item)
#define NXS_GTK_CHOICE_INDEX(data) (GPOINTER_TO_INT(data)-2)
#define NXS_GTK_CONTEXT_CHILD_TITLE(child) nextspace_gtk3_menu_child_title(child)
#define NXS_GTK_CONTEXT_DISPLAY_LABEL(label) gtk3_context_display_label(label)
#define gtk_menu_new_from_model nextspace_gtk3_menu_new_from_model
#define gtk_menu_popup_at_rect nextspace_gtk3_menu_popup_at_rect
#define gtk_menu_popdown nextspace_gtk3_menu_popdown
#include "../NativeUI/Bridge/GtkContextMenus.inc"
#undef gtk_menu_popdown
#undef gtk_menu_popup_at_rect
#undef gtk_menu_new_from_model
#undef NXS_GTK_CONTEXT_SELECT_MENU_ITEM
#undef NXS_GTK_CONTEXT_DISPLAY_LABEL
#undef NXS_GTK_CONTEXT_OBSERVE
#undef NXS_GTK_CONTEXT_PREPARE

void nextspace_gtk3_watch_context_grab(void);
static void source_deactivated(void *menu,struct GtkContextMenu *owner)
{
  g_signal_handler_disconnect(menu,owner->deactivate_handler);
  owner->deactivate_handler=0;
}

void nextspace_gtk3_present_mapped_context(void *menu,void *parent,const void *rect)
{
  /* GTK can call its own popup entry points internally. Keep the original
   * grab until the shared NSMenu has accepted the populated control. */
  void (*popdown)(void *)=gtk_symbol("gtk_menu_popdown");
  if (popdown && !gtk_context_find(0,menu) && gtk_context_present_native(menu,parent,rect)) {
    struct GtkContextMenu *owner=gtk_context_find(0,menu);
    owner->mapped_source=1;
    owner->deactivate_handler=g_signal_connect(menu,"deactivate",G_CALLBACK(source_deactivated),owner);
    popdown(menu);
    nextspace_gtk3_watch_context_grab();
  }
}

void nextspace_gtk3_choice_source_press(void *menu);
static void record_source_press(void)
{
  struct GtkContextMenu *owner=gtk_context_key_owner();
  if (owner) nextspace_gtk3_choice_source_press(owner->widget);
}

void nextspace_gtk3_observe_activation(void)
{
  if (!geometry_library) return;
  int (*observe)(NXSGtk3ActivationToken, void *) =
      dlsym(geometry_library, "nxs_gtk3_activation_observe_requests");
  int (*observe_pointer)(NXSGtk3SourcePointer, void *) =
      dlsym(geometry_library, "nxs_gtk3_source_pointer_observe");
  if (observe && observe(activation_token, NULL) && observe_pointer)
    observe_pointer(source_pointer, NULL);
}

void nextspace_gtk3_observe_context_parent(void *window)
{
  if (!window) return;
  if (!geometry_library) {
    const char *path = g_getenv("NEXTSPACE_GTK3_GEOMETRY_LIBRARY");
    geometry_library = dlopen(path && *path ? path : "libnextspace-gtk3-geometry.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!geometry_library) return;
    gtk_surface_geometry = dlsym(geometry_library, "nxs_gtk3_surface_geometry");
    gtk_surface_parent = dlsym(geometry_library, "nxs_gtk3_surface_parent");
    surface_activation_token = dlsym(geometry_library, "nxs_gtk3_surface_activation_token");
    copy_recent_input = dlsym(geometry_library, "nxs_gtk3_copy_recent_input");
    gtk_activation_request = dlsym(geometry_library, "nxs_gtk3_activation_request");
  }
  if (!gtk_surface_geometry) return;
  NXSGtk3SurfaceGeometry snapshot;
  gtk_surface_geometry(window, &snapshot, NULL);
  if (g_strcmp0(g_getenv("NEXTSPACE_NATIVE_CONTEXT_MENUS"), "off") == 0) return;
  if (channel < 0) {
    if (g_strcmp0(g_getenv("NEXTSPACE_TRACE_NATIVE_CONTEXT_MENUS"), "1") == 0)
      log_fd = STDERR_FILENO;
    if (!gtk_activation_request || !bridge_connect(g_getenv("NEXTSPACE_NATIVE_UI_SOCKET"))) return;
    nextspace_gtk3_observe_activation();
  }
  if (activation_descriptor < 0) {
    activation_descriptor = native_auxiliary_source_watch();
    if (activation_descriptor >= 0)
      g_unix_fd_add(activation_descriptor, G_IO_IN | G_IO_HUP | G_IO_ERR | G_IO_NVAL,
                    activation_ready, NULL);
  }
}

const char *nextspace_gtk3_foreign_parent(uintptr_t surface)
{
  return gtk_surface_parent ? gtk_surface_parent(surface) : NULL;
}

char *nextspace_gtk3_foreign_activation(void *window)
{
  return surface_activation_token ? surface_activation_token(window) : NULL;
}

void *nextspace_gtk3_recent_context_press(void *window,uint32_t time,int type)
{
  return copy_recent_input ? copy_recent_input(window,time,type) : NULL;
}

static void context_binding(void *context,const char *selector)
{
  /* NSMenuView implements complete: by sending cancelOperation:. The
   * installed default Escape binding uses the former selector. */
  if (!strcmp(selector,"complete:") || !strcmp(selector,"cancelOperation:"))
    *(int *)context=1;
}

static int context_cancel_key(const NXSKeyEvent *event)
{
  static NXSEditBindings *bindings;
  if (!bindings) bindings=nxs_edit_bindings_create();
  if (!bindings) return 0;
  nxs_edit_bindings_reset(bindings);
  int cancel=0;
  nxs_edit_bindings_resolve(bindings,event,context_binding,&cancel);
  return cancel;
}

int nextspace_gtk3_context_key(void *window,const NXSKeyEvent *event)
{
  struct GtkContextMenu *owner = gtk_context_key_owner();
  /* The original GTK model can still be waiting for its first idle turn.
   * A dismissal received in that interval belongs to this same popup. */
  for (struct GtkContextOpen *r=gtk_context_opening;r;r=r->next) {
    if (r->cancelled || nxs_gdk_window_get_toplevel(r->window)!=window) continue;
    if (!context_cancel_key(event)) break;
    r->cancelled=1;
    if (!r->idle) r->idle=nxs_g_idle_add(gtk_context_present_idle,r);
    return 1;
  }
  if (!owner)
    return 0;
  uint64_t control = owner->control, generation = owner->generation;
  int finished = 0;
  int handled = native_menu_key_request(0, event, 1, &finished);
  if (!finished && context_cancel_key(event)) {
    /* The source may already own this key before the native menu has
     * displayed its first frame. Retire that exact presentation request. */
    struct NXSResponse *response=native_menu_request(control,30,0);
    if (response && response->parts[3].x==1) handled=finished=1;
  }
  /* The native callback can retire the original model during this RPC. */
  owner = gtk_context_find(control, NULL);
  if (finished && owner && owner->generation == generation)
    owner->keys_released = 1;
  return handled || gtk_context_owns_keys();
}

int nextspace_gtk3_app_menu_key(const NXSKeyEvent *event)
{
  return prepare_menu(gtk_context_command) && native_application_menu_key(event, 1);
}
