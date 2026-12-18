/* -*- mode: c -*- */
//
// Project: SoundKit framework - FreeBSD OSS backend.
//
// This library is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public
// License as published by the Free Software Foundation; either
// version 2 of the License, or (at your option) any later version.
//

#ifndef SND_OSS_PLAYER_H
#define SND_OSS_PLAYER_H

#include <stdbool.h>

// Decode a sound file and play it through the configured OSS device.
// Call on a worker thread. Success means the device accepted and drained PCM.
bool SNDOSSPlayFile(const char *path);

#endif
