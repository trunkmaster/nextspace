/* Load GTK integration only in a process that actually initializes GTK.
 * No GTK or AppKit dependency is injected into other session processes.
 * GPL-2.0-or-later. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

static void *symbol(const char *library,const char *name)
{
  void *value=dlsym(RTLD_NEXT,name);
  if(value) return value;
  /* PyGObject loads its dependencies RTLD_LOCAL; RTLD_NEXT alone cannot see
   * that scope. NOLOAD finds the existing object without injecting a library. */
  void *handle=dlopen(library,RTLD_NOW|RTLD_NOLOAD);
  if(handle) {value=dlsym(handle,name);dlclose(handle);}
  return value;
}
static unsigned gtk_major(void)
{
  unsigned (*major)(void)=symbol("libgtk-4.so.1","gtk_get_major_version");
  if(!major) major=symbol("libgtk-3.so.0","gtk_get_major_version");
  if (major) return major();
  const unsigned *legacy = symbol("libgtk-x11-2.0.so.0", "gtk_major_version");
  return legacy ? *legacy : 0;
}
static void *gtk_module;

static void install(void)
{
  static int installed;
  unsigned major=gtk_major();
  const char *disabled = getenv("NEXTSPACE_TOOLKIT_UI");
  if (installed || (major != 3 && major != 4) || (disabled && strcmp(disabled, "off") == 0)) return;
  Dl_info info;
  if (!dladdr((void *)install, &info)) return;
  char path[PATH_MAX];
  if (snprintf(path, sizeof(path), "%s", info.dli_fname) >= (int)sizeof(path)) return;
  char *slash = strrchr(path, '/'); if (!slash) return; *slash = '\0';
  size_t length = strlen(path);
  if (snprintf(path + length, sizeof(path) - length, "/libnextspace-gtk%u-scrollbars.so",major) >= (int)(sizeof(path) - length)) return;
  void *module = dlopen(path, RTLD_NOW | RTLD_LOCAL);
  void (*initialize)(void) = module ? dlsym(module,major==4?"nextspace_gtk4_scrollbars_init":"nextspace_gtk3_scrollbars_init") : NULL;
  if (initialize) { gtk_module = module; installed = 1; initialize(); }
}
static int install_idle(void *unused) { install();return 0; }

/* GI programs load GTK after process startup and may call gtk_init through a
 * library-local function pointer. GTK's public GObject registration boundary
 * still lets us schedule installation on the main context after construction. */
uintptr_t g_type_register_static_simple(uintptr_t parent,const char *name,unsigned class_size,
    void (*class_init)(void *,void *),unsigned instance_size,void (*instance_init)(void *,void *),unsigned flags)
{
  uintptr_t (*next)(uintptr_t,const char *,unsigned,void (*)(void *,void *),unsigned,void (*)(void *,void *),unsigned)
    =symbol("libgobject-2.0.so.0","g_type_register_static_simple");
  uintptr_t type=next(parent,name,class_size,class_init,instance_size,instance_init,flags);
  if(!strcmp(name,"GtkWidget") || !strcmp(name,"GtkWindow") || !strcmp(name,"GtkScrolledWindow")) {
    unsigned (*idle)(int,int (*)(void *),void *,void (*)(void *))=symbol("libglib-2.0.so.0","g_idle_add_full");
    if(idle) idle(0,install_idle,NULL,NULL);
  }
  return type;
}
/* GTK2 and GTK3 accept arguments. GTK4 does not. */
void gtk_init(int *argc, char ***argv)
{
  unsigned major=gtk_major();
  if (!major) return;
  if (major == 4) { void (*next)(void) = symbol("libgtk-4.so.1", "gtk_init"); next(); }
  else {
    void (*next)(int *, char ***) = symbol(major == 2 ? "libgtk-x11-2.0.so.0" : "libgtk-3.so.0", "gtk_init");
    next(argc, argv);
  }
  install();
}
int gtk_init_check(int *argc, char ***argv)
{
  unsigned major=gtk_major();
  if (!major) return 0;
  int success;
  if (major == 4) { int (*next)(void) = symbol("libgtk-4.so.1", "gtk_init_check"); success = next(); }
  else {
    int (*next)(int *, char ***) = symbol(major == 2 ? "libgtk-x11-2.0.so.0" : "libgtk-3.so.0", "gtk_init_check");
    success = next(argc, argv);
  }
  if (success) install();
  return success;
}
int g_application_run(void *application, int argc, char **argv)
{
  /* GtkApplication initializes GTK internally; install the map hook before its
   * activation handler constructs widgets, including GtkBuilder-created ones. */
  install();
  const char *theme = getenv("GTK_THEME");
  if (gtk_module && theme && !strcmp(theme, "OneStepBack")) {
    void (*preserve_playback)(void) = dlsym(gtk_module, "nextspace_gtk4_preserve_amberol_playback");
    const char *(*application_id)(void *) = symbol("libgio-2.0.so.0", "g_application_get_application_id");
    const char *id = application_id ? application_id(application) : NULL;
    if (preserve_playback && id && !strcmp(id, "io.bassi.Amberol")) {
      /* Libadwaita skips its own theme when GTK_THEME is set. Let it load its
       * original styles and apply OneStepBack as a scoped adapter overlay. */
      unsetenv("GTK_THEME");
      preserve_playback();
    }
  }
  int (*next)(void *, int, char **) = symbol("libgio-2.0.so.0", "g_application_run");
  return next(application, argc, argv);
}

