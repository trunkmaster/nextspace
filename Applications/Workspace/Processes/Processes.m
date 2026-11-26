/* -*- mode: objc -*- */
//
// Project: Workspace
//
// Copyright (C) 2018 Sergii Stoian
//
// This application is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public
// License as published by the Free Software Foundation; either
// version 2 of the License, or (at your option) any later version.
//
// This application is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
// Library General Public License for more details.
//
// You should have received a copy of the GNU General Public
// License along with this library; if not, write to the Free
// Software Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA 02111 USA.
//

#import <sys/types.h>
#include "Foundation/NSValue.h"
#import <signal.h>

#import <DesktopKit/NXTAlert.h>
#import <DesktopKit/Utilities.h>

#import <Processes/ProcessManager.h>
#import <Operations/BGOperation.h>
#import "BGProcess.h"
#import "Processes.h"

#if NEXTSPACE_BUILD_WAYLAND
#import "WSDesktopApplications.h"

static WSDesktopApplication *desktopApplication(NSDictionary *process)
{
  if (![process[@"NSApplicationUsesDistributedObjects"] isEqual:@NO]) return nil;
  return WSDesktopApplicationForWindowID(process[@"NSApplicationName"]);
}
#endif

@implementation Processes

static Processes *shared = nil;

+ shared
{
  if (shared == nil) {
    shared = [self new];
  }
  return shared;
}

- initWithManager:(ProcessManager *)procman
{
  // Only one instance of Processes must exist.
  if (shared != nil)
    return shared;

  self = [super init];
  shared = self;

  ASSIGN(manager, procman);
  displayedFop = -1;

  if ([NSBundle loadNibNamed:@"Processes" owner:self] == NO) {
    NSLog(@"Processes: failed to load NIB");
    return nil;
  }

  [[NSNotificationCenter defaultCenter] addObserver:self
                                           selector:@selector(listDidChangeSelection:)
                                               name:NSTableViewSelectionDidChangeNotification
                                             object:nil];

  [[NSNotificationCenter defaultCenter] addObserver:self
                                           selector:@selector(operationDidChangeState:)
                                               name:WMOperationDidChangeStateNotification
                                             object:nil];

  return self;
}

- (void)awakeFromNib
{
  [procWindow setDelegate:self];
  [procPopup setRefusesFirstResponder:YES];

  // Applications
  RETAIN(appBox);
  [appBox removeFromSuperview];
  DESTROY(appBogusWindow);

  [appList setHeaderView:nil];
  [appList setCornerView:nil];
  [appList setDoubleAction:@selector(activateApp:)];

  // Gorm embeds the old bitmap; load the resource's backing representations.
  NSImage *killImage = [[[NSImage alloc] initWithContentsOfFile:
      [[NSBundle mainBundle] pathForImageResource:@"Kill"]] autorelease];
  if (killImage) {
    [appKillBtn setImage:killImage];
    if ([appKillBtn alternateImage]) [appKillBtn setAlternateImage:killImage];
  }
  [appKillBtn setEnabled:NO];

  // Background processes
  RETAIN(backBox);
  [backBox removeFromSuperview];
  RETAIN(backNoFopLabel);
  [backNoFopLabel removeFromSuperview];
  [backFopBox setContentView:backNoFopLabel];
  DESTROY(backBogusWindow);

  [backList setHeaderView:nil];
  [backList setCornerView:nil];

  // Set active view to 'Applications'
  [procBox setContentView:appBox];
  [appList reloadData];
  [self showApp:nil];

  [procWindow setFrameAutosaveName:@"Processes"];
  // Wait for changes to take effect: avoid flickering of
  // window on creation.
  // [[NSRunLoop currentRunLoop]
  //       runMode:NSDefaultRunLoopMode
  //    beforeDate:[NSDate dateWithTimeIntervalSinceNow:.5]];
}

- (void)dealloc
{
  NSDebugLLog(@"Memory", @"Processes: dealloc");

  [[NSNotificationCenter defaultCenter] removeObserver:self];

  [manager release];

  if (procWindow && [procWindow isVisible]) {
    [procWindow close];
  }
  [procWindow release];

  shared = nil;

  [super dealloc];
}

- (NSWindow *)window
{
  return procWindow;
}

- (void)show
{
  [procWindow makeKeyAndOrderFront:nil];
}

