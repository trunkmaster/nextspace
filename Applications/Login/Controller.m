/* -*- mode: objc -*- */
//
// Project: NEXTSPACE - Login application
//
// Copyright (C) 2014-2019 Sergii Stoian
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

#import "Controller.h"
#include <pwd.h>
#include <unistd.h>
#include <stdio.h>
#include <security/pam_appl.h>
#include <stdlib.h>
#include <string.h>

#include <systemd/sd-bus.h>
#include <wayland-client.h>
#include "ext-session-lock-v1-client-protocol.h"

@interface GSDisplayServer (LoginLockDisplay)
- (struct wl_display *)nativeWaylandDisplay;
@end

struct NativeLoginLock {
  struct wl_display *display;
  struct ext_session_lock_manager_v1 *manager;
  struct ext_session_lock_v1 *lock;
  BOOL acknowledged;
};

static void lockGlobal(void *data, struct wl_registry *registry, uint32_t name,
                       const char *interface, uint32_t version)
{
  struct NativeLoginLock *state = data;
  if (strcmp(interface, ext_session_lock_manager_v1_interface.name) == 0)
    state->manager = wl_registry_bind(registry, name, &ext_session_lock_manager_v1_interface, 1);
}

static void lockGlobalRemoved(void *data, struct wl_registry *registry, uint32_t name) {}
static const struct wl_registry_listener lockRegistry = {lockGlobal, lockGlobalRemoved};

static void lockAcknowledged(void *data, struct ext_session_lock_v1 *lock)
{
  ((struct NativeLoginLock *)data)->acknowledged = YES;
}

static void lockFinished(void *data, struct ext_session_lock_v1 *lock)
{
  /* The supervisor can recover with a fresh capability. */
  exit(1);
}

static const struct ext_session_lock_v1_listener lockListener = {lockAcknowledged, lockFinished};

static struct NativeLoginLock *beginScreenLock(GSDisplayServer *server)
{
  if (![server respondsToSelector:@selector(nativeWaylandDisplay)]) return NULL;
  struct wl_display *display = [server nativeWaylandDisplay];
  if (!display) return NULL;
  struct NativeLoginLock *state = calloc(1, sizeof(*state));
  if (!state) return NULL;
  state->display = display;
  struct wl_registry *registry = wl_display_get_registry(state->display);
  if (registry) {
    wl_registry_add_listener(registry, &lockRegistry, state);
    int synced = wl_display_roundtrip(state->display);
    wl_registry_destroy(registry);
    if (synced >= 0 && state->manager) {
      state->lock = ext_session_lock_manager_v1_lock(state->manager);
      ext_session_lock_manager_v1_destroy(state->manager);
      if (state->lock && ext_session_lock_v1_add_listener(state->lock, &lockListener, state) == 0) {
        wl_display_flush(state->display);
        return state;
      }
    }
  }
  free(state);
  return NULL;
}

struct UnlockPrompt {
  Controller *controller;
  NSString *password;
  BOOL usedPassword;
  BOOL cancelled;
};

