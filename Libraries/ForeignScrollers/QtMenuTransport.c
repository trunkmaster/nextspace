/* Qt uses the same native popup host as GTK. GPL-2.0-or-later. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <sys/eventfd.h>
#include "../NativeUI/Bridge/Protocol.h"
#include "QtMenuTransport.h"

static void note(const char *message) { (void)message; }
#include "../NativeUI/Bridge/Transport.inc"
#include "../NativeUI/Bridge/AuxiliaryActivation.inc"
#include "../NativeUI/Bridge/Menu.inc"

static void *owner;
static NXSQtMenuCommand dispatch;

static int callback(const struct NXSNativeMenuCommand *request)
{
  return request->process == identity() &&
      dispatch(owner, request->control, request->command, request->phase);
}

int nxs_qt_menu_connect(NXSQtMenuCommand command, void *context)
{
  static int lifetime = -1;
  if (channel < 0 && !bridge_connect(getenv("NEXTSPACE_NATIVE_UI_SOCKET"))) return -1;
  if (lifetime < 0) {
    int fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (fd < 0) return -1;
    struct NXSControlRequest request = {
      .magic = NXS_CHROMIUM_CONTROL_MAGIC, .operation = 15, .process = identity()
    };
    struct NXSResponse *response = exchange_bytes_descriptor(&request, sizeof(request), fd);
    if (!response || response->parts[3].x != 1) { close(fd); return -1; }
    lifetime = fd;
  }
  if (!native_menu_filter_register(callback)) return -1;
  owner = context;
  dispatch = command;
  return native_edit_channel;
}

int nxs_qt_menu_dispatch(int fd)
{
  if (fd != native_edit_channel) return 0;
  native_callbacks_dispatch();
  return fd == native_edit_channel;
}

int nxs_qt_menu_items(uint64_t control, uint64_t branch, const char *title,
                      const NXSMenuItem *items, unsigned count)
{
  if (branch) return native_context_menu_branch(control, branch, items, count);
  return native_context_menu_live_model(control, title, items, count);
}

int nxs_qt_menu_popup(uint64_t control, int x, int y)
{ return native_menu_popup_request(control, x, y); }

int nxs_qt_menu_choice(uint64_t control, NXSRect anchor, int selected)
{ return native_menu_choice_request(control, anchor.x, anchor.y, anchor.width, anchor.height, selected); }

void nxs_qt_menu_close(uint64_t control, int destroy)
{ native_menu_request(control, destroy ? 29 : 30, 0); }

int nxs_qt_menu_key(uint64_t control, const NXSKeyEvent *event)
{ return native_model_menu_key(control, event, 1); }

void nxs_qt_menu_activation(uintptr_t surface, uint32_t serial, const char *token,
                            const char *parent)
{ native_auxiliary_token_publish(surface, serial, token, parent); }

void nxs_qt_menu_source_press(uintptr_t surface)
{ native_auxiliary_source_pointer(surface); }
