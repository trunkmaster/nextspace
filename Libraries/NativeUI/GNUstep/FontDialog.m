/* Stage GTK's font choice in the original GNUstep font panel.
 * GPL-2.0-or-later. */
#import "ViewHost.h"
#import <AppKit/NSFontManager.h>
#import <AppKit/NSFontPanel.h>
#include "Provider.h"
#include <math.h>
#include <objc/runtime.h>
#include <stdlib.h>
#include <string.h>

/* GNUstep builds can provide the character panel without its private header. */
@interface NSPanel (NXSCharacterPanel)
+ (instancetype)sharedCharacterPanel;
@end

@interface NXSFontSession : NSObject {
@public
  NSFontPanel *panel;
  NSPanel *characters;
  NSTextView *characterFieldEditor;
  NSFontManager *manager;
  Class managerClass;
  id previousDelegate;
  NSFont *previousFont;
  NSView *previousAccessory;
  NSView *keyViewBefore, *keyViewAfter;
  NSButton *cancelKeyView, *characterKeyView;
  NSString *previousTitle;
  NSRect previousFrame;
  NSRect previousCharacterFrame;
  BOOL previousMultiple, previousKeyPolicy, previousHides;
  BOOL previousCharacterHides, previousCharacterUsesFontPanel;
  SEL previousAction;
  NXSFontFilter filter;
  void *context;
  int decision;
  char *fontName;
  double points;
}
- (BOOL)fontManager:(NSFontManager *)manager willIncludeFont:(NSString *)name;
- (void)cancel:(id)sender;
- (void)fitPanels:(NSNotification *)notification;
@end

static NXSFontSession *current;

static NSButton *font_panel_button(NSView *view,NSFontPanel *panel,const char *actionName)
{
  if ([view isKindOfClass:[NSButton class]]) {
    NSButton *button=(NSButton *)view;
    SEL action=[button action];
    if ([button target]==panel && action && strcmp(sel_getName(action),actionName)==0)
      return button;
  }
  for (NSView *child in [view subviews]) {
    NSButton *button=font_panel_button(child,panel,actionName);
    if (button) return button;
  }
  return nil;
}

/* NSFontPanel consults the delegate while changing families. Its initial
 * selection and Revert also read the manager's full face list directly. */
@interface NXSFontPanelManager : NSFontManager
@end

@implementation NXSFontPanelManager
- (NSArray *)availableMembersOfFontFamily:(NSString *)family
{
  NSArray *members=[super availableMembersOfFontFamily:family];
  if (!current || current->manager!=self || !current->filter) return members;
  NSMutableArray *allowed=[NSMutableArray arrayWithCapacity:[members count]];
  for (NSArray *member in members) {
    if ([current fontManager:self willIncludeFont:[member objectAtIndex:0]])
      [allowed addObject:member];
  }
  return allowed;
}
@end

@implementation NXSFontSession
- (BOOL)fontManager:(NSFontManager *)sender willIncludeFont:(NSString *)name
{
  return !filter || filter([name UTF8String],context);
}

- (void)cancel:(id)sender
{
  if (decision==NXS_FONT_PENDING) decision=NXS_FONT_CANCELLED;
}

- (void)fitPanels:(NSNotification *)notification
{
  NSScreen *screen=[panel screen] ?: [NSScreen mainScreen];
  NSRect chooser=[panel constrainFrameRect:[panel frame] toScreen:screen];
  BOOL showCharacters=characters && (!notification || [characters isVisible]);
  NSRect frame=showCharacters ?
    [characters constrainFrameRect:[characters frame] toScreen:screen] : NSZeroRect;
  NSRect work=[screen visibleFrame];
  CGFloat spare=NSWidth(work)-NSWidth(chooser)-NSWidth(frame);
  if (showCharacters && spare>=0 && NSIntersectsRect(frame,chooser)) {
    /* Pack the two panels side by side, moving the chooser only as far as
     * needed to keep its controls available alongside the character table. */
    CGFloat gap=MIN(spare,8);
    CGFloat min=NSMinX(work), max=NSMaxX(work)-NSWidth(chooser);
    CGFloat width=NSWidth(frame)+gap;
    CGFloat left=MAX(min+width,MIN(NSMinX(chooser),max));
    CGFloat right=MAX(min,MIN(NSMinX(chooser),max-width));
    CGFloat x=NSMinX(chooser);
    CGFloat leftMove=fabs(left-x), rightMove=fabs(right-x);
    BOOL childOnLeft=leftMove<rightMove ||
      (leftMove==rightMove && NSMidX(frame)<NSMidX(chooser));
    chooser.origin.x=childOnLeft ? left : right;
    frame.origin.x=childOnLeft ? left-width : NSMaxX(chooser)+gap;
  }
  if (!NSEqualRects(chooser,[panel frame]))
    [panel setFrame:chooser display:[panel isVisible]];
  if (showCharacters && !NSEqualRects(frame,[characters frame]))
    [characters setFrame:frame display:[characters isVisible]];
}

