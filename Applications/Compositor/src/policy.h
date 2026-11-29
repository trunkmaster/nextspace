/* Logical window levels; focus changes order only within a level. MIT license. */
struct nextspace_layer {
  struct wl_list link;
  struct wlr_scene_tree *tree;
  int level;
};

enum { MAIN_MENU_LEVEL = 20, ACTIVE_DIALOG_LEVEL = MAIN_MENU_LEVEL + 1, MODAL_PANEL_LEVEL = 100 };

static struct wlr_scene_tree *policy_layer(struct nextspace_server *server, int level)
{
  struct nextspace_layer *layer, *higher = NULL;
  wl_list_for_each(layer, &server->layers, link) {
    if (layer->level == level) return layer->tree;
    if (layer->level > level) { higher = layer; break; }
  }
  layer = calloc(1, sizeof(*layer));
  if (!layer) return NULL;
  layer->tree = wlr_scene_tree_create(server->desktop_tree);
  if (!layer->tree) { free(layer); return NULL; }
  layer->level = level;
  wl_list_insert(higher ? higher->link.prev : server->layers.prev, &layer->link);
  if (higher) wlr_scene_node_place_below(&layer->tree->node, &higher->tree->node);
  return layer->tree;
}

static struct wlr_scene_tree *policy_view_layer(struct nextspace_toplevel *view, int level)
{
  return view->lock_panel ? view->server->lock_panel_tree : policy_layer(view->server, level);
}

static struct nextspace_toplevel *policy_parent(struct nextspace_toplevel *view)
{
  if (!view || !view->xdg_toplevel) return NULL;
  struct wlr_xdg_toplevel *parent = view->xdg_toplevel->parent;
  struct wlr_scene_tree *tree = parent ? parent->base->data : NULL;
  return tree ? tree->node.data : NULL;
}

static bool policy_descendant(struct nextspace_toplevel *view, struct nextspace_toplevel *ancestor)
{
  for (unsigned depth = 0; view && depth < 64; depth++, view = policy_parent(view))
    if (view == ancestor) return true;
  return false;
}

static int policy_effective_level(struct nextspace_toplevel *view, struct nextspace_toplevel *focused)
{
  int level = view->level;
  struct nextspace_toplevel *ancestor = view;
  for (unsigned depth = 0; ancestor && depth < 64; depth++, ancestor = policy_parent(ancestor)) {
    if (ancestor->fullscreen && policy_descendant(focused, ancestor))
      return level < MODAL_PANEL_LEVEL ? MODAL_PANEL_LEVEL : level;
    /* A focused foreign dialog can overlap its detached menu. Carry its
       focused transient chain to the same level to keep the child visible. */
    if (level <= MAIN_MENU_LEVEL && ancestor->level <= MAIN_MENU_LEVEL &&
        !ancestor->application_window && policy_parent(ancestor) &&
        policy_descendant(focused, view))
      level = ACTIVE_DIALOG_LEVEL;
  }
  return level;
}

static void policy_focus_layers(struct nextspace_server *server, struct nextspace_toplevel *focused)
{
  /* An inactive fullscreen window retains its geometry without covering the
     newly focused app. Its transient dialogs remain above it while active. */
  struct nextspace_toplevel *view;
  wl_list_for_each_reverse(view, &server->toplevels, link) {
    struct wlr_scene_tree *layer = policy_view_layer(view, policy_effective_level(view, focused));
    if (layer) wlr_scene_node_reparent(&view->scene_tree->node, layer);
  }
}

static struct nextspace_toplevel *popup_owner(struct nextspace_popup *popup)
{
  struct wlr_xdg_surface *root = wlr_xdg_surface_try_from_wlr_surface(popup->xdg_popup->parent);
  while (root && root->role == WLR_XDG_SURFACE_ROLE_POPUP)
    root = wlr_xdg_surface_try_from_wlr_surface(root->popup->parent);
  if (!root || !root->data) return NULL;
  struct wlr_scene_tree *tree = root->data;
  return tree->node.data;
}

