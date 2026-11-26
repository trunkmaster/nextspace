/* Resolve the A chord for focused terminal widgets. GPL-2.0-or-later. */
#ifndef NEXTSPACE_TOOLKIT_TERMINAL_SHORTCUTS_H
#define NEXTSPACE_TOOLKIT_TERMINAL_SHORTCUTS_H

#include "../NativeUI/NativeUI.h"

typedef enum {
  TerminalShortcutNone, TerminalSendControlA, TerminalSelectAll
} TerminalShortcut;

static inline TerminalShortcut terminal_a_shortcut(unsigned modifiers)
{
  if (modifiers == NXS_CONTROL)
    return TerminalSendControlA;
  if (modifiers && modifiers == nxs_physical_modifier(NXS_MENU_COMMAND))
    return TerminalSelectAll;
  return TerminalShortcutNone;
}

#endif
