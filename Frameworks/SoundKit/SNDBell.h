/* -*- mode: objc -*- */
//
// Project: SoundKit framework.
//
// This library is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public
// License as published by the Free Software Foundation; either
// version 2 of the License, or (at your option) any later version.
//

#import <Foundation/Foundation.h>

// Plays a short alert through the platform's audio backend.
// FreeBSD uses /dev/dsp by default. Set NEXTSPACE_OSS_DEVICE in the process
// environment to select another OSS playback device, such as /dev/dsp.virtual.
@interface SNDBell : NSObject

// Plays the first file in `paths` that can be played, trying them in order.
// Entries that are not strings are skipped. Call it from the main thread.
//
// Returns YES if the request was accepted, NO if it was dropped because an
// alert is already playing. When accepted, `completion` (may be nil) is called
// once, on an unspecified thread, with YES if the backend handled the alert
// or NO if the caller should fall back to another signal.
+ (BOOL)playFirstPlayableOf:(NSArray *)paths completion:(void (^)(BOOL played))completion;

@end