static void policy_update_popups(struct nextspace_server *server)
{
  input_popup_update_all(server);
  /* Creation order keeps nested popup parents ahead of their children. */
  struct nextspace_popup *popup;
  wl_list_for_each(popup, &server->popups, link) {
    if (!popup->holder) continue;
    struct wlr_xdg_surface *parent = wlr_xdg_surface_try_from_wlr_surface(popup->xdg_popup->parent);
    struct nextspace_toplevel *owner = popup_owner(popup);
    if (!parent || !parent->data || !owner) continue;
    struct wlr_scene_tree *layer = policy_view_layer(owner, owner->level > 101 ? owner->level : 101);
    if (!layer) continue;
    wlr_scene_node_reparent(&popup->holder->node, layer);
    struct wlr_scene_tree *parent_tree = parent->data;
    int x, y;
    bool visible = wlr_scene_node_coords(&parent_tree->node, &x, &y);
    wlr_scene_node_set_position(&popup->holder->node, x, y);
    wlr_scene_node_set_enabled(&popup->holder->node, visible && !owner->shaded);
    popup->holder->node.data = owner;
  }
}

static void policy_set_level(struct nextspace_toplevel *view, int level)
{
  /* This is stacking metadata, never a session-lock or shell capability. */
  if (level < -1000) level = -1000;
  if (level > 1000) level = 1000;
  if (level == view->level) return;
  view->level = level;
  struct nextspace_toplevel *focused = view_for_surface(view->server, view->server->seat->keyboard_state.focused_surface);
  struct wlr_scene_tree *layer = policy_view_layer(view, policy_effective_level(view, focused));
  if (layer) wlr_scene_node_reparent(&view->scene_tree->node, layer);
  policy_update_popups(view->server);
  shell_window_changed(view);
}

static void policy_order(struct nextspace_toplevel *view, bool above, struct nextspace_toplevel *relative)
{
  if (relative && relative != view && relative->scene_tree &&
      relative->scene_tree->node.parent == view->scene_tree->node.parent) {
    if (above) wlr_scene_node_place_above(&view->scene_tree->node, &relative->scene_tree->node);
    else wlr_scene_node_place_below(&view->scene_tree->node, &relative->scene_tree->node);
  } else if (!relative) {
    if (above) wlr_scene_node_raise_to_top(&view->scene_tree->node);
    else wlr_scene_node_lower_to_bottom(&view->scene_tree->node);
  }
}

static void policy_refresh_pointer(struct nextspace_server *server)
{
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  process_cursor_motion(server, now.tv_sec * 1000 + now.tv_nsec / 1000000);
}

static void policy_dismiss_popups(struct nextspace_toplevel *view)
{
  for (;;) {
    struct nextspace_popup *popup, *last = NULL;
    wl_list_for_each_reverse(popup, &view->server->popups, link)
      if (popup_owner(popup) == view) { last = popup; break; }
    if (!last) return;
    wlr_xdg_popup_destroy(last->xdg_popup);
  }
}

static void policy_update_clip(struct nextspace_toplevel *view)
{
  if (view->server_decorated) {
    wlr_scene_node_set_enabled(&view->content_tree->node, !view->shaded);
    decoration_update(view);
    return;
  }
  struct wlr_box clip;
  view_geometry(view, &clip);
  if (clip.height > (int)view->title_height) clip.height = view->title_height;
  wlr_scene_subsurface_tree_set_clip(view->content_tree ? &view->content_tree->node :
    &view->scene_tree->node, view->shaded ? &clip : NULL);
}

static void policy_set_shaded(struct nextspace_toplevel *view, bool shaded)
{
  if (shaded && view->fullscreen) return;
  if (view->shaded == shaded || (shaded && !view->title_height)) return;
  view->shaded = shaded;
  if (shaded) {
    drag_cancel_origin(view);
    policy_dismiss_popups(view);
    if (view->server->grabbed_toplevel == view) reset_cursor_mode(view->server);
  }
  policy_update_clip(view);
  policy_update_popups(view->server);
  policy_refresh_pointer(view->server);
  decoration_update(view);
  shell_window_changed(view);
}

static bool policy_visible(struct nextspace_toplevel *view)
{
  if (view->lock_panel)
    return view->server->locked && view->server->session_lock && !view->client_hidden;
  return !view->minimized && !view->shell_hidden && !view->client_hidden &&
    (view->sticky || view->desktop == view->server->desktop);
}

static bool policy_can_focus(struct nextspace_toplevel *view)
{
  return view && view->mapped && policy_visible(view) &&
    (!view->application_window || view->application_window->accepts_focus);
}