- (void)setView:(id)sender
{
  if ([sender isKindOfClass:[BGOperation class]]) {
    [procPopup selectItemAtIndex:1];
  }

  switch ([procPopup indexOfSelectedItem]) {
    case 0:
      [procBox setContentView:appBox];
      [procWindow makeFirstResponder:appList];
      break;
    case 1:
      [procBox setContentView:backBox];
      [self showOperation:sender];
      [self windowDidResize:nil];  // adjust table columns
      [procWindow makeFirstResponder:backList];
      break;
  }
}

// NSTable delegate
- (NSInteger)numberOfRowsInTableView:(NSTableView *)aTableView
{
  if (aTableView == appList) {
    return [[manager applications] count];
  } else {
    return [[manager operations] count];
  }
}

- (id)tableView:(NSTableView *)aTableView
    objectValueForTableColumn:(NSTableColumn *)aTableColumn
                          row:(NSInteger)rowIndex
{
  NSString *identifier = [aTableColumn identifier];

  //  NSDebugLLog(@"Processes", @"tableView:objectValueForTableColumn:%@row:%i",
  //  identifier, rowIndex);

  if (aTableView == appList) {
    NSDictionary *app = [[manager applications] objectAtIndex:rowIndex];

    if ([identifier isEqualToString:@"AppName"]) {
#if NEXTSPACE_BUILD_WAYLAND
      NSString *displayName = [desktopApplication(app) name];
      if (displayName) return displayName;
#endif
      return [app objectForKey:@"NSApplicationName"];
    } else {
      if ([app objectForKey:@"StartingUp"] == nil) {
        return _(@"Running");
      } else {
        return _(@"Starting up");
      }
    }
  } else {
    NSArray *opList = [manager operations];
    BGOperation *bgop;

    if ([opList count] <= 0) {
      return nil;
    }

    bgop = [opList objectAtIndex:rowIndex];

    if ([identifier isEqualToString:@"OperationName"]) {
      return NXTShortenString([bgop titleString], [aTableColumn width] - 4,
                              [[aTableColumn dataCell] font], NXPathElement, NXTDotsAtLeft);
    } else if ([identifier isEqualToString:@"OperationState"]) {
      return [bgop stateString];
    } else {
      return [[bgop userInterface] miniIcon];
    }
  }
}

- (void)windowDidResize:(NSNotification *)aNotification
{
  NSTableColumn *tCol;
  NSRect rect;

  [backList sizeLastColumnToFit];

  rect = [backList frame];

  tCol = [backList tableColumnWithIdentifier:@"OperationState"];
  [[tCol dataCell] setAlignment:NSRightTextAlignment];
  [tCol setWidth:(rect.size.width - 21) * 0.2];

  tCol = [backList tableColumnWithIdentifier:@"OperationName"];
  [tCol setWidth:(rect.size.width - 21) * 0.8];
}

- (void)listDidChangeSelection:(NSNotification *)aNotification
{
  id sender = [aNotification object];

  if (sender == appList) {
    [self showApp:appList];
  } else if (sender == backList) {
    [self showOperation:backList];
  }
}

@end

@implementation Processes (Applications)

// 'Kill' button clicked
- (void)kill:(id)sender
{
  NSDictionary *appInfo;

  appInfo = [[manager applications] objectAtIndex:[appList selectedRow]];
  if (NXTRunAlertPanel(_(@"Kill application"), _(@"Really kill application %@?"), _(@"Cancel"),
                       _(@"Kill"), nil,
                       [appInfo objectForKey:@"NSApplicationName"]) != NSAlertDefaultReturn) {
    [manager sendSignal:SIGKILL toApplication:appInfo];
  }

  if (appList != nil) {
    [appList reloadData];
    [self showApp:nil];
  }
}

