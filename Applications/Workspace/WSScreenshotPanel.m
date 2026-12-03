/* Workspace's AppKit screenshot accessories. SPDX-License-Identifier: GPL-2.0-or-later */
#import <AppKit/AppKit.h>
#import <GNUstepGUI/GSDisplayServer.h>
#import "WSScreenshotPanel.h"
#import "nextspace-shell-v1-client-protocol.h"

@interface WSScreenshotOptionsCell : NSPopUpButtonCell
@end
@implementation WSScreenshotOptionsCell
- (NSRect)titleRectForBounds:(NSRect)bounds
{
  NSRect title = [super titleRectForBounds:bounds];
  /* Only the open menu needs a column for checkmarks. */
  title.origin.x = NSMinX(bounds) + 6;
  return title;
}
@end

@interface WSScreenshotOptions : NSPopUpButton
{
  BOOL _openOnMouseUp;
}
- (BOOL)dismissIfOpen;
@end
@implementation WSScreenshotOptions
+ (Class)cellClass { return [WSScreenshotOptionsCell class]; }
- (BOOL)dismissIfOpen
{
  if (![[[self menu] window] isVisible]) return NO;
  [[self cell] dismissPopUp];
  return YES;
}
- (void)showMenu
{
  NSRect anchor = [self bounds];
  NSMenuView *menuView = [[self menu] menuRepresentation];
  [menuView sizeToFit];
  NSWindow *window = [self window];
  NSRect button = [window convertRectToScreen:[self convertRect:anchor toView:nil]];
  NSRect screen = [[window screen] visibleFrame];
  CGFloat above = NSMaxY(screen) - NSMaxY(button), below = NSMinY(button) - NSMinY(screen);
  CGFloat rowHeight = NSHeight([menuView rectOfItemAtIndex:0]);
  CGFloat menuHeight = [self numberOfItems] * rowHeight;
  /* GNUstep aligns a pull-down's first row with the supplied frame. */
  anchor.origin.y += above >= menuHeight + 3 || above >= below
    ? -(menuHeight + 3) : NSHeight(anchor) + 3;
  anchor.size.height = rowHeight;
  [menuView setHighlightedItemIndex:-1];
  [[self cell] attachPopUpWithFrame:anchor inView:self];
}
- (void)mouseDown:(NSEvent *)event
{
  _openOnMouseUp = [self isEnabled] && ![self dismissIfOpen];
}
- (void)mouseUp:(NSEvent *)event
{
  /* Open after the click so the native menu tracks the next gesture. */
  if (_openOnMouseUp && NSMouseInRect([self convertPoint:[event locationInWindow] fromView:nil],
      [self bounds], [self isFlipped])) [self showMenu];
  _openOnMouseUp = NO;
}
- (void)keyDown:(NSEvent *)event
{
  if ([[event characters] isEqualToString:@" "] && [self isEnabled] && ![[[self menu] window] isVisible]) {
    [self showMenu];
    return;
  }
  [super keyDown:event];
}
- (BOOL)performKeyEquivalent:(NSEvent *)event
{
  NSMenuView *menu = [[self menu] menuRepresentation];
  NSString *keys = [event characters];
  if ([[menu window] isVisible] && [keys length] == 1 &&
      !([event modifierFlags] & (NSCommandKeyMask | NSAlternateKeyMask | NSControlKeyMask))) {
    switch ([keys characterAtIndex:0]) {
      case NSUpArrowFunctionKey: case NSDownArrowFunctionKey:
      case NSHomeFunctionKey: case NSEndFunctionKey:
        [menu keyDown:event];
        return YES;
      case ' ': case NSCarriageReturnCharacter: case NSNewlineCharacter: case NSEnterCharacter:
        /* Let the popup commit the choice before the window tries its default button. */
        [super keyDown:event];
        return YES;
    }
  }
  return [super performKeyEquivalent:event];
}
@end

@interface WSScreenshotFeedbackWindow : NSPanel
@end
@implementation WSScreenshotFeedbackWindow
- (BOOL)canBecomeKeyWindow { return NO; }
- (BOOL)canBecomeMainWindow { return NO; }
@end

