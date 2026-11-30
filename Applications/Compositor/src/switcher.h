/* Desktop app switching and its compositor-owned overlay. SPDX-License-Identifier: MIT */
#include <gio/gdesktopappinfo.h>
#include <gtk/gtk.h>
#include "switcher-icon.h"

struct switcher_app {
  uint32_t window;
  char *name;
  GDesktopAppInfo *desktop;
  char *resources;
  cairo_surface_t *icon;
  int icon_pixels;
  bool quit_requested;
  double center, reflow_from;
};

struct switcher_departure {
  cairo_surface_t *icon;
  double x, y;
  int size;
  gint64 started;
};

enum {
  SWITCHER_INSET = 18,
  SWITCHER_CAPTION_HEIGHT = 22,
  SWITCHER_REVEAL_DELAY_MS = 85,
  SWITCHER_QUIT_MS = 180,
  SWITCHER_QUIT_GRACE_MS = 350,
};

struct nextspace_switcher {
  struct nextspace_keyboard *keyboard;
  struct wl_event_source *reveal, *quit_timer;
  struct wlr_scene_tree *tree;
  GtkIconTheme *theme;
  GArray *apps, *windows, *departures;
  unsigned app, window;
  uint32_t command, output;
  struct wlr_box panel, caption;
  unsigned first, visible;
  int step, icon_size, reflow_width;
  double icon_center_y;
  gint64 dismiss_at, reflow_started;
  bool enlarged, commit_on_release;
};

static bool switcher_document(struct nextspace_toplevel *view)
{
  return view->mapped && !policy_parent(view) &&
    (!view->application_window || view->application_window->accepts_focus);
}

static bool switcher_menu(struct nextspace_toplevel *view)
{
  return view->mapped && view->application_window && view->application_window->activation_fallback;
}

static bool switcher_same_app(struct nextspace_toplevel *a, struct nextspace_toplevel *b)
{
  if (a == b) return true;
  pid_t pid = view_pid(a);
  return pid > 0 && pid == view_pid(b);
}

static void switcher_app_clear(void *data)
{
  struct switcher_app *app = data;
  g_free(app->name);
  g_free(app->resources);
  g_clear_object(&app->desktop);
  g_clear_pointer(&app->icon, cairo_surface_destroy);
}

static void switcher_departure_clear(void *data)
{
  struct switcher_departure *departure = data;
  cairo_surface_destroy(departure->icon);
}

