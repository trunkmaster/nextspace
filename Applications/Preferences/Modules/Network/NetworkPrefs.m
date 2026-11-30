#import <AppKit/AppKit.h>
#import "Preferences.h"

@interface NetworkPrefs : NSObject <PrefsModule, NSTableViewDataSource, NSTableViewDelegate>
{
  NSView *pane;
  NSImage *icon;
  NSTableView *list;
  NSTextField *status, *summary, *networkLabel, *message;
  NSMutableArray *ethernetFields;
  NSPopUpButton *networks;
  NSButton *refresh, *radio, *advanced;
  NSArray *services;
  NSString *selectedInterface;
  NSPanel *passwordPanel, *advancedPanel;
  BOOL working, reading, updating;
  NSUInteger generation;
}
@end

enum {
  PaneWidth = 390, Inset = 10, ServiceWidth = 95,
  PanelX = Inset + ServiceWidth + 6, PanelRight = PaneWidth - Inset,
  ValueX = PanelX + 100, ValueWidth = PanelRight - Inset - ValueX,
  ActionGap = 8, ActionHeight = 25, FooterHeight = 42
};

static NSColor *SecondaryText(void)
{
  return [NSColor colorWithCalibratedWhite:0.20 alpha:1];
}

static NSString *ServiceStatus(NSDictionary *service)
{
  if ([[service objectForKey:@"wifi"] boolValue] && [[service objectForKey:@"manager"] isEqual:@"NetworkManager"]
      && ![[service objectForKey:@"connected"] boolValue])
    return [[service objectForKey:@"radio"] boolValue] && [[service objectForKey:@"hardware"] boolValue] ? @"On" : @"Off";
  return [service objectForKey:@"status"];
}

static NSTextField *Label(NSView *view, NSRect frame, NSString *text, BOOL bold)
{
  NSTextField *label = [[[NSTextField alloc] initWithFrame:frame] autorelease];
  [label setEditable:NO];
  [label setSelectable:NO];
  [label setBezeled:NO];
  [label setDrawsBackground:NO];
  [label setFont:bold ? [NSFont boldSystemFontOfSize:12] : [NSFont systemFontOfSize:12]];
  [label setStringValue:text];
  [view addSubview:label];
  return label;
}

static NSButton *Button(NSView *view, NSRect frame, NSString *title, id owner, SEL action)
{
  NSButton *button = [[[NSButton alloc] initWithFrame:frame] autorelease];
  [button setTitle:title];
  [button setFont:[NSFont systemFontOfSize:12]];
  [button setTarget:owner];
  [button setAction:action];
  [view addSubview:button];
  return button;
}

enum { ChangeConnection = 10, ForgetNetwork };

@interface NetworkDetailsPanel : NSPanel
@end

@implementation NetworkDetailsPanel
- (void)cancelOperation:(id)sender { [NSApp stopModalWithCode:NSCancelButton]; }
@end

@implementation NetworkPrefs

- (NSString *)buttonCaption { return @"Network Preferences"; }

- (NSImage *)buttonImage
{
  if (!icon) {
    icon = [[NSImage alloc] initWithContentsOfFile:[[NSBundle bundleForClass:[self class]]
                                                       pathForResource:@"Network" ofType:@"tiff"]];
  }
  return icon;
}

static NSTextField *FormLabel(NSView *view, CGFloat x, CGFloat y, CGFloat valueX, NSString *title)
{
  NSTextField *label = Label(view, NSMakeRect(x, y, valueX - x - 6, 18), title, NO);
  [label setAlignment:NSRightTextAlignment];
  return label;
}

static NSTextField *FormValue(NSView *view, NSRect frame, NSString *text)
{
  NSTextField *field = Label(view, frame, [text length] ? text : @"—", NO);
  [field setSelectable:YES];
  [[field cell] setLineBreakMode:NSLineBreakByTruncatingTail];
  [field setToolTip:text];
  return field;
}