static struct nextspace_toplevel *policy_modal_child(struct nextspace_toplevel *parent)
{
  if (!parent) return NULL;
  struct nextspace_toplevel *view;
  wl_list_for_each(view, &parent->server->toplevels, link) {
    bool native_modal = view->application_window && view->level == MODAL_PANEL_LEVEL;
    if (view != parent && view->lock_panel == parent->lock_panel && policy_can_focus(view) &&
        (native_modal || view->xdg_modal) &&
        policy_descendant(view, parent))
      return view;
  }
  return NULL;
}

static void policy_menu_geometry_changed(struct nextspace_toplevel *menu);

static void policy_apply_visibility(struct nextspace_toplevel *view)
{
  bool visible = policy_visible(view);
  if (!visible && view->server->color_pick_window == view->application_window && view->application_window)
    color_pick_finish(view->server, NEXTSPACE_WINDOW_V1_COLOR_PICK_PHASE_CANCELLED, 0);
  if (!visible) { policy_dismiss_popups(view); drag_cancel_origin(view); }
  wlr_scene_node_set_enabled(&view->scene_tree->node, visible);
  policy_update_popups(view->server);
  if (!visible && view->server->grabbed_toplevel == view) reset_cursor_mode(view->server);
  policy_refresh_pointer(view->server);
  if (!visible && view->server->seat->keyboard_state.focused_surface == view_surface(view)) {
    view_activate(view, false);
    wlr_seat_keyboard_notify_clear_focus(view->server->seat);
    struct nextspace_toplevel *candidate;
    wl_list_for_each(candidate, &view->server->toplevels, link) {
      if (candidate == view || !candidate->mapped || !policy_visible(candidate) ||
          (candidate->application_window && !candidate->application_window->accepts_focus)) continue;
      focus_toplevel(candidate, view_surface(candidate)); break;
    }
    decoration_update_all(view->server);
  }
  decoration_update(view);
  if (visible) policy_menu_geometry_changed(view);
}

static void policy_set_presented(struct nextspace_toplevel *view, bool presented)
{
  if (view->shell_hidden == !presented) return;
  view->shell_hidden = !presented;
  policy_apply_visibility(view);
  shell_window_changed(view);
}

static void policy_set_client_presented(struct nextspace_toplevel *view, bool presented)
{
  if (view->client_hidden == !presented) return;
  view->client_hidden = !presented;
  policy_apply_visibility(view);
  /* A modal transient explicitly attached to the focused parent may regain
     focus when shown again. xdg-foreign authenticates cross-client parenting;
     unrelated/background windows retain the ordinary activation-token path. */
  if (presented && policy_visible(view) && view->application_window &&
      view->application_window->accepts_focus && view->level == MODAL_PANEL_LEVEL &&
      view->xdg_toplevel && view->xdg_toplevel->parent) {
    contain_native_modal(view);
    if (view->server->seat->keyboard_state.focused_surface ==
        view->xdg_toplevel->parent->base->surface)
      focus_toplevel(view, view_surface(view));
  }
  shell_window_changed(view);
}

static void policy_set_minimized(struct nextspace_toplevel *view, bool minimized)
{
  if (view->minimized == minimized) return;
  view->minimized = minimized;
  policy_apply_visibility(view);
  if (view->application_window && wl_resource_get_version(view->application_window->resource) >= 3)
    nextspace_window_v1_send_minimized(view->application_window->resource, minimized);
  shell_window_changed(view);
}

static void policy_request_minimize(struct wl_listener *listener, void *data)
{
  struct nextspace_toplevel *view = wl_container_of(listener, view, request_minimize);
  policy_set_minimized(view, true);
}

/* Maximize and fullscreen share logical output geometry and one normal frame.
 * Fullscreen temporarily supersedes maximization, including its chosen output. */
static struct nextspace_output *policy_size_output(struct nextspace_toplevel *view,
    uint32_t id, struct wlr_output *requested)
{
  struct wlr_box frame;
  view_geometry(view, &frame);
  frame.x = view->scene_tree->node.x; frame.y = view->scene_tree->node.y;
  struct nextspace_output *output, *best = NULL;
  int64_t area = -1;
  wl_list_for_each(output, &view->server->outputs, link) {
    if (!output->wlr_output->enabled) continue;
    if ((requested && output->wlr_output == requested) || (!requested && output->id == id)) return output;
    struct wlr_box bounds, overlap;
    wlr_output_layout_get_box(view->server->output_layout, output->wlr_output, &bounds);
    int64_t visible = wlr_box_intersection(&overlap, &frame, &bounds) ? (int64_t)overlap.width * overlap.height : 0;
    if (visible > area || (visible == area && output->id == view->server->primary_output_id)) {
      best = output; area = visible;
    }
  }
  return best;
}

