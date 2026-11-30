/* Shared native popup transport bindings for the Qt event loop. GPL-2.0-or-later. */
#pragma once
#include "../NativeUI/NativeUI.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef int (*NXSQtMenuCommand)(void *, uint64_t control, uint64_t command, unsigned phase);
int nxs_qt_menu_connect(NXSQtMenuCommand, void *);
int nxs_qt_menu_dispatch(int fd);
int nxs_qt_menu_items(uint64_t control, uint64_t branch, const char *, const NXSMenuItem *, unsigned);
int nxs_qt_menu_popup(uint64_t control, int x, int y);
int nxs_qt_menu_choice(uint64_t control, NXSRect anchor, int selected);
void nxs_qt_menu_close(uint64_t control, int destroy);
int nxs_qt_menu_key(uint64_t control, const NXSKeyEvent *);
void nxs_qt_menu_activation(uintptr_t surface, uint32_t serial, const char *token, const char *parent);
void nxs_qt_menu_source_press(uintptr_t surface);
#ifdef __cplusplus
}
#endif