- (void)setMessage:(NSString *)text
{
  NSRect frame = [message frame];
  [message setStringValue:text];
  [message setToolTip:[text length] ? text : nil];
  CGFloat height = [[message cell] cellSizeForBounds:NSMakeRect(0, 0, NSWidth(frame), FooterHeight)].height;
  frame.size.height = MIN(FooterHeight - 4, ceil(height));
  frame.origin.y = floor((FooterHeight - NSHeight(frame)) / 2);
  [message setFrame:frame];
}

- (NSView *)view
{
  if (!pane) {
    pane = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, PaneWidth, 286)];
    NSRect sidebar = NSMakeRect(Inset, 47, ServiceWidth, 229);
    NSScrollView *scroll = [[[NSScrollView alloc] initWithFrame:sidebar] autorelease];
    [scroll setBorderType:NSBezelBorder];
    [scroll setHasVerticalScroller:YES];
    [scroll setAutohidesScrollers:YES];
    list = [[[NSTableView alloc] initWithFrame:[[scroll contentView] bounds]] autorelease];
    NSTableColumn *column = [[[NSTableColumn alloc] initWithIdentifier:@"service"] autorelease];
    [list addTableColumn:column];
    [list setHeaderView:nil];
    [list setCornerView:nil];
    [list setRowHeight:34];
    [list setAllowsEmptySelection:NO];
    [list setDataSource:self];
    [list setDelegate:self];
    [scroll setDocumentView:list];
    [list sizeLastColumnToFit];
    [pane addSubview:scroll];

    NSBox *group = [[[NSBox alloc] initWithFrame:NSMakeRect(PanelX, NSMinY(sidebar),
                                PanelRight - PanelX, NSHeight(sidebar))] autorelease];
    [group setTitlePosition:NSNoTitle];
    [group setBorderType:NSGrooveBorder];
    [pane addSubview:group];

    FormLabel(pane, PanelX + 2, 245, ValueX, @"Status:");
    status = Label(pane, NSMakeRect(ValueX, 245, ValueWidth, 18), @"Reading…", YES);
    [[status cell] setLineBreakMode:NSLineBreakByTruncatingTail];
    radio = Button(pane, NSMakeRect(PanelRight - Inset - 85, 243, 85, 24), @"Turn Wi-Fi Off", self, @selector(toggleRadio:));
    [radio setFont:[NSFont systemFontOfSize:11]];
    summary = Label(pane, NSMakeRect(ValueX, 191, ValueWidth, 47), @"", NO);
    [summary setFont:[NSFont systemFontOfSize:11]];
    [[summary cell] setWraps:YES];

    ethernetFields = [NSMutableArray new];
    NSArray *captions = @[@"Configure:", @"IP Address:", @"Subnet Mask:", @"Router:", @"DNS Servers:"];
    for (NSUInteger i = 0; i < [captions count]; i++) {
      CGFloat y = 175 - 22 * i;
      NSTextField *caption = FormLabel(pane, PanelX + 2, y, ValueX, [captions objectAtIndex:i]);
      [caption setFont:[NSFont systemFontOfSize:11]];
      NSTextField *value = FormValue(pane, NSMakeRect(ValueX, y, ValueWidth, 18), @"");
      [ethernetFields addObject:@[caption, value]];
    }

    networkLabel = FormLabel(pane, PanelX + 2, 163, ValueX, @"Network Name:");
    [networkLabel setFont:[NSFont systemFontOfSize:11]];
    networks = [[[NSPopUpButton alloc] initWithFrame:NSMakeRect(ValueX, 160, ValueWidth, ActionHeight) pullsDown:NO] autorelease];
    [networks setFont:[NSFont systemFontOfSize:12]];
    [networks setTarget:self];
    [networks setAction:@selector(networkChanged:)];
    [pane addSubview:networks];
    advanced = Button(pane, NSMakeRect(PanelRight - Inset - 97, 55, 97, ActionHeight),
                      @"Advanced…", self, @selector(showAdvanced:));

    NSBox *divider = [[[NSBox alloc] initWithFrame:NSMakeRect(Inset, FooterHeight, PaneWidth - 2 * Inset, 2)] autorelease];
    [divider setBoxType:NSBoxSeparator];
    [pane addSubview:divider];
    CGFloat refreshWidth = 88;
    refresh = Button(pane, NSMakeRect(PaneWidth - Inset - refreshWidth, 10, refreshWidth, ActionHeight), @"Refresh", self, @selector(refresh:));
    message = Label(pane, NSMakeRect(Inset, 0, NSMinX([refresh frame]) - 2 * Inset, FooterHeight), @"", NO);
    [message setFont:[NSFont systemFontOfSize:11]];
    [message setTextColor:SecondaryText()];
    [[message cell] setWraps:YES];
    [self render];
  }
  if (!working) [self refresh:nil];
  return pane;
}