static GDesktopAppInfo *switcher_desktop_info(struct nextspace_toplevel *view, char **resources)
{
  const char *id = view_app_id(view);
  const char *native = g_str_has_prefix(id, "org.nextspace.") ? id + strlen("org.nextspace.") : NULL;
  if (native && *native && strspn(native, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == strlen(native)) {
    const char *roots[] = {"/Applications", "/usr/NextSpace/Apps"};
    g_autofree char *bundle = g_strconcat(native, ".app", NULL);
    g_autofree char *file = g_strconcat(native, ".desktop", NULL);
    for (size_t i = 0; i < G_N_ELEMENTS(roots); ++i) {
      g_autofree char *directory = g_build_filename(roots[i], bundle, "Resources", NULL);
      g_autofree char *path = g_build_filename(directory, file, NULL);
      if (!g_file_test(path, G_FILE_TEST_IS_REGULAR)) continue;
      *resources = g_steal_pointer(&directory);
      return g_desktop_app_info_new_from_filename(path);
    }
  }
  g_autofree char *desktop_id = g_strconcat(id, ".desktop", NULL);
  GDesktopAppInfo *info = g_desktop_app_info_new(desktop_id);
  if (info) return info;
  if (g_str_has_suffix(id, "-browser")) {
    g_autofree char *base = g_strndup(id, strlen(id) - strlen("-browser"));
    g_autofree char *file = g_strconcat(base, ".desktop", NULL);
    info = g_desktop_app_info_new(file);
    if (info) return info;
  }

  g_autofree char *proc = g_strdup_printf("/proc/%d/exe", (int)view_pid(view));
  g_autofree char *executable = g_file_read_link(proc, NULL);
  g_autofree char *basename = g_path_get_basename(executable ?: id);
  GList *installed = g_app_info_get_all();
  for (GList *item = installed; item; item = item->next) {
    GAppInfo *candidate = item->data;
    const char *class = g_desktop_app_info_get_startup_wm_class(G_DESKTOP_APP_INFO(candidate));
    const char *command = g_app_info_get_executable(candidate);
    const char *slash = command ? strrchr(command, '/') : NULL;
    const char *program = slash ? slash + 1 : command;
    if ((class && *id && g_ascii_strcasecmp(class, id) == 0) ||
        (program && g_ascii_strcasecmp(program, basename) == 0)) {
      info = g_object_ref(G_DESKTOP_APP_INFO(candidate));
      break;
    }
  }
  g_list_free_full(installed, g_object_unref);
  return info;
}

static void switcher_app_info(struct switcher_app *app, struct nextspace_toplevel *view)
{
  const char *id = view_app_id(view);
  GDesktopAppInfo *info = app->desktop = switcher_desktop_info(view, &app->resources);
  const char *short_id = app->resources ? strrchr(id, '.') + 1 : id;
  g_autofree char *native_name = app->resources && info ? g_desktop_app_info_get_locale_string(info, "Name") : NULL;
  const char *name = !app->resources && info ? g_app_info_get_display_name(G_APP_INFO(info)) : native_name;
  if (!name || !*name) name = *short_id ? short_id : view_title(view);
  app->name = g_utf8_make_valid(name, -1);
}

static cairo_surface_t *switcher_load_icon(const char *path, int pixels)
{
  const char *suffix = strrchr(path, '.');
  if (suffix && (!g_ascii_strcasecmp(suffix, ".tif") || !g_ascii_strcasecmp(suffix, ".tiff"))) {
    cairo_surface_t *image = switcher_tiff_image(path, pixels);
    if (image) return image;
  }
  g_autoptr(GdkPixbuf) pixbuf = gdk_pixbuf_new_from_file_at_scale(path, pixels, pixels, true, NULL);
  return switcher_pixbuf_image(pixbuf);
}

static cairo_surface_t *switcher_load_app_icon(const struct switcher_app *app,
    struct nextspace_switcher *sw, int pixels, int scale)
{
  GDesktopAppInfo *info = app->desktop;
  if (!info) return NULL;
  if (app->resources) {
    g_autofree char *icon = g_desktop_app_info_get_string(info, "Icon");
    if (icon) {
      g_autofree char *filename = g_path_get_basename(icon);
      g_autofree char *installed = g_build_filename(app->resources, filename, NULL);
      g_autofree char *localized = g_build_filename(app->resources, "English.lproj", filename, NULL);
      const char *paths[] = {icon, installed, localized};
      for (size_t p = 0; p < G_N_ELEMENTS(paths); ++p) {
        if (!g_path_is_absolute(paths[p]) || !g_file_test(paths[p], G_FILE_TEST_IS_REGULAR)) continue;
        cairo_surface_t *image = switcher_load_icon(paths[p], pixels);
        if (image) return image;
      }
    }
  }
  GIcon *icon = g_app_info_get_icon(G_APP_INFO(info));
  if (!icon) return NULL;
  if (G_IS_FILE_ICON(icon)) {
    g_autofree char *path = g_file_get_path(g_file_icon_get_file(G_FILE_ICON(icon)));
    return path ? switcher_load_icon(path, pixels) : NULL;
  }
  /* GTK groups HiDPI theme assets by integer scale. Preserve the actual
     pixel request even when the output's scale is fractional. */
  int theme_scale = (scale + 119) / 120;
  int theme_size = (pixels + theme_scale - 1) / theme_scale;
  if (!sw->theme) {
    sw->theme = gtk_icon_theme_new();
    gtk_icon_theme_set_custom_theme(sw->theme, "hicolor");
  }
  g_autoptr(GtkIconInfo) match = gtk_icon_theme_lookup_by_gicon_for_scale(sw->theme, icon, theme_size, theme_scale, 0);
  if (!match) return NULL;
  g_autoptr(GdkPixbuf) pixbuf = gtk_icon_info_load_icon(match, NULL);
  return switcher_pixbuf_image(pixbuf);
}

static void switcher_cancel(struct nextspace_server *server)
{
  struct nextspace_switcher *sw = server->switcher;
  if (!sw) return;
  server->switcher = NULL;
  g_clear_pointer(&sw->reveal, wl_event_source_remove);
  g_clear_pointer(&sw->quit_timer, wl_event_source_remove);
  if (sw->tree) wlr_scene_node_destroy(&sw->tree->node);
  g_clear_object(&sw->theme);
  g_array_unref(sw->apps);
  g_clear_pointer(&sw->windows, g_array_unref);
  g_clear_pointer(&sw->departures, g_array_unref);
  free(sw);
}

static struct nextspace_toplevel *switcher_app_view(struct nextspace_server *server)
{
  struct nextspace_switcher *sw = server->switcher;
  if (!sw->apps->len) return NULL;
  struct switcher_app *app = &g_array_index(sw->apps, struct switcher_app, sw->app);
  return shell_view(server, app->window);
}

static void switcher_round_rect(cairo_t *cr, double x, double y, double width, double height, double radius)
{
  radius = MIN(radius, MIN(width, height) * .5);
  const double right = x + width, bottom = y + height;
  cairo_new_sub_path(cr);
  cairo_arc(cr, right-radius, y+radius, radius, -M_PI_2, 0);
  cairo_arc(cr, right-radius, bottom-radius, radius, 0, M_PI_2);
  cairo_arc(cr, x+radius, bottom-radius, radius, M_PI_2, M_PI);
  cairo_arc(cr, x+radius, y+radius, radius, M_PI, M_PI * 1.5);
  cairo_close_path(cr);
}

static int switcher_label(cairo_t *cr, const char *text, int center, int y, int width)
{
  g_autoptr(PangoLayout) layout = pango_cairo_create_layout(cr);
  PangoFontDescription *font = pango_font_description_from_string("Sans Bold 10");
  pango_layout_set_font_description(layout, font);
  pango_font_description_free(font);
  pango_layout_set_single_paragraph_mode(layout, true);
  pango_layout_set_text(layout, text, -1);
  int natural;
  pango_layout_get_pixel_size(layout, &natural, NULL);
  width = MIN(width, natural + 22);
  pango_layout_set_width(layout, MAX(1, width - 22) * PANGO_SCALE);
  pango_layout_set_alignment(layout, PANGO_ALIGN_CENTER);
  pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
  int left = center - (width - 22) / 2;
  switcher_round_rect(cr, center - width / 2.0, y, width, SWITCHER_CAPTION_HEIGHT, SWITCHER_CAPTION_HEIGHT / 2);
  cairo_set_source_rgba(cr, .12, .13, .15, .70);
  cairo_fill(cr);
  cairo_set_source_rgb(cr, 1, 1, 1);
  cairo_move_to(cr, left, y + 2);
  pango_cairo_show_layout(cr, layout);
  return width;
}

static cairo_surface_t *switcher_fallback_icon(const char *label, int pixels)
{
  cairo_surface_t *icon = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pixels, pixels);
  if (cairo_surface_status(icon) != CAIRO_STATUS_SUCCESS) {
    cairo_surface_destroy(icon);
    return NULL;
  }
  g_autofree char *initial = g_utf8_substring(label, 0, MIN(1, g_utf8_strlen(label, -1)));
  cairo_t *cr = cairo_create(icon);
  switcher_round_rect(cr, 0, 0, pixels, pixels, pixels * .11);
  cairo_set_source_rgb(cr, .32, .43, .61);
  cairo_fill(cr);
  cairo_text_extents_t ink;
  cairo_set_font_size(cr, pixels * .5);
  cairo_text_extents(cr, initial, &ink);
  cairo_set_source_rgb(cr, .97, .97, .97);
  cairo_move_to(cr, (pixels - ink.width) / 2 - ink.x_bearing,
    (pixels - ink.height) / 2 - ink.y_bearing);
  cairo_show_text(cr, initial);
  cairo_destroy(cr);
  cairo_surface_flush(icon);
  return icon;
}

