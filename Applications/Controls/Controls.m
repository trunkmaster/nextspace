#import <AppKit/AppKit.h>
#import <GNUstepGUI/GSDisplayServer.h>
#import <X11/Xlib.h>
#import <X11/Xatom.h>
#include <time.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

@interface NSControl (ControlsAccessibility)
- (void)setAccessibilityLabel:(NSString *)label;
@end

static BOOL autolaunched;

static NSImage *iconImage(NSString *name)
{
  NSString *path = [[NSBundle mainBundle] pathForResource:name ofType:@"png"];
  return [[[NSImage alloc] initWithContentsOfFile:path] autorelease];
}

static NSString *runCommand(id command, NSString *value)
{
  if (![command isKindOfClass:[NSArray class]] || ![command count]) return nil;
  for (id part in command)
    if (![part isKindOfClass:[NSString class]]) return nil;
  if (![[command objectAtIndex:0] isAbsolutePath]) return nil;
  NSMutableArray *args = [NSMutableArray arrayWithObjects:@"-k", @"1", @"1", nil];
  for (NSString *part in command)
    [args addObject:[part stringByReplacingOccurrencesOfString:@"%value%" withString:value ?: @""]];

  // An already-unlinked file keeps output private and cannot fill a pipe.
  char path[] = "/tmp/Controls.XXXXXX";
  int fd = mkstemp(path);
  if (fd < 0) return nil;
  unlink(path);
  NSFileHandle *output = [[NSFileHandle alloc] initWithFileDescriptor:fd closeOnDealloc:YES];
  NSFileHandle *null = [NSFileHandle fileHandleWithNullDevice];
  NSTask *task = [NSTask new];
  NSString *result = nil;
  @try {
    [task setLaunchPath:@"/bin/timeout"];
    [task setArguments:args];
    [task setStandardInput:null];
    [task setStandardError:null];
    [task setStandardOutput:output];
    [task launch];
    [task waitUntilExit];
    if ([task terminationStatus] == 0) {
      [output seekToFileOffset:0];
      NSData *data = [output readDataOfLength:4096];
      result = [[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding] autorelease];
    }
  } @catch (NSException *error) {
    NSLog(@"Controls: %@", [error reason]);
  }
  [task release];
  [output release];
  return result;
}

@interface ControlSlider : NSSlider
{
  BOOL tracking;
}
- (BOOL)isTracking;
@end
@implementation ControlSlider
- (BOOL)isTracking { return tracking; }
- (void)mouseDown:(NSEvent *)event
{
  tracking = YES;
  [super mouseDown:event];
  tracking = NO;
  if ([self isEnabled]) [self sendAction:[self action] to:[self target]];
}
@end

@interface Controls : NSObject <RunLoopEvents>
{
  NSPanel *panel;
  ControlSlider *sliders[2];
  NSTextField *readouts[2];
  NSButton *muteButton;
  NSDictionary *settings;
  double lastWrite[2];
  NSInteger lastValue[2];
  Display *actionDisplay;
  Window actionWindow;
  Atom actionAtom;
}
- (void)show:(id)sender;
- (void)change:(ControlSlider *)sender;
- (void)mute:(id)sender;
@end

