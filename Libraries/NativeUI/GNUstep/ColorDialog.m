/* Explicit acceptance for toolkits that stage edits in a color chooser.
 * The original NSColorPanel owns its pickers, palette and window decorations.
 * GPL-2.0-or-later. */
#import "ViewHost.h"
#include "Provider.h"
#include <math.h>

@interface NXSColorDialogController : NSObject <NSTextFieldDelegate> {
@public
  NSColorPanel *panel;
  NSView *originalContent;
  NSSize originalMinimum;
  NSRect originalFrame;
  NSUInteger originalMask;
  BOOL originalAlpha, originalKeyPolicy, originalHides;
  NSButtonCell *originalDefault;
  NSView *originalFirstResponder;
  NSString *originalTitle;
  NSTextField *hex;
  NSButton *accept;
  int decision;
  BOOL updatingFromText;
}
- (void)pick:(id)sender;
- (void)cancel:(id)sender;
- (void)colorChanged:(NSNotification *)notification;
@end

static NXSColorDialogController *current;

static NSColor *rgb(NSColorPanel *panel)
{
  return [[panel color] colorUsingColorSpaceName:NSCalibratedRGBColorSpace];
}

@implementation NXSColorDialogController
- (void)colorChanged:(NSNotification *)notification
{
  if (updatingFromText) return;
  NSColor *color = rgb(panel);
  if (!color) { [accept setEnabled:NO]; return; }
  NSString *value = [NSString stringWithFormat:@"#%02lX%02lX%02lX",
    lround([color redComponent]*255), lround([color greenComponent]*255),
    lround([color blueComponent]*255)];
  [hex setStringValue:value];
  if ([hex currentEditor]) [[hex currentEditor] setString:value];
  [accept setEnabled:YES];
}
- (void)controlTextDidChange:(NSNotification *)notification
{
  if (updatingFromText) return;
  NSString *s = [[hex currentEditor] string] ?: [hex stringValue];
  if ([s hasPrefix:@"#"]) s = [s substringFromIndex:1];
  NSCharacterSet *digits = [NSCharacterSet characterSetWithCharactersInString:@"0123456789abcdefABCDEF"];
  BOOL valid = [s length] == 6 && [s rangeOfCharacterFromSet:[digits invertedSet]].location == NSNotFound;
  [accept setEnabled:valid];
  if (!valid) return;
  unsigned value = 0;
  [[NSScanner scannerWithString:s] scanHexInt:&value];
  updatingFromText = YES;
  [panel setColor:[NSColor colorWithCalibratedRed:(value >> 16)/255.0
    green:((value >> 8)&255)/255.0 blue:(value&255)/255.0 alpha:[panel alpha]]];
  updatingFromText = NO;
}
- (void)pick:(id)sender
{
  if ([accept isEnabled]) decision = NXS_COLOR_ACCEPTED;
}
- (void)cancel:(id)sender { decision = NXS_COLOR_CANCELLED; }
- (void)closed:(NSNotification *)notification { [self cancel:nil]; }
@end

static NSButton *button(NSString *title, SEL action, NSString *key)
{
  NSButton *button = [[[NSButton alloc] initWithFrame:NSZeroRect] autorelease];
  [button setTitle:title];
  [button setTarget:current];
  [button setAction:action];
  [button setKeyEquivalent:key];
  [button sizeToFit];
  return button;
}

NSWindow *nxs_gnustep_color_dialog_window(void) { return current ? current->panel : nil; }

int nxs_gnustep_color_dialog_activate(NXSColorDialog *dialog,const char *token)
{
  if (!current || dialog!=(NXSColorDialog *)current || current->decision!=NXS_COLOR_PENDING) return 0;
  NSAutoreleasePool *pool = [NSAutoreleasePool new];
  int result = nxs_host_window_activate(current->panel,token);
  [pool drain];
  return result;
}

static int valid_color(const NXSColorModel *color)
{
  if (!color || color->size < sizeof(*color)) return 0;
  const double components[] = {color->red,color->green,color->blue,color->alpha};
  for (unsigned i=0; i<4; i++)
    if (!isfinite(components[i]) || components[i]<0 || components[i]>1) return 0;
  return 1;
}

int nxs_gnustep_color_dialog_sync(NXSColorDialog *dialog,const NXSColorModel *color)
{
  if (!current || dialog!=(NXSColorDialog *)current || current->decision!=NXS_COLOR_PENDING ||
      !valid_color(color)) return 0;
  NSAutoreleasePool *pool = [NSAutoreleasePool new];
  [current->panel setColor:[NSColor colorWithCalibratedRed:color->red green:color->green
      blue:color->blue alpha:[current->panel showsAlpha]?color->alpha:1]];
  [pool drain];
  return 1;
}