static struct wlr_box foreign_window_minimum(struct nextspace_toplevel *view)
{
  const struct wlr_xdg_toplevel_state *state = &view->xdg_toplevel->current;
  struct wlr_box minimum = {.width = state->min_width, .height = state->min_height};
  if (decoration_visible(view)) {
    minimum.width += ns_frame_horizontal(view->frame);
    minimum.height += ns_frame_vertical(view->frame);
  }
  return minimum;
}

static bool is_detached_main_menu(struct nextspace_toplevel *view)
{
  return view->mapped && view->application_window && view->style == 0 &&
    view->level == MAIN_MENU_LEVEL && policy_visible(view);
}

static bool policy_cancel_attached_menu(struct nextspace_server *server)
{
  if (wlr_seat_keyboard_has_grab(server->seat)) return false;

  /* Detached menus retain the document's keyboard focus. Use the normal
     popup dismissal lifecycle to cancel their visible submenu on Escape. */
  struct nextspace_popup *popup;
  wl_list_for_each_reverse(popup, &server->popups, link) {
    if (!popup->holder || !popup->xdg_popup->base->surface->mapped) continue;
    struct nextspace_toplevel *owner = popup_owner(popup);
    int x, y;
    if (!owner || !is_detached_main_menu(owner) ||
        !wlr_scene_node_coords(&popup->holder->node, &x, &y)) continue;
    policy_dismiss_popups(owner);
    policy_refresh_pointer(server);
    return true;
  }
  return false;
}

static void policy_update_menu_clips(struct nextspace_server *server)
{
  struct nextspace_toplevel *focused =
    view_for_surface(server, server->seat->keyboard_state.focused_surface);
  struct nextspace_output *output = focused && focused->compact_menu && !focused->fullscreen ?
    policy_size_output(focused, 0, NULL) : NULL;
  struct wlr_box work = {0};
  if (output) output_work_area(output, &work);

  struct nextspace_toplevel *menu;
  wl_list_for_each(menu, &server->toplevels, link) {
    if (!is_detached_main_menu(menu) && !menu->menu_clip.height) continue;
    struct wlr_box frame, overlap;
    view_geometry(menu, &frame);
    frame.x = menu->scene_tree->node.x;
    frame.y = menu->scene_tree->node.y;
    bool compact = output && is_detached_main_menu(menu) && frame.x == work.x &&
      wlr_box_intersection(&overlap, &work, &frame);
    int height = 0;
    if (compact) {
      struct wlr_box header = frame;
      if (header.height > DECORATION_TITLE_HEIGHT) header.height = DECORATION_TITLE_HEIGHT;
      double x = server->cursor->x, y = server->cursor->y;
      menu->menu_revealed = wlr_box_contains_point(&header, x, y) ||
        (menu->menu_revealed && (wlr_box_contains_point(&frame, x, y) ||
                               wlr_seat_pointer_has_grab(server->seat)));
      if (!menu->menu_revealed) height = header.height;
    } else {
      menu->menu_revealed = false;
    }
    struct wlr_box clip = height ? (struct wlr_box){.width = frame.width, .height = height} :
      (struct wlr_box){0};
    if (clip.width == menu->menu_clip.width && clip.height == menu->menu_clip.height) continue;
    menu->menu_clip = clip;
    wlr_scene_subsurface_tree_set_clip(&menu->content_tree->node, height ? &clip : NULL);
  }
}

static bool foreign_window_avoid_menus(struct nextspace_toplevel *view,
    struct wlr_box *work, const struct wlr_box *minimum)
{
  int left = work->x, top = work->y;
  struct nextspace_toplevel *menu;
  wl_list_for_each(menu, &view->server->toplevels, link) {
    if (!is_detached_main_menu(menu) || menu->scene_tree->node.x != work->x) continue;
    struct wlr_box frame, overlap;
    view_geometry(menu, &frame);
    frame.x = menu->scene_tree->node.x;
    frame.y = menu->scene_tree->node.y;
    if (frame.width > work->width / 2 || !wlr_box_intersection(&overlap, work, &frame)) continue;
    if (overlap.x + overlap.width > left) left = overlap.x + overlap.width;
    if (overlap.height > DECORATION_TITLE_HEIGHT) overlap.height = DECORATION_TITLE_HEIGHT;
    if (overlap.y + overlap.height > top) top = overlap.y + overlap.height;
  }
  if (left == work->x) return false;
  if (!view->maximized && work->x + work->width - left >= minimum->width) {
    work->width -= left - work->x;
    work->x = left;
    return false;
  }

