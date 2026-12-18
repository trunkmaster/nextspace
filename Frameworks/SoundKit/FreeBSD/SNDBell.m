//
// Project: SoundKit framework - FreeBSD OSS backend.
//
// This library is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public
// License as published by the Free Software Foundation; either
// version 2 of the License, or (at your option) any later version.
//

#import "SNDBell.h"
#import "SNDOSSPlayer.h"

#import <dispatch/dispatch.h>

@implementation SNDBell

+ (BOOL)playFirstPlayableOf:(NSArray *)paths
                 completion:(void (^)(BOOL played))completion
{
  static dispatch_once_t once;
  static dispatch_semaphore_t playbackAvailable;
  dispatch_once(&once, ^{
    playbackAvailable = dispatch_semaphore_create(1);
  });
  if (dispatch_semaphore_wait(playbackAvailable, DISPATCH_TIME_NOW) != 0) {
    return NO;
  }

  // Copy the arguments: the block outlives the caller's autorelease pool.
  NSArray *candidates = [paths copy];

  // Keep device access off the caller's thread.
  dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
    @autoreleasepool {
      BOOL played = NO;
      for (id path in candidates) {
        if ([path isKindOfClass:[NSString class]] &&
            SNDOSSPlayFile([path fileSystemRepresentation])) {
          played = YES;
          break;
        }
      }
      if (completion != nil) {
        completion(played);
      }
    }
    dispatch_semaphore_signal(playbackAvailable);
  });
  [candidates release];

  return YES;
}

@end
