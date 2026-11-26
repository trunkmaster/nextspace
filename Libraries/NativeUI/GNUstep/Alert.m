/* Present the actual GNUstep alert panel in a foreign application's event
 * loop, leaving the application in charge of its own response handlers.
 * GPL-2.0-or-later. */
#import "ViewHost.h"
#include "Provider.h"

@interface NSAlert (NXSAlertPanelSetup)
- (void)_setupPanel;
@end

@interface NXSActiveAlert : NSObject <NSWindowDelegate> {
@public
  NSAlert *alert;
  NSWindow *panel;
  NSButton *actions[3];
  unsigned count;
  int response, cancelButton;
}
- (void)selectButton:(NSButton *)sender;
@end

static NXSActiveAlert *activeAlert;

@implementation NXSActiveAlert
- (void)selectButton:(NSButton *)sender
{
  if (response!=NXS_ALERT_PENDING || ![sender isEnabled]) return;
  for (unsigned i=0; i<count; i++) {
    if (actions[i]==sender) {
      response=(int)i;
      return;
    }
  }
}

- (BOOL)windowShouldClose:(NSWindow *)sender
{
  if (response==NXS_ALERT_PENDING) response=NXS_ALERT_CLOSED;
  return NO;
}

- (void)dealloc
{
  [alert release];
  [super dealloc];
}
@end

static NSButton *find_action(NSView *view,NSInteger tag)
{
  if ([view isKindOfClass:[NSButton class]] && [view tag]==tag)
    return (NSButton *)view;
  for (NSView *child in [view subviews]) {
    NSButton *action=find_action(child,tag);
    if (action) return action;
  }
  return nil;
}

NSWindow *nxs_gnustep_alert_key_window(void)
{
  return activeAlert && [activeAlert->panel isKeyWindow] ? activeAlert->panel : nil;
}

BOOL nxs_gnustep_alert_key(NSEvent *event)
{
  if (!activeAlert || [event window]!=activeAlert->panel || [event type]!=NSKeyDown ||
      ![[event charactersIgnoringModifiers] isEqualToString:@"\033"]) return NO;
  int cancel=activeAlert->cancelButton;
  if (cancel>=0 && [activeAlert->actions[cancel] isEnabled])
    [activeAlert->actions[cancel] performClick:nil];
  else if (activeAlert->response==NXS_ALERT_PENDING)
    activeAlert->response=NXS_ALERT_CLOSED;
  return YES;
}

NXSAlert *nxs_gnustep_alert_open(const NXSAlertConfig *config)
{
  if (!config || config->size<sizeof(*config) || !config->parent || !config->message ||
      !config->buttons || !config->count || config->count>3 ||
      config->default_button < -1 || config->default_button >= (int)config->count ||
      config->cancel_button < -1 || config->cancel_button >= (int)config->count ||
      activeAlert || ![NSThread isMainThread]) return NULL;
  NSAutoreleasePool *pool=[NSAutoreleasePool new];
  if (!nxs_host_initialize()) { [pool drain]; return NULL; }
  NSAlert *alert=[[[NSAlert alloc] init] autorelease];
  if (![alert respondsToSelector:@selector(_setupPanel)]) { [pool drain]; return NULL; }
  NSAlertStyle style=NSInformationalAlertStyle;
  if (config->style==NXS_ALERT_WARNING) style=NSWarningAlertStyle;
  if (config->style==NXS_ALERT_ERROR) style=NSCriticalAlertStyle;
  [alert setAlertStyle:style];
  [alert setMessageText:[NSString stringWithUTF8String:config->message]];
  [alert setInformativeText:config->detail ? [NSString stringWithUTF8String:config->detail] : @""];

  /* GNUstep places the first action in the default position. Give it the
   * application's default and keep tags tied to the source button index. */
  unsigned order[3],count=0;
  if (config->default_button>=0) order[count++]=(unsigned)config->default_button;
  for (unsigned index=0; index<config->count; index++) {
    if ((int)index!=config->default_button) order[count++]=index;
  }
  for (unsigned slot=0; slot<count; slot++) {
    unsigned index=order[slot];
    NSString *title=config->buttons[index] ? [NSString stringWithUTF8String:config->buttons[index]] : nil;
    if (![title length]) { [pool drain]; return NULL; }
    NSButton *button=[alert addButtonWithTitle:title];
    [button setTag:NSAlertFirstButtonReturn+(NSInteger)index];
    [button setKeyEquivalent:(int)index==config->default_button ? @"\r" : @""];
  }
  [alert _setupPanel];
  NSWindow *panel=[alert window];
  if (!panel) { [pool drain]; return NULL; }
  if (config->title && *config->title) [panel setTitle:[NSString stringWithUTF8String:config->title]];
  if (!nxs_host_window_parent(panel,config->parent)) { [pool drain]; return NULL; }

  NXSActiveAlert *state=[NXSActiveAlert new];
  state->alert=[alert retain];
  state->panel=panel;
  state->count=count;
  state->response=NXS_ALERT_PENDING;
  state->cancelButton=config->cancel_button;
  for (unsigned index=0; index<count; index++) {
    NSButton *action=find_action([panel contentView],NSAlertFirstButtonReturn+(NSInteger)index);
    if (!action) { [state release]; [pool drain]; return NULL; }
    state->actions[index]=action;
    [action setTarget:state];
    [action setAction:@selector(selectButton:)];
  }
  [panel setDefaultButtonCell:config->default_button>=0 ?
      [state->actions[config->default_button] cell] : nil];
  [panel setDelegate:state];
  activeAlert=state;
  [panel center];
  [NSApp activateIgnoringOtherApps:YES];
  [panel makeKeyAndOrderFront:nil];
  [pool drain];
  return (NXSAlert *)state;
}

void nxs_gnustep_alert_destroy(NXSAlert *alert)
{
  if (!activeAlert || alert!=(NXSAlert *)activeAlert) return;
  NSAutoreleasePool *pool=[NSAutoreleasePool new];
  NXSActiveAlert *state=activeAlert;
  activeAlert=nil;
  [state->panel setDelegate:nil];
  [state->panel resignKeyWindow];
  [state->panel orderOut:nil];
  nxs_host_window_parent(state->panel,NULL);
  [state release];
  [pool drain];
}

int nxs_gnustep_alert_take_response(NXSAlert *alert)
{
  if (!activeAlert || alert!=(NXSAlert *)activeAlert) return NXS_ALERT_CLOSED;
  int response=activeAlert->response;
  activeAlert->response=NXS_ALERT_PENDING;
  return response;
}

int nxs_gnustep_alert_activate(NXSAlert *alert,const char *token)
{
  if (!activeAlert || alert!=(NXSAlert *)activeAlert) return 0;
  NSAutoreleasePool *pool=[NSAutoreleasePool new];
  int result=nxs_host_window_activate(activeAlert->panel,token);
  [pool drain];
  return result;
}

void nxs_gnustep_alert_enable_button(NXSAlert *alert,unsigned index,int enabled)
{
  if (!activeAlert || alert!=(NXSAlert *)activeAlert || index>=activeAlert->count) return;
  NSButton *action=activeAlert->actions[index];
  if ([action isEnabled]==!!enabled) return;
  NSAutoreleasePool *pool=[NSAutoreleasePool new];
  [action setEnabled:!!enabled];
  [pool drain];
}
