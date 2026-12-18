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

// Plays the sound file at `path` (anything libsndfile can decode) through the
// FreeBSD OSS device `device`, blocking until the samples are written.
//
// `device` is a path such as "/dev/dsp" or a virtual_oss node such as
// "/dev/vdsp.0". NULL selects "/dev/dsp", which sound(4) points at the unit
// named by hw.snd.default_unit.
//
// Returns true only if every sample was written. It fails without writing
// anything when the file cannot be decoded or the device rejects the format.
// Safe to call from any thread; each call owns its file and device descriptors.
bool SNDOSSPlayFile(const char *path, const char *device);

#endif