// Called when application in list clicked
- (void)showApp:(id)sender
{
  NSDictionary *appInfo;
  NSImage *icon;
  NSString *name, *path;
  NSOrderedSet *pid;
  NSWorkspace *ws = [NSWorkspace sharedWorkspace];

  if ([appList selectedRow] < 0)
    return;

  appInfo = [[manager applications] objectAtIndex:[appList selectedRow]];

  // Name
  name = appInfo[@"NSApplicationName"];
#if NEXTSPACE_BUILD_WAYLAND
  WSDesktopApplication *desktop = desktopApplication(appInfo);
  [appName setStringValue:[desktop name] ?: name];
#else
  [appName setStringValue:name];
#endif

  // Status: and Path:
  if ([appInfo objectForKey:@"StartingUp"] != nil) {
    [appStatus setStringValue:_(@"Starting up")];
    path = [ws fullPathForApplication:appInfo[@"NSApplicationName"]];
  } else {
    [appStatus setStringValue:_(@"Running")];
    path = appInfo[@"NSApplicationPath"];
  }
  [appPath setStringValue:path];

  // Process ID:
  pid = appInfo[@"NSApplicationProcessIdentifier"];
  [appPID setStringValue:[[pid array] componentsJoinedByString:@", "]];

  // Icon
  icon = appInfo[@"NSApplicationIcon"];
#if NEXTSPACE_BUILD_WAYLAND
  if (!icon) icon = [desktop image];
#endif
  // NSDebugLLog(@"Processes", @"showApp: icon class name: %@ [%@]", [icon className], icon);
  if ([name isEqualToString:@"Workspace"]) {
    [appIcon setImage:[NSApp applicationIconImage]];
  } else if (icon && [icon isKindOfClass:[NSImage class]]) {
    [appIcon setImage:(NSImage *)icon];
  } else if ([pid containsObject:[NSNumber numberWithInt:-1]] ||
             [appInfo[@"IsXWindowApplication"] isEqualToString:@"YES"]) {
    [appIcon setImage:[NSImage imageNamed:@"XWindow"]];
  } else {
    [appIcon setImage:[ws iconForFile:path]];
  }

  // Apps with empty "" or unknown "-1" PIDs should not be added?
  // We can't manage them.
  if ([pid containsObject:[NSNumber numberWithInt:-1]] || [pid containsObject:@""] ||
      [name isEqualToString:@"Workspace"]) {
    [appKillBtn setEnabled:NO];
    [appKillBtn setTransparent:YES];
    [appKillBtn setHidden:YES];
  } else {
    [appKillBtn setEnabled:YES];
    [appKillBtn setTransparent:NO];
    [appKillBtn setHidden:NO];
  }

  [procPopup selectItemAtIndex:0];
  [self setView:procPopup];

  // [self show];
}

// Called when application in list double clicked
- (void)activateApp:sender
{
  int clickedRow;
  NSDictionary *appInfo;

  clickedRow = [sender clickedRow];

  if (clickedRow < 0) {
    return;
  }

  appInfo = [[manager applications] objectAtIndex:clickedRow];
  if ([appInfo objectForKey:@"StartingUp"] != nil) {
    NXTRunAlertPanel(_(@"The application is still starting up"),
                     _(@"An application that is starting up cannot be activated"), nil, nil, nil);
  } else {
    NSString *app;
    id otherApp;

    app = [appInfo objectForKey:@"NSApplicationName"];
    if ([app isEqualToString:@"Workspace"]) {
      return;
    }
    otherApp = [NSConnection rootProxyForConnectionWithRegisteredName:app host:nil];
    if (otherApp == nil) {
      NXTRunAlertPanel(_(@"Couldn't contact app"), _(@"Couldn't contact application %@."), nil, nil,
                       nil, app);
    } else {
      [otherApp activateIgnoringOtherApps:NO];
      [NSApp deactivate];
    }
  }
}

- (void)updateAppList
{
  if (appList != nil) {
    [appList reloadData];
    [self showApp:self];
  }
}

@end

@implementation Processes (Background)

- (void)operationDidChangeState:(NSNotification *)notif
{
  BGOperation *op = [notif object];

  if ([op state] == OperationAlert) {
    [self setView:op];
    [self show];
  } else {
    [self showOperation:backList];
  }
}

- (void)showOperation:(id)sender
{
  int idx = -1;
  BGOperation *bgop = nil;
  NSArray *opList = [manager operations];

  [backList reloadData];

  if ([opList count] > 0) {
    if ([sender isKindOfClass:[BGOperation class]]) {
      idx = [opList indexOfObjectIdenticalTo:sender];
    } else if ((idx = [backList selectedRow]) < 0) {  // none of operation was selected
      idx = 0;
    }

    bgop = [opList objectAtIndex:idx];

    // NSDebugLLog(@"Processes", @"[Processes showOperation:%@] row #%i selected", [sender className],
    //             idx);

    [backList selectRow:idx byExtendingSelection:NO];

    [backFopBox setContentView:[[bgop userInterface] processView]];
    [bgop updateProcessView:YES];
  } else {
    NSDebugLLog(@"Processes", @"Show NO operation view");
    displayedFop = -1;
    [backFopBox setContentView:backNoFopLabel];
  }
}

- (void)updateBGProcessList
{
  if (backList != nil) {
    [backList reloadData];
  }
}

@end
