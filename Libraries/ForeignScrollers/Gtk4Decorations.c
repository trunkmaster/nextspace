/* Use the desktop frame for standard GTK windows and style embedded headers.
 * GPL-2.0-or-later. */
#include <gtk/gtk.h>
#include <gdk/wayland/gdkwayland.h>
#include "GtkNativeImage.h"

static const char server_frame[] = "nextspace-server-frame";

static gboolean is_widget_type(GtkWidget *widget, const char *name)
{
  GType type = g_type_from_name(name);
  return type && g_type_is_a(G_OBJECT_TYPE(widget), type);
}

static void append_dialog_button_css(GString *rules)
{
  NXSControl *button = nxs_control_create(NXS_BUTTON, NULL, NULL, NULL);
  if (!button) return;
  uint32_t foreground, disabled;
  if (!nxs_control_label_colors(&foreground, &disabled)) {
    nxs_control_destroy(button);
    return;
  }

  /* GTK keeps the label, focus and action. Stretch the same NSButton face
   * around standard text actions in native-framed and embedded dialogs. */
  const char *selector = "headerbar.nextspace-dialog-actions button.text-button:not(.nextspace-original-style)";
  const struct {
    const char *suffix;
    int enabled;
    enum NXSControlPress press;
    uint32_t flags;
  } states[] = {
    {"", 1, NXS_PRESS_RELEASED, 0},
    {".suggested-action", 1, NXS_PRESS_RELEASED, NXS_CONTROL_DEFAULT_BUTTON},
    {":active", 1, NXS_PRESS_HELD, 0},
    {".suggested-action:active", 1, NXS_PRESS_HELD, NXS_CONTROL_DEFAULT_BUTTON},
    {":disabled", 0, NXS_PRESS_RELEASED, 0},
  };
  g_autoptr(GString) faces = g_string_new(NULL);
  g_string_append_printf(faces,
    "%s { background: #aaa; box-shadow: none; border: 3px solid transparent;"
    " border-radius: 0; border-image-slice: 3 fill; border-image-width: 3px;"
    " border-image-repeat: stretch; min-height: 16px; min-width: 32px;"
    " margin: 2px; padding: 0 4px; }"
    "%s:focus-visible { outline: 1px solid currentColor; outline-offset: -3px; }",
    selector, selector);
  for (guint i = 0; i < G_N_ELEMENTS(states); i++) {
    NXSControlConfig config = {
      .size = sizeof(config), .width = 32, .height = 24,
      .enabled = states[i].enabled, .press = states[i].press, .flags = states[i].flags,
    };
    g_autofree char *image = nextspace_gtk_css_image(button, &config, NULL);
    if (!image) {
      nxs_control_destroy(button);
      return;
    }
    g_string_append_printf(faces,
      "%s%s { color: #%06x; border-image-source: %s; }",
      selector, states[i].suffix, config.enabled ? foreground : disabled, image);
  }
  nxs_control_destroy(button);
  g_string_append_len(rules, faces->str, faces->len);
}

static void install_frame_css(GdkDisplay *display)
{
  if (g_object_get_data(G_OBJECT(display), server_frame)) return;
  GtkCssProvider *css = gtk_css_provider_new();
  g_autoptr(GString) rules = g_string_new(
    "window.nextspace-server-frame { border-radius: 0; box-shadow: none; }"
    "headerbar.nextspace-framed-toolbar {"
    " background: none; color: inherit; border: none; box-shadow: none;"
    " border-radius: 0; min-height: 0; }"
    "headerbar.nextspace-framed-toolbar .title { color: inherit; }"
    "headerbar.nextspace-dialog-header { border-radius: 0; }"
    "headerbar.nextspace-dialog-header windowcontrols button {"
    " color: #000; background: #aaa; border-radius: 0; box-shadow: none;"
    " border: 1px solid; border-color: #fff #222 #222 #fff; padding: 0;"
    " min-width: 18px; min-height: 18px; }"
    "headerbar.nextspace-dialog-header windowcontrols button:active {"
    " border-color: #222 #fff #fff #222; background: #888; }"
    "headerbar.nextspace-dialog-header windowcontrols button:disabled { color: #666; }");
  append_dialog_button_css(rules);
  gtk_css_provider_load_from_string(css, rules->str);
  gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(css),
                                             GTK_STYLE_PROVIDER_PRIORITY_USER);
  g_object_unref(css);
  g_object_set_data(G_OBJECT(display), server_frame, GINT_TO_POINTER(1));
}