static double switcher_quit_progress(gint64 started, gint64 now)
{
  return CLAMP((now - started) / (SWITCHER_QUIT_MS * 1000.), 0, 1);
}

static void switcher_draw_icon(cairo_t *cr, cairo_surface_t *icon, double x, double y,
    double size, double x_scale, double y_scale, double opacity)
{
  int w = cairo_image_surface_get_width(icon), h = cairo_image_surface_get_height(icon);
  double factor = size / MAX(w, h);
  int width = MAX(1, lround(w * factor)), height = MAX(1, lround(h * factor));
  cairo_save(cr);
  cairo_identity_matrix(cr);
  cairo_translate(cr, lround(x * x_scale - width * .5), lround(y * y_scale - height * .5));
  cairo_scale(cr, (double)width / w, (double)height / h);
  cairo_set_source_surface(cr, icon, 0, 0);
  cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_BILINEAR);
  cairo_rectangle(cr, 0, 0, w, h);
  cairo_clip(cr);
  cairo_paint_with_alpha(cr, opacity);
  cairo_restore(cr);
}

struct switcher_thumbnail {
  struct wlr_scene_tree *tree;
  int x, y;
  double scale;
};

static void switcher_thumbnail_surface(struct wlr_surface *surface, int x, int y, void *data)
{
  struct switcher_thumbnail *thumbnail = data;
  int w = surface->current.width, h = surface->current.height;
  if (!surface->buffer || w <= 0 || h <= 0) return;
  double scale = thumbnail->scale;
  int left = lround(x * scale), top = lround(y * scale);
  w = lround((x + w) * scale) - left;
  h = lround((y + h) * scale) - top;
  if (w <= 0 || h <= 0) return;
  struct wlr_scene_buffer *scene = wlr_scene_buffer_create(thumbnail->tree, &surface->buffer->base);
  if (!scene) return;
  struct wlr_fbox source;
  wlr_surface_get_buffer_source_box(surface, &source);
  wlr_scene_buffer_set_source_box(scene, &source);
  wlr_scene_buffer_set_transform(scene, surface->current.transform);
  wlr_scene_buffer_set_dest_size(scene, w, h);
  wlr_scene_node_set_position(&scene->node, thumbnail->x + left, thumbnail->y + top);
}

static void switcher_thumbnail(struct wlr_scene_tree *tree, struct nextspace_toplevel *view,
    int center, int top, int width, int height)
{
  struct wlr_box geometry;
  view_geometry(view, &geometry);
  if (geometry.width <= 0 || geometry.height <= 0) return;
  double scale = MIN((double)width / geometry.width, (double)height / geometry.height);
  struct switcher_thumbnail thumbnail = {.tree = tree, .scale = scale,
    .x = center - lround((geometry.x + geometry.width * .5) * scale),
    .y = top + height / 2 - lround((geometry.y + geometry.height * .5) * scale)};
  wlr_surface_for_each_surface(view_surface(view), switcher_thumbnail_surface, &thumbnail);
}

