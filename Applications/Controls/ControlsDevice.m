#import "ControlsDevice.h"
#include <math.h>
#include <stdlib.h>
#include <unistd.h>

static NSString *runCommand(id command, NSString *value)
{
  if (![command isKindOfClass:[NSArray class]] || ![command count]) return nil;
  for (id part in command)
    if (![part isKindOfClass:[NSString class]]) return nil;
  if (![[command objectAtIndex:0] isAbsolutePath]) return nil;
  NSMutableArray *args = [NSMutableArray arrayWithObjects:@"-k", @"1", @"1", nil];
  for (NSString *part in command)
    [args addObject:[part stringByReplacingOccurrencesOfString:@"%value%" withString:value ?: @""]];

  // An already-unlinked file keeps output private and cannot fill a pipe.
  char path[] = "/tmp/Controls.XXXXXX";
  int fd = mkstemp(path);
  if (fd < 0) return nil;
  unlink(path);
  NSFileHandle *output = [[NSFileHandle alloc] initWithFileDescriptor:fd closeOnDealloc:YES];
  NSFileHandle *null = [NSFileHandle fileHandleWithNullDevice];
  NSTask *task = [NSTask new];
  NSString *result = nil;
  @try {
    [task setLaunchPath:@"/bin/timeout"];
    [task setArguments:args];
    [task setStandardInput:null];
    [task setStandardError:null];
    [task setStandardOutput:output];
    [task launch];
    [task waitUntilExit];
    if ([task terminationStatus] == 0) {
      [output seekToFileOffset:0];
      NSData *data = [output readDataOfLength:4096];
      result = [[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] autorelease];
    }
  } @catch (NSException *error) {
    NSLog(@"Controls: %@", [error reason]);
  }
  [task release];
  [output release];
  return result;
}

NSDictionary *ControlsLoadSettings(NSBundle *bundle)
{
  NSString *path = [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Preferences/ControlsWidget.plist"];
  NSDictionary *defaults = [NSDictionary dictionaryWithContentsOfFile:
    [bundle pathForResource:@"ControlsWidget" ofType:@"plist"]];
  NSMutableDictionary *merged = [NSMutableDictionary dictionaryWithDictionary:defaults ?: @{}];
  if ([[NSFileManager defaultManager] fileExistsAtPath:path]) {
    NSDictionary *user = [NSDictionary dictionaryWithContentsOfFile:path];
    if (user) [merged addEntriesFromDictionary:user];
    else [merged removeAllObjects];
  }
  return merged;
}

ControlsReading ControlsRead(NSDictionary *settings, ControlsChannel channel)
{
  NSString *key = channel == ControlsBrightness ? @"BrightnessRead" : @"VolumeRead";
  NSString *output = runCommand([settings objectForKey:key], nil);
  NSInteger percent = -1;
  BOOL muted = NO;
  if (channel == ControlsBrightness && output) {
    NSScanner *scanner = [NSScanner scannerWithString:output];
    NSInteger brightness;
    if ([scanner scanInteger:&brightness] && [scanner isAtEnd]) percent = brightness;
  }
  if (channel == ControlsVolume && output) {
    BOOL hasMute = NO;
    for (NSString *line in [output componentsSeparatedByCharactersInSet:[NSCharacterSet newlineCharacterSet]]) {
      if ([line hasPrefix:@"vol.volume="]) {
        NSScanner *scanner = [NSScanner scannerWithString:[line substringFromIndex:11]];
        double left, right;
        if ([scanner scanDouble:&left] && [scanner scanString:@":" intoString:NULL] &&
            [scanner scanDouble:&right] && [scanner isAtEnd] &&
            left >= 0 && left <= 1 && right >= 0 && right <= 1)
          percent = lround((left + right) * 50);
      }
      if ([line isEqualToString:@"vol.mute=on"] || [line isEqualToString:@"vol.mute=off"]) {
        hasMute = YES;
        muted = [line isEqualToString:@"vol.mute=on"];
      }
    }
    if (!hasMute) percent = -1;
  }
  return (ControlsReading){percent >= 0 && percent <= 100 ? percent : -1, muted};
}

NSInteger ControlsClampBrightness(NSDictionary *settings, NSInteger percent)
{
  id configured = [settings objectForKey:@"MinimumBrightness"];
  NSInteger floor = [configured respondsToSelector:@selector(integerValue)] ? [configured integerValue] : 5;
  return MAX(percent, floor >= 1 && floor <= 100 ? floor : 5);
}

BOOL ControlsWrite(NSDictionary *settings, ControlsChannel channel, NSInteger percent)
{
  NSString *key = channel == ControlsBrightness ? @"BrightnessSet" : @"VolumeSet";
  return runCommand([settings objectForKey:key], [NSString stringWithFormat:@"%ld", (long)percent]) != nil;
}

BOOL ControlsToggleMute(NSDictionary *settings)
{
  return runCommand([settings objectForKey:@"MuteToggle"], nil) != nil;
}
