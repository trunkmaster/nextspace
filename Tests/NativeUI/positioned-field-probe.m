/* Render a real NSTextField at the same origin and size as the foreign field.
 * The surrounding window matters when comparing fractional device pixels. */
#import <AppKit/AppKit.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
  if (argc < 7) return 2;
  NSAutoreleasePool *pool = [NSAutoreleasePool new];
  [NSApplication sharedApplication];
  CGFloat width = atof(argv[1]), height = atof(argv[2]);
  CGFloat x = atof(argv[3]), y = atof(argv[4]), w = atof(argv[5]), h = atof(argv[6]);
  if (width <= 0 || height <= 0 || w <= 0 || h <= 0) return 2;
  NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, width, height)
      styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO];
  [window setReleasedWhenClosed:NO];
  [window setTitle:@"GNUstep positioned field reference"];
  /* Compare edge pixels on the same canvas as the surrounding application. */
  const char *canvas=getenv("NXS_PROBE_CANVAS_RGB");
  if (canvas) {
    if (strlen(canvas)!=6 || strspn(canvas,"0123456789abcdefABCDEF")!=6) return 2;
    unsigned long rgb=strtoul(canvas,NULL,16);
    [window setBackgroundColor:[NSColor colorWithDeviceRed:((rgb>>16)&255)/255.
        green:((rgb>>8)&255)/255. blue:(rgb&255)/255. alpha:1.]];
  }
  NSTextField *field = [[NSTextField alloc] initWithFrame:NSMakeRect(x, height - y - h, w, h)];
  [field setStringValue:@"Existing"];
  [[window contentView] addSubview:field];
  [window orderFront:nil];
  [window display];
  struct pollfd input = {0, POLLIN, 0};
  NSDate *limit = [NSDate dateWithTimeIntervalSinceNow:20];
  while (poll(&input, 1, 0) == 0 && [limit timeIntervalSinceNow] > 0) {
    NSEvent *event = [NSApp nextEventMatchingMask:NSAnyEventMask
        untilDate:[NSDate dateWithTimeIntervalSinceNow:.025] inMode:NSDefaultRunLoopMode dequeue:YES];
    if (event) [NSApp sendEvent:event];
    [NSApp updateWindows];
  }
  [window close];
  [window release];
  [field release];
  [pool drain];
  return 0;
}