static void switcher_render(struct nextspace_server *server)
{
  struct nextspace_switcher *sw = server->switcher;
  g_clear_pointer(&sw->reveal, wl_event_source_remove);
  struct nextspace_output *output = output_by_id(server, sw->output);
  if (!output || !output->wlr_output->enabled)
    output = output_by_id(server, server->primary_output_id);
  if (!output || !output->wlr_output->enabled) { switcher_cancel(server); return; }
  struct wlr_box bounds;
  wlr_output_layout_get_box(server->output_layout, output->wlr_output, &bounds);
  if (bounds.width < 96 || bounds.height < 100) { switcher_cancel(server); return; }
  if (!sw->tree) {
    sw->tree = wlr_scene_tree_create(&server->scene->tree);
    if (!sw->tree) { switcher_cancel(server); return; }
    wlr_scene_node_place_below(&sw->tree->node, &server->lock_tree->node);
  }

  GArray *entries = sw->windows ?: sw->apps;
  unsigned selected = sw->windows ? sw->window : sw->app;
  const int inset = SWITCHER_INSET;
  int preferred = sw->windows ? 218 : 134;
  if (sw->enlarged) preferred = MIN(540, bounds.width - 4 * inset);
  sw->step = MIN(preferred, bounds.width - 4 * inset);
  sw->visible = sw->enlarged ? 1 : MIN(entries->len, (unsigned)((bounds.width - 4 * inset) / sw->step));
  sw->first = MIN(sw->first, entries->len - sw->visible);
  if (selected < sw->first) sw->first = selected;
  if (sw->visible && selected >= sw->first + sw->visible) sw->first = selected - sw->visible + 1;

  gint64 now = g_get_monotonic_time();
  bool reflowing = !sw->windows && sw->reflow_started;
  double progress = reflowing ? switcher_quit_progress(sw->reflow_started, now) : 1;
  double remaining = 1 - progress * progress * (3 - 2 * progress);
  int target_width = MAX(1, sw->visible) * sw->step + 2 * inset;
  int width = target_width;
  if (reflowing) width += lround((sw->reflow_width - target_width) * remaining);
  int height = MIN(bounds.height - 24, sw->enlarged ? 362 : sw->windows ? 198 : 182);
  sw->panel = (struct wlr_box){
    bounds.x + (bounds.width - width) / 2, bounds.y + (bounds.height - height) / 2, width, height
  };
  int scale = lroundf(output->wlr_output->scale * 120);
  struct decoration_buffer *backing = calloc(1, sizeof(*backing));
  if (!backing) { switcher_cancel(server); return; }
  int pixels = ns_scale_edge(width, scale), rows = ns_scale_edge(height, scale);
  backing->image = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pixels, rows);
  if (cairo_surface_status(backing->image) != CAIRO_STATUS_SUCCESS) {
    cairo_surface_destroy(backing->image);
    free(backing);
    switcher_cancel(server);
    return;
  }
  cairo_t *cr = cairo_create(backing->image);
  cairo_scale(cr, (double)pixels / width, (double)rows / height);
  switcher_round_rect(cr, .5, .5, width - 1, height - 1, 23);
  cairo_pattern_t *shade = cairo_pattern_create_linear(0, 0, 0, height);
  if (server->switcher_solid_background) {
    cairo_set_source_rgb(cr, 2. / 3, 2. / 3, 2. / 3);
    cairo_fill_preserve(cr);
    cairo_pattern_add_color_stop_rgb(shade, 0, 1, 1, 1);
    cairo_pattern_add_color_stop_rgb(shade, 1, 1. / 3, 1. / 3, 1. / 3);
    cairo_set_source(cr, shade);
  } else {
    cairo_pattern_add_color_stop_rgba(shade, 0, .32, .33, .35, .52);
    cairo_pattern_add_color_stop_rgba(shade, 1, .20, .21, .23, .55);
    cairo_set_source(cr, shade);
    cairo_fill_preserve(cr);
    cairo_set_source_rgba(cr, .94, .96, 1, .36);
  }
  cairo_pattern_destroy(shade);
  cairo_set_line_width(cr, 1);
  cairo_stroke(cr);

  struct wlr_scene_node *child, *next;
  wl_list_for_each_safe(child, next, &sw->tree->children, link) wlr_scene_node_destroy(child);
  wlr_scene_node_set_position(&sw->tree->node, sw->panel.x, sw->panel.y);
  wlr_buffer_init(&backing->base, &decoration_buffer_impl, pixels, rows);
  int content_top = sw->windows ? 9 : 17;
  int caption_top = height - (sw->windows ? 29 : 26);
  int content_height = caption_top - content_top - 5;
  int target_left = bounds.x + (bounds.width - target_width) / 2;
  sw->icon_size = MIN(MIN(110, content_height - 12), sw->step - 16);
  sw->icon_center_y = content_top + (content_height - sw->icon_size) / 2 + sw->icon_size * .5;
  double x_scale = (double)pixels / width, y_scale = (double)rows / height;
  sw->caption = (struct wlr_box){.y = sw->panel.y + caption_top};
  if (reflowing) {
    cairo_rectangle(cr, 2, 0, width - 4, height);
    cairo_clip(cr);
  }
  unsigned first = sw->windows ? sw->first : 0;
  unsigned end = sw->windows ? sw->first + sw->visible : entries->len;
  for (unsigned index = first; index < end; ++index) {
    int x = inset + ((int)index - (int)sw->first) * sw->step;
    int center = x + sw->step / 2;
    struct switcher_app *app = NULL;
    if (!sw->windows) {
      app = &g_array_index(entries, struct switcher_app, index);
      double target = target_left + center;
      app->center = reflowing ? target + (app->reflow_from - target) * remaining : target;
      center = lround(app->center) - sw->panel.x;
      x = center - sw->step / 2;
      if (x + sw->step <= inset || x >= width - inset) continue;
    }
    bool active = index == selected;
    if (active) {
      switcher_round_rect(cr, x + 4, content_top, sw->step - 8, content_height, 12);
      cairo_set_source_rgba(cr, .16, .19, .24, .22);
      cairo_fill_preserve(cr);
      cairo_set_source_rgba(cr, .94, .97, 1, .96);
      cairo_set_line_width(cr, 3);
      cairo_stroke(cr);
    }
    const char *label;
    if (sw->windows) {
      struct nextspace_toplevel *view = shell_view(server, g_array_index(entries, uint32_t, index));
      if (!view) continue;
      label = view_title(view);
      switcher_thumbnail(sw->tree, view, center, content_top + 7, sw->step - 26, content_height - 14);
    } else {
      if (!app->name) {
        struct nextspace_toplevel *view = shell_view(server, app->window);
        if (!view) continue;
        switcher_app_info(app, view);
      }
      label = app->name;
      int icon_pixels = ns_scale_edge(sw->icon_size, scale);
      if (app->icon_pixels != icon_pixels) {
        g_clear_pointer(&app->icon, cairo_surface_destroy);
        app->icon_pixels = icon_pixels;
        app->icon = switcher_fit_icon(switcher_load_app_icon(app, sw, icon_pixels, scale), icon_pixels);
        if (!app->icon) app->icon = switcher_fallback_icon(label, icon_pixels);
      }
      if (app->icon)
        switcher_draw_icon(cr, app->icon, app->center - sw->panel.x, sw->icon_center_y,
          icon_pixels, x_scale, y_scale, 1);
    }
    if (active) {
      g_autofree char *valid = g_utf8_make_valid(label, -1);
      center = CLAMP(center, inset, width - inset);
      int label_width = MIN(210, 2 * MIN(center, width - center) - 12);
      sw->caption.width = switcher_label(cr, valid, center, caption_top, label_width);
      sw->caption.x = sw->panel.x + center - sw->caption.width / 2;
      sw->caption.height = SWITCHER_CAPTION_HEIGHT;
    }
  }
  if (!sw->windows && sw->departures) for (unsigned i = 0; i < sw->departures->len; ++i) {
    const struct switcher_departure *departure = &g_array_index(sw->departures, struct switcher_departure, i);
    double fade = 1 - switcher_quit_progress(departure->started, now);
    if (fade > 0)
      switcher_draw_icon(cr, departure->icon, departure->x - sw->panel.x, departure->y - sw->panel.y,
        ns_scale_edge(departure->size, scale) * (.5 + .5 * fade), x_scale, y_scale, fade * fade);
  }
  cairo_destroy(cr);
  cairo_surface_flush(backing->image);
  struct wlr_scene_buffer *scene = wlr_scene_buffer_create(sw->tree, &backing->base);
  wlr_buffer_drop(&backing->base);
  if (!scene) { switcher_cancel(server); return; }
  wlr_scene_buffer_set_dest_size(scene, width, height);
  wlr_scene_node_lower_to_bottom(&scene->node);
}