@implementation Controls
- (NSTextField *)label:(NSString *)text frame:(NSRect)frame
{
  NSTextField *label = [[[NSTextField alloc] initWithFrame:frame] autorelease];
  [label setEditable:NO];
  [label setSelectable:NO];
  [label setBezeled:NO];
  [label setDrawsBackground:NO];
  [label setStringValue:text];
  [[panel contentView] addSubview:label];
  return label;
}
- (void)addIcon:(NSString *)name tooltip:(NSString *)tooltip at:(NSPoint)origin
{
  NSImageView *view = [[[NSImageView alloc] initWithFrame:
    NSMakeRect(origin.x, origin.y, 25, 26)] autorelease];
  [view setImage:iconImage(name)];
  [view setImageScaling:NSImageScaleNone];
  [view setToolTip:tooltip];
  [[panel contentView] addSubview:view];
}
- (void)buildPanel
{
  panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0,0,350,146)
    styleMask:NSTitledWindowMask|NSClosableWindowMask backing:NSBackingStoreBuffered defer:NO];
  [panel setTitle:@"Brightness & Volume"];
  [panel setReleasedWhenClosed:NO];
  [panel setDelegate:(id)self];
  for (NSInteger row = 0; row < 2; row++) {
    CGFloat y = 80 - row * 66;
    NSString *name = row == 0 ? @"Brightness" : @"Volume";
    [self label:name frame:NSMakeRect(14,y+30,134,20)];
    readouts[row] = [self label:@"" frame:NSMakeRect(155,y+30,180,20)];
    [readouts[row] setAlignment:NSRightTextAlignment];
    ControlSlider *slider = [[[ControlSlider alloc] initWithFrame:NSMakeRect(58,y,234,26)] autorelease];
    [slider setTag:row];
    [slider setMaxValue:100];
    [slider setContinuous:YES];
    [slider setToolTip:name];
    if ([slider respondsToSelector:@selector(setAccessibilityLabel:)])
      [slider setAccessibilityLabel:name];
    [slider setTarget:self];
    [slider setAction:@selector(change:)];
    [[panel contentView] addSubview:slider];
    sliders[row] = slider;
    [self addIcon:row == 0 ? @"Bright" : @"Loud"
          tooltip:row == 0 ? @"Brighter" : @"Louder" at:NSMakePoint(301,y)];
  }
  [self addIcon:@"Dim" tooltip:@"Dimmer" at:NSMakePoint(20,80)];
  muteButton = [[[NSButton alloc] initWithFrame:NSMakeRect(12,13,40,30)] autorelease];
  [muteButton setImage:iconImage(@"Quiet")];
  [muteButton setImagePosition:NSImageOnly];
  [muteButton setTarget:self];
  [muteButton setAction:@selector(mute:)];
  [[panel contentView] addSubview:muteButton];
  [sliders[0] setNextKeyView:sliders[1]];
  [sliders[1] setNextKeyView:muteButton];
  [muteButton setNextKeyView:sliders[0]];
  [panel setInitialFirstResponder:sliders[0]];
}
- (void)readRow:(NSInteger)row
{
  NSString *key = row == 0 ? @"BrightnessRead" : @"VolumeRead";
  NSString *output = runCommand([settings objectForKey:key], nil);
  NSInteger percent = -1;
  BOOL muted = NO;
  if (row == 0 && output) {
    NSScanner *scanner = [NSScanner scannerWithString:output];
    NSInteger brightness;
    if ([scanner scanInteger:&brightness] && [scanner isAtEnd]) percent = brightness;
  }
  if (row == 1 && output) {
    BOOL hasMute = NO;
    for (NSString *line in [output componentsSeparatedByCharactersInSet:[NSCharacterSet newlineCharacterSet]]) {
      if ([line hasPrefix:@"vol.volume="]) {
        NSScanner *scanner = [NSScanner scannerWithString:[line substringFromIndex:11]];
        double left, right;
        if ([scanner scanDouble:&left] && [scanner scanString:@":" intoString:NULL] &&
            [scanner scanDouble:&right] && [scanner isAtEnd] &&
            left >= 0 && left <= 1 && right >= 0 && right <= 1)
          percent = lround((left + right) * 50);
      }
      if ([line isEqualToString:@"vol.mute=on"] || [line isEqualToString:@"vol.mute=off"]) {
        hasMute = YES;
        muted = [line isEqualToString:@"vol.mute=on"];
      }
    }
    if (!hasMute) percent = -1;
  }
  BOOL available = percent >= 0 && percent <= 100;
  [sliders[row] setEnabled:available];
  if (available) [sliders[row] setIntegerValue:percent];
  lastValue[row] = available ? percent : -1;
  [readouts[row] setStringValue:available ?
    [NSString stringWithFormat:@"%ld%%%@", (long)percent, muted ? @" · Muted" : @""] : @"Unavailable"];
  if (row == 1) {
    [muteButton setEnabled:available];
    [muteButton setImage:iconImage(muted ? @"Muted" : @"Quiet")];
    NSString *action = muted ? @"Unmute" : @"Mute";
    [muteButton setToolTip:action];
    if ([muteButton respondsToSelector:@selector(setAccessibilityLabel:)])
      [muteButton setAccessibilityLabel:action];
  }
}
- (void)change:(ControlSlider *)sender
{
  NSInteger row = [sender tag];
  struct timespec tick;
  clock_gettime(CLOCK_MONOTONIC, &tick);
  double now = tick.tv_sec + tick.tv_nsec / 1e9;
  BOOL tracking = [sender isTracking];
  if (tracking && now - lastWrite[row] < 0.15) return;
  NSInteger value = [sender integerValue];
  if (row == 0) {
    id configured = [settings objectForKey:@"MinimumBrightness"];
    NSInteger floor = [configured respondsToSelector:@selector(integerValue)] ? [configured integerValue] : 5;
    value = MAX(value, floor >= 1 && floor <= 100 ? floor : 5);
  }
  BOOL ok = YES;
  if (value != lastValue[row]) {
    NSString *key = row == 0 ? @"BrightnessSet" : @"VolumeSet";
    lastWrite[row] = now;
    ok = runCommand([settings objectForKey:key],
      [NSString stringWithFormat:@"%ld", (long)value]) != nil;
    if (ok) lastValue[row] = value;
  }
  if (!tracking || !ok) [self readRow:row];
  if (!ok) [readouts[row] setStringValue:@"Change failed"];
}
- (void)mute:(id)sender
{
  BOOL ok = runCommand([settings objectForKey:@"MuteToggle"], nil) != nil;
  [self readRow:1];
  if (!ok) [readouts[1] setStringValue:@"Mute change failed"];
}
- (void)show:(id)sender
{
  if (!panel) [self buildPanel];
  NSString *path = [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Preferences/ControlsWidget.plist"];
  NSDictionary *defaults = [NSDictionary dictionaryWithContentsOfFile:
    [[NSBundle mainBundle] pathForResource:@"ControlsWidget" ofType:@"plist"]];
  NSMutableDictionary *merged = [NSMutableDictionary dictionaryWithDictionary:defaults ?: @{}];
  if ([[NSFileManager defaultManager] fileExistsAtPath:path]) {
    NSDictionary *user = [NSDictionary dictionaryWithContentsOfFile:path];
    if (user) [merged addEntriesFromDictionary:user];
    else [merged removeAllObjects];
  }
  [settings release];
  settings = [merged copy];
  // Display an existing level below the floor accurately. Only writes are clamped.
  [self readRow:0];
  [self readRow:1];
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
}
- (void)windowWillClose:(NSNotification *)note { [NSApp hide:nil]; }
- (BOOL)applicationShouldHandleReopen:(NSApplication *)app hasVisibleWindows:(BOOL)visible
{
  [self show:nil];
  return NO;
}
- (void)applicationDidFinishLaunching:(NSNotification *)note
{
  NSButton *icon = [[[NSButton alloc] initWithFrame:NSMakeRect(0,0,64,64)] autorelease];
  [icon setImage:[NSImage imageNamed:@"Controls.tiff"]];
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
- (void)dealloc
{
  if (actionDisplay) {
    [[NSRunLoop currentRunLoop] removeEvent:(void *)(intptr_t)ConnectionNumber(actionDisplay)
      type:ET_RDESC forMode:NSDefaultRunLoopMode all:YES];
    XCloseDisplay(actionDisplay);
  }
  [panel release];
  [settings release];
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
  Controls *controller = [Controls new];
  [NSApp setDelegate:controller];
  NSMenu *menu = [[NSMenu alloc] initWithTitle:@"Controls"];
  [[menu addItemWithTitle:@"Brightness & Volume…" action:@selector(show:) keyEquivalent:@"b"] setTarget:controller];
  [menu addItemWithTitle:@"Quit" action:@selector(terminate:) keyEquivalent:@"q"];
  [NSApp setMainMenu:menu];
  [menu release];
  [NSApp run];
  [NSApp setDelegate:nil];
  [controller release];
  [pool drain];
  return 0;
}