static int unlockConversation(int count, const struct pam_message **messages,
                              struct pam_response **answer, void *context)
{
  struct UnlockPrompt *prompt = context;
  if (count <= 0 || count > PAM_MAX_NUM_MSG) return PAM_CONV_ERR;
  struct pam_response *responses = calloc(count, sizeof(*responses));
  if (!responses) return PAM_BUF_ERR;
  for (int i = 0; i < count; i++) {
    const struct pam_message *message = messages[i];
    NSString *response = nil;
    if (message->msg_style == PAM_PROMPT_ECHO_OFF && !prompt->usedPassword) {
      prompt->usedPassword = YES;
      response = prompt->password;
    } else {
      NSString *kind;
      switch (message->msg_style) {
        case PAM_PROMPT_ECHO_OFF: kind = @"secret"; break;
        case PAM_PROMPT_ECHO_ON: kind = @"visible"; break;
        case PAM_TEXT_INFO: kind = @"info"; break;
        case PAM_ERROR_MSG: kind = @"error"; break;
        default: goto failed;
      }
      NSString *label = message->msg ? [NSString stringWithUTF8String:message->msg] : nil;
      if (!label) goto failed;
      NSMutableDictionary *request = [NSMutableDictionary dictionaryWithObjectsAndKeys:
        kind, @"auth_message_type", label, @"auth_message", nil];
      [prompt->controller performSelectorOnMainThread:@selector(loginServicePrompt:)
        withObject:request waitUntilDone:YES];
      if ([[request objectForKey:@"cancelled"] boolValue]) {
        prompt->cancelled = YES;
        goto failed;
      }
      response = [request objectForKey:@"response"];
      if ((message->msg_style == PAM_PROMPT_ECHO_OFF || message->msg_style == PAM_PROMPT_ECHO_ON) && !response)
        goto failed;
    }
    if (response && !(responses[i].resp = strdup([response UTF8String]))) goto failed;
  }
  *answer = responses;
  return PAM_SUCCESS;

failed:
  for (int i = 0; i < count; i++) {
    if (responses[i].resp) explicit_bzero(responses[i].resp, strlen(responses[i].resp));
    free(responses[i].resp);
  }
  free(responses);
  return PAM_CONV_ERR;
}

static NSArray *loginAccounts(void)
{
  unsigned int minimum = 1000, maximum = 60000;
  FILE *definitions = fopen("/etc/login.defs", "r");
  if (definitions) {
    char line[256];
    while (fgets(line, sizeof(line), definitions)) {
      if (sscanf(line, " UID_MIN %u", &minimum) == 1) continue;
      sscanf(line, " UID_MAX %u", &maximum);
    }
    fclose(definitions);
  }

  NSMutableSet *names = [NSMutableSet set];
  struct passwd *account;
  setpwent();
  while ((account = getpwent())) {
    if (account->pw_uid == 0 || account->pw_uid > maximum) continue;
    /* Keep existing home accounts whose IDs predate this system's UID_MIN. */
    if (account->pw_uid < minimum && strncmp(account->pw_dir, "/home/", 6) != 0) continue;
    NSString *shell = [[NSString stringWithUTF8String:account->pw_shell] lastPathComponent];
    if ([shell isEqual:@"nologin"] || [shell isEqual:@"false"]) continue;
    NSString *name = [NSString stringWithUTF8String:account->pw_name];
    if ([name length]) [names addObject:name];
  }
  endpwent();
  return [[names allObjects] sortedArrayUsingSelector:@selector(localizedCaseInsensitiveCompare:)];
}

/* The display manager authenticates and activates the other user's session. */
static BOOL displayManagerSwitch(NSString *user)
{
  const char *seat = getenv("XDG_SEAT_PATH");
  if (!seat || !sd_bus_object_path_is_valid(seat)) return NO;
  sd_bus *bus = NULL;
  int result = sd_bus_open_system(&bus);
  if (result >= 0) result = sd_bus_set_method_call_timeout(bus, user ? 5000000 : 500000);
  int canSwitch = 0;
  if (result >= 0 && user) {
    result = sd_bus_call_method(bus, "org.freedesktop.DisplayManager", seat,
      "org.freedesktop.DisplayManager.Seat", "SwitchToUser", NULL, NULL, "ss", [user UTF8String], "");
  } else if (result >= 0) {
    result = sd_bus_get_property_trivial(bus, "org.freedesktop.DisplayManager", seat,
      "org.freedesktop.DisplayManager.Seat", "CanSwitch", NULL, 'b', &canSwitch);
  }
  sd_bus_unref(bus);
  return result >= 0 && (user || canSwitch);
}


