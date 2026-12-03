/* Desktop screenshot shortcuts and capture overlay. SPDX-License-Identifier: MIT */
#include <gio/gio.h>
#include <sys/stat.h>
#include <sys/wait.h>

enum { THUMBNAIL_TIMEOUT_MS = 4000 };

static char *screenshot_save(cairo_surface_t *image, const char *base);

static uint32_t screenshot_modifiers(struct nextspace_server *server)
{
  struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(server->seat);
  return keyboard && !wlr_input_device_get_virtual_keyboard(&keyboard->base) ?
    wlr_keyboard_get_modifiers(keyboard) : 0;
}

static bool screenshot_recording(struct nextspace_server *server)
{
  return server->screenshot.record_pid > 0;
}

static struct nextspace_output *screenshot_output(struct nextspace_server *server)
{
  struct wlr_output *output = wlr_output_layout_output_at(server->output_layout,
    server->cursor->x, server->cursor->y);
  struct nextspace_output *entry;
  wl_list_for_each(entry, &server->outputs, link)
    if (entry->wlr_output == output && output->enabled) return entry;
  return output_by_id(server, server->primary_output_id);
}

static struct wl_resource *screenshot_shell(struct nextspace_server *server)
{
  return server->shell_resource &&
    wl_resource_get_version(server->shell_resource) >= NEXTSPACE_SHELL_V1_SCREENSHOT_PALETTE_SINCE_VERSION ?
    server->shell_resource : NULL;
}

static void screenshot_palette(struct nextspace_server *server, struct nextspace_output *output,
    uint32_t action)
{
  struct nextspace_screenshot *shot = &server->screenshot;
  struct wl_resource *shell = screenshot_shell(server);
  struct wlr_box work = {0};
  if (output) output_work_area(output, &work);
  shot->palette_serial = shell && output ? wl_display_next_serial(server->wl_display) : 0;
  if (shell) nextspace_shell_v1_send_screenshot_palette(shell, shot->palette_serial, action,
    work.x, work.y, work.width, work.height, shot->location, shot->timer_seconds, true);
}

static bool screenshot_send_feedback(struct nextspace_server *server, struct nextspace_output *output,
    cairo_surface_t *image, const char *movie, const char *message);

static bool screenshot_feedback(struct nextspace_server *server, struct nextspace_output *output,
    cairo_surface_t *image, const char *path, const char *message);

static void screenshot_clear_thumbnail(struct nextspace_server *server)
{
  struct nextspace_screenshot *shot = &server->screenshot;
  if (shot->dismiss) wl_event_source_remove(shot->dismiss);
  shot->dismiss = NULL;
  if (shot->feedback_serial) screenshot_send_feedback(server, NULL, NULL, NULL, NULL);
  shot->feedback_serial = 0;
  g_clear_pointer(&shot->thumbnail_image, cairo_surface_destroy);
  g_clear_pointer(&shot->thumbnail_path, g_free);
}

static void screenshot_play_movie(struct nextspace_server *server, char *path)
{
  g_autofree char *uri = g_filename_to_uri(path, NULL, NULL);
  if (uri && g_app_info_launch_default_for_uri(uri, NULL, NULL)) return;
  struct wlr_box work = {.width = 1024, .height = 768};
  struct nextspace_output *output = screenshot_output(server);
  if (output) output_work_area(output, &work);
  g_autofree char *fit = g_strdup_printf("scale='min(iw,%d)':'min(ih,%d)':force_original_aspect_ratio=decrease",
    MAX(1, work.width * 3 / 4), MAX(1, work.height * 3 / 4));
  g_autofree char *title = g_path_get_basename(path);
  char *argv[] = {"ffplay", "-loglevel", "error", "-window_title", title, "-vf", fit, "-i", path, NULL};
  g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
}

static bool screenshot_finish_thumbnail(struct nextspace_server *server, bool open)
{
  struct nextspace_screenshot *shot = &server->screenshot;
  g_autofree char *path = NULL;
  bool pending_save = shot->thumbnail_image && shot->thumbnail_path;
  if (pending_save) {
    path = screenshot_save(shot->thumbnail_image, shot->thumbnail_path);
    if (!path) wlr_log(WLR_ERROR, "Could not save screenshot: %s", shot->thumbnail_path);
  } else if (open) path = g_strdup(shot->thumbnail_path);
  bool save_failed = pending_save && !path;
  screenshot_clear_thumbnail(server);
  if (open && path) {
    if (pending_save) {
      char *argv[] = {"xdg-open", path, NULL};
      g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
    } else screenshot_play_movie(server, path);
  }
  return !save_failed;
}

static int screenshot_dismiss(void *data)
{
  struct nextspace_server *server = data;
  if (!screenshot_finish_thumbnail(server, false) && !server->locked) {
    struct nextspace_output *output = screenshot_output(server);
    if (output) screenshot_feedback(server, output, NULL, NULL, "Could not save screenshot");
  }
  return 0;
}