static void request_frame(GtkWindow *window)
{
  GtkWidget *widget = GTK_WIDGET(window);
  GtkWidget *titlebar = gtk_window_get_titlebar(window);
  if (gtk_widget_has_css_class(widget, server_frame) ||
      !gtk_window_get_decorated(window) || !titlebar) return;
  /* Libadwaita puts its header in the content and installs an invisible
   * placeholder as the real titlebar, including in transient windows. */
  gboolean hidden_header = !gtk_widget_get_visible(titlebar) &&
    (is_widget_type(widget, "AdwApplicationWindow") || is_widget_type(widget, "AdwWindow"));
  if (!GTK_IS_HEADER_BAR(titlebar) && !hidden_header) return;

  GdkSurface *surface = gtk_native_get_surface(GTK_NATIVE(window));
  if (!surface) return;
  GdkDisplay *display = gdk_surface_get_display(surface);
  if (!GDK_IS_WAYLAND_DISPLAY(display) ||
      !gdk_wayland_display_query_registry(display, "org_kde_kwin_server_decoration_manager")) return;

  /* Preserve GTK's titlebar widget and its app actions, such as search. */
  gdk_toplevel_set_decorated(GDK_TOPLEVEL(surface), TRUE);
  gtk_widget_add_css_class(widget, server_frame);
  install_frame_css(display);
}

static gboolean realized(GSignalInvocationHint *hint, guint count,
                         const GValue *values, gpointer unused)
{
  GtkWidget *widget = g_value_get_object(values);
  if (GTK_IS_WINDOW(widget)) request_frame(GTK_WINDOW(widget));
  return TRUE;
}

void nextspace_gtk4_attach_decoration(GtkWidget *widget)
{
  if (g_strcmp0(g_getenv("GTK_CSD"), "0") != 0 ||
      g_strcmp0(g_getenv("NEXTSPACE_NATIVE_CONTROLS"), "off") == 0) return;

  GtkRoot *root = gtk_widget_get_root(widget);
  if (!GTK_IS_WINDOW(root)) return;
  request_frame(GTK_WINDOW(root));

  /* Adaptive dialogs can be embedded in the application window. Their
   * window controls dismiss the dialog and must remain in the client. */
  gboolean header = g_strcmp0(gtk_widget_get_css_name(widget), "headerbar") == 0;
  GType dialog = g_type_from_name("AdwDialog");
  if (dialog && gtk_widget_get_ancestor(widget, dialog)) {
    if (header) {
      install_frame_css(gtk_widget_get_display(widget));
      gtk_widget_add_css_class(widget, "nextspace-dialog-header");
      gtk_widget_add_css_class(widget, "nextspace-dialog-actions");
    }
    return;
  }
  if (!gtk_widget_has_css_class(GTK_WIDGET(root), server_frame)) return;

  if (GTK_IS_WINDOW_CONTROLS(widget)) {
    GtkWindowControls *controls = GTK_WINDOW_CONTROLS(widget);
    if (g_strcmp0(gtk_window_controls_get_decoration_layout(controls), ":") != 0)
      gtk_window_controls_set_decoration_layout(controls, ":");
  } else if (header) {
    gtk_widget_add_css_class(widget, "nextspace-framed-toolbar");
    if (GTK_IS_DIALOG(root) && widget == gtk_window_get_titlebar(GTK_WINDOW(root)))
      gtk_widget_add_css_class(widget, "nextspace-dialog-actions");
  }
}

void nextspace_gtk4_decorations_init(void)
{
  if (g_strcmp0(g_getenv("GTK_CSD"), "0") == 0 &&
      g_strcmp0(g_getenv("NEXTSPACE_NATIVE_CONTROLS"), "off") != 0)
    g_signal_add_emission_hook(g_signal_lookup("realize", GTK_TYPE_WIDGET), 0,
                               realized, NULL, NULL);
}