static NSImage *LoginImage(NSString *name, NSImage *fallback)
{
  NSString *directory = [[NSBundle mainBundle] pathForResource:@"Login" ofType:@"gorm"];
  NSString *path = [directory stringByAppendingPathComponent:[name stringByAppendingPathExtension:@"tiff"]];
  NSImage *image = [[[NSImage alloc] initWithContentsOfFile:path] autorelease];
  return image ?: fallback;
}

@implementation Controller
- (void)awakeFromNib
{
  NSRect rect;

  if (didLoadPanel) return;
  didLoadPanel = YES;

  NSLog(@"awakeFromNib");

  [panelImageView setImage:LoginImage(@"Panel", [panelImageView image])];
  [fieldsImage setImage:nil];
  [fieldsLabelImage setImage:LoginImage(@"UserFieldLabels", [fieldsLabelImage image])];
  // The archived panel uses gray normal images and white/red highlighted images.
  [shutDownBtn setImage:LoginImage(@"powerbuttonup", [shutDownBtn image])];
  [shutDownBtn setAlternateImage:LoginImage(@"powerbuttondown", [shutDownBtn alternateImage])];
  [restartBtn setImage:LoginImage(@"restartbuttonup", [restartBtn image])];
  [restartBtn setAlternateImage:LoginImage(@"restartbuttondown", [restartBtn alternateImage])];

  // Adjust window size to background image size
  rect = [window frame];
  rect.size = [[panelImageView image] size];
  [window setFrame:rect display:NO];

  [shutDownBtn setRefusesFirstResponder:YES];
  [restartBtn setRefusesFirstResponder:YES];
  [fieldsImage setRefusesFirstResponder:YES];
  [fieldsLabelImage setRefusesFirstResponder:YES];
  [panelImageView setRefusesFirstResponder:YES];

  // Open preferences
  prefs = [[OSEDefaults alloc] initWithSystemDefaults];

  [hostnameField retain];
  [self displayHostname];

  [password setEchosBullets:NO];

  NSLog(@"awakeFromNib: end");
}

- (void)displayHostname
{
  char hostname[256] = {0};
  NSString *host_name = @"";
  if (gethostname(hostname, sizeof(hostname) - 1) == 0) {
    hostname[strcspn(hostname, ".")] = '\0';
    host_name = [NSString stringWithUTF8String:hostname] ?: @"";
  }
  [hostnameField setStringValue:host_name];

  if ([[self loginPreference:@"DisplayHostName"] integerValue] == 0) {
    if ([hostnameField superview] != nil) {
      [hostnameField removeFromSuperview];
    }
  } else if ([hostnameField superview] == nil) {
    [panelImageView addSubview:hostnameField];
  }
}

- (void)defaultsDidChange:(NSNotification *)notif
{
  [prefs reload];
  [self displayHostname];
}

- (void)clearFields
{
  [password setStringValue:@""];
}

- (void)applicationDidFinishLaunching:(NSNotification *)notification
{
  [self startNativeLogin];
}

- (NSString *)lastLoggedInUser
{
  return [[self loginPreference:@"RememberLastLoggedInUser"] integerValue] == 1 ?
    [[NSUserDefaults standardUserDefaults] stringForKey:@"NativeLastLoggedInUser"] : nil;
}

- (void)setLastLoggedInUser:(NSString *)user
{
  [[NSUserDefaults standardUserDefaults] setObject:user ?: @"" forKey:@"NativeLastLoggedInUser"];
  [[NSUserDefaults standardUserDefaults] synchronize];
}

- (void)setWindowVisible:(BOOL)visible
{
  [self clearFields];
  if (visible) { [window center]; [window makeKeyAndOrderFront:self]; }
  else [window orderOut:self];
}

- (void)restart:(id)sender
{
  if (NXTRunAlertPanel(_(@"Restart"), _(@"Do you really want to restart the computer?"),
      _(@"Restart"), _(@"Cancel"), nil) == NSAlertDefaultReturn)
    [self requestNativePower:OSEPowerReboot];
}

