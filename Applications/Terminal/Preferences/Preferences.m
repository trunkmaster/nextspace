/*
  Copyright (c) 2015-2017 Sergii Stoian <stoyan255@gmail.com>

  This program is free software; you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation; either version 2 of the License, or
  (at your option) any later version.

  This program is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with this program; if not, write to the Free Software
  Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
*/

#import "../Controller.h"
#import "Preferences.h"

#import "ColorsPrefs.h"
#import "DisplayPrefs.h"
#import "LinuxPrefs.h"
#import "SelectionPrefs.h"
#import "ShellPrefs.h"
#import "StartupPrefs.h"
#import "TitleBarPrefs.h"
#import "WindowPrefs.h"
#import "ActivityPrefs.h"


@interface KeyboardPrefs : NSObject <PrefsModule>
{
  NSView *view;
  NSButton *swallow;
  NSTextField *keycode;
  NSButton *sendControlV;
  NSButton *audibleBell;
}
@end

@implementation KeyboardPrefs

+ (NSString *)name { return @"Keyboard"; }

- (id)init
{
  self = [super init];
  if (!self) return nil;

  view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 360, 155)];
  swallow = [[NSButton alloc] initWithFrame:NSMakeRect(16, 121, 310, 22)];
  [swallow setButtonType:NSSwitchButton];
  [swallow setTitle:@"Swallow Super key when Alternate is Meta"];
  [swallow setTarget:self];
  [swallow setAction:@selector(saveSwallow:)];
  [view addSubview:swallow];
  [swallow release];

  NSTextField *label = [[NSTextField alloc] initWithFrame:NSMakeRect(36, 90, 105, 22)];
  [label setStringValue:@"Super keycode"];
  [label setEditable:NO];
  [label setSelectable:NO];
  [label setBordered:NO];
  [label setDrawsBackground:NO];
  [view addSubview:label];
  [label release];

  keycode = [[NSTextField alloc] initWithFrame:NSMakeRect(145, 90, 70, 22)];
  NSNumberFormatter *formatter = [[NSNumberFormatter alloc] init];
  [formatter setAllowsFloats:NO];
  [formatter setMinimum:@0];
  [formatter setMaximum:@65535];
  [keycode setFormatter:formatter];
  [formatter release];
  [keycode setTarget:self];
  [keycode setAction:@selector(saveKeycode:)];
  [[keycode cell] setSendsActionOnEndEditing:YES];
  [view addSubview:keycode];
  [keycode release];

  sendControlV = [[NSButton alloc] initWithFrame:NSMakeRect(16, 53, 310, 22)];
  [sendControlV setButtonType:NSSwitchButton];
  [sendControlV setTitle:@"Send Control-V to the shell"];
  [sendControlV setTarget:self];
  [sendControlV setAction:@selector(saveControlV:)];
  [view addSubview:sendControlV];
  [sendControlV release];

  audibleBell = [[NSButton alloc] initWithFrame:NSMakeRect(16, 22, 310, 22)];
  [audibleBell setButtonType:NSSwitchButton];
  [audibleBell setTitle:@"Audible terminal bell"];
  [audibleBell setTarget:self];
  [audibleBell setAction:@selector(saveAudibleBell:)];
  [view addSubview:audibleBell];
  [audibleBell release];
  return self;
}

- (void)dealloc
{
  [view release];
  [super dealloc];
}

- (NSView *)view { return view; }

- (void)showWindow
{
  Defaults *defs = [Defaults shared];
  [swallow setState:[defs swallowSuperKey]];
  [keycode setEnabled:[defs swallowSuperKey]];
  [keycode setIntegerValue:[defs superKeyKeycode]];
  [sendControlV setState:[defs boolForKey:SendControlVKey]];
  [audibleBell setState:[defs audibleTerminalBell]];
}

- (void)saveSwallow:(id)sender
{
  Defaults *defs = [Defaults shared];
  [defs setBool:[sender state] == NSOnState forKey:SwallowSuperKeyKey];
  [keycode setEnabled:[defs swallowSuperKey]];
  [defs synchronize];
}

- (void)saveKeycode:(id)sender
{
  Defaults *defs = [Defaults shared];
  NSNumber *value = [sender objectValue];
  if (value && [value integerValue] >= 0 && [value integerValue] <= 65535) {
    [defs setObject:value forKey:SuperKeyKeycode];
    [defs synchronize];
  }
  [keycode setIntegerValue:[defs superKeyKeycode]];
}

- (void)saveAudibleBell:(id)sender
{
  Defaults *defs = [Defaults shared];
  [defs setBool:[sender state] == NSOnState forKey:AudibleTerminalBellKey];
  [defs synchronize];
}