- (void)dealloc
{
  [previousDelegate release];
  [previousFont release];
  [previousAccessory release];
  [previousTitle release];
  free(fontName);
  [super dealloc];
}
@end

NSWindow *nxs_gnustep_font_dialog_key_window(void)
{
  if (!current) return nil;
  if ([current->characters isKeyWindow]) return current->characters;
  return [current->panel isKeyWindow] ? current->panel : nil;
}

BOOL nxs_gnustep_font_dialog_show_characters(id sender)
{
  if (!current || ![sender isKindOfClass:[NSView class]] ||
      [sender window]!=current->panel) return NO;
  if (current->decision!=NXS_FONT_PENDING) return YES;
  Class characterClass=NSClassFromString(@"GSCharacterPanel");
  if (![characterClass respondsToSelector:@selector(sharedCharacterPanel)]) return NO;
  NSPanel *characters=[characterClass sharedCharacterPanel];
  if (!characters) return NO;
  if (!current->characters) {
    /* Leave a separately presented Character Panel with its original owner. */
    if ([characters isVisible] || [characters parentWindow]) return NO;
    current->characters=characters;
    current->previousCharacterFrame=[characters frame];
    current->previousCharacterHides=[characters hidesOnDeactivate];
    [characters setHidesOnDeactivate:NO];
    /* Searching the character table must not set the staged font to the
       field editor's font via the shared font manager. */
    NSText *editor=[characters fieldEditor:YES forObject:nil];
    if ([editor isKindOfClass:[NSTextView class]]) {
      current->characterFieldEditor=(NSTextView *)editor;
      current->previousCharacterUsesFontPanel=[current->characterFieldEditor usesFontPanel];
      [current->characterFieldEditor setUsesFontPanel:NO];
    }
  }
  if ([characters parentWindow]!=current->panel)
    [current->panel addChildWindow:characters ordered:NSWindowAbove];
  [current fitPanels:nil];
  [characters makeKeyAndOrderFront:nil];
  return YES;
}

BOOL nxs_gnustep_font_dialog_action(id sender)
{
  if (!current || sender!=current->manager) return NO;
  if (current->decision!=NXS_FONT_PENDING) return YES;
  NSFont *font=[sender convertFont:[sender selectedFont]];
  const char *name=[[font fontName] UTF8String];
  double points=[font pointSize];
  if (name && isfinite(points) && points>0 &&
      (!current->filter || current->filter(name,current->context))) {
    current->fontName=strdup(name);
    if (current->fontName) {
      current->points=points;
      current->decision=NXS_FONT_ACCEPTED;
    }
  }
  return YES;
}