static void screenshot_cancel(struct nextspace_server *server)
{
  struct nextspace_screenshot *shot = &server->screenshot;
  if (shot->delay) wl_event_source_remove(shot->delay);
  shot->delay = NULL;
  screenshot_finish_thumbnail(server, false);
  if (shot->palette_serial) screenshot_palette(server, NULL, 0);
  if (shot->overlay) wlr_scene_node_destroy(&shot->overlay->node);
  shot->overlay = NULL;
  memset(shot->outline, 0, sizeof(shot->outline));
  shot->mode = SCREENSHOT_IDLE;
  shot->dragging = shot->moving = shot->toolbar_selection = false;
}

/* Workspace identifies its AppKit windows on its existing application connection.
 * Keep the numbers through an asynchronous orderOut so captures can omit them. */
static int screenshot_accessory(struct nextspace_toplevel *view)
{
  if (!view || !view->client_id) return -1;
  struct nextspace_screenshot *shot = &view->server->screenshot;
  for (size_t i = 0; i < G_N_ELEMENTS(shot->accessories); i++) {
    if (view->client_id != shot->accessories[i]) continue;
    pid_t pid;
    wl_client_get_credentials(wl_resource_get_client(view->xdg_toplevel->resource), &pid, NULL, NULL);
    if (pid == shot->workspace_pid) return (int)i;
  }
  return -1;
}

static void screenshot_accessory_focus(struct nextspace_toplevel *view)
{
  if (screenshot_accessory(view) == 0)
    view->focus_return_id = view->server->screenshot.previous_focus;
}

static void shell_screenshot_window(struct wl_client *client, struct wl_resource *resource,
    uint32_t serial, uint32_t pid, uint32_t window_number)
{
  struct nextspace_server *server = wl_resource_get_user_data(resource);
  struct nextspace_screenshot *shot = &server->screenshot;
  if (!serial || !window_number || server->locked || pid <= 1 || pid > INT32_MAX) return;
  int index = serial == shot->palette_serial ? 0 : serial == shot->feedback_serial ? 1 : -1;
  if (index < 0) return;
  if (shot->workspace_pid != (pid_t)pid) memset(shot->accessories, 0, sizeof(shot->accessories));
  shot->workspace_pid = (pid_t)pid;
  shot->accessories[index] = window_number;
  if (index == 1 && shot->dismiss) wl_event_source_timer_update(shot->dismiss, THUMBNAIL_TIMEOUT_MS);
  if (index != 0 || shot->mode != SCREENSHOT_TOOLBAR) return;
  struct nextspace_toplevel *view;
  wl_list_for_each(view, &server->toplevels, link) {
    if (screenshot_accessory(view) != 0) continue;
    /* A reused panel retains its surface when ordered out. This private
       request completes the keyboard shortcut even across a scale change. */
    screenshot_accessory_focus(view);
    policy_set_client_presented(view, true);
    focus_toplevel(view, view_surface(view));
    break;
  }
}

static struct wlr_scene_tree *screenshot_overlay(struct nextspace_server *server)
{
  if (!server->screenshot.overlay)
    server->screenshot.overlay = wlr_scene_tree_create(&server->scene->tree);
  return server->screenshot.overlay;
}

static struct nextspace_toplevel *screenshot_window(struct nextspace_server *server)
{
  struct wlr_surface *surface = NULL;
  double sx, sy;
  struct nextspace_toplevel *view = desktop_toplevel_at(server,
    server->cursor->x, server->cursor->y, &surface, &sx, &sy);
  if (!view) view = view_for_surface(server, surface);
  return view && screenshot_accessory(view) < 0 && view->mapped && policy_visible(view) ? view : NULL;
}

static bool screenshot_window_bounds(struct nextspace_toplevel *view, struct wlr_box *box)
{
  int x, y;
  if (!view || !wlr_scene_node_coords(&view->scene_tree->node, &x, &y)) return false;
  view_geometry(view, box);
  box->x += x; box->y += y;
  if (view->shaded && decoration_visible(view)) box->height = view->frame.top;
  return true;
}

static struct wlr_box screenshot_drag_box(struct nextspace_screenshot *shot)
{
  int left = floor(fmin(shot->from_x, shot->to_x));
  int top = floor(fmin(shot->from_y, shot->to_y));
  return (struct wlr_box){left, top, ceil(fmax(shot->from_x, shot->to_x)) - left,
    ceil(fmax(shot->from_y, shot->to_y)) - top};
}

static void screenshot_update_drag(struct nextspace_server *server)
{
  struct nextspace_screenshot *shot = &server->screenshot;
  double dx = server->cursor->x - shot->drag_x, dy = server->cursor->y - shot->drag_y;
  shot->drag_x = server->cursor->x; shot->drag_y = server->cursor->y;
  if (!dx && !dy) return;
  uint32_t modifiers = screenshot_modifiers(server);
  if (shot->moving) {
    shot->from_x += dx; shot->from_y += dy;
  } else {
    if ((modifiers & WLR_MODIFIER_SHIFT) && shot->resize_axis == SCREENSHOT_BOTH_AXES &&
        shot->from_x != shot->to_x && shot->from_y != shot->to_y)
      shot->resize_axis = fabs(dx) >= fabs(dy) ? SCREENSHOT_HORIZONTAL : SCREENSHOT_VERTICAL;
    if (shot->resize_axis == SCREENSHOT_HORIZONTAL) dy = 0;
    if (shot->resize_axis == SCREENSHOT_VERTICAL) dx = 0;
    if (modifiers & WLR_MODIFIER_LOGO) {
      shot->from_x -= dx; shot->from_y -= dy;
    }
  }
  shot->to_x += dx; shot->to_y += dy;
}