- (void)shutDown:(id)sender
{
  if (NXTRunAlertPanel(_(@"Power"), _(@"Do you really want to turn off the computer?"),
      _(@"Turn it off"), _(@"Cancel"), nil) == NSAlertDefaultReturn)
    [self requestNativePower:OSEPowerOff];
}


- (id)loginPreference:(NSString *)key
{
  id value = [prefs objectForKey:key];
  if (value) return value;
  static NSDictionary *bundled;
  if (!bundled) bundled = [[NSDictionary dictionaryWithContentsOfFile:
    [[NSBundle mainBundle] pathForResource:@"Login" ofType:nil]] retain];
  return [bundled objectForKey:key];
}
- (BOOL)isSwitchingAccount
{
  return lockedUser && ![lockedUser isEqual:[selectedAccount representedObject]];
}

- (NSString *)nativeSubmitTitle
{
  if ([self isSwitchingAccount]) return _(@"Switch User");
  return lockedUser ? _(@"Unlock") : _(@"Log In");
}

- (void)setNativeControlsEnabled:(BOOL)enabled
{
  BOOL switching = [self isSwitchingAccount];
  BOOL passwordEnabled = enabled && selectedAccount && !switching;
  if (!passwordEnabled) [window makeFirstResponder:nil];
  [accountMenu setEnabled:enabled];
  [password setEditable:passwordEnabled];
  [password setEnabled:passwordEnabled];
  [submitButton setEnabled:enabled && selectedAccount != nil];
  NSString *title = [self nativeSubmitTitle];
  if (!enabled && !nativePowerPending) title = switching ? _(@"Switching…") : _(@"Logging in...");
  [submitButton setTitle:title];
  [shutDownBtn setEnabled:enabled];
  [restartBtn setEnabled:enabled];
}

- (id<NSMenuItem>)addLoginAccount:(NSString *)name
{
  for (id<NSMenuItem> item in [accountMenu itemArray]) {
    if ([[item representedObject] isEqual:name]) return item;
  }
  NSInteger index = [accountMenu numberOfItems];
  if (index && ![[accountMenu lastItem] representedObject]) index--;
  [accountMenu insertItemWithTitle:name atIndex:index];
  id<NSMenuItem> item = [accountMenu itemAtIndex:index];
  [item setRepresentedObject:name];
  return item;
}

- (void)focusLoginControl
{
  [window makeFirstResponder:[self isSwitchingAccount] ? submitButton :
    selectedAccount ? password : accountMenu];
}

- (void)accountChanged:(NSPopUpButton *)sender
{
  id<NSMenuItem> choice = [sender selectedItem];
  if (![choice representedObject]) {
    NSMutableDictionary *prompt = [NSMutableDictionary dictionaryWithObjectsAndKeys:
      @"visible", @"auth_message_type", _(@"Enter your account name."), @"auth_message", nil];
    [self loginServicePrompt:prompt];
    NSString *name = [[prompt objectForKey:@"response"] stringByTrimmingCharactersInSet:
      [NSCharacterSet whitespaceAndNewlineCharacterSet]];
    choice = [name length] ? [self addLoginAccount:name] : selectedAccount;
    [sender selectItem:choice ?: [[sender itemArray] firstObject]];
  }
  if (choice != selectedAccount) [password setStringValue:@""];
  selectedAccount = choice;
  [self setNativeControlsEnabled:YES];
  [self focusLoginControl];
}