/* GtkFontChooser exposes its filter setter without a getter. GTK retains
 * ownership of the callback and data. Record the active pair for GtkFontButton. */
typedef int (*FontFilter)(const void *,const void *,void *);
void gtk_font_chooser_set_filter_func(void *chooser,FontFilter filter,void *data,void (*destroy)(void *))
{
  unsigned major=gtk_major();
  void (*original)(void *,FontFilter,void *,void (*)(void *))=symbol(
      major==4 ? "libgtk-4.so.1" : "libgtk-3.so.0","gtk_font_chooser_set_filter_func");
  if (!original) return;
  original(chooser,filter,data,destroy);
  if (major==3) {
    install();
    void (*remember)(void *,FontFilter,void *)=gtk_module ?
        dlsym(gtk_module,"nextspace_gtk3_font_filter") : NULL;
    if (remember) remember(chooser,filter,data);
  }
}

static int present_native_alert(void *window)
{
  if (gtk_major()!=3) return 0;
  install();
  int (*present)(void *)=gtk_module ? dlsym(gtk_module,"nextspace_gtk3_alert_present") : NULL;
  return present && present(window);
}

void gtk_window_present(void *window)
{
  if (present_native_alert(window)) return;
  void (*original)(void *)=symbol(gtk_major()==4 ? "libgtk-4.so.1" : "libgtk-3.so.0",
      "gtk_window_present");
  if (!original) original=symbol("libgtk-x11-2.0.so.0","gtk_window_present");
  if (original) original(window);
}

void gtk_window_present_with_time(void *window,uint32_t time)
{
  if (present_native_alert(window)) return;
  void (*original)(void *,uint32_t)=symbol(gtk_major()==4 ? "libgtk-4.so.1" : "libgtk-3.so.0",
      "gtk_window_present_with_time");
  if (!original) original=symbol("libgtk-x11-2.0.so.0","gtk_window_present_with_time");
  if (original) original(window,time);
}

void gtk_widget_hide(void *widget)
{
  if (gtk_module && gtk_major()==3) {
    void (*dismiss)(void *)=dlsym(gtk_module,"nextspace_gtk3_alert_dismiss");
    if (dismiss) dismiss(widget);
  }
  void (*original)(void *)=symbol(gtk_major()==4 ? "libgtk-4.so.1" : "libgtk-3.so.0","gtk_widget_hide");
  if (!original) original=symbol("libgtk-x11-2.0.so.0","gtk_widget_hide");
  if (original) original(widget);
}