static void screenshot_motion(struct nextspace_server *server)
{
  struct nextspace_screenshot *shot = &server->screenshot;
  if (shot->mode == SCREENSHOT_TOOLBAR) return;
  struct wlr_box box = {0};
  if (shot->mode == SCREENSHOT_WINDOW) screenshot_window_bounds(screenshot_window(server), &box);
  else if (shot->dragging) {
    screenshot_update_drag(server);
    box = screenshot_drag_box(shot);
  }
  struct wlr_scene_tree *tree = screenshot_overlay(server);
  if (!tree) return;
  const float color[] = {.32f, .63f, .98f, 1.f};
  for (size_t i = 0; i < G_N_ELEMENTS(shot->outline); i++) {
    if (!shot->outline[i]) shot->outline[i] = wlr_scene_rect_create(tree, 0, 0, color);
    if (!shot->outline[i]) continue;
    struct wlr_scene_rect *edge = shot->outline[i];
    wlr_scene_node_set_enabled(&edge->node, box.width > 0 && box.height > 0);
    wlr_scene_rect_set_size(edge, i < 2 ? box.width : 2, i < 2 ? 2 : box.height);
    wlr_scene_node_set_position(&edge->node,
      box.x + (i == 3 ? box.width - 2 : 0), box.y + (i == 1 ? box.height - 2 : 0));
  }
}

static cairo_surface_t *screenshot_pixels(struct nextspace_server *server,
    struct nextspace_output *output, struct wlr_box box, struct nextspace_toplevel *view)
{
  struct nextspace_screenshot *shot = &server->screenshot;
  struct wlr_box bounds;
  wlr_output_layout_get_box(server->output_layout, output->wlr_output, &bounds);
  float scale = output->wlr_output->scale;
  if (view && shot->shadow && view->decoration && view->decoration->shadow_visible) {
    box.x -= WINDOW_SHADOW_MARGIN; box.y -= WINDOW_SHADOW_MARGIN;
    box.width += 2 * WINDOW_SHADOW_MARGIN; box.height += 2 * WINDOW_SHADOW_MARGIN;
  }
  int px = lround((box.x - bounds.x) * scale), py = lround((box.y - bounds.y) * scale);
  int width = lround((box.x - bounds.x + box.width) * scale) - px;
  int height = lround((box.y - bounds.y + box.height) * scale) - py;
  if (!view && wlr_box_equal(&box, &bounds))
    wlr_output_transformed_resolution(output->wlr_output, &width, &height);
  if (width <= 0 || height <= 0 || (uint64_t)width * height > 64 * 1024 * 1024) return NULL;
  struct wlr_buffer *buffer = scene_capture_buffer(server, width, height);
  if (!buffer) return NULL;
  cairo_surface_t *image = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
  g_autoptr(GPtrArray) exclude = g_ptr_array_new();
  struct scene_color_render render = {
    .server = server, .scale = scale, .output_x = bounds.x, .output_y = bounds.y,
    .pixel_x = px, .pixel_y = py, .exclude = exclude,
    .omit_shadow = view && !shot->shadow ? view->decoration : NULL,
  };
  struct nextspace_toplevel *accessory;
  wl_list_for_each(accessory, &server->toplevels, link)
    if (screenshot_accessory(accessory) >= 0) g_ptr_array_add(exclude, &accessory->scene_tree->node);
  struct nextspace_popup *popup;
  wl_list_for_each(popup, &server->popups, link)
    if (screenshot_accessory(popup_owner(popup)) >= 0) g_ptr_array_add(exclude, &popup->holder->node);
  struct wlr_scene_node *node = &server->desktop_tree->node;
  int x = 0, y = 0;
  if (view) {
    node = &view->scene_tree->node;
    if (!wlr_scene_node_coords(node, &x, &y)) { x = node->x; y = node->y; }
    x -= node->x; y -= node->y;
  }
  bool ok = cairo_surface_status(image) == CAIRO_STATUS_SUCCESS &&
    scene_read_pixels(render, buffer, node, x, y, view != NULL,
      cairo_image_surface_get_data(image), cairo_image_surface_get_stride(image));
  wlr_buffer_drop(buffer);
  if (!ok) { cairo_surface_destroy(image); return NULL; }
  cairo_surface_mark_dirty(image);
  return image;
}

static char *screenshot_path(const char *label, const char *extension, int location)
{
  const char *directory = g_get_user_special_dir(location == 1 ? G_USER_DIRECTORY_PICTURES : G_USER_DIRECTORY_DESKTOP);
  g_autofree char *fallback = directory ? NULL : g_build_filename(g_get_home_dir(),
    location == 1 ? "Pictures" : "Desktop", NULL);
  if (!directory) directory = fallback;
  if (g_mkdir_with_parents(directory, 0700) < 0) return NULL;
  g_autoptr(GDateTime) now = g_date_time_new_now_local();
  g_autofree char *date = g_date_time_format(now, "%Y-%m-%d at %H.%M.%S");
  g_autofree char *name = g_strdup_printf("%s %s.%s", label, date, extension);
  return g_build_filename(directory, name, NULL);
}

