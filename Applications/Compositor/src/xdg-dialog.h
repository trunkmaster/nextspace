/* Standard Wayland modality hints for the current wlroots backend. MIT license. */
#include "xdg-dialog-v1-protocol.h"

static void xdg_dialog_release(struct wl_client *client, struct wl_resource *resource)
{ wl_resource_destroy(resource); }

static void xdg_dialog_destroy_resource(struct wl_resource *resource)
{
  struct nextspace_toplevel *view = wl_resource_get_user_data(resource);
  if (view) {
    view->xdg_dialog = NULL;
    view->xdg_modal = false;
  }
}

static void xdg_dialog_set_modal(struct wl_client *client, struct wl_resource *resource)
{
  struct nextspace_toplevel *view = wl_resource_get_user_data(resource);
  if (view) view->xdg_modal = true;
}

static void xdg_dialog_unset_modal(struct wl_client *client, struct wl_resource *resource)
{
  struct nextspace_toplevel *view = wl_resource_get_user_data(resource);
  if (view) view->xdg_modal = false;
}

static const struct xdg_dialog_v1_interface xdg_dialog_impl = {
  .destroy = xdg_dialog_release,
  .set_modal = xdg_dialog_set_modal,
  .unset_modal = xdg_dialog_unset_modal,
};

static void xdg_dialog_get(struct wl_client *client, struct wl_resource *manager,
    uint32_t id, struct wl_resource *toplevel_resource)
{
  struct wlr_xdg_toplevel *xdg = wlr_xdg_toplevel_from_resource(toplevel_resource);
  struct wlr_scene_tree *tree = xdg ? xdg->base->data : NULL;
  struct nextspace_toplevel *view = tree ? tree->node.data : NULL;
  if (view && view->xdg_dialog) {
    wl_resource_post_error(manager, XDG_WM_DIALOG_V1_ERROR_ALREADY_USED,
      "the toplevel already has an xdg_dialog_v1 object");
    return;
  }
  struct wl_resource *dialog = wl_resource_create(client, &xdg_dialog_v1_interface, 1, id);
  if (!dialog) {
    wl_client_post_no_memory(client);
    return;
  }
  if (view) view->xdg_dialog = dialog;
  wl_resource_set_implementation(dialog, &xdg_dialog_impl, view, xdg_dialog_destroy_resource);
}

static const struct xdg_wm_dialog_v1_interface xdg_dialog_manager_impl = {
  .destroy = xdg_dialog_release,
  .get_xdg_dialog = xdg_dialog_get,
};

static void xdg_dialog_bind(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
  struct wl_resource *manager = wl_resource_create(client, &xdg_wm_dialog_v1_interface, version, id);
  if (!manager) {
    wl_client_post_no_memory(client);
    return;
  }
  wl_resource_set_implementation(manager, &xdg_dialog_manager_impl, NULL, NULL);
}

static bool xdg_dialog_init(struct wl_display *display)
{ return wl_global_create(display, &xdg_wm_dialog_v1_interface, 1, NULL, xdg_dialog_bind) != NULL; }
