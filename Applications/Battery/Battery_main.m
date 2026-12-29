#import <AppKit/AppKit.h>
#import <SystemKit/OSEPower.h>
#import <X11/Xlib.h>

#import "BatteryView.h"

typedef struct {
  OSEBatteryStatus status;
  BOOL initialRead;
} BatteryReading;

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
  [view setBatteryStatus:(OSEBatteryStatus){ .percentage = -1, .minutesRemaining = -1 }];
  [[NSApp iconWindow] setContentView:view];
  refreshInProgress = YES;
  [NSThread detachNewThreadSelector:@selector(readStatus:) toTarget:self withObject:@YES];
}

- (void)applyStatus:(NSData *)data
{
  BatteryReading reading;
  [data getBytes:&reading length:sizeof(reading)];
  refreshInProgress = NO;
  [view setBatteryStatus:reading.status];

  if (!reading.initialRead || reading.status.presence != OSEBatteryPresencePresent)
    return;

  timer = [[NSTimer scheduledTimerWithTimeInterval:30 target:self
    selector:@selector(refresh:) userInfo:nil repeats:YES] retain];
}

- (void)readStatus:(NSNumber *)initialRead
{
  @autoreleasepool {
    BatteryReading reading = {
      .status = [OSEPower batteryStatus],
      .initialRead = [initialRead boolValue]
    };
    NSData *data = [NSData dataWithBytes:&reading length:sizeof(reading)];
    [self performSelectorOnMainThread:@selector(applyStatus:) withObject:data waitUntilDone:NO];
  }
}

- (void)refresh:(id)sender
{
  if (timer == nil || refreshInProgress)
    return;

  refreshInProgress = YES;
  [NSThread detachNewThreadSelector:@selector(readStatus:) toTarget:self withObject:@NO];
}

- (BOOL)validateMenuItem:(id<NSMenuItem>)item
{
  return [item action] != @selector(refresh:) || timer != nil;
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