static char *screenshot_publish(const char *temporary, const char *base)
{
  const char *extension = strrchr(base, '.');
  for (unsigned number = 1; number <= 1000; number++) {
    char *path = number == 1 ? g_strdup(base) :
      g_strdup_printf("%.*s %u%s", (int)(extension - base), base, number, extension);
    if (link(temporary, path) == 0) return path;
    int error = errno;
    g_free(path);
    if (error != EEXIST) break;
  }
  return NULL;
}

static cairo_status_t screenshot_encode(void *data, const unsigned char *bytes, unsigned int length)
{
  GByteArray *png = data;
  if (length > CLIPBOARD_LIMIT - png->len) return CAIRO_STATUS_WRITE_ERROR;
  g_byte_array_append(png, bytes, length);
  return CAIRO_STATUS_SUCCESS;
}

static bool screenshot_copy_image(struct nextspace_server *server, cairo_surface_t *image)
{
  g_autoptr(GByteArray) png = g_byte_array_new();
  return cairo_surface_write_to_png_stream(image, screenshot_encode, png) == CAIRO_STATUS_SUCCESS &&
    clipboard_set_png(server, png->data, png->len);
}

static cairo_status_t screenshot_preview_write(void *file, const unsigned char *bytes, unsigned length)
{
  return fwrite(bytes, 1, length, file) == length ? CAIRO_STATUS_SUCCESS : CAIRO_STATUS_WRITE_ERROR;
}

static bool screenshot_send_feedback(struct nextspace_server *server, struct nextspace_output *output,
    cairo_surface_t *image, const char *movie, const char *message)
{
  struct wl_resource *shell = screenshot_shell(server);
  if (!shell) return false;
  FILE *file = tmpfile();
  if (!file) return false;
  bool ok = true;
  if (image) {
    int width = cairo_image_surface_get_width(image), height = cairo_image_surface_get_height(image);
    double scale = fmin(1., fmin(344. / width, 248. / height));
    cairo_surface_t *preview = cairo_image_surface_create(CAIRO_FORMAT_ARGB32,
      MAX(1, lround(width * scale)), MAX(1, lround(height * scale)));
    cairo_t *cr = cairo_create(preview);
    cairo_scale(cr, scale, scale);
    cairo_set_source_surface(cr, image, 0, 0);
    cairo_paint(cr);
    cairo_destroy(cr);
    ok = cairo_surface_write_to_png_stream(preview, screenshot_preview_write, file) == CAIRO_STATUS_SUCCESS;
    cairo_surface_destroy(preview);
  }
  ok = ok && fseek(file, 0, SEEK_SET) == 0;
  if (ok) {
    int movie_frame = -1;
    if (movie) {
      char *argv[] = {"ffmpeg", "-nostdin", "-loglevel", "error", "-i", (char *)movie, "-map", "0:v:0",
        "-frames:v", "1", "-vf", "scale=344:248:force_original_aspect_ratio=decrease",
        "-c:v", "png", "-f", "image2pipe", "pipe:1", NULL};
      g_spawn_async_with_pipes(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL,
        &movie_frame, NULL, NULL);
    }
    struct wlr_box work = {0};
    if (output) output_work_area(output, &work);
    uint32_t serial = output ? wl_display_next_serial(server->wl_display) : 0;
    nextspace_shell_v1_send_screenshot_feedback(shell, serial, work.x + work.width,
      work.y + work.height, image != NULL || movie_frame >= 0, message ? message : "",
      movie_frame >= 0 ? movie_frame : fileno(file));
    if (movie_frame >= 0) close(movie_frame);
    if (serial) server->screenshot.feedback_serial = serial;
  }
  fclose(file);
  return ok;
}

static bool screenshot_feedback(struct nextspace_server *server, struct nextspace_output *output,
    cairo_surface_t *image, const char *path, const char *message)
{
  struct nextspace_screenshot *shot = &server->screenshot;
  screenshot_finish_thumbnail(server, false);
  struct wl_event_loop *loop = wl_display_get_event_loop(server->wl_display);
  shot->dismiss = wl_event_loop_add_timer(loop, screenshot_dismiss, server);
  const char *movie = image ? NULL : path;
  /* A movie's four seconds start when Workspace presents its decoded frame. */
  if (!shot->dismiss || (!movie && wl_event_source_timer_update(shot->dismiss, THUMBNAIL_TIMEOUT_MS) < 0) ||
      !screenshot_send_feedback(server, output, image, movie, message)) {
    screenshot_clear_thumbnail(server);
    return false;
  }
  if (image) shot->thumbnail_image = cairo_surface_reference(image);
  shot->thumbnail_path = g_strdup(path);
  return true;
}

static void screenshot_copy_thumbnail(struct nextspace_server *server)
{
  struct nextspace_screenshot *shot = &server->screenshot;
  if (!shot->thumbnail_image) return;
  bool copied = screenshot_copy_image(server, shot->thumbnail_image);
  if (!copied) {
    struct nextspace_output *output = screenshot_output(server);
    screenshot_finish_thumbnail(server, false);
    if (output) screenshot_feedback(server, output, NULL, NULL, "Could not copy screenshot");
  } else screenshot_clear_thumbnail(server);
}

