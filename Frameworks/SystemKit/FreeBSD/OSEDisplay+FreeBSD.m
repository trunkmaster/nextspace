/* -*- mode: objc -*- */
//
// Project: NEXTSPACE - SystemKit framework
//
// Description: FreeBSD specific backend for OSEDisplay
//
// Copyright (C) 2026- Sergii Stoian
//
// Redistribution and use in source and binary forms, with or without 
// modification, are permitted provided that the following conditions are met:
 
// Redistributions of source code must retain the above copyright notice, 
// this list of conditions and the following disclaimer.
  
// Redistributions in binary form must reproduce the above copyright notice, 
// this list of conditions and the following disclaimer in the documentation 
// and/or other materials provided with the distribution.
  
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" 
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE 
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE 
// ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE 
// LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR 
// CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF 
// SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS 
// INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN 
// CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) 
// ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE 
// POSSIBILITY OF SUCH DAMAGE.
//

#if defined (__FreeBSD__)

// Supress clang message: 
// "warning: category is implementing a method which will also be implemented 
// by its primary class [-Wobjc-protocol-method-implementation]"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wobjc-protocol-method-implementation"

#import "OSEDisplay.h"

#include <sys/backlight.h>
#include <sys/ioctl.h>

static char device_name[PATH_MAX] = "/dev/backlight/backlight0";

@implementation OSEDisplay (FreeBSD)

//------------------------------------------------------------------------------
//--- Brightness control
//------------------------------------------------------------------------------
- (int)_openDevice:(char *)name
{
  int fd;

  if ((fd = open(device_name, O_RDWR)) == -1) {
    NSLog(@"Canot open display backlight device %s: %s", device_name, strerror(errno));
  }
  return fd;
}

- (BOOL)hasBrightnessControl
{
  int fd = [self _openDevice:device_name];
  struct backlight_props props;

  if ((fd = [self _openDevice:device_name]) == -1) {
    return NO;
  }

  if (ioctl(fd, BACKLIGHTGETSTATUS, &props) == -1) {
    NSLog(@"Cannot query the backlight device");
    return NO;
  }

  // For debugging purposes
  NSLog(@"Display brightness: %d", props.brightness);
  if (props.nlevels != 0) {
    printf("\tlevels:");
    for (int i = 0; i < props.nlevels; i++)
      printf(" %d", props.levels[i]);
    printf("\n");
  }

  close(fd);

  return YES;
}
- (NSUInteger)brightness
{
  int fd = -1;
  struct backlight_props props;

  if ((fd = open(device_name, O_RDWR)) == -1) {
    NSLog(@"Canot open display backlight device %s: %s", device_name, strerror(errno));
    return 0;
  }

  if (ioctl(fd, BACKLIGHTGETSTATUS, &props) == -1) {
    NSLog(@"Cannot query the backlight device");
    return 0;
  }
  close(fd);

  return props.brightness;
}
- (BOOL)setBrightness:(NSUInteger)level
{
  int fd = -1;
  struct backlight_props props;

  if ((fd = open(device_name, O_RDWR)) == -1) {
    NSLog(@"Canot open display backlight device %s: %s", device_name, strerror(errno));
    return 0;
  }

  props.brightness = (level > BACKLIGHTMAXLEVELS) ? BACKLIGHTMAXLEVELS : level;
  if (ioctl(fd, BACKLIGHTUPDATESTATUS, &props) == -1) {
    NSLog(@"Cannot update the backlight device");
    return NO;
  }

  return YES;
}

@end

#pragma clang diagnostic pop

#endif // __FreeBSD__
