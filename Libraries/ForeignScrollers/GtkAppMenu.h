/* Shared Wayland publication for GTK application menus. GPL-2.0-or-later. */
#pragma once
#include <gtk/gtk.h>

struct org_kde_kwin_appmenu;

gboolean nextspace_gtk_app_menu_watch(GdkDisplay *display, void (*changed)(void));
gboolean nextspace_gtk_app_menu_available(void);
struct org_kde_kwin_appmenu *nextspace_gtk_app_menu_bind(GtkWidget *window, const char *path);
void nextspace_gtk_app_menu_unbind(struct org_kde_kwin_appmenu **menu);

gboolean nextspace_gtk3_has_detached_menu(GtkWindow *window);