static void switcher_activate(struct nextspace_server *server, bool restore);

static void switcher_remove_app(struct nextspace_switcher *sw, unsigned index)
{
  g_array_remove_index(sw->apps, index);
  if (index < sw->app) --sw->app;
  if (sw->app >= sw->apps->len) sw->app = 0;
  if (!sw->windows && index < sw->first) --sw->first;
}

static int switcher_quit_tick(void *data)
{
  struct nextspace_server *server = data;
  struct nextspace_switcher *sw = server->switcher;
  gint64 now = g_get_monotonic_time();
  bool repaint = sw->reflow_started || (sw->departures && sw->departures->len);
  if (sw->departures) for (unsigned i = sw->departures->len; i > 0; --i)
    if (switcher_quit_progress(g_array_index(sw->departures, struct switcher_departure, i - 1).started, now) >= 1)
      g_array_remove_index(sw->departures, i - 1);
  if (sw->reflow_started && switcher_quit_progress(sw->reflow_started, now) >= 1)
    sw->reflow_started = 0;
  bool animating = sw->reflow_started || (sw->departures && sw->departures->len);
  bool awaiting_close = false;
  for (unsigned i = 0; i < sw->apps->len; ++i)
    awaiting_close |= g_array_index(sw->apps, struct switcher_app, i).quit_requested;
  if ((!sw->apps->len && !animating) || (sw->dismiss_at &&
      (now >= sw->dismiss_at || (!animating && !awaiting_close)))) {
    switcher_cancel(server);
    return 0;
  }
  if (repaint && !sw->windows) {
    switcher_render(server);
    if (!server->switcher) return 0;
  }
  int delay = animating ? 16 : sw->dismiss_at ? (sw->dismiss_at - now + 999) / 1000 : 0;
  if (!delay)
    g_clear_pointer(&sw->quit_timer, wl_event_source_remove);
  else if (wl_event_source_timer_update(sw->quit_timer, delay) < 0)
    switcher_cancel(server);
  return 0;
}

