#import <AppKit/AppKit.h>
#import "Preferences.h"
#import "ControlsDevice.h"

@interface Sound : NSObject <PrefsModule>
{
  NSView *view;
  NSImage *image;
  NSSlider *volume;
  NSButton *mute;
  NSTextField *level;
  NSDictionary *settings;
}
@end

@implementation Sound
- (NSString *)buttonCaption { return @"Sound Preferences"; }

- (NSImage *)buttonImage
{
  if (!image) {
    NSBundle *bundle = [NSBundle bundleForClass:[self class]];
    image = [[NSImage alloc] initWithContentsOfFile:[bundle pathForResource:@"Sound" ofType:@"tiff"]];
  }
  return image;
}

- (void)refresh
{
  ControlsReading reading = ControlsRead(settings, ControlsVolume);
  BOOL available = reading.percent >= 0;
  [mute setEnabled:available];
  [volume setEnabled:available];
  if (available) {
    [volume setIntegerValue:reading.percent];
    [mute setState:reading.muted ? NSOnState : NSOffState];
    [level setStringValue:[NSString stringWithFormat:@"%ld%%", (long)reading.percent]];
  } else {
    [mute setState:NSOffState];
    [level setStringValue:@"Unavailable"];
  }
}

- (void)changeVolume:(NSSlider *)sender
{
  BOOL changed = ControlsWrite(settings, ControlsVolume, [sender integerValue]);
  [self refresh];
  if (!changed) [level setStringValue:@"Change failed"];
}

- (void)changeMute:(NSButton *)sender
{
  BOOL changed = ControlsToggleMute(settings);
  [self refresh];
  if (!changed) [level setStringValue:@"Mute change failed"];
}

- (NSView *)view
{
  if (!view) {
    view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 374, 106)];
    NSTextField *label = [[[NSTextField alloc] initWithFrame:NSMakeRect(14, 76, 180, 20)] autorelease];
    [label setEditable:NO];
    [label setBezeled:NO];
    [label setDrawsBackground:NO];
    [label setStringValue:@"Output volume"];
    [view addSubview:label];

    volume = [[[NSSlider alloc] initWithFrame:NSMakeRect(14, 47, 208, 22)] autorelease];
    [volume setMaxValue:100];
    [volume setContinuous:NO];
    [volume setTarget:self];
    [volume setAction:@selector(changeVolume:)];
    [view addSubview:volume];

    level = [[[NSTextField alloc] initWithFrame:NSMakeRect(232, 47, 130, 22)] autorelease];
    [level setEditable:NO];
    [level setBezeled:NO];
    [level setDrawsBackground:NO];
    [view addSubview:level];

    mute = [[[NSButton alloc] initWithFrame:NSMakeRect(14, 14, 130, 22)] autorelease];
    [mute setButtonType:NSSwitchButton];
    [mute setTitle:@"Mute"];
    [mute setTarget:self];
    [mute setAction:@selector(changeMute:)];
    [view addSubview:mute];
  }
  [settings release];
  settings = [ControlsLoadSettings([NSBundle bundleForClass:[self class]]) copy];
  [self refresh];
  return view;
}

- (void)dealloc
{
  [settings release];
  [view release];
  [image release];
  [super dealloc];
}
@end
