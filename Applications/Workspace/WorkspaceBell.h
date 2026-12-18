#ifndef WORKSPACE_BELL_FREEBSD_H
#define WORKSPACE_BELL_FREEBSD_H

// Rings the X server's own bell without notifying Workspace again. Used when no
// sound file could be played through SoundKit.
void WorkspaceForceXkbBell(void);

#endif
