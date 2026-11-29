/* Default shell navigation input shared by native and foreign terminals.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef NEXTSPACE_TERMINAL_INPUT_H
#define NEXTSPACE_TERMINAL_INPUT_H

#include <stddef.h>

static inline const char *terminal_navigation_input(int right, unsigned modifiers,
                                                    unsigned command, unsigned alternate)
{
  if (!modifiers)
    return NULL;
  /* Bash Readline and Zsh ZLE share these Emacs bindings. Home and End
     escape sequences depend on the terminal type and shell configuration. */
  if (modifiers == command)
    return right ? "\005" : "\001";
  if (modifiers == alternate)
    return right ? "\033" "f" : "\033" "b";
  return NULL;
}

#endif
