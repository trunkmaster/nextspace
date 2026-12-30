/*
 * OSESystemInfo_Linux.m - Linux specific backend for OSESystemInfo
 *
 * Copyright 2006, Serg Stoyan
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 * Redistributions of source code must retain the above copyright notice,
 * this list of conditions and the following disclaimer.
 *
 * Redistributions in binary form must reproduce the above copyright notice,
 * this list of conditions and the following disclaimer in the documentation
 * and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

#ifdef LINUX

// Supress clang message:
// "warning: category is implementing a method which will also be implemented
// by its primary class [-Wobjc-protocol-method-implementation]"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wobjc-protocol-method-implementation"

#import <sys/utsname.h>

#import <Foundation/Foundation.h>
#import "OSESystemInfo.h"

static NSString *powerSupplyValue(NSString *supply, NSString *attribute)
{
  NSString *path = [supply stringByAppendingPathComponent:attribute];
  NSString *value = [NSString stringWithContentsOfFile:path
                                             encoding:NSUTF8StringEncoding
                                                error:NULL];
  return [value stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
}

static NSInteger powerSupplyInteger(NSString *supply, NSString *attribute)
{
  NSString *text = powerSupplyValue(supply, attribute);
  if (text.length == 0)
    return -1;

  NSScanner *scanner = [NSScanner scannerWithString:text];
  NSInteger value;
  return [scanner scanInteger:&value] && scanner.isAtEnd ? value : -1;
}

@implementation OSESystemInfo (Linux)

+ (OSEBatteryStatus)batteryStatus
{
  OSEBatteryStatus status = { .percentage = -1, .minutesRemaining = -1 };
  NSString *root = @"/sys/class/power_supply";
  NSArray *supplies = [[NSFileManager defaultManager] contentsOfDirectoryAtPath:root error:NULL];
  BOOL inventoryReadable = supplies != nil;
  NSInteger batteryCount = 0, capacityCount = 0, totalPercentage = 0, seconds = -1;
  BOOL externalPower = NO, externalPowerKnown = NO, discharging = NO;

  for (NSString *entry in supplies) {
    NSString *supply = [root stringByAppendingPathComponent:entry];
    NSString *type = powerSupplyValue(supply, @"type");
    if ([powerSupplyValue(supply, @"scope") isEqualToString:@"Device"])
      continue;
    if (type.length == 0) {
      inventoryReadable = NO;
      continue;
    }

    if (![type isEqualToString:@"Battery"]) {
      NSInteger online = powerSupplyInteger(supply, @"online");
      externalPower |= online == 1;
      externalPowerKnown |= online == 0 || online == 1;
      continue;
    }

    if (powerSupplyInteger(supply, @"present") == 0)
      continue;

    batteryCount++;
    NSInteger capacity = powerSupplyInteger(supply, @"capacity");
    if (capacity >= 0 && capacity <= 100) {
      capacityCount++;
      totalPercentage += capacity;
    }

    NSString *state = powerSupplyValue(supply, @"status");
    status.charging |= [state isEqualToString:@"Charging"];
    if ([state isEqualToString:@"Discharging"]) {
      discharging = YES;
      seconds = powerSupplyInteger(supply, @"time_to_empty_now");
    }
    status.critical |= [powerSupplyValue(supply, @"capacity_level") isEqualToString:@"Critical"];
  }

  if (batteryCount != 0)
    status.presence = OSEBatteryPresencePresent;
  else if (inventoryReadable)
    status.presence = OSEBatteryPresenceAbsent;

  if (capacityCount != 0)
    status.percentage = (totalPercentage + capacityCount / 2) / capacityCount;
  if (externalPower || status.charging)
    status.powerSource = OSEPowerSourceExternal;
  else if (discharging || (externalPowerKnown && batteryCount != 0))
    status.powerSource = OSEPowerSourceBattery;
  if (status.powerSource == OSEPowerSourceBattery && batteryCount == 1 && seconds >= 0)
    status.minutesRemaining = seconds / 60;
  return status;
}

// TODO
+ (BOOL)isUsingMains
{
  return YES;
}

// TODO
+ (unsigned long long)realMemory
{
  NSString *memInfo = [NSString stringWithContentsOfFile:@"/proc/meminfo"];
  NSString *memTotal;
  // NSRange  memRange = [memInfo rangeOfString:@"MemTotal"];
  NSRange memLineRange = [memInfo lineRangeForRange:[memInfo rangeOfString:@"MemTotal"]];
  NSArray *lineComps;

  memLineRange.length--;  // drop EOL
  memTotal = [memInfo substringWithRange:memLineRange];

  lineComps = [memTotal componentsSeparatedByString:@" "];

  return atol([[lineComps objectAtIndex:[lineComps count] - 2] cString]) * 1024;
}

+ (NSString *)_cpuMHz
{
  NSString *result = @"0.0";
  NSString *cpuInfo;
  NSRange modelRange;
  NSString *modelName;
  NSRange modelLineRange;

  cpuInfo = [NSString stringWithContentsOfFile:@"/proc/cpuinfo"];
  if (cpuInfo) {
    modelRange = [cpuInfo rangeOfString:@"cpu MHz"];
    if (modelRange.location != NSNotFound) {
      modelLineRange = [cpuInfo lineRangeForRange:modelRange];
      if (modelLineRange.length > 0) {
        modelLineRange.length--;  // drop EOL
        modelName = [cpuInfo substringWithRange:modelLineRange];
        result = [[modelName componentsSeparatedByString:@":"] objectAtIndex:1];
      }
    }
  }

  return result;
}

+ (unsigned int)cpuMHzSpeed
{
  NSString *cpuMHz = [self _cpuMHz];
  double speedValue;

  // If this isn't a format we recognise, give up.
  if (cpuMHz.length <= 0) {
    return 0;
  }

  if (sscanf([cpuMHz UTF8String], " %lf", &speedValue) != 1) {
    return 0;
  }

  return (unsigned int)speedValue;
}

+ (NSString *)cpuName
{
  NSString *result = @"Unknown";
  NSString *cpuInfo;
  NSRange modelRange;
  NSString *modelName;
  NSRange modelLineRange;

  cpuInfo = [NSString stringWithContentsOfFile:@"/proc/cpuinfo"];
  if (cpuInfo) {
    modelRange = [cpuInfo rangeOfString:@"model name"];
    if (modelRange.location != NSNotFound) {
      modelLineRange = [cpuInfo lineRangeForRange:modelRange];
      if (modelLineRange.length > 0) {
        modelLineRange.length--;  // drop EOL
        modelName = [cpuInfo substringWithRange:modelLineRange];
        result = [[modelName componentsSeparatedByString:@":"] objectAtIndex:1];
      }
    }
  }

  return result;
}

+ (NSString *)_releaseFileValueForField:(NSString *)fieldName
{
  NSString *releaseFile = @"/etc/os-release";
  NSString *fileText;
  NSRange fieldRange;
  NSString *value = nil;

  if ([[NSFileManager defaultManager] fileExistsAtPath:releaseFile]) {
    fileText = [NSString stringWithContentsOfFile:releaseFile];
    fieldRange = [fileText lineRangeForRange:[fileText rangeOfString:fieldName]];
    fieldRange.length--;

    value = [fileText substringWithRange:fieldRange];
    value = [[value componentsSeparatedByString:@"="] objectAtIndex:1];
    value = [value stringByReplacingOccurrencesOfString:@"\"" withString:@""];
  }

  return value;
}

+ (NSString *)operatingSystem
{
  struct utsname buf;
  NSString *osName;

  osName = [OSESystemInfo _releaseFileValueForField:@"NAME"];
  if (osName == nil) {
    uname(&buf);
    osName = [NSString stringWithUTF8String:buf.sysname];
  }

  return osName;
}

+ (NSString *)operatingSystemVersion
{
  struct utsname buf;
  NSString *osVersion;

  osVersion = [OSESystemInfo _releaseFileValueForField:@"VERSION"];
  if (osVersion == nil) {
    uname(&buf);
    osVersion = [NSString stringWithUTF8String:buf.release];
  }

  return osVersion;
}

+ (BOOL)platformSupported
{
  return YES;
}

@end

#pragma clang diagnostic pop

#endif  // LINUX