  /* A movable menu can have its title strip well below the work area's top.
     Overlay the strip when reserving that space would clip the window. */
  int available_height = work->y + work->height - top;
  if (available_height > 0 && available_height >= minimum->height) {
    work->height = available_height;
    work->y = top;
  }
  return true;
}

static bool policy_size_geometry(struct nextspace_toplevel *view)
{
  if ((!view->maximized && !view->fullscreen) || !view->scene_tree) return false;
  uint32_t *id = view->fullscreen ? &view->fullscreen_output : &view->maximized_output;
  struct nextspace_output *output = policy_size_output(view, *id, NULL);
  if (!output) return false;
  *id = output->id;
  struct wlr_box bounds;
  wlr_output_layout_get_box(view->server->output_layout, output->wlr_output, &bounds);
  view->compact_menu = false;
  if (!view->fullscreen) {
    output_work_area(output, &bounds);
    if (!view->application_window && !policy_parent(view) && view->maximized == MAXIMIZE_BOTH) {
      struct wlr_box minimum = foreign_window_minimum(view);
      view->compact_menu = foreign_window_avoid_menus(view, &bounds, &minimum);
    }
  }
  int x = bounds.x, y = bounds.y;
  int width = bounds.width, height = bounds.height;
  if (!view->fullscreen) {
    x = view->maximized & MAXIMIZE_HORIZONTAL ? x + view->maximized_dx : view->normal_geometry.x;
    y = view->maximized & MAXIMIZE_VERTICAL ? y + view->maximized_dy : view->normal_geometry.y;
    if (!(view->maximized & MAXIMIZE_HORIZONTAL)) width = view->normal_geometry.width;
    if (!(view->maximized & MAXIMIZE_VERTICAL)) height = view->normal_geometry.height;
    constrain_position(view, &x, &y);
    if (view->maximized & MAXIMIZE_HORIZONTAL) view->maximized_dx = x - bounds.x;
    else view->normal_geometry.x = x;
    if (view->maximized & MAXIMIZE_VERTICAL) view->maximized_dy = y - bounds.y;
    else view->normal_geometry.y = y;
  }
  view_move(view, x, y);
  if (!view->application_window && view->maximized == MAXIMIZE_BOTH && !view->fullscreen)
    view_fit_to_work_area(view, width, height);
  else
    view_resize(view, width, height);
  policy_update_menu_clips(view->server);
  if (view->fullscreen_background) wlr_scene_rect_set_size(view->fullscreen_background, bounds.width, bounds.height);
  return true;
}

static void policy_menu_geometry_changed(struct nextspace_toplevel *menu)
{
  if (!is_detached_main_menu(menu)) return;
  struct nextspace_server *server = menu->server;
  struct nextspace_toplevel *view = view_for_surface(server, server->seat->keyboard_state.focused_surface);
  if (!view || !view->automatically_placed || view->application_window ||
      policy_parent(view) || view->fullscreen || view == server->grabbed_toplevel)
    return;
  struct nextspace_output *output = policy_size_output(view, 0, NULL);
  if (!output) return;

  /* A bridged menu can arrive after its document's first frame. Adjust the
     compositor's placement once the actual menu width is available. */
  struct wlr_box work;
  output_work_area(output, &work);
  struct wlr_box minimum = foreign_window_minimum(view);
  bool compact = foreign_window_avoid_menus(view, &work, &minimum);
  if (compact != view->compact_menu ||
      view->scene_tree->node.x < work.x || view->scene_tree->node.y < work.y) {
    if (view->maximized == MAXIMIZE_BOTH)
      policy_size_geometry(view);
    else if (!view->maximized)
      place_foreign_window(view, NULL, output);
  }
  policy_update_menu_clips(server);
}

