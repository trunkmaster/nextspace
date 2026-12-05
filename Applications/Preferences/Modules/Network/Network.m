#import <AppKit/AppKit.h>
#import "Preferences.h"
#import "WiFiNetworks.h"

@interface Network : NSObject <PrefsModule, NSTableViewDataSource, NSTableViewDelegate>
{
  NSView *view;
  NSImage *image;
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
  NSString *browserPath;
  NSTimer *statusTimer;
  BOOL busy;
  BOOL canResume;
  BOOL canReturn;
  BOOL connected;
  BOOL terminating;
}
- (void)scan:(id)sender;
- (void)filter:(id)sender;
- (void)join:(id)sender;
- (void)automatic:(id)sender;
- (void)previous:(id)sender;
- (void)portal:(id)sender;
- (void)dns:(id)sender;
@end

@implementation Network
- (NSString *)buttonCaption { return @"Network"; }

- (NSImage *)buttonImage
{
  if (!image) {
    NSBundle *bundle = [NSBundle bundleForClass:[self class]];
    image = [[NSImage alloc] initWithContentsOfFile:[bundle pathForResource:@"WiFi" ofType:@"tiff"]];
  }
  return image;
}

- (NSView *)view
{
  if (!view) {
    [self buildView];
    [self loadSettings];
    [self updateButtons];
    [self scan:nil];
    if (networks) {
      statusTimer = [NSTimer scheduledTimerWithTimeInterval:5 target:self
          selector:@selector(pollStatus:) userInfo:nil repeats:YES];
      [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(stopPolling:)
          name:NSApplicationWillTerminateNotification object:NSApp];
    }
  }
  return view;
}

- (NSTextField *)label:(NSRect)frame
{
  NSTextField *field = [[[NSTextField alloc] initWithFrame:frame] autorelease];
  [field setEditable:NO];
  [field setSelectable:YES];
  [field setBezeled:NO];
  [field setDrawsBackground:NO];
  [view addSubview:field];
  return field;
}
- (NSButton *)button:(NSString *)title action:(SEL)action frame:(NSRect)frame
{
  NSButton *button = [[[NSButton alloc] initWithFrame:frame] autorelease];
  [button setTitle:title];
  [button setTarget:self];
  [button setAction:action];
  [view addSubview:button];
  return button;
}
- (void)buildView
{
  view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 540, 350)];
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
  [view addSubview:scroll];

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
  NSDictionary *settings = WiFiLoadSettings([NSBundle bundleForClass:[self class]]);
  if (!settings) {
    [status setStringValue:@"WiFiWidget.plist is invalid."];
    return;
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
  if ([[view window] isVisible]) [self start:@"status" network:nil message:nil];
}
- (void)stopPolling:(NSNotification *)notification
{
  [statusTimer invalidate];
  statusTimer = nil;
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
- (NSApplicationTerminateReply)prepareToTerminate
{
  if (busy) return NSTerminateCancel;
  if (!canResume) return NSTerminateNow;
  terminating = YES;
  [self automatic:nil];
  return NSTerminateLater;
}
- (void)dealloc
{
  [[NSNotificationCenter defaultCenter] removeObserver:self];
  [view release];
  [image release];
  [networks release];
  [portalURL release];
  [browserPath release];
  [rows release];
  [visibleRows release];
  [super dealloc];
}
@end