- (NSDictionary *)service
{
  for (NSDictionary *service in services)
    if ([[service objectForKey:@"interface"] isEqual:selectedInterface]) return service;
  return nil;
}

- (NSInteger)numberOfRowsInTableView:(NSTableView *)table { return [services count]; }

- (id)tableView:(NSTableView *)table objectValueForTableColumn:(NSTableColumn *)column row:(NSInteger)index
{
  NSDictionary *service = [services objectAtIndex:index];
  NSString *title = [service objectForKey:@"title"];
  NSString *name = [service objectForKey:@"interface"];
  NSString *state = ServiceStatus(service);
  NSUInteger sameTitle = 0;
  for (NSDictionary *other in services)
    if ([[other objectForKey:@"title"] isEqual:title]) sameTitle++;
  if (sameTitle > 1) title = name;
  NSMutableAttributedString *label = [[[NSMutableAttributedString alloc]
    initWithString:[NSString stringWithFormat:@"●\t%@\n\t%@", title, state]] autorelease];
  NSMutableParagraphStyle *style = [[[NSMutableParagraphStyle alloc] init] autorelease];
  NSTextTab *textStart = [[[NSTextTab alloc] initWithType:NSLeftTabStopType location:14] autorelease];
  [style setTabStops:@[textStart]];
  [style setLineBreakMode:NSLineBreakByTruncatingTail];
  [label addAttribute:NSParagraphStyleAttributeName value:style range:NSMakeRange(0, [label length])];
  [label addAttribute:NSFontAttributeName value:[NSFont systemFontOfSize:12]
                range:NSMakeRange(0, [title length] + 2)];
  NSColor *indicator = [NSColor colorWithCalibratedRed:0.67 green:0.19 blue:0.15 alpha:1];
  if ([[service objectForKey:@"connected"] boolValue])
    indicator = [NSColor colorWithCalibratedRed:0.18 green:0.50 blue:0.18 alpha:1];
  else if ([state isEqual:@"On"] || [state isEqual:@"Connecting"])
    indicator = [NSColor colorWithCalibratedRed:0.75 green:0.51 blue:0.07 alpha:1];
  [label addAttribute:NSForegroundColorAttributeName value:indicator range:NSMakeRange(0, 1)];
  NSRange subtitle = NSMakeRange([title length]+3, [state length]+1);
  [label addAttribute:NSFontAttributeName value:[NSFont systemFontOfSize:10] range:subtitle];
  [label addAttribute:NSForegroundColorAttributeName value:SecondaryText() range:subtitle];
  return label;
}

- (void)tableViewSelectionDidChange:(NSNotification *)note
{
  if (updating || [list selectedRow] < 0 || [list selectedRow] >= (NSInteger)[services count]) return;
  NSString *name = [[services objectAtIndex:[list selectedRow]] objectForKey:@"interface"];
  if (![name isEqual:selectedInterface]) {
    [selectedInterface release];
    selectedInterface = [name copy];
    [self setMessage:@""];
    [self render];
  }
}

- (NSDictionary *)selectedNetwork { return [[networks selectedItem] representedObject]; }

