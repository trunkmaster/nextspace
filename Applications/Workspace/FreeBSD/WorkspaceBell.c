#include "WorkspaceBell.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sndfile.h>
#include <sys/ioctl.h>
#include <sys/soundcard.h>
#include <unistd.h>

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
      struct pollfd ready = { .fd = device, .events = POLLOUT };
      if (poll(&ready, 1, 250) != 1 || !(ready.revents & POLLOUT))
        return false;
    } else {
      return false;
    }
  }
  return true;
}

bool WorkspacePlayBell(const char *path)
{
  if (path == NULL)
    return false;

  SF_INFO info = {0};
  SNDFILE *sound = sf_open(path, SFM_READ, &info);
  if (sound == NULL)
    return false;

  bool played = false;
  short samples[4096];
  if (info.channels > 0 && info.channels <= (int)(sizeof(samples) / sizeof(*samples))) {
    int device = open("/dev/dsp", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (device >= 0) {
      int format = AFMT_S16_NE;
      int channels = info.channels;
      int rate = info.samplerate;
      if (ioctl(device, SNDCTL_DSP_SETFMT, &format) == 0 && format == AFMT_S16_NE &&
          ioctl(device, SNDCTL_DSP_CHANNELS, &channels) == 0 && channels == info.channels &&
          ioctl(device, SNDCTL_DSP_SPEED, &rate) == 0) {
        sf_count_t capacity = (sizeof(samples) / sizeof(*samples)) / (size_t)channels;
        sf_count_t frames;
        while ((frames = sf_readf_short(sound, samples, capacity)) > 0) {
          if (!WriteSamples(device, samples, (size_t)frames * (size_t)channels))
            break;
          played = true;
        }
      }
      close(device);
    }
  }

  sf_close(sound);
  return played;
}
