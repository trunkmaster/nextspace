//
// Project: SoundKit framework - FreeBSD (OSS) implementation of SNDBell.
//
// This library is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public
// License as published by the Free Software Foundation; either
// version 2 of the License, or (at your option) any later version.
//

#import "SNDBell.h"
#import "SNDOSSBell.h"

@implementation SNDBell

+ (BOOL)playFirstPlayableOf:(NSArray *)paths completion:(void (^)(BOOL played))completion
{
  return [SNDOSSBell playFirstPlayableOf:paths onDevice:nil completion:completion];
}

@end