static char *screenshot_save(cairo_surface_t *image, const char *base)
{
  g_autofree char *temporary = g_strconcat(base, ".XXXXXX", NULL);
  int fd = g_mkstemp(temporary);
  if (fd < 0) return NULL;
  close(fd);
  char *path = cairo_surface_write_to_png(image, temporary) == CAIRO_STATUS_SUCCESS ?
    screenshot_publish(temporary, base) : NULL;
  unlink(temporary);
  return path;
}

static void screenshot_record_disconnected(struct wl_listener *listener, void *data)
{
  (void)data;
  struct nextspace_screenshot *shot = wl_container_of(listener, shot, record_disconnect);
  shot->record_client = NULL;
  wl_list_remove(&listener->link);
}

static void screenshot_record_finished(struct nextspace_server *server, bool encoded)
{
  struct nextspace_screenshot *shot = &server->screenshot;
  shot->record_pid = 0;
  wl_event_source_remove(shot->record_poll);
  shot->record_poll = NULL;
  if (shot->record_client) wl_client_destroy(shot->record_client);
  screenshot_cancel(server);
  struct stat file;
  bool ok = encoded && stat(shot->record_path, &file) == 0 && file.st_size > 0;
  g_autofree char *base = g_strndup(shot->record_path, strlen(shot->record_path) - 7);
  g_autofree char *path = ok ? screenshot_publish(shot->record_path, base) : NULL;
  if (path || !ok) unlink(shot->record_path);
  else wlr_log(WLR_ERROR, "Could not publish recording; movie retained at %s", shot->record_path);
  g_clear_pointer(&shot->record_path, g_free);
  struct nextspace_output *output = screenshot_output(server);
  if (output && !server->locked)
    screenshot_feedback(server, output, NULL, path, path ? "Recording saved" : "Recording failed");
}

static int screenshot_record_poll(void *data)
{
  struct nextspace_server *server = data;
  struct nextspace_screenshot *shot = &server->screenshot;
  int status;
  pid_t result;
  do { result = waitpid(shot->record_pid, &status, WNOHANG); } while (result < 0 && errno == EINTR);
  if (!result) {
    /* Until the encoder writes its header, stopping it can leave an empty movie. */
    struct stat file;
    if (!shot->palette_serial && !server->locked && stat(shot->record_path, &file) == 0 && file.st_size > 0)
      screenshot_palette(server, output_by_id(server, shot->output_id), NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_STOP);
    wl_event_source_timer_update(shot->record_poll, 200);
  } else screenshot_record_finished(server, result > 0 && WIFEXITED(status) && !WEXITSTATUS(status));
  return 0;
}

static void screenshot_stop_recording(struct nextspace_server *server)
{
  struct nextspace_screenshot *shot = &server->screenshot;
  if (screenshot_recording(server)) kill(shot->record_pid, SIGINT);
}

static void screenshot_shutdown(struct nextspace_server *server)
{
  if (screenshot_recording(server)) {
    screenshot_stop_recording(server);
    /* Let the recorder finish its Wayland requests and close the movie before
       dismantling the display. Stay within the session's shutdown grace period. */
    struct wl_event_loop *loop = wl_display_get_event_loop(server->wl_display);
    gint64 deadline = g_get_monotonic_time() + 2 * G_TIME_SPAN_SECOND;
    while (screenshot_recording(server) && g_get_monotonic_time() < deadline) {
      wl_display_flush_clients(server->wl_display);
      if (wl_event_loop_dispatch(loop, 50) < 0 && errno != EINTR) break;
    }
    if (screenshot_recording(server)) {
      pid_t pid = server->screenshot.record_pid;
      kill(pid, SIGKILL);
      int status;
      pid_t result;
      do { result = waitpid(pid, &status, 0); } while (result < 0 && errno == EINTR);
      screenshot_record_finished(server, result == pid && WIFEXITED(status) && !WEXITSTATUS(status));
    }
  }
  screenshot_cancel(server);
}

static void screenshot_record_child_setup(void *data)
{
  (void)data;
  /* The compositor receives these through signalfd. The recorder uses handlers. */
  sigset_t signals;
  sigemptyset(&signals);
  sigaddset(&signals, SIGINT);
  sigaddset(&signals, SIGTERM);
  sigprocmask(SIG_UNBLOCK, &signals, NULL);
}