- (void)configureNativeFields
{
  NSRect frame = [userName frame];
  [userName setHidden:YES];
  accountMenu = [[NSPopUpButton alloc] initWithFrame:frame pullsDown:NO];
  [accountMenu setFont:[NSFont systemFontOfSize:[NSFont systemFontSize]]];
  [accountMenu setTarget:self];
  [accountMenu setAction:@selector(accountChanged:)];
  [[userName superview] addSubview:accountMenu];
  [accountMenu release];

  if (!lockedUser || canSwitchUsers) {
    for (NSString *name in loginAccounts()) [self addLoginAccount:name];
  }
  NSString *preferred = lockedUser ?: [self lastLoggedInUser];
  if ([preferred length]) {
    selectedAccount = [self addLoginAccount:preferred];
  } else {
    selectedAccount = [[accountMenu itemArray] firstObject];
  }
  if (!lockedUser) [accountMenu addItemWithTitle:_(@"Other…")];
  if (!selectedAccount) {
    [accountMenu insertItemWithTitle:_(@"Choose Account") atIndex:0];
    [[accountMenu menu] setAutoenablesItems:NO];
    [[accountMenu itemAtIndex:0] setEnabled:NO];
    [[accountMenu lastItem] setEnabled:YES];
  }
  [accountMenu selectItem:selectedAccount ?: [[accountMenu itemArray] firstObject]];

  [password setBezeled:YES];
  [password setDrawsBackground:YES];

  NSView *buttonRow = [shutDownBtn superview];
  NSRect powerFrame = [shutDownBtn frame];
  NSRect restartFrame = [restartBtn frame];
  NSRect passwordFrame = [buttonRow convertRect:[password bounds] fromView:password];
  CGFloat submitWidth = 68;
  NSRect buttonFrame = NSMakeRect(NSMaxX(passwordFrame) - submitWidth, NSMinY(powerFrame),
                                  submitWidth, NSHeight(powerFrame));
  NSRect rowBounds = [buttonRow bounds];
  CGFloat leadingInset = NSMaxX(rowBounds) - NSMaxX(powerFrame);
  CGFloat shift = NSMinX(rowBounds) + leadingInset - NSMinX(restartFrame);
  [restartBtn setFrame:NSOffsetRect(restartFrame, shift, 0)];
  [shutDownBtn setFrame:NSOffsetRect(powerFrame, shift, 0)];

  submitButton = [[NSButton alloc] initWithFrame:buttonFrame];
  [submitButton setFont:[NSFont systemFontOfSize:[NSFont smallSystemFontSize]]];
  [submitButton setTarget:self];
  [submitButton setAction:@selector(authenticate:)];
  [submitButton setImage:LoginImage(@"LoginButtonIcon", nil)];
  [submitButton setImagePosition:NSImageAbove];
  [submitButton setKeyEquivalent:@"\r"];
  [buttonRow addSubview:submitButton];
  [submitButton release];

  [accountMenu setNextKeyView:password];
  [password setNextKeyView:submitButton];
  [submitButton setNextKeyView:accountMenu];
  [self setNativeControlsEnabled:YES];
}
- (void)nativeScreensChanged:(NSNotification *)notification
{
  if (isWindowActive && [window isVisible]) [window center];
}
- (void)startNativeLogin
{
  if (getuid() == 0 || geteuid() == 0) return;
  if (![GSCurrentServer() respondsToSelector:@selector(logicalDesktopBounds)]) {
    fprintf(stderr, "Login: the native Wayland backend is required.\n");
    exit(1);
  }
  if (LoginIsScreenLock()) {
    struct passwd *account = getpwuid(getuid());
    if (account) lockedUser = [[NSString alloc] initWithUTF8String:account->pw_name];
    if (![lockedUser length] || !(nativeLock = beginScreenLock(GSCurrentServer()))) {
      fprintf(stderr, "Login: unable to acquire the private Lock Screen role.\n");
      exit(1);
    }
    canSwitchUsers = displayManagerSwitch(nil);
  } else {
    NSString *path = [[[NSProcessInfo processInfo] environment] objectForKey:@"GREETD_SOCK"];
    nativeLogin = [[GreetdSession alloc] initWithSocketPath:path delegate:self];
  }
  [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(nativeScreensChanged:)
    name:NSApplicationDidChangeScreenParametersNotification object:nil];
  [self configureNativeFields];
  [self setWindowVisible:YES];
  [self focusLoginControl];
  isWindowActive = YES;
}