- (void)networkChanged:(id)sender
{
  if ([[networks selectedItem] tag] == ChangeConnection) {
    [self request:@{@"action":@"disconnect", @"interface":selectedInterface,
                    @"activeConnection":[[networks selectedItem] representedObject]} progress:@"Disconnecting…"];
    return;
  }
  NSDictionary *ap = [self selectedNetwork];
  if (!ap || [[ap objectForKey:@"active"] boolValue]) return;
  NSString *kind = [ap objectForKey:@"security"];
  if ([[ap objectForKey:@"profile"] length] || [kind hasSuffix:@"Personal"] ||
      [kind isEqual:@"Open"] || [kind isEqual:@"Enhanced Open"]) {
    [self joinNetwork:sender];
  } else {
    [self setMessage:@"This network requires a configured security profile."];
  }
  [self render];
}

- (void)render
{
  NSDictionary *s = [self service];
  BOOL wifi = [[s objectForKey:@"wifi"] boolValue];
  BOOL managed = [[s objectForKey:@"manager"] isEqual:@"NetworkManager"];
  BOOL wireless = wifi && managed;
  BOOL connected = [[s objectForKey:@"connected"] boolValue];
  BOOL powered = [[s objectForKey:@"radio"] boolValue];
  NSString *connectionState = [s objectForKey:@"status"];
  NSString *state = ServiceStatus(s);
  [status setStringValue:state ?: (services ? @"Unavailable" : @"Reading…")];
  [status setFont:[NSFont boldSystemFontOfSize:wireless ? 11 : 12]];
  [status setFrameSize:NSMakeSize(wireless ? NSMinX([radio frame]) - ValueX - 3 : ValueWidth, 18)];
  [status setToolTip:[s objectForKey:@"status"]];
  [radio setHidden:!wireless];
  [radio setTitle:powered ? @"Turn Wi-Fi Off" : @"Turn Wi-Fi On"];
  [radio setEnabled:!working && [[s objectForKey:@"hardware"] boolValue]];

  [networks removeAllItems];
  NSMenuItem *active = nil;
  NSCountedSet *names = [[[NSCountedSet alloc] initWithArray:[[s objectForKey:@"networks"] valueForKey:@"name"] ?: @[]] autorelease];
  for (NSDictionary *ap in [s objectForKey:@"networks"]) {
    NSString *name = [ap objectForKey:@"name"];
    if ([names countForObject:name] > 1)
      name = [NSString stringWithFormat:@"%@ (%@)", name, [ap objectForKey:@"security"]];
    NSMenuItem *item = [[[NSMenuItem alloc] initWithTitle:name action:NULL keyEquivalent:@""] autorelease];
    [item setRepresentedObject:ap];
    [item setToolTip:[ap objectForKey:@"security"]];
    [[networks menu] addItem:item];
    if ([[ap objectForKey:@"active"] boolValue]) active = item;
  }
  if (active) {
    NSMenuItem *disconnect = [[[NSMenuItem alloc] initWithTitle:@"Disconnect" action:NULL keyEquivalent:@""] autorelease];
    [disconnect setTag:ChangeConnection];
    [disconnect setRepresentedObject:[s objectForKey:@"activeConnection"]];
    [[networks menu] addItem:disconnect];
    [networks selectItem:active];
  } else {
    NSString *prompt = !managed ? @"Unavailable" : !powered ? @"Wi-Fi is off" :
                         [networks numberOfItems] ? @"Choose a network…" : @"No networks found";
    NSMenuItem *placeholder = [[[NSMenuItem alloc] initWithTitle:prompt action:NULL keyEquivalent:@""] autorelease];
    [[networks menu] insertItem:placeholder atIndex:0];
    [networks selectItemAtIndex:0];
  }
  [networkLabel setHidden:!wifi];
  [networks setHidden:!wifi];
  [networks setEnabled:wireless && powered && !working && (connected || [[s objectForKey:@"canConnect"] boolValue]) && [[s objectForKey:@"networks"] count]];

  NSString *description = nil;
  if (connected && active) {
    NSString *name = [[active representedObject] objectForKey:@"name"];
    NSString *ip = [s objectForKey:@"ipv4"];
    description = [ip length] ? [NSString stringWithFormat:@"Joined %@.\nIP address: %@", name, ip]
                              : [NSString stringWithFormat:@"Wi-Fi is connected to %@.", name];
  } else if (wireless && ![[s objectForKey:@"hardware"] boolValue]) {
    description = @"The adapter’s hardware switch is off.";
  } else if (wireless && !powered) {
    description = @"Turn Wi-Fi on to see available networks.";
  } else if (wireless && [[s objectForKey:@"canConnect"] boolValue]) {
    description = @"Wi-Fi is on. Choose a network to join.";
  } else if (wireless) {
    description = connectionState;
  } else if ([[s objectForKey:@"ipv4"] length] && connected) {
    description = [NSString stringWithFormat:@"%@ has the IP address %@.", [s objectForKey:@"title"], [s objectForKey:@"ipv4"]];
  } else if (s) {
    description = [NSString stringWithFormat:@"%@ (%@)", [s objectForKey:@"title"], [s objectForKey:@"interface"]];
  } else {
    description = services ? @"No network interfaces found." : @"Reading network interfaces…";
  }
  [summary setStringValue:description];
  [summary setToolTip:description];
  NSArray *keys = @[@"method", @"ipv4", @"netmask", @"router", @"dns"];
  for (NSUInteger i = 0; i < [keys count]; i++) {
    NSArray *pair = [ethernetFields objectAtIndex:i];
    NSString *value = [s objectForKey:[keys objectAtIndex:i]];
    BOOL hidden = !s || wifi || (i == 0 && ![value length]);
    [[pair objectAtIndex:0] setHidden:hidden];
    NSTextField *field = [pair objectAtIndex:1];
    [field setHidden:hidden];
    [field setStringValue:[value length] ? value : @"—"];
    [field setToolTip:value];
  }
  [advanced setEnabled:s && !working];
  [refresh setTitle:wireless && [[s objectForKey:@"radio"] boolValue] ? @"Scan Again" : @"Refresh"];
  [refresh setEnabled:!working];
  if (!working && [[message stringValue] length] == 0) {
    if (wifi && !managed) [self setMessage:@"Wi-Fi control requires NetworkManager to manage this adapter."];
    else if ([[s objectForKey:@"virtualEthernet"] boolValue] &&
             ![[services valueForKey:@"wifi"] containsObject:[NSNumber numberWithBool:YES]])
      [self setMessage:@"This VM uses virtual Ethernet.\nChoose Wi-Fi on the host."];
  }
}

