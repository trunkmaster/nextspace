/* -*- mode: objc -*- */
//
// Project: NEXTSPACE - SystemKit framework
//
// Description: FreeBSD specific backend for OSESystemInfo
//
// Copyright (C) 2006, David Chisnall, All rights reserved
// Copyright (C) 2014-2019 Sergii Stoian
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

#import "OSESystemInfo.h"
#import "TRSysctlByName.h"

#include <dev/acpica/acpiio.h>
#include <errno.h>

static BOOL readBatterySysctl(const char *name, int *value)
{
  size_t size = sizeof(*value);
  return sysctlbyname(name, value, &size, NULL, 0) == 0 && size == sizeof(*value);
}

@implementation OSESystemInfo (FreeBSD)

+ (OSEBatteryStatus)batteryStatus
{
  OSEBatteryStatus status = { .percentage = -1, .minutesRemaining = -1 };
  int acLine, state, percentage, minutes;

  if (readBatterySysctl("hw.acpi.acline", &acLine)) {
    if (acLine == 1)
      status.powerSource = OSEPowerSourceExternal;
    else if (acLine == 0)
      status.powerSource = OSEPowerSourceBattery;
  }

  int units;
  size_t size = sizeof(units);
  int result = sysctlbyname("hw.acpi.battery.units", &units, &size, NULL, 0);
  // The battery driver creates this node when it first registers a battery device.
  if ((result == -1 && errno == ENOENT)
      || (result == 0 && size == sizeof(units) && units == 0)) {
    status.presence = OSEBatteryPresenceAbsent;
    return status;
  }

  if (!readBatterySysctl("hw.acpi.battery.state", &state)
      || state < 0 || (state & ACPI_BATT_STAT_BST_MASK) == ACPI_BATT_STAT_NOT_PRESENT)
    return status;

  status.presence = OSEBatteryPresencePresent;
  status.charging = (state & ACPI_BATT_STAT_CHARGING) != 0;
  status.critical = (state & ACPI_BATT_STAT_CRITICAL) != 0;
  if (readBatterySysctl("hw.acpi.battery.life", &percentage) && percentage >= 0 && percentage <= 100)
    status.percentage = percentage;
  if (!status.charging && readBatterySysctl("hw.acpi.battery.time", &minutes) && minutes >= 0)
    status.minutesRemaining = minutes;
  return status;
}

+ (BOOL)isUsingMains
{
  return [self batteryStatus].powerSource == OSEPowerSourceExternal;
}

+ (unsigned long long)realMemory
{
  return (unsigned long long) performIntegerSysctlNamed ("hw.physmem");
}

+ (unsigned int)cpuMHzSpeed
{
  unsigned int speed = 0;
  NSString     *name;
  NSRange      speedSeparator;
  char         unit[2];
  double       speedValue;

  speed = (unsigned int)performIntegerSysctlNamed("hw.clockrate");
  if (speed != 0)
    {
      return speed;
    }

  // We should not get to this point normally.
  // Code here is a work-around for the fact that old (pre-5.x) versions
  // of FreeBSD do not support the hw.clockrate sysctl, but instead append
  // the clock frequency of the CPU to the name.

  name = [self cpuName];
  speedSeparator = [name rangeOfString: @"CPU"];

  // If this isn't a format we recognise, give up.
  if (speedSeparator.location == NSNotFound)
    {
      return 0;
    }

  name = [name substringFromIndex:speedSeparator.location + 3];

  // We are expecting this string to contain xGHz.  If it doesn't,
  // then we don't know what to do with it, so give up
  if (sscanf ([name UTF8String]," %lf%cHz", &speedValue, unit) != 2)
    {
      return 0;
    }

  switch (unit[0])
    {
    case 'M':
      return (unsigned int) speedValue;
    case 'G':
      return (unsigned int) (speedValue * 1000.0);
    default:
      return 0;
    }
}

+ (NSString *)cpuName
{
  return performSysctlNamed ("hw.model");
}

+ (BOOL)platformSupported
{
  return YES;
}

@end

#pragma clang diagnostic pop

#endif // FREEBSD