static const char *screenshot_record(struct nextspace_server *server, struct nextspace_output *output,
    const struct wlr_box *area)
{
  struct nextspace_screenshot *shot = &server->screenshot;
  if (screenshot_recording(server) || !output->wlr_output->enabled || server->locked) return "Recording unavailable";
  g_autofree char *program = g_find_program_in_path("wf-recorder");
  g_autofree char *base = screenshot_path("Screen Recording", "mov", shot->record_location);
  if (!program) return "Screen recorder missing";
  if (!base) return "Cannot open save folder";
  struct wlr_box bounds, clip;
  wlr_output_layout_get_box(server->output_layout, output->wlr_output, &bounds);
  if (area && !wlr_box_intersection(&clip, area, &bounds)) return "Area outside screen";
  char geometry[64];
  if (area) snprintf(geometry, sizeof(geometry), "%d,%d %dx%d", clip.x, clip.y, clip.width, clip.height);
  g_autofree char *temporary = g_strconcat(base, ".XXXXXX", NULL);
  int fd = g_mkstemp(temporary);
  if (fd < 0) return "Cannot write to save folder";
  close(fd);
  int sockets[2];
  if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sockets) < 0) {
    unlink(temporary);
    return "Cannot start recorder";
  }
  shot->record_client = wl_client_create(server->wl_display, sockets[0]);
  if (shot->record_client) {
    shot->record_disconnect.notify = screenshot_record_disconnected;
    wl_client_add_destroy_listener(shot->record_client, &shot->record_disconnect);
  } else close(sockets[0]);
  const char *argv[] = {program, "--no-dmabuf", "-D", "-r", "30", "-y", "-m", "mov", "-c", "libx264",
    "-x", "yuv420p", "-F", "pad=ceil(iw/2)*2:ceil(ih/2)*2", "-f", temporary,
    "-o", output->wlr_output->name, area ? "-g" : NULL, area ? geometry : NULL, NULL};
  g_auto(GStrv) env = g_environ_setenv(g_get_environ(), "WAYLAND_SOCKET", "3", TRUE);
  const int child_fd = 3;
  struct wl_event_loop *loop = wl_display_get_event_loop(server->wl_display);
  if (shot->record_client) shot->record_poll = wl_event_loop_add_timer(loop, screenshot_record_poll, server);
  bool started = shot->record_poll && wl_event_source_timer_update(shot->record_poll, 200) == 0 &&
    g_spawn_async_with_pipes_and_fds(NULL, argv, (const char *const *)env, G_SPAWN_DO_NOT_REAP_CHILD,
      screenshot_record_child_setup, NULL, -1, -1, -1, &sockets[1], &child_fd, 1,
      &shot->record_pid, NULL, NULL, NULL, NULL);
  close(sockets[1]);
  if (!started) {
    if (shot->record_poll) wl_event_source_remove(shot->record_poll);
    shot->record_poll = NULL;
    if (shot->record_client) wl_client_destroy(shot->record_client);
    unlink(temporary);
    return "Cannot start recorder";
  }
  shot->record_path = g_steal_pointer(&temporary);
  return NULL;
}

static void screenshot_capture(struct nextspace_server *server, struct nextspace_output *output,
    struct wlr_box area, struct nextspace_toplevel *view, bool all)
{
  struct nextspace_screenshot *shot = &server->screenshot;
  if (!output || server->locked || !output->wlr_output->enabled) return;
  bool copy = shot->copy || shot->location == 2;
  struct nextspace_output *entry;
  wl_list_for_each(entry, &server->outputs, link) {
    if (!entry->wlr_output->enabled || ((!all || copy) && entry != output)) continue;
    if (all) wlr_output_layout_get_box(server->output_layout, entry->wlr_output, &area);
    cairo_surface_t *image = screenshot_pixels(server, entry, area, view);
    bool ok = false;
    if (image && copy) {
      ok = screenshot_copy_image(server, image);
      if (ok) screenshot_feedback(server, entry, image, NULL, NULL);
    } else if (image) {
      g_autofree char *base = screenshot_path("Screen Shot", "png", shot->location);
      if (base) {
        ok = entry == output && screenshot_feedback(server, entry, image, base, NULL);
        if (!ok) {
          g_autofree char *path = screenshot_save(image, base);
          ok = path != NULL;
        }
      }
    }
    if (image) cairo_surface_destroy(image);
    if (!ok) screenshot_feedback(server, entry, NULL, NULL, "Capture failed");
  }
}

static int screenshot_after_delay(void *data)
{
  struct nextspace_server *server = data;
  struct nextspace_screenshot *shot = &server->screenshot;
  enum screenshot_action action = shot->action;
  struct wlr_box area = shot->area;
  struct nextspace_output *output = output_by_id(server, shot->output_id);
  struct nextspace_toplevel *view = action == CAPTURE_WINDOW ? shell_view(server, shot->window_id) : NULL;
  screenshot_cancel(server);
  policy_refresh_pointer(server);
  if (!output || server->locked) return 0;
  if (action >= RECORD_SCREEN) {
    const char *error = screenshot_record(server, output, action == RECORD_AREA ? &area : NULL);
    if (error) screenshot_feedback(server, output, NULL, NULL, error);
  } else if (action != CAPTURE_WINDOW || (view && view->mapped && policy_visible(view) && screenshot_window_bounds(view, &area))) {
    if (view) output = policy_size_output(view, 0, NULL);
    screenshot_capture(server, output, area, view, action == CAPTURE_SCREEN);
  }
  return 0;
}

