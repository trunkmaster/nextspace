/* -*- mode: objc -*- */
//
// Project: Workspace
//
// Copyright (C) 2011-2021 Sergii Stoian
//
// This application is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public
// License as published by the Free Software Foundation; either
// version 2 of the License, or (at your option) any later version.
//
// This application is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
// Library General Public License for more details.
//
// You should have received a copy of the GNU General Public
// License along with this library; if not, write to the Free
// Software Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA 02111 USA.
//

#include <AppKit/AppKit.h>

#import "Workspace+WM.h"

@interface RecyclerIconView : NSView
{
  NSTimer *timer;
  unsigned int draggingMask;
}
- (void)setImage:(NSImage *)anImage;
@end

@class Recycler;

@interface RecyclerIcon : NSWindow

+ (WAppIcon *)createAppIconForDock:(WDock *)dock;
+ (WAppIcon *)recyclerAppIconForDock:(WDock *)dock;
+ (int)newPositionInDock:(WDock *)dock recyclerIcon:(WAppIcon *)recyclerIcon;
+ (void)updatePositionInDock:(WDock *)dock;

- (id)initWithWindowRef:(void *)X11Window recycler:(Recycler *)theRecycler;

@end