static bool switcher_schedule_quit(struct nextspace_server *server, int delay)
{
  struct nextspace_switcher *sw = server->switcher;
  if (!sw->quit_timer) {
    struct wl_event_loop *loop = wl_display_get_event_loop(server->wl_display);
    sw->quit_timer = wl_event_loop_add_timer(loop, switcher_quit_tick, server);
  }
  return sw->quit_timer && wl_event_source_timer_update(sw->quit_timer, delay) == 0;
}

static void switcher_release(struct nextspace_server *server, bool restore)
{
  struct nextspace_switcher *sw = server->switcher;
  if (sw->commit_on_release && switcher_app_view(server)) {
    switcher_activate(server, restore);
    return;
  }
  if (sw->dismiss_at) return;
  bool quitting = sw->departures && sw->departures->len;
  for (unsigned i = 0; i < sw->apps->len; ++i) {
    quitting |= g_array_index(sw->apps, struct switcher_app, i).quit_requested;
  }
  if (quitting) {
    sw->dismiss_at = g_get_monotonic_time() + SWITCHER_QUIT_GRACE_MS * 1000;
    if (switcher_schedule_quit(server, sw->quit_timer ? 16 : SWITCHER_QUIT_GRACE_MS))
      return;
  }
  switcher_cancel(server);
}

static int switcher_reveal(void *data)
{
  switcher_render(data);
  return 0;
}

static void switcher_begin(struct nextspace_keyboard *keyboard, uint32_t modifiers, bool reverse)
{
  struct nextspace_server *server = keyboard->server;
  if (server->cursor_mode != NEXTSPACE_CURSOR_PASSTHROUGH) return;
  struct nextspace_toplevel *focused = view_for_surface(server, server->seat->keyboard_state.focused_surface);
  GArray *apps = g_array_new(false, false, sizeof(struct switcher_app));
  g_array_set_clear_func(apps, switcher_app_clear);

  unsigned current = UINT32_MAX;
  /* Focus moves the real toplevel to the head. Preserve this order for the
     whole gesture so previewing a selection does not change the next tap. */
  for (unsigned pass = 0; pass < 2; ++pass) {
    struct nextspace_toplevel *view;
    wl_list_for_each(view, &server->toplevels, link) {
      bool eligible = pass == 0 ? switcher_document(view) :
        switcher_menu(view) && (view->switcher_seen || policy_visible(view));
      if (!eligible) continue;
      bool duplicate = false;
      for (unsigned i = 0; i < apps->len; ++i) {
        struct nextspace_toplevel *known = shell_view(server, g_array_index(apps, struct switcher_app, i).window);
        if (known && switcher_same_app(view, known)) { duplicate = true; break; }
      }
      if (duplicate) continue;
      if (focused && switcher_same_app(view, focused)) current = apps->len;
      struct switcher_app entry = {.window = view->id};
      g_array_append_val(apps, entry);
    }
  }
  if (apps->len < 2) { g_array_unref(apps); return; }

  struct nextspace_switcher *sw = calloc(1, sizeof(*sw));
  if (!sw) { g_array_unref(apps); return; }
  sw->apps = apps;
  sw->keyboard = keyboard;
  sw->command = (modifiers & ~WLR_MODIFIER_SHIFT) ?: modifiers;
  sw->commit_on_release = true;
  sw->app = current == UINT32_MAX ? 0 : (current + (reverse ? apps->len - 1 : 1)) % apps->len;
  sw->output = server->primary_output_id;
  struct wlr_output *under_cursor = wlr_output_layout_output_at(server->output_layout,
    server->cursor->x, server->cursor->y);
  struct nextspace_output *output;
  wl_list_for_each(output, &server->outputs, link)
    if (output->wlr_output == under_cursor) { sw->output = output->id; break; }
  server->switcher = sw;
  if (!sw->command) {
    switcher_activate(server, false);
    return;
  }
  /* A quick release switches apps without ever drawing the panel. */
  struct wl_event_loop *loop = wl_display_get_event_loop(server->wl_display);
  sw->reveal = wl_event_loop_add_timer(loop, switcher_reveal, server);
  if (!sw->reveal || wl_event_source_timer_update(sw->reveal, SWITCHER_REVEAL_DELAY_MS) < 0)
    switcher_render(server);
}