- (void)request:(NSDictionary *)request progress:(NSString *)progress
{
  BOOL background = [[request objectForKey:@"action"] isEqual:@"status"] && !progress;
  if (working || (reading && background)) return;
  reading = background;
  working = !background;
  if (working) {
    [self setMessage:progress];
    [self render];
  }
  NSDictionary *job = @{@"request":request, @"generation":@(++generation)};
  [NSThread detachNewThreadSelector:@selector(runRequest:) toTarget:self withObject:job];
}

- (void)runRequest:(NSDictionary *)job
{
  NSAutoreleasePool *pool = [NSAutoreleasePool new];
  NSDictionary *reply = nil;
  @try {
    NSTask *task = [[[NSTask alloc] init] autorelease];
    NSPipe *input = [NSPipe pipe], *output = [NSPipe pipe];
    [task setLaunchPath:@"/usr/bin/python3"];
    NSString *helper = [[NSBundle bundleForClass:[self class]] pathForResource:@"network" ofType:@"py"];
    [task setArguments:@[@"-I", helper]];
    [task setStandardInput:input];
    [task setStandardOutput:output];
    [task launch];
    [[input fileHandleForWriting] writeData:[NSJSONSerialization dataWithJSONObject:[job objectForKey:@"request"] options:0 error:NULL]];
    [[input fileHandleForWriting] closeFile];
    NSData *data = [[output fileHandleForReading] readDataToEndOfFile];
    [task waitUntilExit];
    if ([task terminationStatus] == 0)
      reply = [NSJSONSerialization JSONObjectWithData:data options:0 error:NULL];
  } @catch (NSException *exception) {
    reply = nil;
  }
  if (!reply) reply = @{@"error": @"Could not read network settings. Check the installed network tools."};
  [self performSelectorOnMainThread:@selector(didFinish:) withObject:@{@"reply":reply,
    @"generation":[job objectForKey:@"generation"], @"action":[[job objectForKey:@"request"] objectForKey:@"action"]} waitUntilDone:YES];
  [pool drain];
}

