/* Resolve focused terminal shortcuts. GPL-2.0-or-later. */
#ifndef NEXTSPACE_TOOLKIT_TERMINAL_SHORTCUTS_H
#define NEXTSPACE_TOOLKIT_TERMINAL_SHORTCUTS_H

#include "../NativeUI/NativeUI.h"
#include "../../Applications/Terminal/TerminalInput.h"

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

static inline const char *terminal_navigation_for_key(unsigned key, unsigned modifiers)
{
  if (key != NXS_KEY_LEFT && key != NXS_KEY_RIGHT)
    return NULL;
  return terminal_navigation_input(key == NXS_KEY_RIGHT, modifiers,
                                   nxs_physical_modifier(NXS_MENU_COMMAND),
                                   nxs_physical_modifier(NXS_MENU_ALTERNATE));
}

#endif