- (void)saveControlV:(id)sender
{
  Defaults *defs = [Defaults shared];
  [defs setBool:[sender state] == NSOnState forKey:SendControlVKey];
  [defs synchronize];
}
@end

// This class manages key/main window state for FontPanel opening
@implementation PreferencesPanel
- (BOOL)canBecomeMainWindow
{
  return NO;
  // return fontPanelOpened;
}
- (void)fontPanelOpened:(BOOL)isOpened
{
  // fontPanelOpened = isOpened;
  if (isOpened == NO) {
    [mainWindow makeMainWindow];
    [self makeKeyAndOrderFront:mainWindow];
  }
  // else
  //   {
  //     mainWindow = [NSApp mainWindow];
  //     [self makeMainWindow];
  //   }
}
@end

@implementation Preferences

static Preferences *shared = nil;

+ shared
{
  if (shared == nil) {
    shared = [self new];
  }
  return shared;
}

- init
{
  self = shared = [super init];

  prefModules = @{
    [ActivityPrefs name] : [ActivityPrefs new],
    [ColorsPrefs name] : [ColorsPrefs new],
    [DisplayPrefs name] : [DisplayPrefs new],
    [KeyboardPrefs name] : [KeyboardPrefs new],
    [LinuxPrefs name] : [LinuxPrefs new],
    [ShellPrefs name] : [ShellPrefs new],
    [StartupPrefs name] : [StartupPrefs new],
    [TitleBarPrefs name] : [TitleBarPrefs new],
    [SelectionPrefs name] : [SelectionPrefs new],
    [WindowPrefs name] : [WindowPrefs new]
  };
  [prefModules retain];

  [[NSNotificationCenter defaultCenter] addObserver:self
                                           selector:@selector(mainWindowDidChange:)
                                               name:NSWindowDidBecomeMainNotification
                                             object:nil];

  mainWindow = [NSApp mainWindow];

  return self;
}

- (void)activatePanel
{
  if (window == nil) {
    [NSBundle loadNibNamed:@"PreferencesPanel" owner:self];
  } else {
    [self switchMode:modeBtn];
  }
  [window makeKeyAndOrderFront:nil];
}

- (void)awakeFromNib
{
  [window setFrameAutosaveName:@"Preferences"];
  [modeBtn addItemWithTitle:[KeyboardPrefs name]];
  [modeBtn selectItemAtIndex:0];
  [self switchMode:modeBtn];
}

- (void)closePanel
{
  [window close];
}

- (void)switchMode:(id)sender
{
  id<PrefsModule> module;
  NSView *moduleView;

  module = [prefModules objectForKey: [sender titleOfSelectedItem]];
  moduleView = [module view];
  if ([modeContentBox contentView] != moduleView) {
    [(NSBox *)modeContentBox setContentView:moduleView];
  }
  [module showWindow];
}

- (void)mainWindowDidChange:(NSNotification *)notif
{
  id<PrefsModule> module;

  NSLog(@"Preferences: main window now: %@", [[notif object] title]);

  if ([[NSApp delegate] preferencesForWindow:[notif object] live:NO] == nil) {
    // NSLog(@"Preferences: main window is not terminal window.");
    return;
  }

  if (mainWindow == [notif object]) {
    // NSLog(@"Preferences: main terminal window left unchanged.");
    return;
  }

  mainWindow = [notif object];

  module = [prefModules objectForKey: [modeBtn titleOfSelectedItem]];
  [module showWindow];
}

- (Defaults *)mainWindowPreferences
{
  Defaults *prefs;

  prefs = [[NSApp delegate] preferencesForWindow:mainWindow live:NO];

  // This is the case: no terminal windows opened.
  if (!prefs) {
    prefs = [Defaults shared];
  }
  return prefs;
}

// This method should be called by Preferences.bundle modules only.
// Modules will only read live preferences and never directly write them.
// This method should be called to be sure if livePreferences exists -
// and read them.
// If module wants to change default preferences must call
// 'mainWindowPreferences' (implemented above).
- (Defaults *)mainWindowLivePreferences
{
  Defaults *prefs;

  prefs = [[NSApp delegate] preferencesForWindow:mainWindow live:YES];

  if (!prefs) {
    prefs = [[NSApp delegate] preferencesForWindow:mainWindow live:NO];
  }
  // Caller wants live preferences but there's no main window visible.
  // Sample case: no Terminal window exist and Terminal Prefernces panel was
  // opened.
  if (!prefs) {
    prefs = [self mainWindowPreferences];
  }
  return prefs;
}

@end