@interface WSScreenshotThumbnail : NSButton
@property(nonatomic) BOOL showsPlayIndicator;
@end
@implementation WSScreenshotThumbnail
- (void)drawRect:(NSRect)dirty
{
  [super drawRect:dirty];
  if (!self.showsPlayIndicator) return;
  NSRect bounds = [self bounds];
  CGFloat x = NSMidX(bounds), y = NSMidY(bounds);
  CGFloat r = MIN(16, MIN(NSWidth(bounds), NSHeight(bounds)) / 3);
  [[NSColor colorWithCalibratedWhite:0 alpha:0.75] setFill];
  [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(x - r, y - r, 2 * r, 2 * r)] fill];
  NSBezierPath *play = [NSBezierPath bezierPath];
  [play moveToPoint:NSMakePoint(x - r / 4, y - r / 2)];
  [play lineToPoint:NSMakePoint(x + r / 2, y)];
  [play lineToPoint:NSMakePoint(x - r / 4, y + r / 2)];
  [play closePath];
  [[NSColor whiteColor] setFill];
  [play fill];
}
- (void)rightMouseDown:(NSEvent *)event {}
- (void)rightMouseUp:(NSEvent *)event
{
  if (![self menu]) return;
  [[self target] performSelector:@selector(beginScreenshotMenu:) withObject:self];
  [NSMenu popUpContextMenu:[self menu] withEvent:event forView:self];
  [[self target] performSelector:@selector(endScreenshotMenu:) withObject:self];
}
@end

@interface WSScreenshotPanel () <NSWindowDelegate>
{
  WSShellConnection *_connection;
  NSPanel *_palette, *_recording, *_feedback;
  NSButton *_recordButton;
  WSScreenshotThumbnail *_thumbnail;
  WSScreenshotOptions *_options;
  NSMenu *_thumbnailMenu;
  NSViewAnimation *_feedbackAnimation;
  NSFileHandle *_preview;
  NSPoint _previewCorner;
  NSString *_previewMessage;
  uint32_t _paletteSerial, _feedbackSerial, _menuSerial;
  uint32_t _captureTarget;
  NSUInteger _destination, _timer;
}
@end

static NSButton *actionButton(NSView *view, NSRect frame, NSString *title, id target, SEL action)
{
  NSButton *button = [[[NSButton alloc] initWithFrame:frame] autorelease];
  [button setTitle:title];
  [button setTarget:target];
  [button setAction:action];
  [view addSubview:button];
  return button;
}

static NSPanel *newPanel(NSString *title, CGFloat width, id<NSWindowDelegate> delegate)
{
  NSPanel *panel = [[NSPanel alloc] initWithContentRect:NSMakeRect(0, 0, width, 51)
    styleMask:NSTitledWindowMask | NSClosableWindowMask backing:NSBackingStoreBuffered defer:NO];
  [panel setTitle:title];
  [panel setDelegate:delegate];
  [panel setLevel:NSModalPanelWindowLevel];
  [panel setReleasedWhenClosed:NO];
  [panel setHidesOnDeactivate:NO];
  [panel setExcludedFromWindowsMenu:YES];
  return panel;
}

/* The Wayland backend uses the bottom of the logical desktop as AppKit's zero. */
@interface GSDisplayServer (ScreenshotGeometry)
- (NSRect)logicalDesktopBounds;
@end

static CGFloat desktopHeight(void) { return MAX(0, NSMaxY([GSCurrentServer() logicalDesktopBounds])); }

