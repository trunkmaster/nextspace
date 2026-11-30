/* SPDX-License-Identifier: GPL-2.0-or-later */
#import <DesktopKit/NXTIcon.h>
#import <DesktopKit/NXTIconView.h>
#import "WSApplicationsPanel.h"
#import "WSDesktopApplications.h"
#import "WindowManager.h"

@implementation WSApplicationsPanel
- (id)init
{
  if (!(self = [super init])) return nil;

  NSRect frame = NSMakeRect(0, 0, 550, 385);
  _window = [[NSWindow alloc] initWithContentRect:frame
    styleMask:(NSTitledWindowMask | NSClosableWindowMask | NSMiniaturizableWindowMask | NSResizableWindowMask)
    backing:NSBackingStoreBuffered defer:NO];
  [_window setTitle:NSLocalizedString(@"Applications", @"")];
  [_window setReleasedWhenClosed:NO];
  [_window setContentMinSize:NSMakeSize(250, 180)];

  NSScrollView *scroll = [[NSScrollView alloc] initWithFrame:frame];
  [scroll setHasVerticalScroller:YES];
  [_window setContentView:scroll];

  _grid = [[NXTIconView alloc] initWithFrame:[[scroll contentView] bounds]];
  [_grid setSlotSize:NSMakeSize(106, 78)];
  [_grid setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
  [_grid setAllowsMultipleSelection:NO];
  [_grid setSendsDoubleActionOnReturn:YES];
  [_grid setTarget:self];
  [_grid setDoubleAction:@selector(openSelection:)];
  [scroll setDocumentView:_grid];
  [scroll release];

  _launchers = [[NSMapTable strongToStrongObjectsMapTable] retain];
  [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(applicationsChanged:)
    name:WSDesktopApplicationsDidChange object:nil];
  [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(screenParametersChanged:)
    name:NSApplicationDidChangeScreenParametersNotification object:NSApp];
  [_window center];
  [_window setFrameAutosaveName:@"Applications"];
  return self;
}

- (void)dealloc
{
  [[NSNotificationCenter defaultCenter] removeObserver:self];
  [_window close];
  [_window release];
  [_grid release];
  [_launchers release];
  [super dealloc];
}

- (void)fitWindowToScreen
{
  NSScreen *screen = [_window screen] ?: [NSScreen mainScreen];
  NSRect workArea = [screen visibleFrame];
  if (NSIsEmptyRect(workArea)) return;

  NSRect original = [_window frame];
  NSRect frame = original;
  NSSize minimum = [_window minSize];
  frame.size.width = MAX(minimum.width, MIN(NSWidth(frame), NSWidth(workArea)));
  frame.size.height = MAX(minimum.height, MIN(NSHeight(frame), NSHeight(workArea)));
  frame.origin.x = MAX(NSMinX(workArea), MIN(NSMinX(frame), NSMaxX(workArea) - NSWidth(frame)));
  frame.origin.y = MAX(NSMinY(workArea), MIN(NSMinY(frame), NSMaxY(workArea) - NSHeight(frame)));
  if (!NSEqualRects(original, frame)) [_window setFrame:frame display:[_window isVisible]];
}

- (void)screenParametersChanged:(NSNotification *)notification
{
  if ([_window isVisible] && ![_window isMiniaturized]) [self fitWindowToScreen];
}

- (void)show
{
  if (![_window isVisible] || [_window isMiniaturized]) [self fitWindowToScreen];
  if (![_window isVisible]) [self applicationsChanged:nil];
  if ([_window isMiniaturized]) [_window deminiaturize:self];
  [_window makeFirstResponder:_grid];
  [_window makeKeyAndOrderFront:self];
}

- (void)applicationsChanged:(NSNotification *)notification
{
  if (notification && ![_window isVisible]) return;
  NSWorkspace *workspace = [NSWorkspace sharedWorkspace];
  NSMutableSet *bundleNames = [NSMutableSet set];
  NSMutableArray *entries = [NSMutableArray array];
  NSFileManager *files = [NSFileManager defaultManager];

  for (NSString *directory in NSSearchPathForDirectoriesInDomains(NSApplicationDirectory, NSAllDomainsMask, YES)) {
    for (NSString *file in [files contentsOfDirectoryAtPath:directory error:NULL]) {
      if (![[file pathExtension] isEqualToString:@"app"] || [bundleNames containsObject:file]) continue;
      NSString *path = [directory stringByAppendingPathComponent:file];
      NSBundle *bundle = [NSBundle bundleWithPath:path];
      if (![bundle executablePath]) continue;
      [bundleNames addObject:file];
      NSString *name = [bundle objectForInfoDictionaryKey:@"CFBundleDisplayName"] ?:
        [file stringByDeletingPathExtension];
      [entries addObject:@{@"name": name, @"launcher": path}];
    }
  }
  for (WSDesktopApplication *app in WSVisibleDesktopApplications())
    [entries addObject:@{@"name": [app name], @"launcher": app}];

  NSSortDescriptor *byName = [NSSortDescriptor sortDescriptorWithKey:@"name" ascending:YES
    selector:@selector(localizedCaseInsensitiveCompare:)];
  [entries sortUsingDescriptors:@[byName]];
  NSMutableArray *icons = [NSMutableArray arrayWithCapacity:[entries count]];
  [_launchers removeAllObjects];
  for (NSDictionary *entry in entries) {
    id launcher = [entry objectForKey:@"launcher"];
    NSImage *image = [launcher isKindOfClass:[NSString class]] ?
      [workspace iconForFile:launcher] : [launcher image];
    NXTIcon *icon = [[[NXTIcon alloc] initWithFrame:NSMakeRect(0, 0, 48, 48)] autorelease];
    [icon setIconImage:image ?: [NSImage imageNamed:@"NXUnknownApplication"]];
    [icon setLabelString:[entry objectForKey:@"name"]];
    [icon setToolTip:[entry objectForKey:@"name"]];
    [icons addObject:icon];
    [_launchers setObject:launcher forKey:icon];
  }
  [_grid fillWithIcons:icons];
}

- (void)openSelection:(NXTIconView *)sender
{
  NXTIcon *icon = [[sender selectedIcons] anyObject];
  id launcher = icon ? [_launchers objectForKey:icon] : nil;
  if (!launcher) return;

  NSString *error = nil;
  BOOL launched;
  if ([launcher isKindOfClass:[NSString class]]) {
    NSString *executable = [[NSBundle bundleWithPath:launcher] executablePath];
    launched = [WSCurrentWindowManager() activateRunningApplicationAtPath:executable] ||
      [[NSWorkspace sharedWorkspace] launchApplication:launcher];
  } else {
    launched = [launcher launchWithError:&error];
  }
  if (!launched)
    NSRunAlertPanel(NSLocalizedString(@"Could Not Open Application", @""), @"%@",
      NSLocalizedString(@"OK", @""), nil, nil, error ?: [icon labelString]);
}
@end