typedef void (*SetAccels)(void *, const char *, const char *const *);
void gtk_application_set_accels_for_action(void *app, const char *action, const char *const *accels)
{
  unsigned major=gtk_major();
  SetAccels original=symbol(major==4 ? "libgtk-4.so.1" : "libgtk-3.so.0",
                            "gtk_application_set_accels_for_action");
  if (!original) return;
  install();
  void (*bind)(void *, const char *, const char *const *, SetAccels) =
      gtk_module ? dlsym(gtk_module, "nextspace_gtk_set_accels") : NULL;
  if (bind) bind(app, action, accels, original);
  else original(app, action, accels);
}

/* Bind public GTK menu requests even when the client did not use one of the
 * interposed GTK initialization entry points. */
static void *menu_function(const char *native, const char *original)
{
  unsigned major = gtk_major();
  const char *policy = getenv("NEXTSPACE_NATIVE_CONTEXT_MENUS");
  if (major == 3 && (!policy || strcmp(policy, "off"))) {
    install();
    if (gtk_module) {
      void *entry = dlsym(gtk_module, native);
      if (entry) return entry;
    }
  }
  return symbol(major == 2 ? "libgtk-x11-2.0.so.0" : "libgtk-3.so.0", original);
}

void *gtk_menu_new_from_model(void *model)
{
  void *(*call)(void *) = menu_function("nextspace_gtk3_menu_new_from_model", "gtk_menu_new_from_model");
  return call ? call(model) : NULL;
}

void gtk_menu_popup_at_rect(void *menu, void *window, const void *rectangle,
                            int rect_anchor, int menu_anchor, const void *event)
{
  void (*call)(void *, void *, const void *, int, int, const void *) =
      menu_function("nextspace_gtk3_menu_popup_at_rect", "gtk_menu_popup_at_rect");
  if (call) call(menu, window, rectangle, rect_anchor, menu_anchor, event);
}

void gtk_menu_popdown(void *menu)
{
  void (*call)(void *) = menu_function("nextspace_gtk3_menu_popdown", "gtk_menu_popdown");
  if (call) call(menu);
}

/* GtkMenu positions its popup against the actual event or caret GdkWindow.
 * GDK 3 exposes a setter for that transient parent but no public getter. */
void gdk_window_set_transient_for(void *window, void *parent)
{
  unsigned major = gtk_major();
  void (*original)(void *, void *) = symbol(major == 2 ? "libgdk-x11-2.0.so.0" : "libgdk-3.so.0",
                                            "gdk_window_set_transient_for");
  if (!original) return;
  original(window, parent);
  if (major == 3 && gtk_module) {
    void (*remember)(void *, void *) = dlsym(gtk_module, "nextspace_gtk3_context_parent");
    if (remember) remember(window, parent);
  }
}

void gtk_menu_popup_at_pointer(void *menu, const void *event)
{
  void (*call)(void *, const void *) =
      menu_function("nextspace_gtk3_menu_popup_at_pointer", "gtk_menu_popup_at_pointer");
  if (call) call(menu, event);
}

typedef void (*MenuPosition)(void *, int *, int *, int *, void *);

void gtk_menu_popup(void *menu, void *parent_shell, void *parent_item,
                    MenuPosition position, void *data, unsigned button, uint32_t time)
{
  unsigned major = gtk_major();
  const char *policy = getenv("NEXTSPACE_NATIVE_CONTEXT_MENUS");
  if (major == 3 && !parent_shell && !parent_item && !position &&
      (!policy || strcmp(policy, "off"))) {
    install();
    int (*present)(void *, unsigned, uint32_t) =
        gtk_module ? dlsym(gtk_module, "nextspace_gtk3_try_legacy_context_menu") : NULL;
    if (present && present(menu, button, time))
      return;
  }
  void (*original)(void *, void *, void *, MenuPosition, void *, unsigned, uint32_t) =
      symbol(major == 2 ? "libgtk-x11-2.0.so.0" : "libgtk-3.so.0", "gtk_menu_popup");
  if (original)
    original(menu, parent_shell, parent_item, position, data, button, time);
}
