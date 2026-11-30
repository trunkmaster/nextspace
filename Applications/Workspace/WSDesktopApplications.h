/* SPDX-License-Identifier: GPL-2.0-or-later */
#import <AppKit/AppKit.h>
#include <gio/gdesktopappinfo.h>

extern NSString *const WSDesktopApplicationsDidChange;

@interface WSDesktopApplication : NSObject
{
  GDesktopAppInfo *_info;
  NSImage *_image;
}
- (NSString *)identifier;
- (NSString *)name;
- (NSString *)launcherExecutable;
- (BOOL)isVisible;
- (NSImage *)image;
- (BOOL)launchWithError:(NSString **)error;
@end

NSArray *WSVisibleDesktopApplications(void);
WSDesktopApplication *WSDesktopApplicationForID(NSString *identifier);
WSDesktopApplication *WSVisibleDesktopApplicationForID(NSString *identifier);
WSDesktopApplication *WSDesktopApplicationForWindowID(NSString *identifier);