static void screenshot_commit(struct nextspace_server *server, struct nextspace_toplevel *view)
{
  struct nextspace_screenshot *shot = &server->screenshot;
  shot->window_id = view ? view->id : 0;
  if (screenshot_modifiers(server) & WLR_MODIFIER_CTRL) shot->copy = true;
  if (shot->toolbar_selection && shot->timer_seconds) {
    screenshot_cancel(server);
    struct wl_event_loop *loop = wl_display_get_event_loop(server->wl_display);
    shot->delay = wl_event_loop_add_timer(loop, screenshot_after_delay, server);
    if (shot->delay && wl_event_source_timer_update(shot->delay, shot->timer_seconds * 1000) == 0) {
      policy_refresh_pointer(server);
      return;
    }
  }
  screenshot_after_delay(server);
}

static void screenshot_begin(struct nextspace_server *server, enum screenshot_mode mode)
{
  struct nextspace_screenshot *shot = &server->screenshot;
  if (mode == SCREENSHOT_TOOLBAR) {
    struct nextspace_output *output = output_by_id(server, shot->output_id);
    if (!output || !screenshot_shell(server)) return;
    struct nextspace_toplevel *previous = view_for_surface(server, server->seat->keyboard_state.focused_surface);
    if (screenshot_accessory(previous) < 0) shot->previous_focus = previous ? previous->id : 0;
    screenshot_palette(server, output, shot->action);
  } else {
    if (shot->palette_serial) screenshot_palette(server, NULL, 0);
    wlr_cursor_set_xcursor(server->cursor, server->cursor_mgr,
      mode == SCREENSHOT_WINDOW ? "cell" : "crosshair");
  }
  shot->mode = mode;
  if (mode != SCREENSHOT_TOOLBAR) screenshot_motion(server);
}

static void shell_screenshot_command(struct wl_client *client, struct wl_resource *resource,
    uint32_t serial, uint32_t action, uint32_t value)
{
  struct nextspace_server *server = wl_resource_get_user_data(resource);
  struct nextspace_screenshot *shot = &server->screenshot;
  if (!serial || server->locked) return;
  if (serial == shot->feedback_serial) {
    if (action == NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_OPEN_THUMBNAIL)
      screenshot_finish_thumbnail(server, true);
    else if (action == NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_COPY_THUMBNAIL)
      screenshot_copy_thumbnail(server);
    else if (action == NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_TRACK_THUMBNAIL_MENU &&
        wl_event_source_timer_update(shot->dismiss, value ? 0 : THUMBNAIL_TIMEOUT_MS) < 0)
      screenshot_finish_thumbnail(server, false);
    return;
  }
  if (serial != shot->palette_serial) return;
  if (screenshot_recording(server)) {
    if (action == NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_STOP) screenshot_stop_recording(server);
    return;
  }
  if (shot->mode != SCREENSHOT_TOOLBAR) return;
  if (action <= RECORD_AREA) {
    shot->action = action;
    if (action >= RECORD_SCREEN) {
      /* Older panels sent the screenshot copy flag for both kinds of capture. */
      shot->record_location = value == NEXTSPACE_SHELL_V1_RECORDING_FOLDER_PICTURES ? 1 :
        value == NEXTSPACE_SHELL_V1_RECORDING_FOLDER_DESKTOP ? 0 : shot->location;
    } else shot->copy |= value != 0;
    if (action == CAPTURE_WINDOW) screenshot_begin(server, SCREENSHOT_WINDOW);
    else if (action == CAPTURE_AREA || action == RECORD_AREA) screenshot_begin(server, SCREENSHOT_AREA);
    else screenshot_commit(server, NULL);
  } else if (action == NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_CANCEL) {
    screenshot_cancel(server);
    policy_refresh_pointer(server);
  } else if (action == NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_DESTINATION && value <= 2) {
    shot->location = value;
  } else if (action == NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_TIMER && (value == 0 || value == 5 || value == 10)) {
    shot->timer_seconds = value;
  }
}

