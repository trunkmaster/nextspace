#import <AppKit/AppKit.h>
#import <GNUstepGUI/GSDisplayServer.h>
#import <X11/Xlib.h>
#import <X11/Xatom.h>
#import "WiFiNetworks.h"
#include <string.h>
#include <strings.h>

static BOOL autolaunched;

@interface WiFi : NSObject <RunLoopEvents, NSTableViewDataSource, NSTableViewDelegate>
{
  NSPanel *panel;
  NSTableView *table;
  NSTextField *current;
  NSTextField *status;
  NSButton *filter;
  NSButton *rescan;
  NSButton *join;
  NSButton *automatic;
  NSButton *previous;
  NSButton *portal;
  NSButton *dns;
  NSArray *rows;
  NSArray *visibleRows;
  WiFiNetworks *networks;
  NSURL *portalURL;
  NSTimer *statusTimer;
  NSString *browserPath;
  BOOL busy;
  BOOL canResume;
  BOOL canReturn;
  BOOL connected;
  BOOL terminating;
  Display *actionDisplay;
  Window actionWindow;
  Atom actionAtom;
}
- (void)show:(id)sender;
- (void)scan:(id)sender;
- (void)filter:(id)sender;
- (void)join:(id)sender;
- (void)automatic:(id)sender;
- (void)previous:(id)sender;
- (void)portal:(id)sender;
- (void)dns:(id)sender;
@end

