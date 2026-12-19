//
// Project: SoundKit framework - FreeBSD OSS backend.
//
// This library is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public
// License as published by the Free Software Foundation; either
// version 2 of the License, or (at your option) any later version.
//

#include "SNDOSSPlayer.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sndfile.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/soundcard.h>
#include <time.h>
#include <unistd.h>

#define SND_OSS_DEFAULT_DEVICE "/dev/dsp"
#define SND_OSS_WRITE_TIMEOUT_MS 250

static bool WriteSamples(int device, const short *samples, size_t count)
{
  const char *next = (const char *)samples;
  size_t remaining = count * sizeof(*samples);
  while (remaining > 0) {
    ssize_t written = write(device, next, remaining);
    if (written > 0) {
      next += written;
      remaining -= (size_t)written;
    } else if (written < 0 && errno == EINTR) {
      continue;
    } else if (written < 0 && errno == EAGAIN) {
      // The device buffer is full: wait for sound(4) to drain some of it.
      // A signal arriving during the wait (Workspace gets plenty) is not a
      // failure: wait again instead of abandoning a half-played sound.
      struct pollfd ready = { .fd = device, .events = POLLOUT };
      int result;
      do {
        result = poll(&ready, 1, SND_OSS_WRITE_TIMEOUT_MS);
      } while (result < 0 && errno == EINTR);
      if (result != 1 || !(ready.revents & POLLOUT))
        return false;
    } else {
      return false;
    }
  }
  return true;
}

static bool DrainSamples(int device)
{
  // virtual_oss may discard queued samples on close. POST starts short writes
  // on sound(4), and GETODELAY lets us wait without a blocking sync.
  if (ioctl(device, SNDCTL_DSP_POST) < 0)
    return false;

  const struct timespec interval = { .tv_nsec = 10000000 };
  for (int attempt = 0; attempt < 100; attempt++) {
    int pending;
    if (ioctl(device, SNDCTL_DSP_GETODELAY, &pending) < 0)
      return false;
    if (pending == 0)
      return true;
    nanosleep(&interval, NULL);
  }
  return false;
}

bool SNDOSSPlayFile(const char *path)
{
  if (path == NULL)
    return false;
  const char *device_path = getenv("NEXTSPACE_OSS_DEVICE");
  if (device_path == NULL || *device_path == '\0')
    device_path = SND_OSS_DEFAULT_DEVICE;

  SF_INFO info = {0};
  SNDFILE *sound = sf_open(path, SFM_READ, &info);
  if (sound == NULL)
    return false;

  bool played = false;
  short samples[4096];
  if (info.channels > 0 && info.channels <= (int)(sizeof(samples) / sizeof(*samples))) {
    int device = open(device_path, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (device >= 0) {
      // sound(4) and virtual_oss with resampling enabled can accept the file's
      // rate. Check what the endpoint accepted before sending any samples.
      int format = AFMT_S16_NE;
      int channels = info.channels;
      int rate = info.samplerate;
      if (ioctl(device, SNDCTL_DSP_SETFMT, &format) == 0 && format == AFMT_S16_NE &&
          ioctl(device, SNDCTL_DSP_CHANNELS, &channels) == 0 && channels == info.channels &&
          ioctl(device, SNDCTL_DSP_SPEED, &rate) == 0 && rate == info.samplerate) {
        sf_count_t capacity = (sizeof(samples) / sizeof(*samples)) / (size_t)channels;
        sf_count_t frames = sf_readf_short(sound, samples, capacity);
        if (frames > 0) {
          do {
            if (!WriteSamples(device, samples, (size_t)frames * (size_t)channels))
              break;
            frames = sf_readf_short(sound, samples, capacity);
          } while (frames > 0);
          played = frames == 0 && sf_error(sound) == SF_ERR_NO_ERROR && DrainSamples(device);
        }
      }
      close(device);
    }
  }

  sf_close(sound);
  return played;
}