NXSFontDialog *nxs_gnustep_font_dialog_open(const char *name,double points,
    const char *title,const char *parent,NXSFontFilter filter,void *context)
{
  if (current || !name || !parent || !isfinite(points) || points<=0 ||
      ![NSThread isMainThread]) return NULL;
  NSAutoreleasePool *pool=[NSAutoreleasePool new];
  if (!nxs_host_initialize()) { [pool drain]; return NULL; }
  NSFont *initial=[NSFont fontWithName:[NSString stringWithUTF8String:name] size:points];
  NSFontManager *manager=[NSFontManager sharedFontManager];
  Class managerClass=object_getClass(manager);
  if (filter && managerClass!=[NSFontManager class]) { [pool drain]; return NULL; }
  NSFontPanel *panel=initial ? [manager fontPanel:YES] : nil;
  if (!panel || [panel isVisible] || !nxs_host_window_parent(panel,parent)) {
    [pool drain];
    return NULL;
  }

  current=[NXSFontSession new];
  current->panel=panel;
  current->manager=manager;
  current->managerClass=managerClass;
  current->filter=filter;
  current->context=context;
  current->previousDelegate=[[manager delegate] retain];
  current->previousFont=[[manager selectedFont] retain];
  current->previousMultiple=[manager isMultiple];
  current->previousAction=[manager action];
  current->previousAccessory=[[panel accessoryView] retain];
  current->previousTitle=[[panel title] copy];
  current->previousFrame=[panel frame];
  current->previousKeyPolicy=[panel becomesKeyOnlyIfNeeded];
  current->previousHides=[panel hidesOnDeactivate];

  NSButton *cancel=[[[NSButton alloc] initWithFrame:NSZeroRect] autorelease];
  [cancel setTitle:NSLocalizedString(@"Cancel",nil)];
  [cancel setTarget:current];
  [cancel setAction:@selector(cancel:)];
  [cancel setKeyEquivalent:@"\033"];
  [cancel sizeToFit];
  NSView *accessory=[[[NSView alloc] initWithFrame:[cancel frame]] autorelease];
  [accessory addSubview:cancel];
  [panel setAccessoryView:accessory];
  NSView *content=[panel contentView];
  NSButton *revert=font_panel_button(content,panel,"cancel:");
  NSView *before=[revert previousKeyView];
  if (before && [before nextKeyView]==revert) {
    NSButton *characters=font_panel_button(content,panel,"characterPanel:");
    if ([characters previousKeyView] || [characters nextKeyView]) characters=nil;
    current->keyViewBefore=before;
    current->keyViewAfter=revert;
    current->cancelKeyView=cancel;
    current->characterKeyView=characters;
    [before setNextKeyView:cancel];
    [cancel setNextKeyView:characters ?: revert];
    [characters setNextKeyView:revert];
  }
  [panel setBecomesKeyOnlyIfNeeded:NO];
  [panel setHidesOnDeactivate:NO];
  if (title && *title) [panel setTitle:[NSString stringWithUTF8String:title]];
  [[NSNotificationCenter defaultCenter] addObserver:current selector:@selector(cancel:)
      name:NSWindowWillCloseNotification object:panel];
  [[NSNotificationCenter defaultCenter] addObserver:current selector:@selector(fitPanels:)
      name:NSApplicationDidChangeScreenParametersNotification object:NSApp];
  if (filter) object_setClass(manager,[NXSFontPanelManager class]);
  [manager setDelegate:current];
  [manager setAction:@selector(changeFont:)];
  [manager setSelectedFont:initial isMultiple:NO];
  [panel reloadDefaultFontFamilies];
  [panel center];
  [current fitPanels:nil];
  [NSApp activateIgnoringOtherApps:YES];
  [panel makeKeyAndOrderFront:nil];
  [pool drain];
  return (NXSFontDialog *)current;
}

int nxs_gnustep_font_dialog_result(NXSFontDialog *dialog,const char **name,double *points)
{
  if (!current || dialog!=(NXSFontDialog *)current) return NXS_FONT_CANCELLED;
  if (current->decision==NXS_FONT_ACCEPTED) {
    if (name) *name=current->fontName;
    if (points) *points=current->points;
  }
  return current->decision;
}

int nxs_gnustep_font_dialog_activate(NXSFontDialog *dialog,const char *token)
{
  if (!current || dialog!=(NXSFontDialog *)current || current->decision!=NXS_FONT_PENDING)
    return 0;
  NSAutoreleasePool *pool=[NSAutoreleasePool new];
  int result=nxs_host_window_activate(current->panel,token);
  [pool drain];
  return result;
}

void nxs_gnustep_font_dialog_destroy(NXSFontDialog *dialog)
{
  if (!current || dialog!=(NXSFontDialog *)current) return;
  NSAutoreleasePool *pool=[NSAutoreleasePool new];
  NSFontPanel *panel=current->panel;
  [[NSNotificationCenter defaultCenter] removeObserver:current];
  if (current->characters) {
    NSPanel *characters=current->characters;
    [characters orderOut:nil];
    if ([characters parentWindow]==panel) [panel removeChildWindow:characters];
    [characters setFrame:current->previousCharacterFrame display:NO];
    [characters setHidesOnDeactivate:current->previousCharacterHides];
    [current->characterFieldEditor setUsesFontPanel:current->previousCharacterUsesFontPanel];
  }
  [panel resignKeyWindow];
  [panel orderOut:nil];
  nxs_host_window_parent(panel,NULL);
  if (current->keyViewBefore) {
    [current->cancelKeyView setNextKeyView:nil];
    [current->characterKeyView setNextKeyView:nil];
    [current->keyViewBefore setNextKeyView:current->keyViewAfter];
  }
  [panel setAccessoryView:current->previousAccessory];
  [panel setFrame:current->previousFrame display:NO];
  [panel setTitle:current->previousTitle];
  [panel setHidesOnDeactivate:current->previousHides];
  [panel setBecomesKeyOnlyIfNeeded:current->previousKeyPolicy];
  if (current->filter) object_setClass(current->manager,current->managerClass);
  [current->manager setAction:current->previousAction];
  [current->manager setDelegate:current->previousDelegate];
  [current->manager setSelectedFont:current->previousFont isMultiple:current->previousMultiple];
  [panel reloadDefaultFontFamilies];
  [current release];
  current=nil;
  [pool drain];
}
