#include "WorkspaceBell.h"

#include <X11/XKBlib.h>

void WorkspaceForceXkbBell(void)
{
  // This worker owns its connection. A normal bell would notify Workspace again.
  Display *display = XOpenDisplay(NULL);
  if (display != NULL) {
    XkbForceBell(display, 0);
    XCloseDisplay(display);
  }
}
