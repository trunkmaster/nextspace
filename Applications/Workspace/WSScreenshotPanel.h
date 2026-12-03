/* Workspace's AppKit screenshot accessories. SPDX-License-Identifier: GPL-2.0-or-later */
#import "WSShellConnection.h"

@interface WSScreenshotPanel : NSObject <WSScreenshotPresentation>
- (instancetype)initWithConnection:(WSShellConnection *)connection;
@end