- (void)unlockFinished:(NSDictionary *)result
{
  unlockPending = NO;
  if ([[result objectForKey:@"success"] boolValue] && nativeLock->acknowledged) {
    [window shrinkPanel];
    ext_session_lock_v1_unlock_and_destroy(nativeLock->lock);
    if (wl_display_roundtrip(nativeLock->display) < 0) exit(1);
    [NSApp stop:self];
    return;
  }
  [self loginServiceFinished:@{@"authentication_error": [NSNumber numberWithBool:YES],
    @"cancelled": [result objectForKey:@"cancelled"]}];
}

- (void)unlockWithPassword:(NSString *)submittedPassword
{
  NSAutoreleasePool *pool = [NSAutoreleasePool new];
  struct UnlockPrompt prompt = {.controller = self, .password = submittedPassword};
  struct pam_conv conversation = {unlockConversation, &prompt};
  pam_handle_t *handle = NULL;
  /* Use the distribution's existing unprivileged screen-lock PAM policy. */
  int status = pam_start("swaylock", [lockedUser UTF8String], &conversation, &handle);
  if (status == PAM_SUCCESS) {
    status = pam_authenticate(handle, PAM_DISALLOW_NULL_AUTHTOK);
    if (status == PAM_SUCCESS) status = pam_acct_mgmt(handle, 0);
    if (status == PAM_SUCCESS) {
      const void *authenticatedUser = NULL;
      status = pam_get_item(handle, PAM_USER, &authenticatedUser);
      if (status == PAM_SUCCESS && (!authenticatedUser || strcmp(authenticatedUser, [lockedUser UTF8String])))
        status = PAM_USER_UNKNOWN;
    }
    pam_end(handle, status);
  }
  [self performSelectorOnMainThread:@selector(unlockFinished:)
    withObject:@{@"success": [NSNumber numberWithBool:status == PAM_SUCCESS],
                 @"cancelled": [NSNumber numberWithBool:prompt.cancelled]} waitUntilDone:NO];
  [pool drain];
}

- (void)userSwitchFinished:(NSNumber *)switched
{
  unlockPending = NO;
  selectedAccount = [self addLoginAccount:lockedUser];
  [accountMenu selectItem:selectedAccount];
  [self setNativeControlsEnabled:YES];
  if (![switched boolValue])
    NXTRunAlertPanel(_(@"Switch User"), _(@"The display manager could not switch users."),
      _(@"OK"), nil, nil);
  [self focusLoginControl];
}

- (void)switchToUser:(NSString *)name
{
  NSAutoreleasePool *pool = [NSAutoreleasePool new];
  NSNumber *switched = [NSNumber numberWithBool:displayManagerSwitch(name)];
  [self performSelectorOnMainThread:@selector(userSwitchFinished:) withObject:switched waitUntilDone:NO];
  [pool drain];
}

