//
// Project: SoundKit framework - PulseAudio implementation of SNDBell.
//
// This library is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public
// License as published by the Free Software Foundation; either
// version 2 of the License, or (at your option) any later version.
//

#import "SNDBell.h"
#import "NXTSound.h"

@implementation SNDBell

+ (BOOL)playFirstPlayableOf:(NSArray *)paths completion:(void (^)(BOOL played))completion
{
  // One NXTSound per file, kept for reuse. NXTSound ignores -play while the
  // same sound is still playing.
  static NSMutableDictionary *sounds = nil;
  if (sounds == nil) {
    sounds = [[NSMutableDictionary alloc] init];
  }

  NSFileManager *fileManager = [NSFileManager defaultManager];
  for (id path in paths) {
    if (![path isKindOfClass:[NSString class]] || ![fileManager fileExistsAtPath:path]) {
      continue;
    }
    NXTSound *sound = [sounds objectForKey:path];
    if (sound == nil) {
      sound = [[[NXTSound alloc] initWithContentsOfFile:path
                                            byReference:YES
                                             streamType:SNDEventType] autorelease];
      if (sound == nil) {
        continue;
      }
      [sounds setObject:sound forKey:path];
    }
    [sound play];
    if (completion != nil) {
      completion(YES);
    }
    return YES;
  }

  if (completion != nil) {
    completion(NO);
  }
  return YES;
}

@end