@implementation WiFi
- (NSTextField *)label:(NSRect)frame
{
  NSTextField *field = [[[NSTextField alloc] initWithFrame:frame] autorelease];
  [field setEditable:NO];
  [field setSelectable:YES];
  [field setBezeled:NO];
  [field setDrawsBackground:NO];
  [[panel contentView] addSubview:field];
  return field;
}
- (NSButton *)button:(NSString *)title action:(SEL)action frame:(NSRect)frame
{
  NSButton *button = [[[NSButton alloc] initWithFrame:frame] autorelease];
  [button setTitle:title];
  [button setTarget:self];
  [button setAction:action];
  [[panel contentView] addSubview:button];
  return button;
}
- (void)buildPanel
{
  panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0,0,540,350)
    styleMask:NSTitledWindowMask|NSClosableWindowMask backing:NSBackingStoreBuffered defer:NO];
  [panel setTitle:@"Wi-Fi"];
  [panel setReleasedWhenClosed:NO];
  [panel setDelegate:(id)self];
  current = [self label:NSMakeRect(12,320,516,22)];
  [current setFont:[NSFont boldSystemFontOfSize:13]];
  [current setStringValue:@"Wi-Fi status"];
  filter = [self button:@"Open only" action:@selector(filter:) frame:NSMakeRect(12,284,130,28)];
  [filter setButtonType:NSSwitchButton];
  rescan = [self button:@"Rescan" action:@selector(scan:) frame:NSMakeRect(424,284,104,28)];

  NSScrollView *scroll = [[[NSScrollView alloc] initWithFrame:NSMakeRect(12,111,516,166)] autorelease];
  [scroll setHasVerticalScroller:YES];
  [scroll setBorderType:NSBezelBorder];
  table = [[[NSTableView alloc] initWithFrame:[scroll bounds]] autorelease];
  NSArray *columns = @[@[@"network", @"Network", @249], @[@"security", @"Security", @101],
                       @[@"signal", @"Signal", @69], @[@"profile", @"Profile", @65]];
  for (NSArray *spec in columns) {
    NSTableColumn *column = [[[NSTableColumn alloc] initWithIdentifier:spec[0]] autorelease];
    [[column headerCell] setStringValue:spec[1]];
    [column setWidth:[spec[2] doubleValue]];
    [column setEditable:NO];
    [table addTableColumn:column];
  }
  [table setDataSource:self];
  [table setDelegate:self];
  [table setAllowsMultipleSelection:NO];
  [table setTarget:self];
  [table setDoubleAction:@selector(join:)];
  [scroll setDocumentView:table];
  [[panel contentView] addSubview:scroll];
  [panel setInitialFirstResponder:table];

  status = [self label:NSMakeRect(12,70,516,35)];
  [[status cell] setWraps:YES];
  automatic = [self button:@"Resume Automatic Selection" action:@selector(automatic:) frame:NSMakeRect(12,39,224,28)];
  previous = [self button:@"Return to Previous" action:@selector(previous:) frame:NSMakeRect(245,39,153,28)];
  join = [self button:@"Connect" action:@selector(join:) frame:NSMakeRect(414,39,114,28)];
  portal = [self button:@"Open Login Page" action:@selector(portal:) frame:NSMakeRect(12,6,149,28)];
  dns = [self button:@"Check DNS" action:@selector(dns:) frame:NSMakeRect(172,6,105,28)];
  [join setKeyEquivalent:@"\r"];
}
- (void)loadSettings
{
  NSString *path = [[NSBundle mainBundle] pathForResource:@"WiFiWidget" ofType:@"plist"];
  NSDictionary *defaults = [NSDictionary dictionaryWithContentsOfFile:path];
  NSMutableDictionary *settings = [NSMutableDictionary dictionaryWithDictionary:defaults ?: @{}];
  NSString *userPath = [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Preferences/WiFiWidget.plist"];
  if ([[NSFileManager defaultManager] fileExistsAtPath:userPath]) {
    NSDictionary *user = [NSDictionary dictionaryWithContentsOfFile:userPath];
    if (!user) {
      [status setStringValue:@"WiFiWidget.plist is invalid."];
      return;
    }
    [settings addEntriesFromDictionary:user];
  }
  id value = settings[@"PortalURL"];
  NSURL *url = [value isKindOfClass:[NSString class]] ? [NSURL URLWithString:value] : nil;
  if ([[url scheme] isEqual:@"http"] && [[url host] length] && ![url user] && ![url password])
    portalURL = [url retain];
  id browser = settings[@"BrowserPath"];
  if ([browser isKindOfClass:[NSString class]] && [browser isAbsolutePath] &&
      [[NSFileManager defaultManager] isExecutableFileAtPath:browser]) browserPath = [browser copy];
  networks = [[WiFiNetworks alloc] initWithSettings:settings];
  if (networks) [[NSNotificationCenter defaultCenter] addObserver:self
    selector:@selector(acquiringAddress:) name:@"WiFiAcquiringAddress" object:networks];
  else [status setStringValue:@"Set a wlan interface and an absolute wpa_cli path in WiFiWidget.plist."];
}
- (NSDictionary *)selection
{
  NSInteger index = [table selectedRow];
  return index >= 0 && (NSUInteger)index < [visibleRows count] ? visibleRows[index] : nil;
}
- (void)updateButtons
{
  NSDictionary *row = [self selection];
  BOOL open = row && [row[@"security"] isEqual:@"Open"];
  BOOL saved = row[@"id"] != nil;
  [join setTitle:open && !saved ? @"Join Once" : @"Connect"];
  [join setEnabled:!busy && (open || saved)];
  [rescan setEnabled:!busy && networks != nil];
  [automatic setEnabled:!busy && canResume];
  [previous setEnabled:!busy && canReturn];
  [portal setEnabled:!busy && connected && portalURL != nil];
  [dns setEnabled:!busy && connected];
}
- (void)filter:(id)sender
{
  NSDictionary *selected = [self selection];
  NSMutableArray *filtered = [NSMutableArray array];
  BOOL openOnly = [filter state] == NSOnState;
  NSInteger selectedIndex = -1;
  for (NSDictionary *row in rows) {
    if (openOnly && ![row[@"security"] isEqual:@"Open"]) continue;
    if ([row[@"ssid"] isEqual:selected[@"ssid"]] &&
        (row[@"id"] ? [row[@"id"] isEqual:selected[@"id"]] :
         !selected[@"id"] && [row[@"security"] isEqual:selected[@"security"]]))
      selectedIndex = [filtered count];
    [filtered addObject:row];
  }
  [visibleRows release];
  visibleRows = [filtered copy];
  [table reloadData];
  if (selectedIndex >= 0)
    [table selectRowIndexes:[NSIndexSet indexSetWithIndex:selectedIndex] byExtendingSelection:NO];
  else [table deselectAll:nil];
  [self updateButtons];
}
- (NSInteger)numberOfRowsInTableView:(NSTableView *)sender { return [visibleRows count]; }
- (id)tableView:(NSTableView *)sender objectValueForTableColumn:(NSTableColumn *)column row:(NSInteger)index
{
  NSDictionary *row = visibleRows[index];
  NSString *key = [column identifier];
  if ([key isEqual:@"network"]) {
    if ([row[@"flags"] containsString:@"CURRENT"]) return [@"✓ " stringByAppendingString:row[@"name"]];
    return row[@"name"];
  }
  if ([key isEqual:@"signal"]) return row[@"signal"] ? [NSString stringWithFormat:@"%@ dBm", row[@"signal"]] : @"Not seen";
  if ([key isEqual:@"profile"]) return row[@"id"] ? @"Saved" : @"";
  return row[@"security"];
}
- (void)tableViewSelectionDidChange:(NSNotification *)note { [self updateButtons]; }
- (void)finished:(NSDictionary *)result
{
  busy = NO;
  BOOL updateRows = result[@"rows"] != nil;
  if (updateRows) {
    [rows release];
    rows = [result[@"rows"] copy];
  }
  NSString *name = result[@"current"];
  NSString *address = result[@"address"];
  [current setStringValue:[name length] ? ([address length] ?
    [NSString stringWithFormat:@"%@   %@",name,address] : name) : @"Wi-Fi disconnected"];
  BOOL hasRoute = [result[@"defaultRoute"] boolValue];
  if (result[@"message"]) [status setStringValue:result[@"message"]];
  else if (!connected && hasRoute) [status setStringValue:@"Connected to Wi-Fi."];
  canResume = [result[@"automatic"] boolValue];
  canReturn = [result[@"previous"] boolValue];
  connected = hasRoute;
  if (updateRows) [self filter:nil];
  else [self updateButtons];
  if (terminating) {
    terminating = NO;
    [NSApp replyToApplicationShouldTerminate:!canResume];
  }
}
- (void)displayProgress:(NSString *)message { [status setStringValue:message]; }
- (void)acquiringAddress:(NSNotification *)notification
{
  [self performSelectorOnMainThread:@selector(displayProgress:)
    withObject:@"Associated. Getting an IPv4 address…" waitUntilDone:NO];
}
- (void)work:(NSDictionary *)request
{
  NSAutoreleasePool *pool = [NSAutoreleasePool new];
  NSDictionary *result = [networks perform:request[@"operation"] network:request[@"network"]];
  [self performSelectorOnMainThread:@selector(finished:) withObject:result waitUntilDone:NO];
  [pool drain];
}
- (void)start:(NSString *)operation network:(NSDictionary *)network message:(NSString *)message
{
  if (busy || !networks) return;
  busy = YES;
  if (message) [status setStringValue:message];
  [self updateButtons];
  NSMutableDictionary *request = [NSMutableDictionary dictionaryWithObject:operation forKey:@"operation"];
  if (network) request[@"network"] = network;
  [NSThread detachNewThreadSelector:@selector(work:) toTarget:self withObject:request];
}
- (void)pollStatus:(NSTimer *)timer
{
  if ([panel isVisible]) [self start:@"status" network:nil message:nil];
}
- (void)scan:(id)sender { [self start:@"scan" network:nil message:@"Scanning for nearby Wi-Fi…"]; }
- (void)join:(id)sender
{
  NSDictionary *row = [self selection];
  if (!row || (!row[@"id"] && ![row[@"security"] isEqual:@"Open"])) return;
  [self start:@"join" network:row message:[NSString stringWithFormat:@"Associating with %@…",row[@"name"]]];
}
- (void)automatic:(id)sender { [self start:@"automatic" network:nil message:@"Restoring automatic selection…"]; }
- (void)previous:(id)sender { [self start:@"previous" network:nil message:@"Returning to previous Wi-Fi…"]; }
- (void)dns:(id)sender { [self start:@"dns" network:nil message:@"Checking DNS…"]; }
- (void)portal:(id)sender
{
  if (!connected || !portalURL) return;
  BOOL opened = NO;
  if (browserPath) {
    NSTask *browser = [[[NSTask alloc] init] autorelease];
    NSFileHandle *null = [NSFileHandle fileHandleWithNullDevice];
    @try {
      [browser setLaunchPath:browserPath];
      [browser setArguments:@[[portalURL absoluteString]]];
      [browser setStandardInput:null];
      [browser setStandardOutput:null];
      [browser setStandardError:null];
      [browser launch];
      opened = YES;
    } @catch (NSException *exception) {
      NSLog(@"Wi-Fi browser launch: %@", [exception reason]);
    }
  }
  if (!opened) opened = [[NSWorkspace sharedWorkspace] openURL:portalURL];
  [status setStringValue:opened ? @"Sent the login page to the browser." :
    @"Could not open the Wi-Fi login page in the browser."];
}
- (void)show:(id)sender
{
  if (!panel) {
    [self buildPanel];
    [self loadSettings];
    [self updateButtons];
  }
  [NSApp activateIgnoringOtherApps:YES];
  if (![panel isVisible]) {
    NSRect area = [[NSScreen mainScreen] visibleFrame];
    NSWindow *iconWindow = [NSApp iconWindow];
    NSRect icon = [iconWindow frame];
    // Workspace reparents the icon when it is docked. AppKit may still cache
    // its old frame, so base the panel placement on the actual X position.
    GSDisplayServer *server = GSCurrentServer();
    Display *display = [server serverDevice];
    Window window = (Window)[server windowDevice:[iconWindow windowNumber]];
    int originX, originY;
    Window child;
    if (window && XTranslateCoordinates(display, window, DefaultRootWindow(display),
          0, 0, &originX, &originY, &child)) {
      icon.origin.x = originX;
      icon.origin.y = DisplayHeight(display, DefaultScreen(display)) - originY - NSHeight(icon);
    }
    NSRect frame = [panel frame];
    CGFloat x = NSMidX(icon) > NSMidX(area) ? NSMinX(icon)-NSWidth(frame)-6 : NSMaxX(icon)+6;
    CGFloat y = NSMaxY(icon)-NSHeight(frame);
    [panel setFrameOrigin:NSMakePoint(MAX(NSMinX(area), MIN(x, NSMaxX(area)-NSWidth(frame))),
                                      MAX(NSMinY(area), MIN(y, NSMaxY(area)-NSHeight(frame))))];
  }
  [panel makeKeyAndOrderFront:nil];
  [self scan:nil];
  if (!statusTimer) statusTimer = [[NSTimer scheduledTimerWithTimeInterval:5
    target:self selector:@selector(pollStatus:) userInfo:nil repeats:YES] retain];
}
- (void)windowWillClose:(NSNotification *)note
{
  [statusTimer invalidate];
  [statusTimer release];
  statusTimer = nil;
  [NSApp hide:nil];
}
- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)visible
{
  [self show:nil];
  return NO;
}
- (void)applicationDidFinishLaunching:(NSNotification *)note
{
  NSButton *icon = [[[NSButton alloc] initWithFrame:NSMakeRect(0,0,64,64)] autorelease];
  [icon setImage:[NSImage imageNamed:@"WiFi.tiff"]];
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
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)app
{
  if (busy) return NSTerminateCancel;
  if (!canResume) return NSTerminateNow;
  terminating = YES;
  [self automatic:nil];
  return NSTerminateLater;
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
  [[NSNotificationCenter defaultCenter] removeObserver:self];
  [panel release];
  [networks release];
  [portalURL release];
  [browserPath release];
  [rows release];
  [visibleRows release];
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
  [[menu addItemWithTitle:@"Networks…" action:@selector(show:) keyEquivalent:@"b"] setTarget:controller];
  [menu addItemWithTitle:@"Quit" action:@selector(terminate:) keyEquivalent:@"q"];
  [NSApp setMainMenu:menu];
  [menu release];
  [NSApp run];
  [NSApp setDelegate:nil];
  [controller release];
  [pool drain];
  return 0;
}