- (void)authenticate:(id)sender
{
  if (![submitButton isEnabled]) return;
  if ([nativeLogin isActive] || unlockPending || nativePowerPending) return;
  NSString *user = [selectedAccount representedObject];
  if (![user length]) return;
  if (lockedUser && !nativeLock->acknowledged) return;
  if ([self isSwitchingAccount]) {
    if (!canSwitchUsers) return;
    unlockPending = YES;
    [self setNativeControlsEnabled:NO];
    [NSThread detachNewThreadSelector:@selector(switchToUser:) toTarget:self withObject:user];
    return;
  }
  [password validateEditing];
  NSString *submitted = [[password stringValue] copy];
  [self setNativeControlsEnabled:NO];
  [password setStringValue:@""];
  if (lockedUser) {
    unlockPending = YES;
    [NSThread detachNewThreadSelector:@selector(unlockWithPassword:) toTarget:self withObject:submitted];
    [submitted release];
    return;
  }
  NSArray *arguments = [self loginPreference:@"NativeSessionCommand"];
  if (!arguments) arguments = [NSArray arrayWithObject:@"/usr/NextSpace/bin/nextspace-wayland-session"];
  [nativeLogin authenticateUser:user password:submitted arguments:arguments];
  [submitted release];
}
- (void)loginServicePrompt:(NSMutableDictionary *)message
{
  NSString *kind = [message objectForKey:@"auth_message_type"];
  BOOL input = [kind isEqual:@"secret"] || [kind isEqual:@"visible"];
  NXTAlert *prompt = [[NXTAlert alloc] initWithTitle:_(@"Login")
    message:[message objectForKey:@"auth_message"] defaultButton:_(@"Continue")
    alternateButton:_(@"Cancel") otherButton:nil];
  NSTextField *field = nil;
  if (input) {
    field = [kind isEqual:@"secret"] ? [[NSSecureTextField alloc] initWithFrame:NSMakeRect(0,0,320,24)] :
      [[NSTextField alloc] initWithFrame:NSMakeRect(0,0,320,24)];
    [field setTarget:prompt];
    [field setAction:@selector(buttonPressed:)];
    [field setTag:NSAlertDefaultReturn];
    [prompt setAccessoryView:field];
    [[prompt panel] makeFirstResponder:field];
  }
  NSInteger result = [prompt runModal];
  if (result != NSAlertDefaultReturn) [message setObject:[NSNumber numberWithBool:YES] forKey:@"cancelled"];
  else if (input) [message setObject:[[[field stringValue] copy] autorelease] forKey:@"response"];
  [field setStringValue:@""];
  [field release]; [prompt release];
}
- (void)loginServiceWillStart:(NSString *)user
{
  [self setLastLoggedInUser:user];
  [window shrinkPanel];
  [self setWindowVisible:NO];
  isWindowActive = NO;
}
- (void)loginServiceFinished:(NSDictionary *)result
{
  if ([[result objectForKey:@"success"] boolValue]) { [NSApp stop:self]; return; }
  [password setStringValue:@""];
  [submitButton setTitle:[self nativeSubmitTitle]];
  [self setWindowVisible:YES];
  isWindowActive = YES;
  if (![[result objectForKey:@"cancelled"] boolValue]) {
    [window shakePanel];
    if (![[result objectForKey:@"authentication_error"] boolValue])
      NXTRunAlertPanel(_(@"Login"), @"%@", _(@"OK"), nil, nil,
        [result objectForKey:@"message"] ?: _(@"Unable to start the session."));
  }
  [self setNativeControlsEnabled:YES];
  [self focusLoginControl];
}
- (void)requestNativePower:(OSEPowerAction)action
{
  if ([nativeLogin isActive] || unlockPending || nativePowerPending) return;
  nativePowerPending = YES;
  [self setNativeControlsEnabled:NO];
  [password setStringValue:@""];
  [NSThread detachNewThreadSelector:@selector(nativePower:) toTarget:self
    withObject:[NSNumber numberWithUnsignedInteger:action]];
}
- (void)nativePower:(NSNumber *)action
{
  NSAutoreleasePool *pool = [NSAutoreleasePool new];
  NSError *error = nil;
  BOOL accepted = [OSEPower requestAction:[action unsignedIntegerValue] error:&error];
  NSMutableDictionary *result = [NSMutableDictionary dictionaryWithObject:[NSNumber numberWithBool:accepted] forKey:@"accepted"];
  if (error) [result setObject:[error localizedDescription] forKey:@"message"];
  [self performSelectorOnMainThread:@selector(nativePowerFinished:) withObject:result waitUntilDone:YES];
  [pool drain];
}
- (void)nativePowerFinished:(NSDictionary *)result
{
  if ([[result objectForKey:@"accepted"] boolValue]) return;
  nativePowerPending = NO;
  [self setNativeControlsEnabled:YES];
  NXTRunAlertPanel(_(@"Power"), @"%@", _(@"OK"), nil, nil,
    [result objectForKey:@"message"] ?: _(@"The power request was not accepted."));
  [self focusLoginControl];
}
@end