- (void)didFinish:(NSDictionary *)job
{
  if ([[job objectForKey:@"generation"] unsignedIntegerValue] != generation) return;
  NSDictionary *reply = [job objectForKey:@"reply"];
  BOOL foreground = working;
  working = reading = NO;
  NSString *error = [reply objectForKey:@"error"];
  BOOL changed = ![services isEqual:[reply objectForKey:@"services"]];
  BOOL statusFailed = error && [[job objectForKey:@"action"] isEqual:@"status"];
  if (changed && (!error || statusFailed)) {
    updating = YES;
    [services release];
    services = [[reply objectForKey:@"services"] copy];
    if (![self service]) {
      [selectedInterface release];
      selectedInterface = [[[services firstObject] objectForKey:@"interface"] copy];
    }
    [list reloadData];
    if ([self service]) [list selectRowIndexes:[NSIndexSet indexSetWithIndex:[services indexOfObject:[self service]]]
                          byExtendingSelection:NO];
    updating = NO;
  }
  if (foreground || changed || error) {
    [self setMessage:error ?: [reply objectForKey:@"notice"] ?: @""];
    [self render];
    if (statusFailed) {
      [status setStringValue:@"Unavailable"];
      [summary setStringValue:@"Could not read network status."];
    }
  }
  if ([[pane window] isVisible]) {
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(poll) object:nil];
    [self performSelector:@selector(poll) withObject:nil afterDelay:10];
  }
}

- (void)poll
{
  if (![[pane window] isVisible] || passwordPanel || advancedPanel) return;
  if (!working) [self refresh:nil];
}

- (void)refresh:(id)sender
{
  BOOL scan = sender && [[refresh title] isEqual:@"Scan Again"];
  [self request:@{@"action": scan ? @"scan" : @"status", @"interface":selectedInterface ?: @""}
       progress:scan ? @"Scanning for networks…" : (sender ? @"Refreshing…" : nil)];
}

- (void)toggleRadio:(id)sender
{
  BOOL enabled = ![[[self service] objectForKey:@"radio"] boolValue];
  [self request:@{@"action":@"radio", @"interface":selectedInterface, @"enabled":@(enabled)}
       progress:@"Updating Wi-Fi…"];
}


static NSView *AddTab(NSTabView *tabs, NSString *title)
{
  NSTabViewItem *tab = [[[NSTabViewItem alloc] initWithIdentifier:title] autorelease];
  [tab setLabel:title];
  NSView *view = [[[NSView alloc] initWithFrame:[tabs contentRect]] autorelease];
  [tab setView:view];
  [tabs addTabViewItem:tab];
  return view;
}

- (void)closeAdvanced:(NSButton *)sender { [NSApp stopModalWithCode:[sender tag]]; }