static void switcher_activate(struct nextspace_server *server, bool restore)
{
  struct nextspace_switcher *sw = server->switcher;
  struct nextspace_toplevel *app = switcher_app_view(server);
  struct nextspace_toplevel *target = sw->windows ?
    shell_view(server, g_array_index(sw->windows, uint32_t, sw->window)) : NULL;
  bool window_selected = sw->windows != NULL;
  switcher_cancel(server);
  if (!app || !app->mapped) return;

  struct nextspace_toplevel *view, *minimized = NULL, *menu = NULL;
  wl_list_for_each(view, &server->toplevels, link) {
    if (!view->mapped || !switcher_same_app(view, app)) continue;
    if (switcher_menu(view)) menu = view;
    if (!switcher_document(view)) continue;
    if (view->minimized) {
      if (!minimized) minimized = view;
    } else if (!target) target = view;
  }
  if (!target && restore) target = minimized;
  if (!target) target = menu;
  if (target && !target->sticky) desktop_switch(server, target->desktop);
  /* Unhide together while preserving any independently minimized windows. */
  struct nextspace_toplevel *temporary;
  wl_list_for_each_safe(view, temporary, &server->toplevels, link)
    if (view->mapped && switcher_same_app(view, app)) {
      policy_set_presented(view, true);
      policy_set_client_presented(view, true);
    }
  if (target) {
    if (restore || window_selected) policy_set_minimized(target, false);
    activate_toplevel(target);
  }
}

static bool switcher_application_windows(struct nextspace_server *server)
{
  struct nextspace_switcher *sw = server->switcher;
  struct nextspace_toplevel *app = switcher_app_view(server), *view;
  if (!app) return false;
  GArray *windows = g_array_new(false, false, sizeof(uint32_t));
  wl_list_for_each(view, &server->toplevels, link)
    if (switcher_document(view) && switcher_same_app(view, app))
      g_array_append_val(windows, view->id);
  if (!windows->len) { g_array_unref(windows); return false; }
  g_clear_pointer(&sw->windows, g_array_unref);
  sw->windows = windows;
  sw->window = 0;
  sw->enlarged = false;
  return true;
}

static void switcher_cycle_window(struct nextspace_server *server, struct nextspace_toplevel *focused,
    bool reverse)
{
  if (!focused) return;
  struct nextspace_toplevel *view, *edge = NULL, *next = NULL;
  wl_list_for_each(view, &server->toplevels, link) {
    if (!switcher_document(view) || !policy_visible(view) || !switcher_same_app(view, focused)) continue;
    if (!edge || (reverse ? view->id > edge->id : view->id < edge->id)) edge = view;
    bool after = reverse ? view->id < focused->id : view->id > focused->id;
    if (after && (!next || (reverse ? view->id > next->id : view->id < next->id))) next = view;
  }
  if (next || edge) activate_toplevel(next ?: edge);
}

static bool switcher_key(struct nextspace_server *server, xkb_keysym_t key, uint32_t modifiers)
{
  struct nextspace_switcher *sw = server->switcher;
  if (!sw) return false;
  if (key == XKB_KEY_Escape || key == XKB_KEY_period) {
    switcher_cancel(server);
    return true;
  }
  if (sw->dismiss_at) {
    switcher_cancel(server);
    return false;
  }
  if (key == XKB_KEY_b || key == XKB_KEY_B) {
    server->switcher_solid_background = !server->switcher_solid_background;
    switcher_render(server);
    return true;
  }
  if (!sw->apps->len) return true;
  if (key == XKB_KEY_Return || key == XKB_KEY_KP_Enter || (key == XKB_KEY_space && !sw->windows)) {
    switcher_activate(server, false);
    return true;
  }
  if (!sw->windows && (key == XKB_KEY_h || key == XKB_KEY_q)) {
    struct nextspace_toplevel *app = switcher_app_view(server);
    sw->commit_on_release = false;
    if (app && key == XKB_KEY_q && request_application_close(app)) {
      g_array_index(sw->apps, struct switcher_app, sw->app).quit_requested = true;
      if (!sw->tree) switcher_render(server);
    }
    if (app && key == XKB_KEY_h) {
      bool show = app->shell_hidden || app->client_hidden;
      struct nextspace_toplevel *view, *next;
      wl_list_for_each_safe(view, next, &server->toplevels, link) {
        if (!view->mapped || !switcher_same_app(app, view)) continue;
        policy_set_presented(view, show);
        if (show) policy_set_client_presented(view, true);
      }
    }
    return true;
  }
  bool back = key == XKB_KEY_Left || key == XKB_KEY_grave ||
    (key == XKB_KEY_Tab && (modifiers & WLR_MODIFIER_SHIFT));
  if (!sw->windows && (key == XKB_KEY_Up || key == XKB_KEY_Down || key == XKB_KEY_1)) {
    if (!switcher_application_windows(server)) return true;
  } else if (sw->windows && key == XKB_KEY_space) {
    sw->enlarged = !sw->enlarged;
  } else if (sw->windows && (key == XKB_KEY_Tab || key == XKB_KEY_grave)) {
    unsigned previous = sw->app;
    do {
      sw->app = (sw->app + (back ? sw->apps->len - 1 : 1)) % sw->apps->len;
    } while (sw->app != previous && !switcher_application_windows(server));
  } else if (back || key == XKB_KEY_Right || key == XKB_KEY_Tab ||
      (sw->windows && (key == XKB_KEY_Up || key == XKB_KEY_Down))) {
    GArray *items = sw->windows ?: sw->apps;
    unsigned *selected = sw->windows ? &sw->window : &sw->app;
    bool previous = back || key == XKB_KEY_Up;
    *selected = (*selected + (previous ? items->len - 1 : 1)) % items->len;
  } else {
    return true;
  }
  sw->commit_on_release = true;
  switcher_render(server);
  return true;
}

