#import <AppKit/AppKit.h>
#import <GNUstepGUI/GSDisplayServer.h>
#import <X11/Xlib.h>
#import <X11/Xatom.h>
#import "WiFiNetworks.h"
#include <string.h>
#include <strings.h>

static BOOL autolaunched;

@interface WiFi : NSObject <RunLoopEvents>
{
  NSButton *icon;
  WiFiNetworks *networks;
  NSTimer *statusTimer;
  BOOL polling;
  Display *actionDisplay;
  Window actionWindow;
  Atom actionAtom;
}
@end

@implementation WiFi
- (void)show:(id)sender
{
  NSWorkspace *workspace = [NSWorkspace sharedWorkspace];
  NSString *path = [workspace fullPathForApplication:@"Preferences"];
  NSBundle *preferences = path ? [NSBundle bundleWithPath:path] : nil;
  NSString *pane = [preferences pathForResource:@"Network" ofType:@"preferences"];
  if (!pane || ![workspace openFile:pane withApplication:@"Preferences" andDeactivate:YES])
    NSRunAlertPanel(@"Wi-Fi", @"Could not open Network Preferences.", @"OK", nil, nil);
}

- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)visible
{
  [self show:nil];
  return NO;
}

- (void)updateStatus:(NSDictionary *)status
{
  polling = NO;
  NSString *name = status[@"current"];
  NSString *address = status[@"address"];
  NSString *signal = status[@"signal"];
  if (![status[@"available"] boolValue]) {
    [icon setTitle:@"Unavailable"];
    [icon setToolTip:@"Cannot reach wpa_supplicant. Click to open Network Preferences."];
  } else if (![status[@"associated"] boolValue]) {
    [icon setTitle:@"Offline"];
    [icon setToolTip:@"Wi-Fi disconnected. Click to open Network Preferences."];
  } else {
    if (![name length]) name = @"Associated";
    [icon setTitle:[signal length] ? [NSString stringWithFormat:@"%@ dBm", signal] : @"Associated"];
    [icon setToolTip:[address length] ? [NSString stringWithFormat:@"%@ • %@", name, address] : name];
  }
}

- (void)readStatus:(id)unused
{
  NSAutoreleasePool *pool = [NSAutoreleasePool new];
  [self performSelectorOnMainThread:@selector(updateStatus:)
     withObject:[networks linkStatus] waitUntilDone:NO];
  [pool drain];
}

- (void)pollStatus:(NSTimer *)timer
{
  if (polling) return;
  if (!networks) {
    [self updateStatus:nil];
    return;
  }
  polling = YES;
  [NSThread detachNewThreadSelector:@selector(readStatus:) toTarget:self withObject:nil];
}

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
  NSDictionary *settings = WiFiLoadSettings([NSBundle mainBundle]);
  networks = [[WiFiNetworks alloc] initWithSettings:settings];
  icon = [[[NSButton alloc] initWithFrame:NSMakeRect(0,0,64,64)] autorelease];
  NSImage *image = [[[NSImage imageNamed:@"WiFi.tiff"] copy] autorelease];
  [image setSize:NSMakeSize(40, 40)];
  [icon setImage:image];
  [icon setImagePosition:NSImageAbove];
  [icon setFont:[NSFont systemFontOfSize:9]];
  [icon setBordered:NO];
  [icon setTarget:self];
  [icon setAction:@selector(show:)];
  [[NSApp iconWindow] setContentView:icon];
  [[NSApp iconWindow] setContentSize:NSMakeSize(64,64)];
  [[NSApp iconWindow] display];

  actionDisplay = XOpenDisplay(NULL);
  if (actionDisplay) {
    actionWindow = XCreateSimpleWindow(actionDisplay, DefaultRootWindow(actionDisplay),0,0,1,1,0,0,0);
    actionAtom = XInternAtom(actionDisplay, "_NEXTSPACE_DOCK_ACTION", False);
    XSync(actionDisplay, False);
    [[NSRunLoop currentRunLoop] addEvent:(void *)(intptr_t)ConnectionNumber(actionDisplay)
      type:ET_RDESC watcher:self forMode:NSDefaultRunLoopMode];
    GSDisplayServer *server = GSCurrentServer();
    Display *display = [server serverDevice];
    Window window = (Window)[server windowDevice:[[NSApp iconWindow] windowNumber]];
    XChangeProperty(display, window, XInternAtom(display, "_NEXTSPACE_DOCK_ACTION_WINDOW", False),
      XA_WINDOW, 32, PropModeReplace, (unsigned char *)&actionWindow, 1);
    XFlush(display);
  }
  [self pollStatus:nil];
  statusTimer = [[NSTimer scheduledTimerWithTimeInterval:10 target:self
    selector:@selector(pollStatus:) userInfo:nil repeats:YES] retain];
  if (!autolaunched) [self show:nil];
}
- (void)receivedEvent:(void *)data type:(RunLoopEventType)type extra:(void *)extra forMode:(NSString *)mode
{
  BOOL show = NO;
  while (XPending(actionDisplay)) {
    XEvent event;
    XNextEvent(actionDisplay, &event);
    if (event.type == ClientMessage && event.xclient.window == actionWindow &&
        event.xclient.message_type == actionAtom && event.xclient.format == 32) show = YES;
  }
  if (show) [self show:nil];
}
- (void)applicationWillTerminate:(NSNotification *)notification
{
  [statusTimer invalidate];
}

- (void)dealloc
{
  if (actionDisplay) {
    [[NSRunLoop currentRunLoop] removeEvent:(void *)(intptr_t)ConnectionNumber(actionDisplay)
      type:ET_RDESC forMode:NSDefaultRunLoopMode all:YES];
    XCloseDisplay(actionDisplay);
  }
  [statusTimer invalidate];
  [statusTimer release];
  [networks release];
  [super dealloc];
}
@end

int main(int argc, const char **argv)
{
  NSAutoreleasePool *pool = [NSAutoreleasePool new];
  for (int i = 1; i + 1 < argc; i++)
    if ((!strcmp(argv[i], "-autolaunch") || !strcmp(argv[i], "-NXAutoLaunch")) &&
        !strcasecmp(argv[i+1], "YES")) autolaunched = YES;
  XInitThreads();
  [NSApplication sharedApplication];
  WiFi *controller = [WiFi new];
  [NSApp setDelegate:controller];
  NSMenu *menu = [[NSMenu alloc] initWithTitle:@"Wi-Fi"];
  [[menu addItemWithTitle:@"Network Preferences…" action:@selector(show:) keyEquivalent:@"b"] setTarget:controller];
  [menu addItemWithTitle:@"Quit" action:@selector(terminate:) keyEquivalent:@"q"];
  [NSApp setMainMenu:menu];
  [menu release];
  [NSApp run];
  [NSApp setDelegate:nil];
  [controller release];
  [pool drain];
  return 0;
}