- (void)showAdvanced:(id)sender
{
  NSDictionary *s = [[[self service] retain] autorelease];
  if (!s || working || advancedPanel) return;
  BOOL wireless = [[s objectForKey:@"wifi"] boolValue] && [[s objectForKey:@"manager"] isEqual:@"NetworkManager"];
  BOOL connected = [[s objectForKey:@"connected"] boolValue];
  advancedPanel = [[NetworkDetailsPanel alloc] initWithContentRect:NSMakeRect(0, 0, 350, 220)
                                      styleMask:NSTitledWindowMask backing:NSBackingStoreBuffered defer:NO];
  [advancedPanel setTitle:[NSString stringWithFormat:@"%@ (%@)", [s objectForKey:@"title"], [s objectForKey:@"interface"]]];
  NSView *content = [advancedPanel contentView];
  NSTabView *tabs = [[[NSTabView alloc] initWithFrame:NSMakeRect(Inset, 47, 330, 163)] autorelease];
  [content addSubview:tabs];
  NSPopUpButton *saved = nil;
  if (wireless) {
    NSView *wifi = AddTab(tabs, @"Wi-Fi");
    FormLabel(wifi, 3, 98, 111, @"Saved network:");
    saved = [[[NSPopUpButton alloc] initWithFrame:NSMakeRect(111, 94, 191, ActionHeight) pullsDown:NO] autorelease];
    [wifi addSubview:saved];
    NSArray *profiles = [s objectForKey:@"savedNetworks"];
    NSCountedSet *names = [[[NSCountedSet alloc] initWithArray:[profiles valueForKey:@"name"] ?: @[]] autorelease];
    NSMenuItem *active = nil;
    for (NSDictionary *profile in profiles) {
      NSString *title = [profile objectForKey:@"name"];
      if ([names countForObject:title] > 1)
        title = [NSString stringWithFormat:@"%@ (%@)", title, [profile objectForKey:@"uuid"]];
      NSMenuItem *item = [[[NSMenuItem alloc] initWithTitle:title action:NULL keyEquivalent:@""] autorelease];
      [item setRepresentedObject:profile];
      [[saved menu] addItem:item];
      if ([[profile objectForKey:@"active"] boolValue]) active = item;
    }
    BOOL canForget = [saved numberOfItems] > 0;
    if (!canForget) [saved addItemWithTitle:@"None saved"];
    [saved selectItem:active ?: [saved itemAtIndex:0]];
    [saved setEnabled:canForget];
    NSButton *forget = Button(wifi, NSMakeRect(111, 57, 84, ActionHeight), @"Forget…", self, @selector(closeAdvanced:));
    [forget setTag:ForgetNetwork];
    [forget setEnabled:canForget];
  }

  NSView *tcp = AddTab(tabs, @"TCP/IP");
  NSArray *captions = @[@"IP Addresses:", @"Subnet Mask:", @"Router:"];
  NSArray *keys = @[@"ip", @"netmask", @"router"];
  for (NSUInteger i = 0; i < [keys count]; i++) {
    CGFloat y = 98 - 25 * i;
    FormLabel(tcp, 3, y, 111, [captions objectAtIndex:i]);
    FormValue(tcp, NSMakeRect(111, y, 192, 18), [s objectForKey:[keys objectAtIndex:i]]);
  }
  BOOL renew = [[s objectForKey:@"renew"] boolValue];
  NSString *action = nil;
  if (renew) action = @"renew";
  else if ([[s objectForKey:@"manager"] isEqual:@"NetworkManager"]) {
    if (connected) action = @"disconnect";
    else if (!wireless && [[s objectForKey:@"canConnect"] boolValue]) action = @"connect";
  }
  if (action) {
    NSString *title = renew ? @"Renew DHCP Lease" : connected ? @"Disconnect" : @"Connect";
    NSButton *button = Button(tcp, NSMakeRect(111, 12, 141, ActionHeight), title, self, @selector(closeAdvanced:));
    [button setTag:ChangeConnection];
  }
  NSView *dns = AddTab(tabs, @"DNS");
  FormLabel(dns, 3, 98, 111, @"DNS Servers:");
  NSString *servers = [[s objectForKey:@"dns"] stringByReplacingOccurrencesOfString:@", " withString:@"\n"];
  NSTextField *serverList = FormValue(dns, NSMakeRect(111, 10, 192, 106), servers);
  [[serverList cell] setWraps:YES];
  [tabs selectTabViewItemAtIndex:0];
  NSButton *ok = Button(content, NSMakeRect(262, Inset, 78, ActionHeight), @"OK", self, @selector(closeAdvanced:));
  [ok setTag:NSOKButton];
  [ok setKeyEquivalent:@"\r"];
  [advancedPanel center];
  NSInteger result = [NSApp runModalForWindow:advancedPanel];
  NSDictionary *profile = [[[[saved selectedItem] representedObject] retain] autorelease];
  [advancedPanel orderOut:nil];
  [advancedPanel release];
  advancedPanel = nil;

  NSString *interface = [s objectForKey:@"interface"];
  if (result == ChangeConnection && action) {
    [self request:@{@"action":action, @"interface":interface, @"activeConnection":[s objectForKey:@"activeConnection"] ?: @"/"}
         progress:@"Updating connection…"];
  } else if (result == ForgetNetwork && profile) {
    NSInteger choice = NSRunAlertPanel(@"Forget Wi-Fi Network", @"Remove the saved connection for %@?",
                                       @"Cancel", @"Forget", nil, [profile objectForKey:@"name"]);
    if (choice == NSAlertAlternateReturn) {
      [self request:@{@"action":@"forget", @"interface":interface, @"profile":[profile objectForKey:@"profile"],
                      @"uuid":[profile objectForKey:@"uuid"], @"ssid":[profile objectForKey:@"ssid"]}
           progress:@"Removing saved connection…"];
      return;
    }
    [self refresh:nil];
  } else {
    [self refresh:nil];
  }
}