static void policy_center_fullscreen(struct nextspace_toplevel *view)
{
  if (!view->fullscreen || !view->mapped || !view->xdg_toplevel->current.fullscreen) return;
  struct nextspace_output *output = policy_size_output(view, view->fullscreen_output, NULL);
  if (!output) return;
  struct wlr_box bounds, geometry;
  wlr_output_layout_get_box(view->server->output_layout, output->wlr_output, &bounds);
  view_geometry(view, &geometry);
  int dx = geometry.width < bounds.width ? (bounds.width - geometry.width) / 2 : 0;
  int dy = geometry.height < bounds.height ? (bounds.height - geometry.height) / 2 : 0;
  view_move(view, bounds.x + dx, bounds.y + dy);
  if (view->fullscreen_background) {
    wlr_scene_node_set_position(&view->fullscreen_background->node, -dx, -dy);
    wlr_scene_rect_set_size(view->fullscreen_background, bounds.width, bounds.height);
  }
}

static void policy_cancel_interactive(struct nextspace_toplevel *view)
{
  if (view->server->grabbed_toplevel == view) reset_cursor_mode(view->server);
}

static void policy_apply_size_state(struct nextspace_toplevel *view, unsigned maximized,
    bool fullscreen, struct wlr_output *requested, bool during_move)
{
  if (!view->scene_tree) return;
  if (!during_move) policy_cancel_interactive(view);
  if (!view->maximized && !view->fullscreen && (maximized || fullscreen) &&
      (!view->xdg_toplevel->current.maximized && !view->xdg_toplevel->current.fullscreen)) {
    view_geometry(view, &view->normal_geometry);
    view->normal_geometry.x = view->scene_tree->node.x;
    view->normal_geometry.y = view->scene_tree->node.y;
  }
  if (maximized != view->maximized) {
    view->maximized_dx = view->maximized_dy = 0;
    struct nextspace_output *output = policy_size_output(view, 0, NULL);
    view->maximized_output = output ? output->id : 0;
  }
  if (fullscreen && (!view->fullscreen || requested)) {
    struct nextspace_output *output = policy_size_output(view, 0, requested);
    view->fullscreen_output = output ? output->id : 0;
  }
  bool restore = (view->maximized || view->fullscreen) && !maximized && !fullscreen;
  wlr_log(WLR_DEBUG, "Window %u state max=%u full=%d normal=%dx%d at %d,%d", view->id,
    maximized, fullscreen, view->normal_geometry.width, view->normal_geometry.height,
    view->normal_geometry.x, view->normal_geometry.y);
  view->maximized = maximized; view->fullscreen = fullscreen;
  if (maximized || fullscreen) policy_set_shaded(view, false);
  wlr_xdg_toplevel_set_maximized(view->xdg_toplevel, maximized != 0);
  wlr_xdg_toplevel_set_fullscreen(view->xdg_toplevel, fullscreen);

  policy_focus_layers(view->server, view_for_surface(view->server, view->server->seat->keyboard_state.focused_surface));
  if (fullscreen && !view->fullscreen_background) {
    const float black[] = {0, 0, 0, 1};
    view->fullscreen_background = wlr_scene_rect_create(view->scene_tree, 0, 0, black);
    if (view->fullscreen_background) wlr_scene_node_lower_to_bottom(&view->fullscreen_background->node);
  } else if (!fullscreen && view->fullscreen_background) {
    wlr_scene_node_destroy(&view->fullscreen_background->node);
    view->fullscreen_background = NULL;
  }
  if (!policy_size_geometry(view) && restore) {
    int x = view->normal_geometry.x, y = view->normal_geometry.y;
    constrain_position(view, &x, &y);
    view_move(view, x, y);
    view_resize(view, view->normal_geometry.width, view->normal_geometry.height);
  }
  policy_update_popups(view->server);
  if (!during_move) policy_refresh_pointer(view->server);
  shell_window_changed(view);
}

static void policy_set_size_state(struct nextspace_toplevel *view, unsigned maximized,
    bool fullscreen, struct wlr_output *requested)
{ policy_apply_size_state(view, maximized, fullscreen, requested, false); }

static void policy_set_fullscreen(struct nextspace_toplevel *view, bool fullscreen, struct wlr_output *requested)
{
  /* Read the preserved axis state after rolling back any superseded move. */
  policy_cancel_interactive(view);
  policy_set_size_state(view, view->maximized, fullscreen, requested);
}

static void policy_finish(struct nextspace_server *server)
{
  struct nextspace_layer *layer, *temporary;
  wl_list_for_each_safe(layer, temporary, &server->layers, link) {
    wl_list_remove(&layer->link);
    free(layer);
  }
}
