/* -*- mode: objc -*- */
//
// Project: SoundKit framework - FreeBSD OSS backend.
//
// This library is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public
// License as published by the Free Software Foundation; either
// version 2 of the License, or (at your option) any later version.
//

#import <Foundation/Foundation.h>

// Plays short alert sounds through a FreeBSD OSS device without blocking the
// caller. Only one alert plays at a time; a request made while one is playing
// is dropped, so a burst of bell events cannot queue up audio.
@interface SNDOSSBell : NSObject

// Plays the first file in `paths` that can be played, trying them in order.
// Entries that are not strings are skipped. `device` names an OSS node such as
// "/dev/dsp" or "/dev/vdsp.0"; nil selects the default (hw.snd.default_unit).
//
// Returns YES if the request was accepted, NO if an alert is already playing
// (nothing is played and `completion` is not called). When accepted,
// `completion` runs once on a background queue with YES if some file played, or
// NO if none could be. `completion` may be nil.
+ (BOOL)playFirstPlayableOf:(NSArray *)paths
                   onDevice:(NSString *)device
                 completion:(void (^)(BOOL played))completion;

@end