@implementation WSScreenshotPanel
- (instancetype)initWithConnection:(WSShellConnection *)connection
{
  self = [super init];
  if (self) _connection = connection;
  return self;
}
- (void)dealloc
{
  [self cancelPreviewRead];
  [_palette setDelegate:nil];
  [_recording setDelegate:nil];
  [_palette release];
  [_recording release];
  [self stopFeedbackAnimation];
  [_feedback release];
  [_thumbnailMenu release];
  [super dealloc];
}
- (void)hide
{
  [self cancelPreviewRead];
  [_options dismissIfOpen];
  [_palette orderOut:nil];
  [_recording orderOut:nil];
  [self stopFeedbackAnimation];
  [_feedback orderOut:nil];
  _paletteSerial = _feedbackSerial = 0;
}
- (void)refreshChoices
{
  BOOL canRecord = _captureTarget != NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_WINDOW && _destination != 2;
  [_recordButton setEnabled:canRecord];
  [_recordButton setToolTip:canRecord ? nil : @"To record, choose Entire Screen or Selected Area and save to Desktop or Pictures."];
  for (NSMenuItem *item in [[_options menu] itemArray]) {
    SEL action = [item action];
    BOOL checked = (action == @selector(setCaptureTarget:) && [item tag] == _captureTarget) ||
      (action == @selector(setDestination:) && [item tag] == _destination) ||
      (action == @selector(setTimer:) && [item tag] == _timer);
    [item setState:checked ? NSOnState : NSOffState];
  }
}
- (void)addOption:(NSString *)title action:(SEL)action value:(NSInteger)value
{
  NSMenuItem *item = (NSMenuItem *)[[_options menu] addItemWithTitle:title action:action keyEquivalent:@""];
  [item setTag:value];
  [item setTarget:self];
  [item setChangesState:YES];
}
- (void)addHeading:(NSString *)title
{
  [[[_options menu] addItemWithTitle:title action:NULL keyEquivalent:@""] setEnabled:NO];
}
- (void)buildPalette
{
  _palette = newPanel(@"Screen Capture", 386, self);
  NSView *content = [_palette contentView];
  _options = [[[WSScreenshotOptions alloc] initWithFrame:NSMakeRect(11, 11, 72, 29) pullsDown:YES] autorelease];
  NSPopUpButtonCell *cell = [_options cell];
  [cell setAltersStateOfSelectedItem:NO];
  [cell setUsesItemFromMenu:NO];
  [cell setTitle:@"Options"];
  [[_options menu] setAutoenablesItems:NO];
  [content addSubview:_options];
  [self addHeading:@"Capture"];
  [self addOption:@"Entire Screen" action:@selector(setCaptureTarget:) value:NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_SCREEN];
  [self addOption:@"Window" action:@selector(setCaptureTarget:) value:NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_WINDOW];
  [self addOption:@"Selected Area" action:@selector(setCaptureTarget:) value:NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_AREA];
  [self addHeading:@"Save to"];
  [self addOption:@"Desktop" action:@selector(setDestination:) value:0];
  [self addOption:@"Pictures" action:@selector(setDestination:) value:1];
  [self addOption:@"Clipboard" action:@selector(setDestination:) value:2];
  [self addHeading:@"Timer"];
  [self addOption:@"None" action:@selector(setTimer:) value:0];
  [self addOption:@"5 Seconds" action:@selector(setTimer:) value:5];
  [self addOption:@"10 Seconds" action:@selector(setTimer:) value:10];
  NSButton *photo = actionButton(content, NSMakeRect(91, 11, 144, 29), @"Take Screenshot", self, @selector(capture:));
  [photo setImage:[NSImage imageNamed:@"TakeScreenshot"]];
  [photo setImagePosition:NSImageLeft];
  [_palette setDefaultButtonCell:[photo cell]];
  _recordButton = actionButton(content, NSMakeRect(243, 11, 132, 29), @"Record Screen", self, @selector(capture:));
  [_recordButton setImage:[NSImage imageNamed:@"RecordScreen"]];
  [_recordButton setImagePosition:NSImageLeft];
  [_palette recalculateKeyViewLoop];
  [_palette setInitialFirstResponder:photo];
}
- (void)buildFeedback
{
  _feedback = [[WSScreenshotFeedbackWindow alloc] initWithContentRect:NSMakeRect(0, 0, 180, 38)
    styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO];
  [_feedback setLevel:NSModalPanelWindowLevel];
  [_feedback setHidesOnDeactivate:NO];
  [_feedback setExcludedFromWindowsMenu:YES];
  [_feedback setReleasedWhenClosed:NO];
  _thumbnail = [[[WSScreenshotThumbnail alloc] initWithFrame:[[_feedback contentView] bounds]] autorelease];
  [(NSButtonCell *)[_thumbnail cell] setImageScaling:NSImageScaleProportionallyUpOrDown];
  [_thumbnail setTarget:self];
  [_thumbnail setAction:@selector(openThumbnail:)];
  [_thumbnail setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
  [[_feedback contentView] addSubview:_thumbnail];
  _thumbnailMenu = [[NSMenu alloc] initWithTitle:@"Screenshot"];
  [[_thumbnailMenu addItemWithTitle:@"Save to Clipboard" action:@selector(copyThumbnail:) keyEquivalent:@""]
    setTarget:self];
}
- (void)showPalette:(uint32_t)serial action:(uint32_t)action workArea:(NSRect)area
        destination:(NSUInteger)destination timer:(NSUInteger)timer
{
  _paletteSerial = serial;
  if (!serial) {
    [_options dismissIfOpen];
    [_palette orderOut:nil];
    [_recording orderOut:nil];
    return;
  }
  if (action == NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_STOP) {
    if (!_recording) {
      _recording = newPanel(@"Screen Recording", 153, self);
      actionButton([_recording contentView], NSMakeRect(11, 11, 131, 29),
        @"Stop Recording", self, @selector(stopRecording:));
    }
    [_recording setFrameTopLeftPoint:NSMakePoint(MAX(NSMinX(area), NSMaxX(area) - NSWidth([_recording frame]) - 12),
      desktopHeight() - NSMinY(area) - 8)];
    [_recording orderFrontRegardless];
    [_connection identifyScreenshotWindow:[_recording windowNumber] serial:serial];
    return;
  }
  _destination = destination;
  _timer = timer;
  if (!_palette) {
    [self buildPalette];
    if (action <= NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_AREA) _captureTarget = action;
    else if (action == NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_RECORD_AREA)
      _captureTarget = NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_AREA;
  }
  [self refreshChoices];
  NSRect frame = [_palette frame];
  CGFloat x = NSMidX(area) - NSWidth(frame) / 2;
  CGFloat y = NSMaxY(area) - NSHeight(frame) - 24;
  [_palette setFrameTopLeftPoint:NSMakePoint(MAX(NSMinX(area), x), desktopHeight() - y)];
  [_palette makeFirstResponder:[_palette initialFirstResponder]];
  [_palette makeKeyAndOrderFront:nil];
  [_connection identifyScreenshotWindow:[_palette windowNumber] serial:serial];
}
- (void)stopFeedbackAnimation
{
  [_feedbackAnimation setDelegate:nil];
  if ([_feedbackAnimation isAnimating]) [_feedbackAnimation stopAnimation];
  [_feedbackAnimation release];
  _feedbackAnimation = nil;
}
- (void)animateFeedback:(NSRect)frame appearing:(BOOL)appearing
{
  NSRect small = NSMakeRect(NSMaxX(frame) - 20, NSMinY(frame), 20, MAX(4, round(NSHeight(frame) * 20 / NSWidth(frame))));
  NSRect start = appearing ? small : [_feedback frame];
  NSRect end = appearing ? frame : small;
  [_feedback setFrame:start display:NO];
  if (appearing) [_feedback orderFrontRegardless];
  _feedbackAnimation = [[NSViewAnimation alloc] initWithViewAnimations:@[@{
    NSViewAnimationTargetKey: _feedback, NSViewAnimationStartFrameKey: [NSValue valueWithRect:start],
    NSViewAnimationEndFrameKey: [NSValue valueWithRect:end]}]];
  [_feedbackAnimation setDuration:0.18];
  [_feedbackAnimation setAnimationCurve:appearing ? NSAnimationEaseOut : NSAnimationEaseIn];
  [_feedbackAnimation setDelegate:self];
  [_feedbackAnimation startAnimation];
}
- (void)animationDidEnd:(NSAnimation *)animation
{
  if (animation == _feedbackAnimation && !_feedbackSerial) [_feedback orderOut:nil];
}
- (void)cancelPreviewRead
{
  if (!_preview) return;
  [[NSNotificationCenter defaultCenter] removeObserver:self
    name:NSFileHandleReadToEndOfFileCompletionNotification object:_preview];
  [_preview closeFile];
  [_preview release];
  _preview = nil;
  [_previewMessage release];
  _previewMessage = nil;
}
- (void)displayFeedbackAt:(NSPoint)corner image:(NSData *)data message:(NSString *)message
{
  if (!_feedback) [self buildFeedback];
  NSImage *image = data ? [[[NSImage alloc] initWithData:data] autorelease] : nil;
  BOOL movie = image && [message length];
  [_thumbnail setShowsPlayIndicator:movie];
  [_feedback setTitle:movie ? @"Recording Preview" : @"Screenshot Preview"];
  [_thumbnail setToolTip:movie ? @"Play recording" : nil];
  NSSize size = [image size];
  CGFloat height = size.width > 0 ? MIN(132, MAX(46, 8 + 172 * size.height / size.width)) : 38;
  [_thumbnail setImage:image];
  [_thumbnail setImagePosition:image ? NSImageOnly : NSNoImage];
  [_thumbnail setTitle:message];
  [_thumbnail setMenu:image && !movie ? _thumbnailMenu : nil];
  NSRect frame = NSMakeRect(corner.x - 194, desktopHeight() - corner.y + 14, 180, height);
  if (image) [self animateFeedback:frame appearing:YES];
  else {
    [_feedback setFrame:frame display:NO];
    [_feedback orderFrontRegardless];
  }
  [_connection identifyScreenshotWindow:[_feedback windowNumber] serial:_feedbackSerial];
}
- (void)previewReady:(NSNotification *)notification
{
  if ([notification object] != _preview) return;
  [self displayFeedbackAt:_previewCorner image:[[notification userInfo] objectForKey:NSFileHandleNotificationDataItem]
    message:_previewMessage];
  [self cancelPreviewRead];
}
- (void)showFeedback:(uint32_t)serial corner:(NSPoint)corner preview:(NSFileHandle *)preview message:(NSString *)message
{
  [self cancelPreviewRead];
  [self stopFeedbackAnimation];
  _feedbackSerial = serial;
  if (!serial) {
    if ([_feedback isVisible] && [_thumbnail image]) [self animateFeedback:[_feedback frame] appearing:NO];
    else [_feedback orderOut:nil];
  } else if (preview) {
    [_feedback orderOut:nil];
    _preview = [preview retain];
    _previewCorner = corner;
    _previewMessage = [message copy];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(previewReady:)
      name:NSFileHandleReadToEndOfFileCompletionNotification object:preview];
    [preview readToEndOfFileInBackgroundAndNotify];
  } else {
    [self displayFeedbackAt:corner image:nil message:message];
  }
}
- (void)setCaptureTarget:(NSMenuItem *)sender
{
  _captureTarget = [sender tag];
  [self refreshChoices];
}
- (void)windowDidResignKey:(NSNotification *)notification { [_options dismissIfOpen]; }
- (void)setDestination:(NSMenuItem *)sender
{
  _destination = [sender tag];
  [_connection screenshotCommand:NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_DESTINATION value:_destination serial:_paletteSerial];
  [self refreshChoices];
}
- (void)setTimer:(NSMenuItem *)sender
{
  _timer = [sender tag];
  [_connection screenshotCommand:NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_TIMER value:_timer serial:_paletteSerial];
  [self refreshChoices];
}
- (void)capture:(id)sender
{
  [_options dismissIfOpen];
  uint32_t action = _captureTarget;
  uint32_t value = ([[NSApp currentEvent] modifierFlags] & NSControlKeyMask) != 0;
  if (sender == _recordButton) {
    action = _captureTarget == NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_AREA ?
      NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_RECORD_AREA : NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_RECORD_SCREEN;
    value = _destination == 1 ? NEXTSPACE_SHELL_V1_RECORDING_FOLDER_PICTURES : NEXTSPACE_SHELL_V1_RECORDING_FOLDER_DESKTOP;
  }
  [_connection screenshotCommand:action value:value serial:_paletteSerial];
  [_palette orderOut:nil];
}
- (void)stopRecording:(id)sender
{
  [_connection screenshotCommand:NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_STOP value:0 serial:_paletteSerial];
}
- (BOOL)windowShouldClose:(id)sender
{
  if (sender == _recording) [self stopRecording:sender];
  else [_connection screenshotCommand:NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_CANCEL value:0 serial:_paletteSerial];
  return NO;
}
- (void)openThumbnail:(id)sender
{
  [_connection screenshotCommand:NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_OPEN_THUMBNAIL value:0 serial:_feedbackSerial];
}
- (void)copyThumbnail:(id)sender
{
  [_connection screenshotCommand:NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_COPY_THUMBNAIL value:0 serial:_menuSerial];
}
- (void)beginScreenshotMenu:(id)sender
{
  _menuSerial = _feedbackSerial;
  [_connection screenshotCommand:NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_TRACK_THUMBNAIL_MENU value:1 serial:_menuSerial];
}
- (void)endScreenshotMenu:(id)sender
{
  [_connection screenshotCommand:NEXTSPACE_SHELL_V1_SCREENSHOT_ACTION_TRACK_THUMBNAIL_MENU value:0 serial:_menuSerial];
  _menuSerial = 0;
}
@end