- (void)acceptPassword:(id)sender { [NSApp stopModalWithCode:NSOKButton]; }
- (void)cancelPassword:(id)sender { [NSApp stopModalWithCode:NSCancelButton]; }

- (void)joinNetwork:(id)sender
{
  NSDictionary *ap = [self selectedNetwork];
  if (!ap || working) return;
  NSMutableDictionary *request = [NSMutableDictionary dictionaryWithObjectsAndKeys:
    @"join", @"action", selectedInterface, @"interface", [ap objectForKey:@"key"], @"network", nil];
  if ([[ap objectForKey:@"security"] hasSuffix:@"Personal"] && ![[ap objectForKey:@"profile"] length]) {
    CGFloat width = 306, fieldWidth = width - 2 * Inset, buttonWidth = 76;
    passwordPanel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, width, 112)
      styleMask:NSTitledWindowMask backing:NSBackingStoreBuffered defer:NO];
    [passwordPanel setTitle:@"Join Wi-Fi Network"];
    NSView *content = [passwordPanel contentView];
    NSString *prompt = [NSString stringWithFormat:@"Password for %@", [ap objectForKey:@"name"]];
    NSTextField *caption = Label(content, NSMakeRect(Inset, 81, fieldWidth, 18), prompt, NO);
    [[caption cell] setWraps:YES];
    CGFloat captionHeight = MAX(18, ceil([[caption cell] cellSizeForBounds:NSMakeRect(0, 0, fieldWidth, 64)].height));
    [passwordPanel setContentSize:NSMakeSize(width, 81 + captionHeight + Inset)];
    [caption setFrame:NSMakeRect(Inset, 81, fieldWidth, captionHeight)];
    NSSecureTextField *passwordField = [[[NSSecureTextField alloc] initWithFrame:NSMakeRect(Inset, 50, fieldWidth, ActionHeight)] autorelease];
    [content addSubview:passwordField];
    CGFloat joinX = width - Inset - buttonWidth;
    NSButton *cancel = Button(content, NSMakeRect(joinX - ActionGap - buttonWidth, Inset, buttonWidth, ActionHeight), @"Cancel", self, @selector(cancelPassword:));
    [cancel setKeyEquivalent:@"\033"];
    NSButton *ok = Button(content, NSMakeRect(joinX, Inset, buttonWidth, ActionHeight), @"Join", self, @selector(acceptPassword:));
    [ok setKeyEquivalent:@"\r"];
    [passwordPanel setInitialFirstResponder:passwordField];
    [passwordPanel center];
    NSInteger result = [NSApp runModalForWindow:passwordPanel];
    if (result == NSOKButton) [request setObject:[passwordField stringValue] forKey:@"password"];
    [passwordField setStringValue:@""];
    [passwordPanel orderOut:nil];
    [passwordPanel release];
    passwordPanel = nil;
    if (result != NSOKButton) { [self refresh:nil]; return; }
  }
  [self request:request progress:@"Joining network…"];
}

- (void)dealloc
{
  [NSObject cancelPreviousPerformRequestsWithTarget:self];
  [list setDelegate:nil];
  [list setDataSource:nil];
  [selectedInterface release];
  [services release];
  [ethernetFields release];
  [pane release];
  [icon release];
  [super dealloc];
}
@end
