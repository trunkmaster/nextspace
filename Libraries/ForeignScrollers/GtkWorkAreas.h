/* Work areas published by the NEXTSPACE compositor. GPL-2.0-or-later. */
#ifndef NEXTSPACE_GTK_WORK_AREAS_H
#define NEXTSPACE_GTK_WORK_AREAS_H

#include <gtk/gtk.h>

typedef void (*NXSWorkAreasChanged)(GdkDisplay *display);
G_GNUC_INTERNAL void nxs_gtk_observe_work_areas(GdkDisplay *display, NXSWorkAreasChanged changed);
G_GNUC_INTERNAL gboolean nxs_gtk_monitor_work_area(GdkMonitor *monitor, GdkRectangle *result);

#endif
