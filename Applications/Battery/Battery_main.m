#import <AppKit/AppKit.h>
#import <SystemKit/OSEPower.h>
#import <X11/Xlib.h>

#import "BatteryView.h"

@interface BatteryController : NSObject
{
  BatteryView *view;
  NSTimer *timer;
  BOOL refreshInProgress;
}
- (void)refresh:(id)sender;
@end

@implementation BatteryController
- (void)applicationDidFinishLaunching:(NSNotification *)notification
{
  view = [[BatteryView alloc] initWithFrame:NSMakeRect(0, 0, 64, 64)];
  [view setUnavailable];
  [[NSApp iconWindow] setContentView:view];
  timer = [[NSTimer scheduledTimerWithTimeInterval:30 target:self
    selector:@selector(refresh:) userInfo:nil repeats:YES] retain];
  [self refresh:nil];
}

- (void)applyStatus:(NSData *)data
{
  OSEBatteryStatus status;
  [data getBytes:&status length:sizeof(status)];
  refreshInProgress = NO;

  if (status.percentage >= 0)
    [view setBatteryStatus:status];
  else
    [view setUnavailable];
}

- (void)readStatus
{
  @autoreleasepool {
    OSEBatteryStatus status = [OSEPower batteryStatus];
    NSData *data = [NSData dataWithBytes:&status length:sizeof(status)];
    [self performSelectorOnMainThread:@selector(applyStatus:) withObject:data waitUntilDone:NO];
  }
}

- (void)refresh:(id)sender
{
  if (refreshInProgress)
    return;

  refreshInProgress = YES;
  [NSThread detachNewThreadSelector:@selector(readStatus) toTarget:self withObject:nil];
}

- (void)applicationWillTerminate:(NSNotification *)notification
{
  [timer invalidate];
}

- (void)dealloc
{
  [timer invalidate];
  [timer release];
  [view release];
  [super dealloc];
}
@end

int main(int argc, const char **argv)
{
  NSAutoreleasePool *pool = [NSAutoreleasePool new];
  XInitThreads();
  [NSApplication sharedApplication];
  BatteryController *controller = [BatteryController new];
  [NSApp setDelegate:controller];
  NSMenu *menu = [[NSMenu alloc] initWithTitle:@"Battery"];
  id<NSMenuItem> refresh = [menu addItemWithTitle:@"Refresh" action:@selector(refresh:) keyEquivalent:@"r"];
  [refresh setTarget:controller];
  [menu addItemWithTitle:@"Quit" action:@selector(terminate:) keyEquivalent:@"q"];
  [NSApp setMainMenu:menu];
  [menu release];
  [NSApp run];
  [NSApp setDelegate:nil];
  [controller release];
  [pool drain];
  return 0;
}