static bool screenshot_key(struct nextspace_keyboard *keyboard, xkb_keysym_t sym, uint32_t mods)
{
  struct nextspace_server *server = keyboard->server;
  struct nextspace_screenshot *shot = &server->screenshot;
  const uint32_t command = WLR_MODIFIER_ALT, shift = WLR_MODIFIER_SHIFT, control = WLR_MODIFIER_CTRL;
  if (wlr_input_device_get_virtual_keyboard(&keyboard->wlr_keyboard->base)) return false;
  if (screenshot_recording(server) && sym == XKB_KEY_Escape && mods == (command | control)) {
    screenshot_stop_recording(server);
    return true;
  }
  bool chord = (mods & ~control) == (command | shift) && sym >= XKB_KEY_3 && sym <= XKB_KEY_5 &&
    (sym != XKB_KEY_5 || !(mods & control));
  if (chord) {
    const char *session = getenv("XDG_SESSION_CLASS");
    if (session && !strcmp(session, "greeter")) return false;
    if (server->cursor_mode != NEXTSPACE_CURSOR_PASSTHROUGH || server->seat->drag ||
        server->seat->pointer_state.button_count || shot->buttons) return true;
    if (screenshot_recording(server)) return true;
    bool was_open = shot->mode == SCREENSHOT_TOOLBAR;
    screenshot_cancel(server);
    if (was_open && sym == XKB_KEY_5) { policy_refresh_pointer(server); return true; }
    struct nextspace_output *output = screenshot_output(server);
    if (!output) return true;
    switcher_cancel(server);
    shot->output_id = output->id;
    shot->copy = mods & control;
    shot->shadow = true;
    if (sym == XKB_KEY_3) screenshot_capture(server, output, (struct wlr_box){0}, NULL, true);
    else {
      if (sym == XKB_KEY_4) shot->action = CAPTURE_AREA;
      else shot->toolbar_selection = true;
      screenshot_begin(server, sym == XKB_KEY_5 ? SCREENSHOT_TOOLBAR : SCREENSHOT_AREA);
    }
    return true;
  }
  if (shot->mode == SCREENSHOT_TOOLBAR) {
    if (sym != XKB_KEY_Escape || mods) return false;
    struct nextspace_popup *popup;
    wl_list_for_each_reverse(popup, &server->popups, link) {
      struct nextspace_toplevel *owner = popup_owner(popup);
      if (screenshot_accessory(owner) != 0 || !popup->xdg_popup->base->surface->mapped) continue;
      policy_dismiss_popups(owner);
      policy_refresh_pointer(server);
      return true;
    }
    screenshot_cancel(server);
    policy_refresh_pointer(server);
    return true;
  }
  if (sym == XKB_KEY_Escape && (shot->mode != SCREENSHOT_IDLE || shot->delay)) {
    screenshot_cancel(server);
    policy_refresh_pointer(server);
    return true;
  }
  if (shot->mode == SCREENSHOT_IDLE) return false;
  if (sym == XKB_KEY_space) {
    if (shot->dragging) {
      shot->moving = true;
    } else if (!shot->toolbar_selection) {
      shot->action = shot->mode == SCREENSHOT_AREA ? CAPTURE_WINDOW : CAPTURE_AREA;
      screenshot_begin(server, shot->mode == SCREENSHOT_AREA ? SCREENSHOT_WINDOW : SCREENSHOT_AREA);
    }
  }
  /* Keep key presses and releases paired with the focused app when modifiers change. */
  return !(sym >= XKB_KEY_Shift_L && sym <= XKB_KEY_Hyper_R);
}

static void screenshot_forward_thumbnail_click(struct nextspace_server *server,
    struct wlr_pointer_button_event *event)
{
  struct nextspace_screenshot *shot = &server->screenshot;
  if (event->button != BTN_LEFT) return;
  if (event->state == WL_POINTER_BUTTON_STATE_PRESSED && !server->locked && shot->thumbnail_image &&
      (screenshot_modifiers(server) & WLR_MODIFIER_CTRL)) {
    struct wlr_surface *surface = NULL;
    double x, y;
    struct nextspace_toplevel *view = desktop_toplevel_at(server, server->cursor->x,
      server->cursor->y, &surface, &x, &y);
    /* Wayland only sends keyboard modifiers to the focused application.
       Deliver the context gesture to the thumbnail without stealing focus. */
    shot->thumbnail_control_click = screenshot_accessory(view) == 1 && surface == view_surface(view);
  }
  if (shot->thumbnail_control_click) event->button = BTN_RIGHT;
  if (event->state == WL_POINTER_BUTTON_STATE_RELEASED) shot->thumbnail_control_click = false;
}

static bool screenshot_button(struct nextspace_server *server, struct wlr_pointer_button_event *event)
{
  struct nextspace_screenshot *shot = &server->screenshot;
  const double x = server->cursor->x, y = server->cursor->y;
  uint32_t bit = event->button >= BTN_LEFT && event->button < BTN_LEFT + 32 ?
    1u << (event->button - BTN_LEFT) : 0;
  bool held = shot->buttons & bit, press = event->state == WL_POINTER_BUTTON_STATE_PRESSED;
  bool left = event->button == BTN_LEFT;
  if (shot->mode <= SCREENSHOT_TOOLBAR && !held) return false;
  if (press) shot->buttons |= bit;
  else shot->buttons &= ~bit;
  if (server->locked || shot->mode <= SCREENSHOT_TOOLBAR) return held;
  if (event->button == BTN_RIGHT && press) screenshot_cancel(server);
  if (!left) return true;
  if (shot->mode == SCREENSHOT_WINDOW) {
    if (!press && held) {
      struct nextspace_toplevel *view = screenshot_window(server);
      if (view) {
        struct nextspace_output *output = screenshot_output(server);
        if (output) shot->output_id = output->id;
        shot->shadow = !(screenshot_modifiers(server) & WLR_MODIFIER_LOGO);
        screenshot_commit(server, view);
      }
    }
  } else if (press) {
    shot->from_x = shot->to_x = shot->drag_x = x;
    shot->from_y = shot->to_y = shot->drag_y = y;
    shot->resize_axis = SCREENSHOT_BOTH_AXES;
    struct nextspace_output *output = screenshot_output(server);
    if (output) shot->output_id = output->id;
    shot->dragging = true; shot->moving = false;
  } else if (held && shot->dragging) {
    screenshot_update_drag(server);
    shot->area = screenshot_drag_box(shot);
    if (shot->area.width > 1 && shot->area.height > 1) screenshot_commit(server, NULL);
    else { shot->dragging = false; shot->moving = false; screenshot_motion(server); }
  }
  if (!press || shot->mode == SCREENSHOT_IDLE) policy_refresh_pointer(server);
  return true;
}