NXSColorDialog *nxs_gnustep_color_dialog_open(const NXSColorModel *color, int alpha,
                                             const char *title, const char *parent)
{
  if (current || !valid_color(color) || !parent || ![NSThread isMainThread]) return NULL;
  NSAutoreleasePool *pool = [NSAutoreleasePool new];
  if (!nxs_host_initialize()) { [pool drain]; return NULL; }
  NSColorPanel *panel = [NSColorPanel sharedColorPanel];
  if ([panel isVisible] || !nxs_host_window_parent(panel,parent)) { [pool drain]; return NULL; }
  current = [NXSColorDialogController new];
  current->panel = panel;
  current->originalContent = [[panel contentView] retain];
  current->originalMinimum = [panel contentMinSize];
  current->originalFrame = [panel frame];
  current->originalMask = [current->originalContent autoresizingMask];
  current->originalAlpha = [panel showsAlpha];
  current->originalKeyPolicy = [panel becomesKeyOnlyIfNeeded];
  current->originalHides = [panel hidesOnDeactivate];
  current->originalTitle = [[panel title] copy];
  current->originalDefault = [[panel defaultButtonCell] retain];
  current->originalFirstResponder = [[panel initialFirstResponder] retain];

  NSButton *cancel = button(NSLocalizedString(@"Cancel",nil),@selector(cancel:),@"\033");
  NSButton *accept = button(NSLocalizedString(@"Select",nil),@selector(pick:),@"\r");
  current->accept = accept;
  CGFloat cancelWidth = MAX(70,NSWidth([cancel frame])+6);
  CGFloat acceptWidth = MAX(70,NSWidth([accept frame])+6);
  CGFloat buttonHeight = MAX(24,MAX(NSHeight([cancel frame]),NSHeight([accept frame])));
  CGFloat footer = buttonHeight+16;
  CGFloat width = MAX(330,136+cancelWidth+acceptWidth);
  NSView *original = current->originalContent;
  NSSize size = NSMakeSize(MAX(width,NSWidth([original bounds])),
                           MAX(250,NSHeight([original bounds]))+footer);
  NSView *container = [[[NSView alloc] initWithFrame:NSMakeRect(0,0,size.width,size.height)] autorelease];
  [panel setContentView:container];
  [panel setContentMinSize:NSMakeSize(width,current->originalMinimum.height+footer)];
  [panel setContentSize:size];
  [original setFrame:NSMakeRect(0,footer,size.width,size.height-footer)];
  [original setAutoresizingMask:NSViewWidthSizable|NSViewHeightSizable];
  [container addSubview:original];

  CGFloat acceptX = size.width-8-acceptWidth, cancelX = acceptX-6-cancelWidth;
  NSTextField *hex = [[[NSTextField alloc] initWithFrame:NSMakeRect(8,8,cancelX-16,buttonHeight)] autorelease];
  current->hex = hex;
  [hex setAutoresizingMask:NSViewWidthSizable|NSViewMaxYMargin];
  [hex setDelegate:current];
  [hex setTarget:current];
  [hex setAction:@selector(pick:)];
  [container addSubview:hex];
  [cancel setFrame:NSMakeRect(cancelX,8,cancelWidth,buttonHeight)];
  [accept setFrame:NSMakeRect(acceptX,8,acceptWidth,buttonHeight)];
  for (NSButton *item in @[cancel,accept]) {
    [item setAutoresizingMask:NSViewMinXMargin|NSViewMaxYMargin];
    [container addSubview:item];
  }
  [panel setDefaultButtonCell:[accept cell]];
  [panel setInitialFirstResponder:hex];
  [panel setBecomesKeyOnlyIfNeeded:NO];
  [panel setHidesOnDeactivate:NO];
  [panel setShowsAlpha:!!alpha];
  if (title && *title) [panel setTitle:[NSString stringWithUTF8String:title]];
  NSNotificationCenter *center = [NSNotificationCenter defaultCenter];
  [center addObserver:current selector:@selector(colorChanged:) name:NSColorPanelColorDidChangeNotification object:panel];
  [center addObserver:current selector:@selector(closed:) name:NSWindowWillCloseNotification object:panel];
  nxs_gnustep_color_dialog_sync((NXSColorDialog *)current,color);
  [NSApp activateIgnoringOtherApps:YES];
  [panel makeKeyAndOrderFront:nil];
  [hex selectText:nil];
  [pool drain];
  return (NXSColorDialog *)current;
}

int nxs_gnustep_color_dialog_result(NXSColorDialog *dialog,NXSColorModel *color)
{
  if (!current || dialog!=(NXSColorDialog *)current || !color || color->size<sizeof(*color)) return NXS_COLOR_CANCELLED;
  if (current->decision == NXS_COLOR_CANCELLED) return NXS_COLOR_CANCELLED;
  NSAutoreleasePool *pool = [NSAutoreleasePool new];
  NSColor *value = rgb(current->panel);
  if (value) *color = (NXSColorModel){.size=sizeof(*color),.red=[value redComponent],
    .green=[value greenComponent],.blue=[value blueComponent],.alpha=[value alphaComponent]};
  int result = value || current->decision == NXS_COLOR_PENDING ? current->decision : NXS_COLOR_CANCELLED;
  [pool drain];
  return result;
}

void nxs_gnustep_color_dialog_destroy(NXSColorDialog *dialog)
{
  if (!current || dialog!=(NXSColorDialog *)current) return;
  NSAutoreleasePool *pool = [NSAutoreleasePool new];
  NSColorPanel *panel = current->panel;
  [[NSNotificationCenter defaultCenter] removeObserver:current];
  [panel resignKeyWindow];
  [panel orderOut:nil];
  nxs_host_window_parent(panel,NULL);
  [panel makeFirstResponder:panel];
  [panel setInitialFirstResponder:current->originalFirstResponder];
  [panel setDefaultButtonCell:current->originalDefault];
  [current->hex setDelegate:nil];
  [current->originalContent removeFromSuperview];
  [panel setContentView:current->originalContent];
  [current->originalContent setAutoresizingMask:current->originalMask];
  [panel setContentMinSize:current->originalMinimum];
  [panel setFrame:current->originalFrame display:NO];
  [panel setTitle:current->originalTitle];
  [panel setShowsAlpha:current->originalAlpha];
  [panel setHidesOnDeactivate:current->originalHides];
  [panel setBecomesKeyOnlyIfNeeded:current->originalKeyPolicy];
  [current->originalContent release];
  [current->originalDefault release];
  [current->originalFirstResponder release];
  [current->originalTitle release];
  [current release];
  current = nil;
  [pool drain];
}