static void switcher_unmap(struct nextspace_toplevel *view)
{
  struct nextspace_server *server = view->server;
  struct nextspace_switcher *sw = server->switcher;
  if (!policy_parent(view) && (!view->application_window || view->application_window->accepts_focus)) {
    struct nextspace_toplevel *other;
    wl_list_for_each(other, &server->toplevels, link)
      if (switcher_menu(other) && switcher_same_app(view, other)) other->switcher_seen = true;
  }
  if (!sw) return;
  bool changed = false;
  /* Replace a representative as its window closes. Keep the remaining order. */
  for (unsigned i = 0; i < sw->apps->len; ++i) {
    struct switcher_app *app = &g_array_index(sw->apps, struct switcher_app, i);
    if (app->window != view->id) continue;
    changed = true;
    struct nextspace_toplevel *other;
    wl_list_for_each(other, &server->toplevels, link) {
      if (other != view && switcher_same_app(view, other) &&
          (switcher_document(other) || switcher_menu(other))) {
        app->window = other->id;
        break;
      }
    }
    if (app->window == view->id) {
      if (app->quit_requested && sw->tree && !sw->windows && app->icon &&
          app->center + sw->step * .5 > sw->panel.x + SWITCHER_INSET &&
          app->center - sw->step * .5 < sw->panel.x + sw->panel.width - SWITCHER_INSET &&
          switcher_schedule_quit(server, 16)) {
        gint64 now = g_get_monotonic_time();
        if (!sw->departures) {
          sw->departures = g_array_new(false, false, sizeof(struct switcher_departure));
          g_array_set_clear_func(sw->departures, switcher_departure_clear);
        }
        struct switcher_departure departure = {.icon = cairo_surface_reference(app->icon),
          .x = app->center, .y = sw->panel.y + sw->icon_center_y, .size = sw->icon_size, .started = now};
        g_array_append_val(sw->departures, departure);
        /* Another quit can arrive while the icons are moving. Start at the
           positions that are currently drawn. */
        sw->reflow_width = sw->panel.width;
        sw->reflow_started = now;
        for (unsigned j = 0; j < sw->apps->len; ++j) {
          struct switcher_app *survivor = &g_array_index(sw->apps, struct switcher_app, j);
          survivor->reflow_from = survivor->center;
        }
        if (sw->dismiss_at)
          sw->dismiss_at = MAX(sw->dismiss_at, now + SWITCHER_QUIT_MS * 1000);
      }
      switcher_remove_app(sw, i);
      if (!sw->apps->len && !sw->reflow_started) { switcher_cancel(server); return; }
    }
    break;
  }
  if (sw->windows) for (unsigned i = 0; i < sw->windows->len; ++i) {
    if (g_array_index(sw->windows, uint32_t, i) != view->id) continue;
    changed = true;
    g_array_remove_index(sw->windows, i);
    if (!sw->windows->len) g_clear_pointer(&sw->windows, g_array_unref);
    else if (i < sw->window) --sw->window;
    else if (sw->window >= sw->windows->len) sw->window = 0;
    if (!sw->windows) sw->enlarged = false;
    break;
  }
  if (changed && sw->tree) switcher_render(server);
}

static bool switcher_pointer(struct nextspace_server *server)
{
  struct nextspace_switcher *sw = server->switcher;
  if (!sw || !sw->tree || sw->dismiss_at) return false;
  double x = server->cursor->x, y = server->cursor->y;
  if (y >= sw->caption.y)
    return (sw->windows || switcher_app_view(server)) && wlr_box_contains_point(&sw->caption, x, y);
  if (y < sw->panel.y + 7 ||
      x < sw->panel.x + SWITCHER_INSET || x >= sw->panel.x + sw->panel.width - SWITCHER_INSET)
    return false;
  unsigned index = sw->first + (int)(x - sw->panel.x - SWITCHER_INSET) / sw->step;
  if (!sw->windows) {
    index = sw->apps->len;
    double nearest = sw->step * .5;
    for (unsigned i = 0; i < sw->apps->len; ++i) {
      double distance = fabs(x - g_array_index(sw->apps, struct switcher_app, i).center);
      if (distance <= nearest) {
        nearest = distance;
        index = i;
      }
    }
    if (index == sw->apps->len) return false;
  }
  unsigned *selection = sw->windows ? &sw->window : &sw->app;
  if (index != *selection) {
    *selection = index;
    sw->commit_on_release = true;
    switcher_render(server);
  }
  return server->switcher != NULL;
}
