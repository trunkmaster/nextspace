/* SPDX-License-Identifier: GPL-2.0-or-later */
#import <AppKit/AppKit.h>

@class NXTIconView;

@interface WSApplicationsPanel : NSObject
{
  NSWindow *_window;
  NXTIconView *_grid;
  NSMapTable *_launchers;
}
- (void)show;
@end
